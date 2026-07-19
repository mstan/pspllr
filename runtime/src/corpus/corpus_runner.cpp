#include "corpus_runner.hpp"

#include "import_boundary.hpp"
#include "interpreter.hpp"
#include "machine_memory.hpp"
#include "memory_adapter.hpp"
#include "profile.hpp"
#include "prx_loader.hpp"
#include "scheduler.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace psprecomp::corpus {
namespace {

namespace pb = baremetal;
namespace pc = cpu;
namespace pl = loadcore;
namespace pm = machine;
namespace pmm = memory;
namespace pcrypto = crypto;

constexpr std::uint64_t kMaximumRegisteredArtifactBytes = 4U * 1024U * 1024U;

struct CodeFingerprint final {
  std::uint32_t relative_address{};
  std::array<std::uint32_t, 4> words{};
};

enum class HexCase : std::uint8_t { Upper, Lower };

struct FormatRule final {
  std::uint32_t relative_address{};
  std::string bytes;
  HexCase hex_case{HexCase::Upper};
  std::uint8_t argument_count{};
};

struct FixtureDescriptor final {
  std::string artifact_id;
  std::string artifact_sha256;
  std::string relocated_image_digest;
  std::uint64_t artifact_size{};
  std::uint32_t load_address{};
  std::uint32_t test_main_relative_address{};
  std::uint32_t semihost_output_relative_address{};
  std::uint32_t semihost_putchar_relative_address{};
  CodeFingerprint test_main_fingerprint;
  CodeFingerprint semihost_output_fingerprint;
  CodeFingerprint semihost_putchar_fingerprint;
  std::uint32_t initial_stack_pointer{0x09fff000U};
  std::uint32_t return_sentinel{0x0badf00cU};
  bool has_putchar{};
  std::uint8_t semihost_putchar_value{'\n'};
  std::size_t maximum_format_bytes{256U};
  std::size_t default_transcript_bytes{4096U};
  std::vector<FormatRule> formats;
  std::vector<std::uint32_t> first_compiled_block_words;
  std::uint32_t second_compiled_block_relative_address{};
  std::vector<std::uint32_t> second_compiled_block_words;
  std::uint32_t third_compiled_block_relative_address{};
  std::vector<std::uint32_t> third_compiled_block_words;
  bool inject_boundary_mutation{};
};

std::string calculate_sha256(const std::vector<std::uint8_t>& input) {
  return pcrypto::sha256(input).lower_hex();
}

bool checked_add(const std::uint32_t base, const std::uint32_t relative,
                 std::uint32_t& result) noexcept {
  const auto wide = static_cast<std::uint64_t>(base) + relative;
  if (wide > std::numeric_limits<std::uint32_t>::max()) return false;
  result = static_cast<std::uint32_t>(wide);
  return true;
}

bool valid_artifact_id(const std::string& value) noexcept {
  if (value.empty() || value.front() == '/' || value.back() == '/') {
    return false;
  }
  std::size_t segment_begin = 0U;
  for (std::size_t index = 0; index <= value.size(); ++index) {
    if (index != value.size() && value[index] != '/') {
      const auto character = value[index];
      const bool ascii_alphanumeric =
          (character >= 'a' && character <= 'z') ||
          (character >= 'A' && character <= 'Z') ||
          (character >= '0' && character <= '9');
      if (!(ascii_alphanumeric || character == '_' || character == '-' ||
            character == '.')) {
        return false;
      }
      continue;
    }
    if (index == segment_begin) return false;
    const auto count = index - segment_begin;
    if ((count == 1U && value[segment_begin] == '.') ||
        (count == 2U && value[segment_begin] == '.' &&
         value[segment_begin + 1U] == '.')) {
      return false;
    }
    segment_begin = index + 1U;
  }
  return true;
}

bool valid_lower_sha256(const std::string& value) noexcept {
  if (value.size() != 64U) return false;
  for (const auto character : value) {
    if (!((character >= '0' && character <= '9') ||
          (character >= 'a' && character <= 'f'))) {
      return false;
    }
  }
  return true;
}

bool valid_relocated_image_digest(const std::string& value) {
  static constexpr char kPrefix[] = "sha256:relocated-image-v1:";
  const std::string prefix(kPrefix);
  return value.size() == prefix.size() + 64U &&
         value.compare(0U, prefix.size(), prefix) == 0 &&
         valid_lower_sha256(value.substr(prefix.size()));
}

bool in_import_stub(const pb::LoadedPrx& image,
                    const std::uint32_t address) noexcept {
  for (const auto& library : image.imports) {
    for (std::size_t index = 0; index < library.function_nids.size(); ++index) {
      const auto stub = static_cast<std::uint64_t>(library.function_stubs) +
                        static_cast<std::uint64_t>(index) * 8U;
      if (stub <= address && static_cast<std::uint64_t>(address) < stub + 8U) {
        return true;
      }
    }
  }
  return false;
}

bool range_inside_segment(const pb::LoadedPrx& image,
                          const std::uint32_t address,
                          const std::uint32_t size) noexcept {
  const auto begin = static_cast<std::uint64_t>(address);
  const auto end = begin + size;
  for (const auto& segment : image.segments) {
    const auto segment_begin =
        static_cast<std::uint64_t>(segment.runtime_address);
    const auto segment_end = segment_begin + segment.size();
    if (segment_begin <= begin && end <= segment_end) return true;
  }
  return false;
}

bool range_overlaps_segment(const pb::LoadedPrx& image,
                            const std::uint32_t address,
                            const std::uint32_t size) noexcept {
  const auto begin = static_cast<std::uint64_t>(address);
  const auto end = begin + size;
  for (const auto& segment : image.segments) {
    const auto segment_begin =
        static_cast<std::uint64_t>(segment.runtime_address);
    const auto segment_end = segment_begin + segment.size();
    if (begin < segment_end && segment_begin < end) return true;
  }
  return false;
}

bool read_unattached_image_word(const pb::LoadedPrx& image,
                                const std::uint32_t address,
                                std::uint32_t& value) noexcept {
  for (const auto& segment : image.segments) {
    if (address < segment.runtime_address) continue;
    const auto offset = static_cast<std::uint64_t>(address) -
                        static_cast<std::uint64_t>(segment.runtime_address);
    if (offset > segment.bytes.size() ||
        segment.bytes.size() - static_cast<std::size_t>(offset) < 4U) {
      continue;
    }
    const auto at = static_cast<std::size_t>(offset);
    value = static_cast<std::uint32_t>(segment.bytes[at]) |
            (static_cast<std::uint32_t>(segment.bytes[at + 1U]) << 8U) |
            (static_cast<std::uint32_t>(segment.bytes[at + 2U]) << 16U) |
            (static_cast<std::uint32_t>(segment.bytes[at + 3U]) << 24U);
    return true;
  }
  return false;
}

void append_u32_le(std::vector<std::uint8_t>& bytes,
                   const std::uint32_t value) {
  for (unsigned int shift = 0U; shift < 32U; shift += 8U) {
    bytes.push_back(static_cast<std::uint8_t>(value >> shift));
  }
}

std::string relocated_image_digest(const pb::LoadedPrx& image) {
  static constexpr char kDomain[] = "psprecomp.relocated-image.v1";
  std::vector<const pb::LoadedSegment*> ordered;
  ordered.reserve(image.segments.size());
  std::size_t total = sizeof(kDomain);
  for (const auto& segment : image.segments) {
    if (segment.bytes.size() >
        std::numeric_limits<std::size_t>::max() - total - 8U) {
      throw std::length_error("relocated corpus image is too large to hash");
    }
    total += 8U + segment.bytes.size();
    ordered.push_back(&segment);
  }
  std::sort(ordered.begin(), ordered.end(), [](const auto* left,
                                               const auto* right) {
    return left->runtime_address < right->runtime_address;
  });
  std::vector<std::uint8_t> canonical;
  canonical.reserve(total);
  canonical.insert(canonical.end(), kDomain, kDomain + sizeof(kDomain));
  for (const auto* segment : ordered) {
    if (segment->bytes.size() >
        static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max())) {
      throw std::length_error("relocated corpus segment is too large to hash");
    }
    append_u32_le(canonical, segment->runtime_address);
    append_u32_le(canonical,
                  static_cast<std::uint32_t>(segment->bytes.size()));
    canonical.insert(canonical.end(), segment->bytes.begin(),
                     segment->bytes.end());
  }
  return "sha256:relocated-image-v1:" + calculate_sha256(canonical);
}

enum class BoundaryKind : std::uint8_t {
  None,
  FormatOutput,
  CharacterOutput,
  Returned,
  Import,
};

class StrictBoundary final : public pc::InstructionBoundary {
 public:
  StrictBoundary(const pb::LoadedPrx& image, const std::uint32_t output,
                 const std::uint32_t putchar,
                 const bool has_putchar,
                 const std::uint32_t sentinel) noexcept
      : imports_(image),
        output_(output),
        putchar_(putchar),
        has_putchar_(has_putchar),
        sentinel_(sentinel) {}

  bool stop_before(const pc::CoreId core,
                   const pc::CpuState& state) noexcept override {
    kind_ = BoundaryKind::None;
    if (core != pc::CoreId::Main) return false;
    // Imports have priority even if a future caller supplies an invalid
    // overlapping manifest. They can never be reclassified as semihost I/O.
    if (imports_.stop_before(core, state)) {
      kind_ = BoundaryKind::Import;
      return true;
    }
    if (state.pc == output_) {
      kind_ = BoundaryKind::FormatOutput;
      return true;
    }
    if (has_putchar_ && state.pc == putchar_) {
      kind_ = BoundaryKind::CharacterOutput;
      return true;
    }
    if (state.pc == sentinel_) {
      kind_ = BoundaryKind::Returned;
      return true;
    }
    return false;
  }

  [[nodiscard]] BoundaryKind kind() const noexcept { return kind_; }
  [[nodiscard]] const pb::PrxImportBoundary& imports() const noexcept {
    return imports_;
  }

 private:
  pb::PrxImportBoundary imports_;
  std::uint32_t output_{};
  std::uint32_t putchar_{};
  bool has_putchar_{};
  std::uint32_t sentinel_{};
  BoundaryKind kind_{BoundaryKind::None};
};

bool fetch_word(pmm::MachineMemory& memory, const pc::CpuState& state,
                const std::uint32_t address, std::uint32_t& value,
                std::string& detail) {
  pc::MemoryFault fault;
  if (memory.fetch_u32(state, address, value, fault)) return true;
  detail = "guest instruction fetch rejected at " +
           std::to_string(address) + ": " + fault.message;
  return false;
}

bool verify_fingerprint(pmm::MachineMemory& memory, const pc::CpuState& state,
                        const std::uint32_t load_address,
                        const CodeFingerprint& fingerprint,
                        std::string& detail) {
  std::uint32_t address = 0U;
  if (!checked_add(load_address, fingerprint.relative_address, address)) {
    detail = "fingerprint address overflow";
    return false;
  }
  for (std::size_t index = 0; index < fingerprint.words.size(); ++index) {
    std::uint32_t actual = 0U;
    const auto byte_offset = static_cast<std::uint32_t>(index * 4U);
    if (address > std::numeric_limits<std::uint32_t>::max() - byte_offset ||
        !fetch_word(memory, state, address + byte_offset, actual, detail)) {
      return false;
    }
    if (actual != fingerprint.words[index]) {
      detail = "code fingerprint mismatch at " +
               std::to_string(address + byte_offset);
      return false;
    }
  }
  return true;
}

bool read_byte(pmm::MachineMemory& memory, const pc::CpuState& state,
               const std::uint32_t address, std::uint8_t& value,
               std::string& detail) {
  pc::MemoryFault fault;
  std::uint32_t word = 0U;
  if (!memory.cpu_read(state, pmm::CpuReadKind::Data, address, 1U, word,
                       fault)) {
    detail = "guest byte read rejected at " + std::to_string(address) +
             ": " + fault.message;
    return false;
  }
  value = static_cast<std::uint8_t>(word);
  return true;
}

bool append_hex8(std::string& output, const std::uint32_t value,
                 const std::size_t maximum, const HexCase hex_case) {
  if (output.size() > maximum || maximum - output.size() < 8U) return false;
  constexpr char kUpper[] = "0123456789ABCDEF";
  constexpr char kLower[] = "0123456789abcdef";
  const auto* digits = hex_case == HexCase::Upper ? kUpper : kLower;
  for (unsigned int shift = 28U;; shift -= 4U) {
    output.push_back(digits[(value >> shift) & 0xfU]);
    if (shift == 0U) break;
  }
  return true;
}

bool coherent_frontier(const pc::CpuState& state,
                       const std::uint32_t address) noexcept {
  return address <= std::numeric_limits<std::uint32_t>::max() - 4U &&
         state.pc == address && state.next_pc == address + 4U &&
         !state.in_delay_slot && state.delay_slot_owner_pc == 0U;
}

bool validate_semihost_frontier(pmm::MachineMemory& memory,
                                const pc::CpuState& state,
                                const pb::LoadedPrx& image,
                                const std::uint32_t target,
                                const std::uint32_t other_target,
                                const std::uint32_t sentinel,
                                std::string& detail) {
  if (!coherent_frontier(state, target)) {
    detail = "semihost entry has an incoherent PC/delay frontier";
    return false;
  }
  const auto resume = state.read_gpr(31U);
  if ((resume & 3U) != 0U || resume == target || resume == other_target ||
      resume == sentinel || in_import_stub(image, resume) ||
      !range_inside_segment(image, resume, 4U)) {
    detail = "semihost return address is not a valid guest instruction";
    return false;
  }
  std::uint32_t return_word = 0U;
  return fetch_word(memory, state, resume, return_word, detail);
}

bool coherent_return_frontier(const pc::CpuState& state,
                              const std::uint32_t sentinel) noexcept {
  return coherent_frontier(state, sentinel) &&
         state.read_gpr(31U) == sentinel;
}

bool format_output_call(pmm::MachineMemory& memory, pc::CpuState& state,
                        const pb::LoadedPrx& image,
                        const FixtureDescriptor& fixture,
                        const std::uint32_t output,
                        const std::uint32_t putchar,
                        const std::size_t transcript_budget,
                        std::string& transcript, std::string& detail) {
  if (!validate_semihost_frontier(memory, state, image, output, putchar,
                                  fixture.return_sentinel, detail)) {
    return false;
  }
  const auto format_address = state.read_gpr(4U);
  if (format_address < fixture.load_address) {
    detail = "format string is outside the registered allowlist";
    return false;
  }
  const auto relative = format_address - fixture.load_address;
  const FormatRule* rule = nullptr;
  for (const auto& candidate : fixture.formats) {
    if (candidate.relative_address == relative) {
      rule = &candidate;
      break;
    }
  }
  if (rule == nullptr || rule->bytes.size() + 1U >
                             fixture.maximum_format_bytes) {
    detail = "format string is outside the registered allowlist";
    return false;
  }
  for (std::size_t index = 0; index <= rule->bytes.size(); ++index) {
    std::uint8_t actual = 0U;
    if (format_address > std::numeric_limits<std::uint32_t>::max() - index ||
        !read_byte(memory, state,
                   format_address + static_cast<std::uint32_t>(index), actual,
                   detail)) {
      return false;
    }
    const auto expected = index == rule->bytes.size()
                              ? 0U
                              : static_cast<std::uint8_t>(rule->bytes[index]);
    if (actual != expected) {
      detail = "registered format bytes changed at runtime";
      return false;
    }
  }

  std::string staged;
  std::size_t argument = 0U;
  for (std::size_t index = 0; index < rule->bytes.size(); ++index) {
    const auto character = static_cast<std::uint8_t>(rule->bytes[index]);
    if (character != static_cast<std::uint8_t>('%')) {
      if (staged.size() >= transcript_budget ||
          transcript.size() > transcript_budget - staged.size() - 1U) {
        detail = "transcript limit reached";
        return false;
      }
      staged.push_back(static_cast<char>(character));
      continue;
    }
    std::array<std::uint8_t, 3> suffix{};
    for (std::size_t suffix_index = 0; suffix_index < suffix.size();
         ++suffix_index) {
      ++index;
      if (index >= rule->bytes.size()) {
        detail = "registered output policy has a truncated token";
        return false;
      }
      suffix[suffix_index] =
          static_cast<std::uint8_t>(rule->bytes[index]);
    }
    const auto expected_case = rule->hex_case == HexCase::Upper ? 'X' : 'x';
    if (suffix != std::array<std::uint8_t, 3>{
                      {'0', '8', static_cast<std::uint8_t>(expected_case)}}) {
      detail = "registered output policy contains an invalid token";
      return false;
    }
    if (argument >= 4U) {
      detail = "output format exceeds the pinned four-word PSP EABI lane";
      return false;
    }
    const auto value =
        state.read_gpr(static_cast<std::uint8_t>(5U + argument));
    if (transcript.size() > transcript_budget ||
        !append_hex8(staged, value, transcript_budget - transcript.size(),
                     rule->hex_case)) {
      detail = "transcript limit reached";
      return false;
    }
    ++argument;
  }
  if (argument != rule->argument_count) {
    detail = "registered output policy argument count is inconsistent";
    return false;
  }
  const auto call_size = staged.size();
  if (call_size > static_cast<std::size_t>(
                      std::numeric_limits<std::uint32_t>::max())) {
    detail = "output call result exceeds the guest return register";
    return false;
  }
  const auto resume = state.read_gpr(31U);
  transcript.append(staged);
  state.write_gpr(2U, static_cast<std::uint32_t>(call_size));
  state.pc = resume;
  state.next_pc = resume + 4U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
  return true;
}

bool append_character_call(pmm::MachineMemory& memory, pc::CpuState& state,
                           const pb::LoadedPrx& image,
                           const FixtureDescriptor& fixture,
                           const std::uint32_t putchar,
                           const std::uint32_t output,
                           const std::size_t transcript_budget,
                           std::string& transcript, std::string& detail) {
  if (!validate_semihost_frontier(memory, state, image, putchar, output,
                                  fixture.return_sentinel, detail)) {
    return false;
  }
  const auto value = state.read_gpr(4U);
  if (value != fixture.semihost_putchar_value) {
    detail = "semihost character is outside its manifest lane";
    return false;
  }
  if (transcript.size() == transcript_budget) {
    detail = "transcript limit reached";
    return false;
  }
  const auto resume = state.read_gpr(31U);
  transcript.push_back(static_cast<char>(value));
  state.write_gpr(2U, value);
  state.pc = resume;
  state.next_pc = resume + 4U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
  return true;
}

FormatRule upper_rule(const std::uint32_t rva, const char* bytes,
                      const std::uint8_t arguments) {
  return {rva, bytes, HexCase::Upper, arguments};
}

FormatRule lower_rule(const std::uint32_t rva, const char* bytes) {
  return {rva, bytes, HexCase::Lower, 1U};
}

FixtureDescriptor lsu_fixture() {
  FixtureDescriptor fixture;
  fixture.artifact_id = "pspautotests/cpu/lsu/lsu.prx";
  fixture.artifact_sha256 =
      "3f3e9816d516432291d40d6bcfc72f2b6def9526c14f23bcd8a7ec4411cafcd5";
  fixture.relocated_image_digest =
      "sha256:relocated-image-v1:1df86226ec3f09053017a667886fb385aa4ae3fe5d8bd6a1cf0798bfd8d9cbaa";
  fixture.artifact_size = 130362U;
  fixture.load_address = 0x08804000U;
  fixture.test_main_relative_address = 0x1a3cU;
  fixture.semihost_output_relative_address = 0x5000U;
  fixture.semihost_putchar_relative_address = 0x5094U;
  fixture.test_main_fingerprint = {
      0x1a3cU, {{0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U}}};
  fixture.semihost_output_fingerprint = {
      0x5000U, {{0x27bdffd0U, 0xafa60018U, 0x00803021U, 0x3c040882U}}};
  fixture.semihost_putchar_fingerprint = {
      0x5094U, {{0x00802821U, 0x3c040882U, 0x8c84c04cU, 0x0a2040f3U}}};
  fixture.has_putchar = true;
  fixture.maximum_format_bytes = 64U;
  fixture.formats = {
      upper_rule(0x15b14U, "lwr_0_0 0x%08X\n", 1U),
      upper_rule(0x15b24U, "lwr_1_0 0x%08X\n", 1U),
      upper_rule(0x15b34U, "lwr_2_0 0x%08X\n", 1U),
      upper_rule(0x15b44U, "lwr_3_0 0x%08X\n", 1U),
      upper_rule(0x15b54U, "lwl_0_0 0x%08X\n", 1U),
      upper_rule(0x15b64U, "lwl_1_0 0x%08X\n", 1U),
      upper_rule(0x15b74U, "lwl_2_0 0x%08X\n", 1U),
      upper_rule(0x15b84U, "lwl_3_0 0x%08X\n", 1U),
      upper_rule(0x15b94U, "swr_0_0 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15bbcU, "swr_1_0 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15be4U, "swr_2_0 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15c0cU, "swr_3_0 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15c34U, "swl_0_0 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15c5cU, "swl_1_0 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15c84U, "swl_2_0 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15cacU, "swl_3_0 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15cd4U, "lwr_0_7 0x%08X\n", 1U),
      upper_rule(0x15ce4U, "lwr_1_7 0x%08X\n", 1U),
      upper_rule(0x15cf4U, "lwr_2_7 0x%08X\n", 1U),
      upper_rule(0x15d04U, "lwr_3_7 0x%08X\n", 1U),
      upper_rule(0x15d14U, "lwl_0_7 0x%08X\n", 1U),
      upper_rule(0x15d24U, "lwl_1_7 0x%08X\n", 1U),
      upper_rule(0x15d34U, "lwl_2_7 0x%08X\n", 1U),
      upper_rule(0x15d44U, "lwl_3_7 0x%08X\n", 1U),
      upper_rule(0x15d54U, "swr_0_7 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15d7cU, "swr_1_7 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15da4U, "swr_2_7 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15dccU, "swr_3_7 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15df4U, "swl_0_7 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15e1cU, "swl_1_7 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15e44U, "swl_2_7 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15e6cU, "swl_3_7 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15e94U, "lwr_NEG0_5 0x%08X\n", 1U),
      upper_rule(0x15ea8U, "lwr_NEG1_5 0x%08X\n", 1U),
      upper_rule(0x15ebcU, "lwr_NEG2_5 0x%08X\n", 1U),
      upper_rule(0x15ed0U, "lwr_NEG3_5 0x%08X\n", 1U),
      upper_rule(0x15ee4U, "lwl_NEG0_5 0x%08X\n", 1U),
      upper_rule(0x15ef8U, "lwl_NEG1_5 0x%08X\n", 1U),
      upper_rule(0x15f0cU, "lwl_NEG2_5 0x%08X\n", 1U),
      upper_rule(0x15f20U, "lwl_NEG3_5 0x%08X\n", 1U),
      upper_rule(0x15f34U, "lwr_NEG0_5 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15f60U, "lwr_NEG1_5 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15f8cU, "lwr_NEG2_5 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15fb8U, "lwr_NEG3_5 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x15fe4U, "lwl_NEG0_5 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x16010U, "lwl_NEG1_5 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x1603cU, "lwl_NEG2_5 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
      upper_rule(0x16068U, "lwl_NEG3_5 0x%08X, 0x%08X, 0x%08X, 0x%08X\n", 4U),
  };
  return fixture;
}

FixtureDescriptor cpu_branch_fixture() {
  FixtureDescriptor fixture;
  fixture.artifact_id = "pspautotests/cpu/cpu_alu/cpu_branch.prx";
  fixture.artifact_sha256 =
      "d35f1f38efce70594d7ad207fab2fdc4ad22cf4bc386b85df1ff4db6a6ef954d";
  fixture.relocated_image_digest =
      "sha256:relocated-image-v1:2ab344c71bc201ac6f1df7855c16cecc60030f9396160fc42e38374e7109fc35";
  fixture.artifact_size = 138762U;
  fixture.load_address = 0x08804000U;
  fixture.test_main_relative_address = 0x063cU;
  fixture.semihost_output_relative_address = 0x4028U;
  fixture.test_main_fingerprint = {
      0x063cU, {{0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U}}};
  fixture.semihost_output_fingerprint = {
      0x4028U, {{0x27bdffd0U, 0xafa60018U, 0x00803021U, 0x3c040882U}}};
  fixture.maximum_format_bytes = 64U;
  fixture.formats = {
      lower_rule(0x17b20U, "jal: ra order: %08x\n"),
      lower_rule(0x17b38U, "jalr: ra order: %08x\n"),
      lower_rule(0x17b50U, "jalr: non-ra: %08x\n"),
      lower_rule(0x17b64U, "jalr: non-ra order: %08x\n"),
      lower_rule(0x17b80U, "jalr: rs/rd match: %08x\n"),
      lower_rule(0x17b9cU, "bltzal: ra order: %08x\n"),
      lower_rule(0x17bb4U, "bltzall: ra order: %08x\n"),
      lower_rule(0x17bd0U, "bgezal: ra order: %08x\n"),
      lower_rule(0x17be8U, "bgezall: ra order: %08x\n"),
  };
  fixture.first_compiled_block_words = {
      0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
      0xafc40000U, 0xafc50004U, 0x0e2010d0U, 0x00000000U,
  };
  fixture.second_compiled_block_relative_address = 0x0340U;
  fixture.second_compiled_block_words = {
      0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
      0x2402ffffU, 0xafc20000U, 0x8fc20000U, 0x03e05021U,
      0x24080000U, 0x0e2010deU, 0x241f0002U,
  };
  fixture.third_compiled_block_relative_address = 0x0378U;
  fixture.third_compiled_block_words = {
      0x03e01021U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bb20U, 0x8fc50000U, 0x0e20200aU, 0x03c0e821U,
  };
  return fixture;
}

bool descriptor_well_formed(const FixtureDescriptor& fixture) {
  if (!valid_artifact_id(fixture.artifact_id) ||
      !valid_lower_sha256(fixture.artifact_sha256) ||
      !valid_relocated_image_digest(fixture.relocated_image_digest) ||
      fixture.artifact_size == 0U ||
      fixture.artifact_size > kMaximumRegisteredArtifactBytes ||
      fixture.maximum_format_bytes == 0U ||
      fixture.default_transcript_bytes == 0U || fixture.formats.empty() ||
      fixture.test_main_fingerprint.relative_address !=
          fixture.test_main_relative_address ||
      fixture.semihost_output_fingerprint.relative_address !=
          fixture.semihost_output_relative_address ||
      (fixture.has_putchar &&
       fixture.semihost_putchar_fingerprint.relative_address !=
           fixture.semihost_putchar_relative_address) ||
      (!fixture.has_putchar &&
       (fixture.semihost_putchar_relative_address != 0U ||
        fixture.semihost_putchar_fingerprint.relative_address != 0U))) {
    return false;
  }
  if (!fixture.first_compiled_block_words.empty()) {
    if (fixture.first_compiled_block_words.size() != 8U ||
        fixture.test_main_relative_address >
            std::numeric_limits<std::uint32_t>::max() - 32U) {
      return false;
    }
    for (std::size_t index = 0U;
         index < fixture.test_main_fingerprint.words.size(); ++index) {
      if (fixture.first_compiled_block_words[index] !=
          fixture.test_main_fingerprint.words[index]) {
        return false;
      }
    }
  }
  if (fixture.second_compiled_block_words.empty()) {
    if (fixture.second_compiled_block_relative_address != 0U) return false;
  } else if (fixture.second_compiled_block_words.size() != 11U ||
             (fixture.second_compiled_block_relative_address & 3U) != 0U ||
             fixture.second_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 44U) {
    return false;
  }
  if (fixture.third_compiled_block_words.empty()) {
    if (fixture.third_compiled_block_relative_address != 0U) return false;
  } else if (fixture.third_compiled_block_words.size() != 8U ||
             (fixture.third_compiled_block_relative_address & 3U) != 0U ||
             fixture.third_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 32U) {
    return false;
  }
  for (std::size_t index = 0; index < fixture.formats.size(); ++index) {
    const auto& rule = fixture.formats[index];
    if (rule.bytes.empty() || rule.bytes.size() + 1U >
                                  fixture.maximum_format_bytes ||
        rule.argument_count > 4U) {
      return false;
    }
    std::size_t parsed_arguments = 0U;
    for (std::size_t byte = 0; byte < rule.bytes.size(); ++byte) {
      if (rule.bytes[byte] == '\0') return false;
      if (rule.bytes[byte] != '%') continue;
      const auto token_case = rule.hex_case == HexCase::Upper ? 'X' : 'x';
      if (byte + 3U >= rule.bytes.size() || rule.bytes[byte + 1U] != '0' ||
          rule.bytes[byte + 2U] != '8' ||
          rule.bytes[byte + 3U] != token_case) {
        return false;
      }
      ++parsed_arguments;
      byte += 3U;
    }
    if (parsed_arguments != rule.argument_count) return false;
    for (std::size_t other = index + 1U; other < fixture.formats.size();
         ++other) {
      if (fixture.formats[other].relative_address == rule.relative_address) {
        return false;
      }
    }
  }
  return true;
}

std::optional<FixtureDescriptor> registered_fixture(
    const std::string& artifact_id) {
  if (artifact_id == "pspautotests/cpu/lsu/lsu.prx") return lsu_fixture();
  if (artifact_id == "pspautotests/cpu/cpu_alu/cpu_branch.prx") {
    return cpu_branch_fixture();
  }
  return std::nullopt;
}

RunResult reject_manifest(const std::string& detail) {
  RunResult result;
  result.status = RunStatus::ManifestMismatch;
  result.detail = detail;
  return result;
}

struct PreparedFixture final {
  pb::LoadedPrx loaded;
  std::shared_ptr<pmm::MachineMemory> memory;
  pc::CpuState main{pc::CoreId::Main};
  pc::CpuState media_engine{pc::CoreId::MediaEngine};
  std::uint32_t test_main{};
  std::uint32_t output{};
  std::uint32_t putchar{};
  std::vector<std::uint32_t> first_compiled_block_words;
  std::uint32_t second_compiled_block{};
  std::vector<std::uint32_t> second_compiled_block_words;
  std::uint32_t third_compiled_block{};
  std::vector<std::uint32_t> third_compiled_block_words;
};

struct InternalPreparation final {
  std::string detail;
  std::unique_ptr<PreparedFixture> fixture;

  [[nodiscard]] bool ready() const noexcept { return fixture != nullptr; }
};

InternalPreparation reject_preparation(std::string detail) {
  InternalPreparation result;
  result.detail = std::move(detail);
  return result;
}

InternalPreparation prepare_registered_fixture(
    const std::string& artifact_path, const FixtureDescriptor& fixture) {
  if (!descriptor_well_formed(fixture)) {
    return reject_preparation("registered corpus descriptor is inconsistent");
  }
  std::error_code size_error;
  const auto host_size = std::filesystem::file_size(artifact_path, size_error);
  if (size_error) {
    return reject_preparation("corpus artifact could not be sized");
  }
  if (host_size != fixture.artifact_size ||
      host_size > kMaximumRegisteredArtifactBytes) {
    return reject_preparation(
        "corpus artifact size does not match its registry");
  }
  std::ifstream stream(artifact_path, std::ios::binary);
  if (!stream) {
    return reject_preparation("corpus artifact could not be opened");
  }
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(host_size));
  stream.read(reinterpret_cast<char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
  if (!stream || stream.peek() != std::ifstream::traits_type::eof()) {
    return reject_preparation("corpus artifact could not be read exactly");
  }
  if (calculate_sha256(bytes) != fixture.artifact_sha256) {
    return reject_preparation(
        "corpus artifact SHA-256 does not match its registry");
  }

  std::uint32_t test_main = 0U;
  std::uint32_t output = 0U;
  std::uint32_t putchar = 0U;
  std::uint32_t second_compiled_block = 0U;
  std::uint32_t third_compiled_block = 0U;
  if (!checked_add(fixture.load_address,
                   fixture.test_main_relative_address, test_main) ||
      !checked_add(fixture.load_address,
                   fixture.semihost_output_relative_address, output) ||
      (fixture.has_putchar &&
       !checked_add(fixture.load_address,
                    fixture.semihost_putchar_relative_address, putchar)) ||
      (!fixture.second_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.second_compiled_block_relative_address,
                    second_compiled_block)) ||
      (!fixture.third_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.third_compiled_block_relative_address,
                    third_compiled_block)) ||
      (fixture.load_address & 3U) != 0U || (test_main & 3U) != 0U ||
      (output & 3U) != 0U ||
      (fixture.has_putchar && (putchar & 3U) != 0U) ||
      (fixture.initial_stack_pointer & 7U) != 0U ||
      (fixture.return_sentinel & 3U) != 0U ||
      fixture.return_sentinel >
          std::numeric_limits<std::uint32_t>::max() - 4U ||
      fixture.return_sentinel == test_main ||
      fixture.return_sentinel == output ||
      (fixture.has_putchar &&
       (fixture.return_sentinel == putchar || output == putchar ||
        putchar == test_main)) ||
      output == test_main ||
      (!fixture.first_compiled_block_words.empty() &&
       test_main > std::numeric_limits<std::uint32_t>::max() -
                       static_cast<std::uint32_t>(
                           fixture.first_compiled_block_words.size() * 4U)) ||
      (!fixture.second_compiled_block_words.empty() &&
       second_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.second_compiled_block_words.size() * 4U)) ||
      (!fixture.third_compiled_block_words.empty() &&
       third_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.third_compiled_block_words.size() * 4U))) {
    return reject_preparation("registered corpus runtime addresses are invalid");
  }

  pb::LoadedPrx loaded;
  try {
    loaded = pb::PrxImage::parse(std::move(bytes)).load(fixture.load_address);
  } catch (const std::exception& error) {
    return reject_preparation(std::string("corpus PRX rejected: ") +
                              error.what());
  }
  if (!range_inside_segment(loaded, test_main, 16U) ||
      !range_inside_segment(loaded, output, 16U) ||
      (fixture.has_putchar && !range_inside_segment(loaded, putchar, 16U))) {
    return reject_preparation(
        "corpus executable boundary is outside its image");
  }
  if (in_import_stub(loaded, output) ||
      (fixture.has_putchar && in_import_stub(loaded, putchar))) {
    return reject_preparation(
        "semihost boundary overlaps an imported stub");
  }
  if (in_import_stub(loaded, fixture.return_sentinel) ||
      range_overlaps_segment(loaded, fixture.return_sentinel, 4U)) {
    return reject_preparation(
        "corpus return sentinel overlaps its image or an import");
  }
  for (const auto& rule : fixture.formats) {
    std::uint32_t format_address = 0U;
    if (!checked_add(fixture.load_address, rule.relative_address,
                     format_address) ||
        !range_inside_segment(
            loaded, format_address,
            static_cast<std::uint32_t>(rule.bytes.size() + 1U))) {
      return reject_preparation(
          "registered format is outside the corpus image");
    }
  }

  const auto post_relocation_digest = relocated_image_digest(loaded);
  if (post_relocation_digest != fixture.relocated_image_digest) {
    return reject_preparation(
        "corpus relocated-image SHA-256 does not match its registry");
  }
  std::vector<std::uint32_t> first_compiled_block_words;
  first_compiled_block_words.reserve(
      fixture.first_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.first_compiled_block_words.size(); ++index) {
    const auto address =
        test_main + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.first_compiled_block_words[index]) {
      return reject_preparation(
          "registered first compiled block changed after relocation");
    }
    first_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> second_compiled_block_words;
  second_compiled_block_words.reserve(
      fixture.second_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.second_compiled_block_words.size(); ++index) {
    const auto address =
        second_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.second_compiled_block_words[index]) {
      return reject_preparation(
          "registered second compiled block changed after relocation");
    }
    second_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> third_compiled_block_words;
  third_compiled_block_words.reserve(
      fixture.third_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.third_compiled_block_words.size(); ++index) {
    const auto address =
        third_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.third_compiled_block_words[index]) {
      return reject_preparation(
          "registered third compiled block changed after relocation");
    }
    third_compiled_block_words.push_back(actual);
  }

  auto memory = std::make_shared<pmm::MachineMemory>(
      pm::MachineProfile::locked_01g_661(0U));
  try {
    auto adapter = pl::MemoryAdapter::create(memory);
    adapter->attach(loaded);
    adapter->seal();
  } catch (const std::exception& error) {
    return reject_preparation(std::string("corpus installation rejected: ") +
                              error.what());
  }

  pc::CpuState main(pc::CoreId::Main, test_main,
                    pc::EntryContext::PspProcess);
  main.write_gpr(4U, 0U);
  main.write_gpr(5U, 0U);
  main.write_gpr(29U, fixture.initial_stack_pointer);
  main.write_gpr(31U, fixture.return_sentinel);
  main.provenance = {fixture.artifact_id,
                     ".text",
                     "hash-pinned test-main",
                     post_relocation_digest,
                     "PrxImage+MemoryAdapter",
                     1U};
  std::string verification_detail;
  if (!verify_fingerprint(*memory, main, fixture.load_address,
                          fixture.test_main_fingerprint,
                          verification_detail) ||
      !verify_fingerprint(*memory, main, fixture.load_address,
                          fixture.semihost_output_fingerprint,
                          verification_detail) ||
      (fixture.has_putchar &&
       !verify_fingerprint(*memory, main, fixture.load_address,
                           fixture.semihost_putchar_fingerprint,
                           verification_detail))) {
    return reject_preparation(verification_detail);
  }

  auto prepared = std::make_unique<PreparedFixture>();
  prepared->loaded = std::move(loaded);
  prepared->memory = std::move(memory);
  prepared->main = std::move(main);
  prepared->media_engine.runnable = false;
  prepared->test_main = test_main;
  prepared->output = output;
  prepared->putchar = putchar;
  prepared->first_compiled_block_words =
      std::move(first_compiled_block_words);
  prepared->second_compiled_block = second_compiled_block;
  prepared->second_compiled_block_words =
      std::move(second_compiled_block_words);
  prepared->third_compiled_block = third_compiled_block;
  prepared->third_compiled_block_words =
      std::move(third_compiled_block_words);
  InternalPreparation result;
  result.fixture = std::move(prepared);
  return result;
}

}  // namespace

class PreparedCpuBranchAuthority final {
 public:
  PreparedCpuBranchAuthority(
      baremetal::LoadedPrx image,
      std::shared_ptr<memory::MachineMemory> machine_memory,
      FixtureDescriptor registered_fixture,
      cpu::ExecutionProvenance registered_provenance,
      const std::uint32_t output_address,
      const std::uint32_t first_format_address,
      const std::uint32_t resume_address)
      : memory(std::move(machine_memory)),
        loaded(std::move(image)),
        installation_owner(loaded.memory.get()),
        fixture(std::move(registered_fixture)),
        provenance(std::move(registered_provenance)),
        output(output_address),
        first_format(first_format_address),
        resume(resume_address),
        boundary(loaded, output, 0U, false, fixture.return_sentinel) {}

  PreparedCpuBranchAuthority(const PreparedCpuBranchAuthority&) = delete;
  PreparedCpuBranchAuthority& operator=(
      const PreparedCpuBranchAuthority&) = delete;

  std::shared_ptr<memory::MachineMemory> memory;
  baremetal::LoadedPrx loaded;
  const baremetal::LoadedPrxMemory* installation_owner{};
  FixtureDescriptor fixture;
  cpu::ExecutionProvenance provenance;
  std::uint32_t output{};
  std::uint32_t first_format{};
  std::uint32_t resume{};
  StrictBoundary boundary;
  bool serviced{};
};

std::string sha256_hex(const std::vector<std::uint8_t>& bytes) {
  return calculate_sha256(bytes);
}

PreparedCpuBranchFirstBlock prepare_cpu_branch_first_block(
    const std::string& artifact_path) {
  PreparedCpuBranchFirstBlock result;
  try {
    const auto descriptor = cpu_branch_fixture();
    auto preparation = prepare_registered_fixture(artifact_path, descriptor);
    if (!preparation.ready()) {
      result.status = PreparationStatus::ManifestMismatch;
      result.detail = std::move(preparation.detail);
      return result;
    }
    auto prepared = std::move(preparation.fixture);
    result.begin_pc = prepared->test_main;
    result.end_pc =
        prepared->test_main + static_cast<std::uint32_t>(
                                  prepared->first_compiled_block_words.size() *
                                  4U);
    result.words = std::move(prepared->first_compiled_block_words);
    result.second_begin_pc = prepared->second_compiled_block;
    result.second_end_pc = prepared->second_compiled_block +
                           static_cast<std::uint32_t>(
                               prepared->second_compiled_block_words.size() *
                               4U);
    result.second_words =
        std::move(prepared->second_compiled_block_words);
    result.third_begin_pc = prepared->third_compiled_block;
    result.third_end_pc = prepared->third_compiled_block +
                          static_cast<std::uint32_t>(
                              prepared->third_compiled_block_words.size() *
                              4U);
    result.third_words =
        std::move(prepared->third_compiled_block_words);
    std::uint32_t first_format = 0U;
    if (descriptor.formats.empty() ||
        !checked_add(descriptor.load_address,
                     descriptor.formats.front().relative_address,
                     first_format)) {
      throw std::logic_error(
          "registered cpu_branch first-output policy is inconsistent");
    }
    const auto resume = result.third_end_pc;
    auto authority = std::make_shared<PreparedCpuBranchAuthority>(
        std::move(prepared->loaded), prepared->memory, descriptor,
        prepared->main.provenance, prepared->output, first_format, resume);
    result.memory = std::shared_ptr<pmm::MachineMemory>(
        authority, authority->memory.get());
    result.authority_ = std::move(authority);
    result.main = std::move(prepared->main);
    result.media_engine = std::move(prepared->media_engine);
    result.status = PreparationStatus::Ready;
    return result;
  } catch (const std::exception& error) {
    PreparedCpuBranchFirstBlock failure;
    failure.status = PreparationStatus::HostFailure;
    failure.detail = error.what();
    return failure;
  } catch (...) {
    PreparedCpuBranchFirstBlock failure;
    failure.status = PreparationStatus::HostFailure;
    failure.detail = "unknown host exception during corpus preparation";
    return failure;
  }
}

cpu::InstructionBoundary* cpu_branch_first_output_boundary(
    PreparedCpuBranchFirstBlock& prepared) noexcept {
  const auto& authority = prepared.authority_;
  if (!prepared.ready() || authority == nullptr || prepared.memory == nullptr ||
      prepared.memory.get() != authority->memory.get() ||
      authority->loaded.memory.get() != authority->installation_owner) {
    return nullptr;
  }
  return &authority->boundary;
}

CpuBranchFirstOutputResult service_cpu_branch_first_output(
    PreparedCpuBranchFirstBlock& prepared) noexcept {
  const auto reject = [](const CpuBranchFirstOutputStatus status,
                         std::string detail) {
    CpuBranchFirstOutputResult result;
    result.status = status;
    result.detail = std::move(detail);
    return result;
  };
  try {
    const auto& authority = prepared.authority_;
    if (!prepared.ready() || authority == nullptr) {
      return reject(CpuBranchFirstOutputStatus::NotReady,
                    "cpu_branch first-output authority is not ready");
    }
    if (authority->serviced) {
      return reject(CpuBranchFirstOutputStatus::AlreadyServiced,
                    "cpu_branch first output was already serviced");
    }
    if (prepared.memory == nullptr ||
        prepared.memory.get() != authority->memory.get() ||
        authority->loaded.memory.get() != authority->installation_owner ||
        authority->installation_owner == nullptr ||
        prepared.main.core != pc::CoreId::Main || !prepared.main.runnable ||
        prepared.media_engine.core != pc::CoreId::MediaEngine ||
        prepared.media_engine.runnable ||
        prepared.main.provenance.module != authority->provenance.module ||
        prepared.main.provenance.segment != authority->provenance.segment ||
        prepared.main.provenance.edge != authority->provenance.edge ||
        prepared.main.provenance.post_relocation_digest !=
            authority->provenance.post_relocation_digest ||
        prepared.main.provenance.last_executable_writer !=
            authority->provenance.last_executable_writer ||
        prepared.main.provenance.instruction_visibility_epoch !=
            authority->provenance.instruction_visibility_epoch) {
      return reject(CpuBranchFirstOutputStatus::IdentityMismatch,
                    "cpu_branch first-output prepared identity changed");
    }
    if (authority->boundary.kind() != BoundaryKind::FormatOutput) {
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch first output boundary was not observed");
    }
    if (!coherent_frontier(prepared.main, authority->output) ||
        prepared.main.read_gpr(31U) != authority->resume ||
        prepared.main.read_gpr(4U) != authority->first_format) {
      return reject(CpuBranchFirstOutputStatus::OutputRejected,
                    "cpu_branch first output frontier is not the pinned call");
    }

    std::string detail;
    if (!verify_fingerprint(*authority->memory, prepared.main,
                            authority->fixture.load_address,
                            authority->fixture.semihost_output_fingerprint,
                            detail)) {
      return reject(CpuBranchFirstOutputStatus::LiveFingerprintMismatch,
                    "live semihost " + detail);
    }

    auto staged_state = prepared.main;
    std::string staged_transcript;
    constexpr std::size_t kFirstOutputBytes = 24U;
    if (!format_output_call(*authority->memory, staged_state,
                            authority->loaded, authority->fixture,
                            authority->output, 0U, kFirstOutputBytes,
                            staged_transcript, detail) ||
        staged_transcript.size() != kFirstOutputBytes ||
        staged_state.pc != authority->resume ||
        staged_state.next_pc != authority->resume + 4U ||
        staged_state.in_delay_slot ||
        staged_state.delay_slot_owner_pc != 0U ||
        staged_state.read_gpr(2U) !=
            static_cast<std::uint32_t>(kFirstOutputBytes)) {
      if (detail.empty()) {
        detail = "cpu_branch first output violated its fixed service policy";
      }
      return reject(CpuBranchFirstOutputStatus::OutputRejected,
                    std::move(detail));
    }

    CpuBranchFirstOutputResult result;
    result.status = CpuBranchFirstOutputStatus::Serviced;
    result.output_calls = 1U;
    result.transcript = std::move(staged_transcript);
    prepared.main.write_gpr(2U, staged_state.read_gpr(2U));
    prepared.main.pc = staged_state.pc;
    prepared.main.next_pc = staged_state.next_pc;
    prepared.main.in_delay_slot = false;
    prepared.main.delay_slot_owner_pc = 0U;
    authority->serviced = true;
    return result;
  } catch (const std::exception& error) {
    return reject(CpuBranchFirstOutputStatus::HostFailure, error.what());
  } catch (...) {
    return reject(CpuBranchFirstOutputStatus::HostFailure,
                  "unknown host exception during cpu_branch output service");
  }
}

static RunResult run_internal(const std::string& artifact_path,
                               const FixtureDescriptor& fixture,
                               const std::size_t instruction_budget,
                               const std::size_t transcript_budget) {
  if (transcript_budget == 0U ||
      transcript_budget > fixture.default_transcript_bytes) {
    return reject_manifest("corpus transcript budget is outside its fixture");
  }
  auto preparation = prepare_registered_fixture(artifact_path, fixture);
  if (!preparation.ready()) return reject_manifest(preparation.detail);
  auto prepared = std::move(preparation.fixture);
  auto& loaded = prepared->loaded;
  auto& memory = prepared->memory;
  auto& main = prepared->main;
  auto& media_engine = prepared->media_engine;
  const auto output = prepared->output;
  const auto putchar = prepared->putchar;
  std::string verification_detail;
  if (fixture.inject_boundary_mutation) {
    std::uint32_t original = 0U;
    pc::MemoryFault fault;
    if (!fetch_word(*memory, main, output, original, verification_detail) ||
        !memory->cpu_write(main, output, original ^ 1U, 4U, fault) ||
        !memory->cache_operation(
            main, pmm::CacheOperation::DataWritebackInvalidate, output, 4U,
            fault) ||
        !memory->cache_operation(main,
                                 pmm::CacheOperation::InstructionInvalidate,
                                 output, 4U, fault)) {
      return reject_manifest(
          "live-boundary mutation probe could not expose changed code");
    }
  }

  pc::Interpreter interpreter;
  pc::InstructionTiming timing;
  pc::CooperativeScheduler scheduler;
  StrictBoundary boundary(loaded, output, putchar, fixture.has_putchar,
                          fixture.return_sentinel);
  RunResult result;
  result.final_state = main;
  while (result.instructions < instruction_budget) {
    const auto remaining = instruction_budget - result.instructions;
    const auto summary = scheduler.run(main, media_engine, *memory, interpreter,
                                       remaining, timing, nullptr, &boundary);
    result.instructions += summary.instructions;
    result.cycle = summary.cycle;
    result.boundary_pc = main.pc;
    if (summary.reason == pc::StopReason::CpuFault) {
      result.status = RunStatus::CpuFault;
      result.detail = main.fault.message;
      break;
    }
    if (summary.reason == pc::StopReason::NoRunnableCpu) {
      result.status = RunStatus::NoRunnableCpu;
      result.detail = "corpus main CPU became unrunnable";
      break;
    }
    if (summary.reason == pc::StopReason::InstructionBudget) {
      // The scheduler checks instruction boundaries before a step but returns
      // immediately after consuming its exact budget. Recognize only the
      // out-of-image return sentinel at that post-retirement frontier; no
      // semihost call or import receives work beyond the instruction budget.
      if (main.pc == fixture.return_sentinel) {
        result.status = coherent_return_frontier(
                            main, fixture.return_sentinel)
                            ? RunStatus::HarnessAssistedComplete
                            : RunStatus::ReturnRejected;
        if (result.status == RunStatus::ReturnRejected) {
          result.detail = "corpus return sentinel has an incoherent frontier";
        }
      } else {
        result.status = RunStatus::InstructionBudget;
        result.detail = "corpus instruction budget exhausted";
      }
      break;
    }
    if (boundary.kind() == BoundaryKind::Returned) {
      result.status = coherent_return_frontier(main, fixture.return_sentinel)
                          ? RunStatus::HarnessAssistedComplete
                          : RunStatus::ReturnRejected;
      if (result.status == RunStatus::ReturnRejected) {
        result.detail = "corpus return sentinel has an incoherent frontier";
      }
      break;
    }
    if (boundary.kind() == BoundaryKind::Import) {
      result.status = RunStatus::UnexpectedImport;
      const auto* library = boundary.imports().library();
      result.detail = "unexpected import " +
                      std::string(library == nullptr ? "<unknown>" :
                                                        library->name) +
                      " NID " +
                      std::to_string(boundary.imports().function_nid());
      break;
    }
    if (boundary.kind() != BoundaryKind::FormatOutput &&
        boundary.kind() != BoundaryKind::CharacterOutput) {
      result.status = RunStatus::OutputRejected;
      result.detail = "scheduler reported an unclassified corpus boundary";
      break;
    }
    verification_detail.clear();
    const auto& live_fingerprint =
        boundary.kind() == BoundaryKind::FormatOutput
            ? fixture.semihost_output_fingerprint
            : fixture.semihost_putchar_fingerprint;
    if (!verify_fingerprint(*memory, main, fixture.load_address,
                            live_fingerprint, verification_detail)) {
      result.status = RunStatus::ManifestMismatch;
      result.detail = "live semihost " + verification_detail;
      break;
    }
    const bool output_ok = boundary.kind() == BoundaryKind::FormatOutput
                               ? format_output_call(*memory, main, loaded,
                                                    fixture, output, putchar,
                                                    transcript_budget,
                                                    result.transcript,
                                                    result.detail)
                               : append_character_call(*memory, main, loaded,
                                                       fixture, putchar,
                                                       output,
                                                       transcript_budget,
                                                       result.transcript,
                                                       result.detail);
    if (!output_ok) {
      result.status = RunStatus::OutputRejected;
      break;
    }
    ++result.output_calls;
  }
  if (result.instructions == instruction_budget &&
      result.status == RunStatus::ManifestMismatch) {
    result.status = RunStatus::InstructionBudget;
    result.detail = "corpus instruction budget exhausted";
  }
  result.final_state = main;
  result.boundary_pc = main.pc;
  result.memory_digest = memory->drain_and_snapshot();
  return result;
}

namespace {

RunResult unknown_fixture(const std::string& detail) {
  RunResult result;
  result.status = RunStatus::UnknownFixture;
  result.detail = detail;
  return result;
}

RunResult host_failure(const std::string& detail) {
  RunResult result;
  result.status = RunStatus::HostFailure;
  result.detail = detail;
  return result;
}

bool apply_rejection_probe(FixtureDescriptor& fixture,
                           const RejectionProbe probe) {
  switch (probe) {
    case RejectionProbe::None:
      return true;
    case RejectionProbe::LiveFingerprintMismatch:
      fixture.test_main_fingerprint.words[2] ^= 1U;
      return true;
    case RejectionProbe::LiveBoundaryFingerprintMismatch:
      fixture.inject_boundary_mutation = true;
      return true;
    case RejectionProbe::UnalignedEntry:
      ++fixture.test_main_relative_address;
      fixture.test_main_fingerprint.relative_address =
          fixture.test_main_relative_address;
      return true;
    case RejectionProbe::EntryAtImport:
      fixture.test_main_relative_address =
          fixture.artifact_id == "pspautotests/cpu/lsu/lsu.prx" ? 0x15624U
                                                                  : 0x175e8U;
      fixture.test_main_fingerprint = {
          fixture.test_main_relative_address,
          {{0x03e00008U, 0x00000000U, 0x03e00008U, 0x00000000U}}};
      return true;
    case RejectionProbe::EntryAtGatedInstruction:
      if (fixture.artifact_id != "pspautotests/cpu/lsu/lsu.prx") return false;
      fixture.test_main_relative_address = 0x8a24U;
      fixture.test_main_fingerprint = {
          0x8a24U, {{0x70020024U, 0x70000026U, 0x00000000U, 0x00000000U}}};
      return true;
    case RejectionProbe::InvalidOutputReturnAddress:
      if (fixture.artifact_id != "pspautotests/cpu/lsu/lsu.prx") return false;
      fixture.semihost_output_relative_address = 0x1a4cU;
      fixture.semihost_output_fingerprint = {
          0x1a4cU, {{0xafc40000U, 0xafc50004U, 0x0e20128dU, 0x00000000U}}};
      return true;
    case RejectionProbe::DelaySlotOutputEntry:
      if (fixture.artifact_id != "pspautotests/cpu/lsu/lsu.prx") return false;
      fixture.semihost_output_relative_address = 0x1a58U;
      fixture.semihost_output_fingerprint = {
          0x1a58U, {{0x00000000U, 0x0e2013e3U, 0x00000000U, 0x0e201539U}}};
      return true;
    case RejectionProbe::DisallowedFormatAddress:
      if (fixture.formats.empty()) return false;
      fixture.formats.erase(fixture.formats.begin());
      return true;
    case RejectionProbe::FormatContentMismatch:
      if (fixture.formats.empty() || fixture.formats.front().bytes.empty()) {
        return false;
      }
      fixture.formats.front().bytes.front() ^= 1;
      return true;
    case RejectionProbe::InvalidPutcharValue:
      if (!fixture.has_putchar) return false;
      fixture.semihost_putchar_value = '\r';
      return true;
    case RejectionProbe::OutputAtImport:
      fixture.semihost_output_relative_address =
          fixture.artifact_id == "pspautotests/cpu/lsu/lsu.prx" ? 0x15624U
                                                                  : 0x175e8U;
      fixture.semihost_output_fingerprint = {
          fixture.semihost_output_relative_address,
          {{0x03e00008U, 0x00000000U, 0x03e00008U, 0x00000000U}}};
      return true;
    case RejectionProbe::DuplicateBoundary:
      fixture.has_putchar = true;
      fixture.semihost_putchar_relative_address =
          fixture.semihost_output_relative_address;
      fixture.semihost_putchar_fingerprint = fixture.semihost_output_fingerprint;
      return true;
    case RejectionProbe::SentinelInImage:
      fixture.return_sentinel =
          fixture.load_address + fixture.test_main_relative_address + 4U;
      return true;
    case RejectionProbe::HostException:
      throw std::runtime_error("injected corpus host exception");
  }
  return false;
}

}  // namespace

RunResult run_registered(const std::string& artifact_path,
                         const std::string& canonical_artifact_id,
                         const std::size_t instruction_budget,
                         const std::size_t transcript_budget) {
  try {
    const auto fixture = registered_fixture(canonical_artifact_id);
    if (!fixture) {
      return unknown_fixture("corpus artifact ID is not registered");
    }
    return run_internal(artifact_path, *fixture, instruction_budget,
                        transcript_budget);
  } catch (const std::exception& error) {
    return host_failure(std::string("corpus host failure: ") + error.what());
  } catch (...) {
    return host_failure("corpus host failure: unknown exception");
  }
}

RunResult run_rejection_probe(const std::string& artifact_path,
                              const std::string& canonical_artifact_id,
                              const std::size_t instruction_budget,
                              const RejectionProbe probe,
                              const std::size_t transcript_budget) {
  try {
    auto fixture = registered_fixture(canonical_artifact_id);
    if (!fixture) {
      return unknown_fixture("corpus artifact ID is not registered");
    }
    if (!apply_rejection_probe(*fixture, probe)) {
      return reject_manifest("rejection probe is unavailable for this fixture");
    }
    return run_internal(artifact_path, *fixture, instruction_budget,
                        transcript_budget);
  } catch (const std::exception& error) {
    return host_failure(std::string("corpus host failure: ") + error.what());
  } catch (...) {
    return host_failure("corpus host failure: unknown exception");
  }
}

}  // namespace psprecomp::corpus
