#include "corpus_runner.hpp"

#include "import_boundary.hpp"
#include "interpreter.hpp"
#include "machine_memory.hpp"
#include "memory_adapter.hpp"
#include "profile.hpp"
#include "prx_loader.hpp"
#include "scheduler.hpp"

#include <array>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <memory>
#include <sstream>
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

std::uint32_t rotate_right(const std::uint32_t value,
                           const unsigned int count) noexcept {
  return (value >> count) | (value << (32U - count));
}

std::string calculate_sha256(const std::vector<std::uint8_t>& input) {
  static constexpr std::array<std::uint32_t, 64> kRound{{
      0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
      0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
      0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
      0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
      0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
      0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
      0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
      0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
      0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
      0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
      0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
      0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
      0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
      0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
      0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
      0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U,
  }};
  std::array<std::uint32_t, 8> hash{{
      0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
      0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U,
  }};
  if (input.size() >
      (std::numeric_limits<std::uint64_t>::max() - 72U) / 8U) {
    throw std::length_error("corpus artifact is too large to hash");
  }
  std::vector<std::uint8_t> message = input;
  const auto bit_length = static_cast<std::uint64_t>(message.size()) * 8U;
  message.push_back(0x80U);
  while ((message.size() & 63U) != 56U) message.push_back(0U);
  for (unsigned int shift = 56U;; shift -= 8U) {
    message.push_back(static_cast<std::uint8_t>(bit_length >> shift));
    if (shift == 0U) break;
  }
  for (std::size_t block = 0; block < message.size(); block += 64U) {
    std::array<std::uint32_t, 64> words{};
    for (std::size_t index = 0; index < 16U; ++index) {
      const auto at = block + index * 4U;
      words[index] = (static_cast<std::uint32_t>(message[at]) << 24U) |
                     (static_cast<std::uint32_t>(message[at + 1U]) << 16U) |
                     (static_cast<std::uint32_t>(message[at + 2U]) << 8U) |
                     static_cast<std::uint32_t>(message[at + 3U]);
    }
    for (std::size_t index = 16U; index < words.size(); ++index) {
      const auto s0 = rotate_right(words[index - 15U], 7U) ^
                      rotate_right(words[index - 15U], 18U) ^
                      (words[index - 15U] >> 3U);
      const auto s1 = rotate_right(words[index - 2U], 17U) ^
                      rotate_right(words[index - 2U], 19U) ^
                      (words[index - 2U] >> 10U);
      words[index] = words[index - 16U] + s0 + words[index - 7U] + s1;
    }
    std::uint32_t a = hash[0];
    std::uint32_t b = hash[1];
    std::uint32_t c = hash[2];
    std::uint32_t d = hash[3];
    std::uint32_t e = hash[4];
    std::uint32_t f = hash[5];
    std::uint32_t g = hash[6];
    std::uint32_t h = hash[7];
    for (std::size_t index = 0; index < words.size(); ++index) {
      const auto sum1 = rotate_right(e, 6U) ^ rotate_right(e, 11U) ^
                        rotate_right(e, 25U);
      const auto choose = (e & f) ^ (~e & g);
      const auto temp1 = h + sum1 + choose + kRound[index] + words[index];
      const auto sum0 = rotate_right(a, 2U) ^ rotate_right(a, 13U) ^
                        rotate_right(a, 22U);
      const auto majority = (a & b) ^ (a & c) ^ (b & c);
      const auto temp2 = sum0 + majority;
      h = g;
      g = f;
      f = e;
      e = d + temp1;
      d = c;
      c = b;
      b = a;
      a = temp1 + temp2;
    }
    hash[0] += a;
    hash[1] += b;
    hash[2] += c;
    hash[3] += d;
    hash[4] += e;
    hash[5] += f;
    hash[6] += g;
    hash[7] += h;
  }
  std::ostringstream result;
  result << std::hex << std::setfill('0');
  for (const auto word : hash) result << std::setw(8) << word;
  return result.str();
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
                 const std::uint32_t sentinel) noexcept
      : imports_(image),
        output_(output),
        putchar_(putchar),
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
    if (state.pc == putchar_) {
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
                 const std::size_t maximum) {
  if (output.size() > maximum || maximum - output.size() < 8U) return false;
  constexpr char kHex[] = "0123456789ABCDEF";
  for (unsigned int shift = 28U;; shift -= 4U) {
    output.push_back(kHex[(value >> shift) & 0xfU]);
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
                        const ExecutionManifest& manifest,
                        const std::uint32_t output,
                        const std::uint32_t putchar,
                        std::string& transcript, std::string& detail) {
  if (!validate_semihost_frontier(memory, state, image, output, putchar,
                                  manifest.return_sentinel, detail)) {
    return false;
  }
  std::string staged;
  const auto format_address = state.read_gpr(4U);
  std::size_t argument = 0U;
  bool terminated = false;
  for (std::size_t index = 0; index < manifest.maximum_format_bytes;
       ++index) {
    if (format_address > std::numeric_limits<std::uint32_t>::max() - index) {
      detail = "format string address overflow";
      return false;
    }
    std::uint8_t character = 0U;
    if (!read_byte(memory, state,
                   format_address + static_cast<std::uint32_t>(index),
                   character, detail)) {
      return false;
    }
    if (character == 0U) {
      terminated = true;
      break;
    }
    if (character != static_cast<std::uint8_t>('%')) {
      if (staged.size() >= manifest.maximum_transcript_bytes ||
          transcript.size() > manifest.maximum_transcript_bytes -
                                  staged.size() - 1U) {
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
      if (index >= manifest.maximum_format_bytes ||
          format_address >
              std::numeric_limits<std::uint32_t>::max() - index ||
          !read_byte(memory, state,
                     format_address + static_cast<std::uint32_t>(index),
                     suffix[suffix_index], detail)) {
        if (detail.empty()) detail = "truncated output format";
        return false;
      }
    }
    if (suffix != std::array<std::uint8_t, 3>{{'0', '8', 'X'}}) {
      detail = "output format is outside the literal/%08X lane";
      return false;
    }
    std::uint32_t value = 0U;
    // This PSP EABI artifact passes the fourth variadic word in t0. The lane
    // deliberately stops there; stack variadics are not inferred from one
    // compiler output.
    if (argument >= 4U) {
      detail = "output format exceeds the pinned four-word PSP EABI lane";
      return false;
    }
    value = state.read_gpr(static_cast<std::uint8_t>(5U + argument));
    if (transcript.size() > manifest.maximum_transcript_bytes ||
        !append_hex8(staged, value,
                     manifest.maximum_transcript_bytes -
                         transcript.size())) {
      detail = "transcript limit reached";
      return false;
    }
    ++argument;
  }
  if (!terminated) {
    detail = "output format is not terminated within its manifest limit";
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
                           const ExecutionManifest& manifest,
                           const std::uint32_t putchar,
                           const std::uint32_t output,
                           std::string& transcript, std::string& detail) {
  if (!validate_semihost_frontier(memory, state, image, putchar, output,
                                  manifest.return_sentinel, detail)) {
    return false;
  }
  const auto value = state.read_gpr(4U);
  if (value != manifest.semihost_putchar_value) {
    detail = "semihost character is outside its manifest lane";
    return false;
  }
  if (transcript.size() == manifest.maximum_transcript_bytes) {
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

RunResult reject_manifest(const std::string& detail) {
  RunResult result;
  result.status = RunStatus::ManifestMismatch;
  result.detail = detail;
  return result;
}

}  // namespace

std::string sha256_hex(const std::vector<std::uint8_t>& bytes) {
  return calculate_sha256(bytes);
}

RunResult run_strict(const std::string& artifact_path,
                     const ExecutionManifest& manifest,
                     const std::size_t instruction_budget) {
  if (!valid_artifact_id(manifest.artifact_id) ||
      !valid_lower_sha256(manifest.artifact_sha256) ||
      manifest.artifact_size == 0U || manifest.maximum_format_bytes == 0U ||
      manifest.maximum_transcript_bytes == 0U ||
      manifest.test_main_fingerprint.relative_address !=
          manifest.test_main_relative_address ||
      manifest.semihost_output_fingerprint.relative_address !=
          manifest.semihost_output_relative_address ||
      manifest.semihost_putchar_fingerprint.relative_address !=
          manifest.semihost_putchar_relative_address) {
    return reject_manifest("corpus manifest is incomplete or inconsistent");
  }
  std::ifstream stream(artifact_path, std::ios::binary);
  if (!stream) return reject_manifest("corpus artifact could not be opened");
  std::vector<std::uint8_t> bytes(std::istreambuf_iterator<char>(stream), {});
  if (stream.bad()) return reject_manifest("corpus artifact could not be read");
  if (bytes.size() != manifest.artifact_size) {
    return reject_manifest("corpus artifact size does not match its manifest");
  }
  if (calculate_sha256(bytes) != manifest.artifact_sha256) {
    return reject_manifest("corpus artifact SHA-256 does not match its manifest");
  }

  std::uint32_t test_main = 0U;
  std::uint32_t output = 0U;
  std::uint32_t putchar = 0U;
  if (!checked_add(manifest.load_address,
                   manifest.test_main_relative_address, test_main) ||
      !checked_add(manifest.load_address,
                   manifest.semihost_output_relative_address,
                   output) ||
      !checked_add(manifest.load_address,
                   manifest.semihost_putchar_relative_address,
                   putchar) ||
      (manifest.load_address & 3U) != 0U || (test_main & 3U) != 0U ||
      (output & 3U) != 0U || (putchar & 3U) != 0U ||
      (manifest.initial_stack_pointer & 7U) != 0U ||
      (manifest.return_sentinel & 3U) != 0U ||
      manifest.return_sentinel >
          std::numeric_limits<std::uint32_t>::max() - 4U ||
      manifest.return_sentinel == test_main ||
      manifest.return_sentinel == output ||
      manifest.return_sentinel == putchar || output == putchar ||
      output == test_main || putchar == test_main) {
    return reject_manifest("corpus runtime address manifest is invalid");
  }

  pb::LoadedPrx loaded;
  try {
    loaded = pb::PrxImage::parse(std::move(bytes)).load(manifest.load_address);
  } catch (const std::exception& error) {
    return reject_manifest(std::string("corpus PRX rejected: ") + error.what());
  }
  if (!range_inside_segment(loaded, test_main, 16U) ||
      !range_inside_segment(loaded, output, 16U) ||
      !range_inside_segment(loaded, putchar, 16U)) {
    return reject_manifest("corpus executable boundary is outside its image");
  }
  if (in_import_stub(loaded, output) || in_import_stub(loaded, putchar)) {
    return reject_manifest("semihost boundary overlaps an imported stub");
  }
  if (in_import_stub(loaded, manifest.return_sentinel) ||
      range_overlaps_segment(loaded, manifest.return_sentinel, 4U)) {
    return reject_manifest(
        "corpus return sentinel overlaps its image or an import");
  }
  auto memory = std::make_shared<pmm::MachineMemory>(
      pm::MachineProfile::locked_01g_661(0U));
  try {
    auto adapter = pl::MemoryAdapter::create(memory);
    adapter->attach(loaded);
    adapter->seal();
  } catch (const std::exception& error) {
    return reject_manifest(std::string("corpus installation rejected: ") +
                           error.what());
  }

  pc::CpuState main(pc::CoreId::Main, test_main,
                    pc::EntryContext::PspProcess);
  main.write_gpr(4U, 0U);
  main.write_gpr(5U, 0U);
  main.write_gpr(29U, manifest.initial_stack_pointer);
  main.write_gpr(31U, manifest.return_sentinel);
  main.provenance = {manifest.artifact_id,
                     ".text",
                     "hash-pinned test-main",
                     "sha256:" + manifest.artifact_sha256,
                     "PrxImage+MemoryAdapter",
                     1U};
  std::string verification_detail;
  if (!verify_fingerprint(*memory, main, manifest.load_address,
                          manifest.test_main_fingerprint,
                          verification_detail) ||
      !verify_fingerprint(*memory, main, manifest.load_address,
                          manifest.semihost_output_fingerprint,
                          verification_detail) ||
      !verify_fingerprint(*memory, main, manifest.load_address,
                          manifest.semihost_putchar_fingerprint,
                          verification_detail)) {
    return reject_manifest(verification_detail);
  }

  pc::CpuState media_engine(pc::CoreId::MediaEngine);
  media_engine.runnable = false;
  pc::Interpreter interpreter;
  pc::InstructionTiming timing;
  pc::CooperativeScheduler scheduler;
  StrictBoundary boundary(loaded, output, putchar, manifest.return_sentinel);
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
      if (main.pc == manifest.return_sentinel) {
        result.status = coherent_return_frontier(
                            main, manifest.return_sentinel)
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
      result.status = coherent_return_frontier(main, manifest.return_sentinel)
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
    const bool output_ok = boundary.kind() == BoundaryKind::FormatOutput
                               ? format_output_call(*memory, main, loaded,
                                                    manifest, output, putchar,
                                                    result.transcript,
                                                    result.detail)
                               : append_character_call(*memory, main, loaded,
                                                       manifest, putchar,
                                                       output,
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

}  // namespace psprecomp::corpus
