#include "corpus_runner.hpp"

#include "checkpoint.hpp"
#include "compiled_dispatcher.hpp"
#include "compiled_program.hpp"
#include "import_boundary.hpp"
#include "interpreter.hpp"
#include "machine_memory.hpp"
#include "memory_adapter.hpp"
#include "profile.hpp"
#include "prx_image_identity.hpp"
#include "prx_loader.hpp"
#include "scheduler.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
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
namespace pcrypto = crypto;

constexpr std::uint64_t kMaximumRegisteredArtifactBytes = 4U * 1024U * 1024U;

struct CodeFingerprint final {
  std::uint32_t relative_address{};
  std::array<std::uint32_t, 4> words{};
};

enum class HexCase : std::uint8_t { Upper, Lower };

enum class FormatKind : std::uint8_t {
  Hex32,
  LeftAlignedStaticString8,
  Unsigned64Decimal,
  Hex64Lower16,
  // An ordered sequence of up to four `%s`/`%d`/`%i`/`%f`/`%g` tokens
  // interspersed with literal text. `%s` is a registered static string (no
  // left-alignment/padding, unlike LeftAlignedStaticString8); `%d` and `%i`
  // are both a signed 32-bit decimal (fpu.c's own helpers print `%i`, not
  // `%d`, for identical int results); `%f`/`%g` are a float promoted to
  // double by the C vararg rule, differing only in text rendering (fixed
  // six-decimal vs. variable-precision), never in ABI slot cost. Each 32-bit
  // token consumes one register from the fixed sequence a1,a2,a3,t0,t1,t2,...
  // in order; each double token first pads to an 8-byte-aligned pair within
  // that same sequence (skipping one register if the cursor is misaligned),
  // then consumes the aligned pair (low word in the lower-numbered register,
  // PSP is little-endian). Introduced for cpu_branch2 (`%s`/`%d` only,
  // 4-register lane); extended for fpu.prx, whose test_main mixes up to
  // three `%f` doubles with a `%s` in one format string and therefore needs
  // registers past the original four-word EABI lane (measured live at
  // fpu.prx's own callsites -- see generic_token_scalar_register /
  // generic_token_double_registers below for the exact evidence).
  GenericTokens,
};

struct FormatRule final {
  std::uint32_t relative_address{};
  std::string bytes;
  FormatKind kind{FormatKind::Hex32};
  HexCase hex_case{HexCase::Upper};
  std::uint8_t argument_count{};
};

struct StaticStringRule final {
  std::uint32_t relative_address{};
  std::string bytes;
};

// The host-owned transcript bridge is admitted only at these exact observed
// guest frontiers. The receipt is deliberately narrower than a PSP service
// trace: it records only the scheduler-observed boundary and the guest return
// link which the fixture is permitted to synthesize.
struct ExpectedOutputBoundary final {
  OutputBoundaryKind kind{OutputBoundaryKind::Format};
  std::uint32_t pc{};
  std::uint32_t return_pc{};
  std::uint64_t cycle{};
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
  // The third semihost output boundary: PSP libc's puts(), reached whenever
  // the compiler lowers a printf("literal\n") call (no non-%% conversion
  // specifiers) to puts("literal") -- the trailing newline is folded into
  // puts' own implicit newline, per the standard printf->puts peephole (gcc
  // documents this transform; measured live in fpu.prx, where
  // printf("SKIPPED\n") compiles to a direct `jal` at the puts entry with a0
  // = the address of the *un*-terminated-by-\n literal "SKIPPED"). Interception
  // mirrors putchar/format_output: the boundary fires at puts' own entry, the
  // body never executes, and only a registered exact literal (no substring,
  // no formatting) may be printed through it -- fail-closed exactly like
  // static_strings, but kept in its own field because a puts argument and a
  // %s argument are different call sites even when their bytes coincide.
  std::uint32_t semihost_puts_relative_address{};
  CodeFingerprint semihost_puts_fingerprint;
  bool has_puts{};
  std::vector<StaticStringRule> puts_strings;
  std::uint32_t initial_stack_pointer{0x09fff000U};
  std::uint32_t return_sentinel{0x0badf00cU};
  bool has_putchar{};
  std::uint8_t semihost_putchar_value{'\n'};
  std::size_t maximum_format_bytes{256U};
  std::size_t maximum_transcript_bytes{4096U};
  std::vector<FormatRule> formats;
  std::vector<StaticStringRule> static_strings;
  std::vector<ExpectedOutputBoundary> expected_output_boundaries;
  std::vector<std::uint32_t> first_compiled_block_words;
  std::uint32_t second_compiled_block_relative_address{};
  std::vector<std::uint32_t> second_compiled_block_words;
  std::uint32_t third_compiled_block_relative_address{};
  std::vector<std::uint32_t> third_compiled_block_words;
  std::uint32_t fourth_compiled_block_relative_address{};
  std::vector<std::uint32_t> fourth_compiled_block_words;
  std::uint32_t fifth_compiled_block_relative_address{};
  std::vector<std::uint32_t> fifth_compiled_block_words;
  std::uint32_t sixth_compiled_block_relative_address{};
  std::vector<std::uint32_t> sixth_compiled_block_words;
  std::uint32_t seventh_compiled_block_relative_address{};
  std::vector<std::uint32_t> seventh_compiled_block_words;
  std::uint32_t eighth_compiled_block_relative_address{};
  std::vector<std::uint32_t> eighth_compiled_block_words;
  std::uint32_t ninth_compiled_block_relative_address{};
  std::vector<std::uint32_t> ninth_compiled_block_words;
  std::uint32_t tenth_compiled_block_relative_address{};
  std::vector<std::uint32_t> tenth_compiled_block_words;
  std::uint32_t eleventh_compiled_block_relative_address{};
  std::vector<std::uint32_t> eleventh_compiled_block_words;
  std::uint32_t twelfth_compiled_block_relative_address{};
  std::vector<std::uint32_t> twelfth_compiled_block_words;
  std::uint32_t thirteenth_compiled_block_relative_address{};
  std::vector<std::uint32_t> thirteenth_compiled_block_words;
  std::uint32_t fourteenth_compiled_block_relative_address{};
  std::vector<std::uint32_t> fourteenth_compiled_block_words;
  std::uint32_t fifteenth_compiled_block_relative_address{};
  std::vector<std::uint32_t> fifteenth_compiled_block_words;
  std::uint32_t sixteenth_compiled_block_relative_address{};
  std::vector<std::uint32_t> sixteenth_compiled_block_words;
  std::uint32_t seventeenth_compiled_block_relative_address{};
  std::vector<std::uint32_t> seventeenth_compiled_block_words;
  std::uint32_t eighteenth_compiled_block_relative_address{};
  std::vector<std::uint32_t> eighteenth_compiled_block_words;
  std::uint32_t nineteenth_compiled_block_relative_address{};
  std::vector<std::uint32_t> nineteenth_compiled_block_words;
  std::uint32_t twentieth_compiled_block_relative_address{};
  std::vector<std::uint32_t> twentieth_compiled_block_words;
  std::uint32_t twenty_first_compiled_block_relative_address{};
  std::vector<std::uint32_t> twenty_first_compiled_block_words;
  std::uint32_t twenty_second_compiled_block_relative_address{};
  std::vector<std::uint32_t> twenty_second_compiled_block_words;
  std::uint32_t twenty_third_compiled_block_relative_address{};
  std::vector<std::uint32_t> twenty_third_compiled_block_words;
  std::uint32_t twenty_fourth_compiled_block_relative_address{};
  std::vector<std::uint32_t> twenty_fourth_compiled_block_words;
  std::uint32_t twenty_fifth_compiled_block_relative_address{};
  std::vector<std::uint32_t> twenty_fifth_compiled_block_words;
  std::uint32_t twenty_sixth_compiled_block_relative_address{};
  std::vector<std::uint32_t> twenty_sixth_compiled_block_words;
  std::uint32_t twenty_seventh_compiled_block_relative_address{};
  std::vector<std::uint32_t> twenty_seventh_compiled_block_words;
  bool inject_boundary_mutation{};
  bool inject_scheduler_event_rejection{};
  bool inject_scheduler_interrupt_rejection{};
  bool inject_unsupported_live_instruction{};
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

std::string to_hex32(const std::uint32_t value) {
  std::ostringstream stream;
  stream << std::hex << value;
  return stream.str();
}

enum class BoundaryKind : std::uint8_t {
  None,
  FormatOutput,
  CharacterOutput,
  StringOutput,
  Returned,
  Import,
};

std::optional<OutputBoundaryKind> output_boundary_kind(
    const BoundaryKind kind) noexcept {
  switch (kind) {
    case BoundaryKind::FormatOutput:
      return OutputBoundaryKind::Format;
    case BoundaryKind::CharacterOutput:
      return OutputBoundaryKind::Character;
    case BoundaryKind::StringOutput:
      return OutputBoundaryKind::String;
    default:
      return std::nullopt;
  }
}

class RejectingSchedulerHooks final : public pc::SchedulerHooks {
 public:
  [[nodiscard]] bool before_barrier(pc::BarrierReason, pc::CoreId,
                                    pc::CoreId,
                                    std::uint64_t) noexcept override {
    return false;
  }

  void deliver_event(const pc::ScheduledEvent& event, pc::CpuState& main,
                     pc::CpuState& media_engine) noexcept override {
    static_cast<void>(event);
    static_cast<void>(main);
    static_cast<void>(media_engine);
  }
};

class StrictBoundary final : public pc::InstructionBoundary {
 public:
  StrictBoundary(const pb::LoadedPrx& image, const std::uint32_t output,
                 const std::uint32_t putchar,
                 const bool has_putchar,
                 const std::uint32_t sentinel,
                 const std::uint32_t puts = 0U,
                 const bool has_puts = false) noexcept
      : imports_(image),
        output_(output),
        putchar_(putchar),
        has_putchar_(has_putchar),
        puts_(puts),
        has_puts_(has_puts),
        sentinel_(sentinel) {}

  bool stop_before(const pc::CoreId core,
                   const pc::CpuState& state) noexcept override {
    return classify(core, state) != BoundaryKind::None;
  }

  [[nodiscard]] BoundaryKind kind() const noexcept { return kind_; }
  [[nodiscard]] const pb::PrxImportBoundary& imports() const noexcept {
    return imports_;
  }

  bool consume_observation(const BoundaryKind expected,
                           const pc::CpuState& state,
                           const std::uint64_t scheduler_cycle) noexcept {
    const bool accepted =
        observation_pending_ && kind_ == expected &&
        observed_cycle_ == scheduler_cycle &&
        scheduler_cycle == state.retired_cycles &&
        pc::same_cpu_state(observed_state_, state);
    observation_pending_ = false;
    kind_ = BoundaryKind::None;
    return accepted;
  }

  void discard_observation() noexcept {
    observation_pending_ = false;
    kind_ = BoundaryKind::None;
  }

 private:
  [[nodiscard]] BoundaryKind classify(
      const pc::CoreId core, const pc::CpuState& state) noexcept {
    if (core != pc::CoreId::Main) return BoundaryKind::None;
    // Imports have priority even if a future caller supplies an invalid
    // overlapping manifest. They can never be reclassified as semihost I/O.
    if (imports_.stop_before(core, state)) {
      return BoundaryKind::Import;
    }
    if (state.pc == output_) {
      return BoundaryKind::FormatOutput;
    }
    if (has_putchar_ && state.pc == putchar_) {
      return BoundaryKind::CharacterOutput;
    }
    if (has_puts_ && state.pc == puts_) {
      return BoundaryKind::StringOutput;
    }
    if (state.pc == sentinel_) {
      return BoundaryKind::Returned;
    }
    return BoundaryKind::None;
  }

  void record_observation(const pc::CoreId core,
                          const pc::CpuState& state,
                          const std::uint64_t scheduler_cycle) noexcept override {
    observation_pending_ = false;
    kind_ = BoundaryKind::None;
    if (scheduler_cycle != state.retired_cycles) return;
    kind_ = classify(core, state);
    if (kind_ == BoundaryKind::None) return;
    try {
      observed_state_ = state;
      observed_cycle_ = scheduler_cycle;
      observation_pending_ = true;
    } catch (...) {
      kind_ = BoundaryKind::None;
    }
  }

  pb::PrxImportBoundary imports_;
  std::uint32_t output_{};
  std::uint32_t putchar_{};
  bool has_putchar_{};
  std::uint32_t puts_{};
  bool has_puts_{};
  std::uint32_t sentinel_{};
  BoundaryKind kind_{BoundaryKind::None};
  pc::CpuState observed_state_{pc::CoreId::Main};
  std::uint64_t observed_cycle_{};
  bool observation_pending_{};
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

// Reads one 32-bit data word from guest memory (the caller's own stack, for
// the GenericTokens spill lane below). Fails closed: any unreadable byte --
// unmapped, MMIO, protected, or a guest data-cache disagreement -- rejects
// the whole output call instead of returning a partial or synthesized word.
bool read_data_word(pmm::MachineMemory& memory, const pc::CpuState& state,
                    const std::uint32_t address, std::uint32_t& value,
                    std::string& detail) {
  pc::MemoryFault fault;
  if (!memory.cpu_read(state, pmm::CpuReadKind::Data, address, 4U, value,
                       fault)) {
    detail = "guest stack word read rejected at " + std::to_string(address) +
             ": " + fault.message;
    return false;
  }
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

bool append_hex16_lower(std::string& output, const std::uint64_t value,
                        const std::size_t maximum) {
  if (output.size() > maximum || maximum - output.size() < 16U) return false;
  constexpr char kDigits[] = "0123456789abcdef";
  for (unsigned int shift = 60U;; shift -= 4U) {
    output.push_back(kDigits[(value >> shift) & 0xfU]);
    if (shift == 0U) break;
  }
  return true;
}

bool append_unsigned_decimal(std::string& output, std::uint64_t value,
                             const std::size_t maximum) {
  std::array<char, 20> reversed{};
  std::size_t count = 0U;
  do {
    reversed[count++] = static_cast<char>('0' + value % 10U);
    value /= 10U;
  } while (value != 0U);
  if (output.size() > maximum || maximum - output.size() < count) {
    return false;
  }
  while (count != 0U) output.push_back(reversed[--count]);
  return true;
}

bool append_signed_decimal32(std::string& output, const std::uint32_t raw,
                             const std::size_t maximum) {
  const auto value = static_cast<std::int32_t>(raw);
  std::array<char, 11> reversed{};
  std::size_t count = 0U;
  if (value == std::numeric_limits<std::int32_t>::min()) {
    static constexpr char kMin[] = "-2147483648";
    if (output.size() > maximum || maximum - output.size() < sizeof(kMin) - 1U) {
      return false;
    }
    output.append(kMin, sizeof(kMin) - 1U);
    return true;
  }
  const bool negative = value < 0;
  std::uint32_t magnitude =
      negative ? static_cast<std::uint32_t>(-value) : static_cast<std::uint32_t>(value);
  do {
    reversed[count++] = static_cast<char>('0' + magnitude % 10U);
    magnitude /= 10U;
  } while (magnitude != 0U);
  const auto needed = count + (negative ? 1U : 0U);
  if (output.size() > maximum || maximum - output.size() < needed) return false;
  if (negative) output.push_back('-');
  while (count != 0U) output.push_back(reversed[--count]);
  return true;
}

// ---- GenericTokens vararg slot layout (see FormatKind::GenericTokens) -----
//
// Measured live from fpu.prx's own compiled callsites (PRX-relative 0x14a78
// for "%f, %f => ", two floats; 0x14538 for "... FS=%d => %g", an int then a
// float): the semihost trampoline packs varargs into a1,a2,a3,t0,t1,t2,t3
// strictly left to right, with a double padding to the next 8-byte-aligned
// slot. `cursor` is the byte offset counted from a0's own start (so a1
// begins at cursor==4, its real position after the 4-byte format pointer)
// -- alignment is judged against that absolute offset, not one relative to
// a1, so a lone double correctly lands on a2:a3 rather than a1:a2. A
// register's GPR number is `4U + cursor / 4U`.
//
// That register lane is exactly 8 words (a0..a3,t0..t3, cursor in
// [0, kGenericTokenRegisterWindowBytes)); it is NOT arbitrarily extendable
// through the saved registers ($s0..$s7) or $t4+ -- measured live at
// fpu.prx's testRoundingMul callsite (PRX-relative caller at absolute
// 0x8804400-0x8804460, format "mul.s %f * %f, %s = %f\n", the sole format
// string in fpu.c whose argument words exceed the 8-word lane): the
// compiled code stores the FOURTH vararg (the mul.s "result", a promoted
// double landing at cursor==32 after alignment) directly to the CALLER's
// own stack with `sw $v0, 0($sp)` / `sw $v1, 4($sp)` at 0x880443C/0x8804440,
// two instructions before the `jal` to semihost_output at 0x8804460 -- it
// never touches $t4/$t5 at all (those registers hold unrelated stale
// values at the call boundary). Live-captured at the first such call
// (instruction-stream index #3170, title "RINT_0"): $sp == 0x9FFEF30, and
// guest memory at sp+0x00/sp+0x04 held 0xA0000000/0x403262F6 -- exactly the
// IEEE-754 double bit pattern for 18.386575994873046875, which renders as
// "18.386576" and matches fpu.expected line 1881 byte-for-byte. Every other
// multi-argument printf in fpu.c (the %f/%f/%s/%s comparison rows, the
// FS=%d/%g flush-to-zero row, the cvt.w.s %f/%i rows) was audited and stays
// within the 8-word register lane; testRoundingMul's format is the only one
// that spills.
//
// The measured rule: once `cursor` reaches kGenericTokenRegisterWindowBytes
// (32, one byte past $t3's slot), the slot is NOT a register at all -- it is
// guest memory at `sp + (cursor - kGenericTokenRegisterWindowBytes)`, where
// `sp` is the caller's own stack pointer read at the semihost boundary
// (state.read_gpr(29)). This is the register window's own layout continued
// verbatim onto the stack (the same padding-to-8-byte-alignment rule
// applies identically whether a slot resolves to a register or a stack
// word), which is why the single `cursor` variable and its alignment logic
// are unchanged -- only what backs a cursor value now branches on the
// window boundary.
constexpr std::uint32_t kGenericTokenRegisterWindowBytes = 32U;  // a0..t3.
// argument_count is capped at 4 (see descriptor_well_formed); the widest
// realistic 4-argument shape is four 8-byte doubles with one alignment pad,
// so cursor cannot legitimately exceed 4 (initial) + 4*8 + 4 (one pad) = 40.
// Capped well above that, at a round 96 bytes, purely as a fail-closed
// backstop against a corrupted/adversarial argument_count driving an
// unbounded stack scan -- not a value ever expected to bind in practice.
constexpr std::uint32_t kGenericTokenMaxCursor = 96U;

// A resolved GenericTokens argument slot: either a GPR number or a guest
// data address (the low word, for a double slot -- the high word is always
// address+4, matching the register pair's low/high-numbered convention).
struct GenericTokenSlot final {
  bool in_register{};
  std::uint32_t reg{};
  std::uint32_t address{};
};

GenericTokenSlot resolve_generic_token_slot(const std::uint32_t cursor,
                                            const std::uint32_t sp) {
  GenericTokenSlot slot;
  if (cursor < kGenericTokenRegisterWindowBytes) {
    slot.in_register = true;
    slot.reg = 4U + cursor / 4U;
  } else {
    slot.in_register = false;
    slot.address = sp + (cursor - kGenericTokenRegisterWindowBytes);
  }
  return slot;
}

bool generic_token_scalar_slot(std::uint32_t& cursor, const std::uint32_t sp,
                               GenericTokenSlot& slot) {
  if (cursor >= kGenericTokenMaxCursor) return false;
  slot = resolve_generic_token_slot(cursor, sp);
  cursor += 4U;
  return true;
}

bool generic_token_double_slot(std::uint32_t& cursor, const std::uint32_t sp,
                               GenericTokenSlot& low, GenericTokenSlot& high) {
  if (cursor % 8U != 0U) cursor += 4U;
  if (cursor >= kGenericTokenMaxCursor ||
      kGenericTokenMaxCursor - cursor < 8U) {
    return false;
  }
  low = resolve_generic_token_slot(cursor, sp);
  high = resolve_generic_token_slot(cursor + 4U, sp);
  // A double slot always starts 8-byte aligned and the register/stack
  // boundary (kGenericTokenRegisterWindowBytes) is itself 8-aligned, so the
  // pair can never straddle it; reject rather than silently mix lanes if
  // that invariant is ever violated.
  if (low.in_register != high.in_register) return false;
  cursor += 8U;
  return true;
}

double generic_token_bit_cast_double(const std::uint32_t low,
                                     const std::uint32_t high) {
  const auto bits = (static_cast<std::uint64_t>(high) << 32U) |
                    static_cast<std::uint64_t>(low);
  double value{};
  std::memcpy(&value, &bits, sizeof value);
  return value;
}

// Renders a promoted-double vararg exactly as the PSP corpus's own printf
// renders it: standard host libc %f/%g formatting on the live IEEE-754
// value (host rendering is corpus-equivalent for these values -- proven
// byte-exact against fpu.expected), except NaN, which the PSP oracle always
// spells as a bare "nan" with no sign regardless of the operand's sign bit
// (measured: fpu.expected prints "nan" for both the NAN and -NAN operand
// rows, never "-nan"). Infinity keeps its sign in both the oracle and the
// host libc, so it is left to snprintf.
bool append_double_token(std::string& output, const double value,
                         const bool general_g, const std::size_t maximum) {
  char buffer[64];
  int written;
  if (std::isnan(value)) {
    buffer[0] = 'n';
    buffer[1] = 'a';
    buffer[2] = 'n';
    written = 3;
  } else {
    written = general_g ? std::snprintf(buffer, sizeof buffer, "%g", value)
                        : std::snprintf(buffer, sizeof buffer, "%f", value);
  }
  if (written < 0) return false;
  const auto length = static_cast<std::size_t>(written);
  if (output.size() > maximum || maximum - output.size() < length) {
    return false;
  }
  output.append(buffer, length);
  return true;
}

bool append_bytes(std::string& output, const std::string& bytes,
                  const std::size_t maximum) {
  if (output.size() > maximum || maximum - output.size() < bytes.size()) {
    return false;
  }
  output.append(bytes);
  return true;
}

const StaticStringRule* find_static_string_rule(
    const FixtureDescriptor& fixture, const std::uint32_t address) {
  if (address < fixture.load_address) return nullptr;
  const auto relative = address - fixture.load_address;
  for (const auto& rule : fixture.static_strings) {
    if (rule.relative_address == relative) return &rule;
  }
  return nullptr;
}

bool verify_static_string(pmm::MachineMemory& memory,
                          const pc::CpuState& state,
                          const std::uint32_t address,
                          const StaticStringRule& rule,
                          std::string& detail) {
  for (std::size_t index = 0U; index <= rule.bytes.size(); ++index) {
    std::uint8_t actual = 0U;
    if (address > std::numeric_limits<std::uint32_t>::max() - index ||
        !read_byte(memory, state,
                   address + static_cast<std::uint32_t>(index), actual,
                   detail)) {
      return false;
    }
    const auto expected = index == rule.bytes.size()
                              ? 0U
                              : static_cast<std::uint8_t>(rule.bytes[index]);
    if (actual != expected) {
      detail = "registered static string bytes changed at runtime";
      return false;
    }
  }
  return true;
}

bool coherent_frontier(const pc::CpuState& state,
                       const std::uint32_t address) noexcept {
  return address <= std::numeric_limits<std::uint32_t>::max() - 4U &&
         state.pc == address && state.next_pc == address + 4U &&
         !state.in_delay_slot && state.delay_slot_owner_pc == 0U;
}

bool validate_semihost_frontier(
    pmm::MachineMemory& memory, const pc::CpuState& state,
    const pb::LoadedPrx& image, const std::uint32_t target,
    const std::uint32_t other_target, const std::uint32_t sentinel,
    std::string& detail,
    const std::optional<std::uint32_t> third_target = std::nullopt) {
  if (!coherent_frontier(state, target)) {
    detail = "semihost entry has an incoherent PC/delay frontier";
    return false;
  }
  const auto resume = state.read_gpr(31U);
  if ((resume & 3U) != 0U || resume == target || resume == other_target ||
      resume == sentinel ||
      (third_target.has_value() && resume == *third_target) ||
      in_import_stub(image, resume) ||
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
                        std::string& transcript, std::string& detail,
                        const std::optional<std::uint32_t> puts_boundary =
                            std::nullopt) {
  if (!validate_semihost_frontier(memory, state, image, output, putchar,
                                  fixture.return_sentinel, detail,
                                  puts_boundary)) {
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

  if (transcript.size() > transcript_budget) {
    detail = "transcript limit reached";
    return false;
  }
  const auto staged_budget = transcript_budget - transcript.size();
  std::string staged;
  switch (rule->kind) {
    case FormatKind::Hex32: {
      std::size_t argument = 0U;
      for (std::size_t index = 0; index < rule->bytes.size(); ++index) {
        const auto character =
            static_cast<std::uint8_t>(rule->bytes[index]);
        if (character != static_cast<std::uint8_t>('%')) {
          if (staged.size() == staged_budget) {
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
        const auto expected_case =
            rule->hex_case == HexCase::Upper ? 'X' : 'x';
        if (suffix != std::array<std::uint8_t, 3>{
                          {'0', '8',
                           static_cast<std::uint8_t>(expected_case)}}) {
          detail = "registered output policy contains an invalid token";
          return false;
        }
        if (argument >= 4U) {
          detail = "output format exceeds the pinned four-word PSP EABI lane";
          return false;
        }
        const auto value =
            state.read_gpr(static_cast<std::uint8_t>(5U + argument));
        if (!append_hex8(staged, value, staged_budget, rule->hex_case)) {
          detail = "transcript limit reached";
          return false;
        }
        ++argument;
      }
      if (argument != rule->argument_count) {
        detail = "registered output policy argument count is inconsistent";
        return false;
      }
      break;
    }
    case FormatKind::LeftAlignedStaticString8: {
      static constexpr char kToken[] = "%-8s";
      const auto token = rule->bytes.find(kToken);
      if (token == std::string::npos ||
          rule->bytes.find('%') != token ||
          rule->bytes.find('%', token + sizeof(kToken) - 1U) !=
              std::string::npos ||
          rule->argument_count != 1U) {
        detail = "registered string output policy is inconsistent";
        return false;
      }
      const auto string_address = state.read_gpr(5U);
      const auto* string_rule =
          find_static_string_rule(fixture, string_address);
      if (string_rule == nullptr ||
          !verify_static_string(memory, state, string_address, *string_rule,
                                detail)) {
        if (string_rule == nullptr) {
          detail = "static string argument is outside the registered allowlist";
        }
        return false;
      }
      if (!append_bytes(staged, rule->bytes.substr(0U, token),
                        staged_budget) ||
          !append_bytes(staged, string_rule->bytes, staged_budget)) {
        detail = "transcript limit reached";
        return false;
      }
      for (std::size_t width = string_rule->bytes.size(); width < 8U;
           ++width) {
        if (staged.size() == staged_budget) {
          detail = "transcript limit reached";
          return false;
        }
        staged.push_back(' ');
      }
      if (!append_bytes(
              staged,
              rule->bytes.substr(token + sizeof(kToken) - 1U),
              staged_budget)) {
        detail = "transcript limit reached";
        return false;
      }
      break;
    }
    case FormatKind::Unsigned64Decimal: {
      static constexpr char kToken[] = "%llu";
      const auto token = rule->bytes.find(kToken);
      if (token == std::string::npos ||
          rule->bytes.find('%') != token ||
          rule->bytes.find('%', token + sizeof(kToken) - 1U) !=
              std::string::npos ||
          rule->argument_count != 1U ||
          !append_bytes(staged, rule->bytes.substr(0U, token),
                        staged_budget)) {
        detail = "registered decimal output policy is inconsistent";
        return false;
      }
      const auto value =
          static_cast<std::uint64_t>(state.read_gpr(6U)) |
          (static_cast<std::uint64_t>(state.read_gpr(7U)) << 32U);
      if (!append_unsigned_decimal(staged, value, staged_budget) ||
          !append_bytes(
              staged,
              rule->bytes.substr(token + sizeof(kToken) - 1U),
              staged_budget)) {
        detail = "transcript limit reached";
        return false;
      }
      break;
    }
    case FormatKind::Hex64Lower16: {
      static constexpr char kToken[] = "%016llx";
      const auto token = rule->bytes.find(kToken);
      if (token == std::string::npos ||
          rule->bytes.find('%') != token ||
          rule->bytes.find('%', token + sizeof(kToken) - 1U) !=
              std::string::npos ||
          rule->argument_count != 1U ||
          !append_bytes(staged, rule->bytes.substr(0U, token),
                        staged_budget)) {
        detail = "registered 64-bit hexadecimal output policy is inconsistent";
        return false;
      }
      const auto value =
          static_cast<std::uint64_t>(state.read_gpr(6U)) |
          (static_cast<std::uint64_t>(state.read_gpr(7U)) << 32U);
      if (!append_hex16_lower(staged, value, staged_budget) ||
          !append_bytes(
              staged,
              rule->bytes.substr(token + sizeof(kToken) - 1U),
              staged_budget)) {
        detail = "transcript limit reached";
        return false;
      }
      break;
    }
    case FormatKind::GenericTokens: {
      std::size_t argument = 0U;
      std::uint32_t cursor = 4U;  // a1 begins at byte offset 4 (after a0).
      const auto sp = state.read_gpr(29U);
      for (std::size_t index = 0; index < rule->bytes.size(); ++index) {
        const auto character = static_cast<std::uint8_t>(rule->bytes[index]);
        if (character != static_cast<std::uint8_t>('%')) {
          if (staged.size() == staged_budget) {
            detail = "transcript limit reached";
            return false;
          }
          staged.push_back(static_cast<char>(character));
          continue;
        }
        if (index + 1U >= rule->bytes.size()) {
          detail = "registered output policy has a truncated token";
          return false;
        }
        const auto token = rule->bytes[index + 1U];
        if (token != 's' && token != 'd' && token != 'i' && token != 'f' &&
            token != 'g') {
          detail = "registered output policy has a truncated token";
          return false;
        }
        if (token == 's' || token == 'd' || token == 'i') {
          GenericTokenSlot slot;
          if (!generic_token_scalar_slot(cursor, sp, slot)) {
            detail = "output format exceeds the generic-token argument lane";
            return false;
          }
          std::uint32_t value = 0U;
          if (slot.in_register) {
            value = state.read_gpr(static_cast<std::uint8_t>(slot.reg));
          } else if (!read_data_word(memory, state, slot.address, value,
                                     detail)) {
            return false;
          }
          if (token == 's') {
            const auto* string_rule = find_static_string_rule(fixture, value);
            if (string_rule == nullptr ||
                !verify_static_string(memory, state, value, *string_rule,
                                      detail)) {
              if (string_rule == nullptr) {
                detail =
                    "static string argument is outside the registered allowlist";
              }
              return false;
            }
            if (!append_bytes(staged, string_rule->bytes, staged_budget)) {
              detail = "transcript limit reached";
              return false;
            }
          } else {
            if (!append_signed_decimal32(staged, value, staged_budget)) {
              detail = "transcript limit reached";
              return false;
            }
          }
        } else {
          GenericTokenSlot low;
          GenericTokenSlot high;
          if (!generic_token_double_slot(cursor, sp, low, high)) {
            detail = "output format exceeds the generic-token argument lane";
            return false;
          }
          std::uint32_t low_word = 0U;
          std::uint32_t high_word = 0U;
          if (low.in_register) {
            low_word = state.read_gpr(static_cast<std::uint8_t>(low.reg));
            high_word = state.read_gpr(static_cast<std::uint8_t>(high.reg));
          } else {
            if (!read_data_word(memory, state, low.address, low_word,
                                detail) ||
                !read_data_word(memory, state, high.address, high_word,
                                detail)) {
              return false;
            }
          }
          const auto value =
              generic_token_bit_cast_double(low_word, high_word);
          if (!append_double_token(staged, value, token == 'g',
                                   staged_budget)) {
            detail = "transcript limit reached";
            return false;
          }
        }
        ++index;
        ++argument;
      }
      if (argument != rule->argument_count) {
        detail = "registered output policy argument count is inconsistent";
        return false;
      }
      break;
    }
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
                           std::string& transcript, std::string& detail,
                           const std::optional<std::uint32_t> puts_boundary =
                               std::nullopt) {
  if (!validate_semihost_frontier(memory, state, image, putchar, output,
                                  fixture.return_sentinel, detail,
                                  puts_boundary)) {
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

// Third registered output boundary: PSP libc's puts(). Interception mirrors
// append_character_call exactly -- capture, synthesize return, never execute
// the body -- with two puts-specific differences measured live in fpu.prx:
//  - the argument is a string pointer (a0), not an inline character, and must
//    match a registered literal byte-for-byte (fail-closed, same discipline
//    as static_strings' %s allowlist: an unregistered pointer or a runtime
//    content change is rejected, never partially emitted);
//  - puts() appends a newline the literal itself does not carry (glibc-family
//    semantics: puts(s) writes s then '\n'; the compiler's printf("lit\n") ->
//    puts("lit") peephole strips exactly that trailing '\n' from the literal
//    before storing it, so this function must add it back for the transcript
//    to match the corpus oracle's real output).
// v0 is set to the registered string's length plus one (the newline), the
// ordinary non-negative "success" convention every puts() implementation
// documents; fpu.c discards the return value of every affected call
// (`printf("SKIPPED\n");` as a bare statement), so this exact value is
// unverifiable against real hardware from this corpus alone and is recorded
// here as a documented assumption, not a measured fact.
bool append_string_call(pmm::MachineMemory& memory, pc::CpuState& state,
                        const pb::LoadedPrx& image,
                        const FixtureDescriptor& fixture,
                        const std::uint32_t puts, const std::uint32_t output,
                        const std::uint32_t putchar,
                        const std::size_t transcript_budget,
                        std::string& transcript, std::string& detail) {
  if (!validate_semihost_frontier(memory, state, image, puts, output,
                                  fixture.return_sentinel, detail, putchar)) {
    return false;
  }
  const auto string_address = state.read_gpr(4U);
  const StaticStringRule* rule = nullptr;
  if (string_address >= fixture.load_address) {
    const auto relative = string_address - fixture.load_address;
    for (const auto& candidate : fixture.puts_strings) {
      if (candidate.relative_address == relative) {
        rule = &candidate;
        break;
      }
    }
  }
  if (rule == nullptr) {
    detail = "puts argument is outside the registered allowlist";
    return false;
  }
  if (!verify_static_string(memory, state, string_address, *rule, detail)) {
    return false;
  }
  const auto emitted = rule->bytes.size() + 1U;  // + the implicit newline.
  if (transcript.size() > transcript_budget ||
      transcript_budget - transcript.size() < emitted) {
    detail = "transcript limit reached";
    return false;
  }
  const auto resume = state.read_gpr(31U);
  transcript.append(rule->bytes);
  transcript.push_back('\n');
  state.write_gpr(2U, static_cast<std::uint32_t>(emitted));
  state.pc = resume;
  state.next_pc = resume + 4U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
  return true;
}

FormatRule upper_rule(const std::uint32_t rva, const char* bytes,
                      const std::uint8_t arguments) {
  return {rva, bytes, FormatKind::Hex32, HexCase::Upper, arguments};
}

FormatRule lower_rule(const std::uint32_t rva, const char* bytes) {
  return {rva, bytes, FormatKind::Hex32, HexCase::Lower, 1U};
}

FormatRule static_string_rule(const std::uint32_t rva, const char* bytes) {
  return {rva, bytes, FormatKind::LeftAlignedStaticString8, HexCase::Upper,
          1U};
}

FormatRule decimal64_rule(const std::uint32_t rva, const char* bytes) {
  return {rva, bytes, FormatKind::Unsigned64Decimal, HexCase::Lower, 1U};
}

FormatRule hex64_rule(const std::uint32_t rva, const char* bytes) {
  return {rva, bytes, FormatKind::Hex64Lower16, HexCase::Lower, 1U};
}

FormatRule tokens_rule(const std::uint32_t rva, const char* bytes,
                       const std::uint8_t arguments) {
  return {rva, bytes, FormatKind::GenericTokens, HexCase::Upper, arguments};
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
  // Complete test-owned lsu receipt sequence. These boundaries describe only
  // the harness interception of the PRX's formatting/character helpers; they
  // are neither PSP service traces nor hardware display/firmware evidence.
  fixture.expected_output_boundaries = {
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804a70U, 38U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804a9cU, 64U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804ac8U, 90U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804af4U, 116U},
      {OutputBoundaryKind::Character, 0x08809094U, 0x08804b00U, 119U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804b2cU, 145U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804b58U, 171U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804b84U, 197U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804bb0U, 223U},
      {OutputBoundaryKind::Character, 0x08809094U, 0x08804bbcU, 226U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804c30U, 303U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804ca4U, 380U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804d18U, 457U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804d8cU, 534U},
      {OutputBoundaryKind::Character, 0x08809094U, 0x08804d98U, 537U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804e0cU, 614U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804e80U, 691U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804ef4U, 768U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804f68U, 845U},
      {OutputBoundaryKind::Character, 0x08809094U, 0x08804f74U, 848U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804fc8U, 886U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08804ff4U, 912U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805020U, 938U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x0880504cU, 964U},
      {OutputBoundaryKind::Character, 0x08809094U, 0x08805058U, 967U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805084U, 993U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x088050b0U, 1019U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x088050dcU, 1045U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805108U, 1071U},
      {OutputBoundaryKind::Character, 0x08809094U, 0x08805114U, 1074U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805188U, 1151U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x088051fcU, 1228U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805270U, 1305U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x088052e4U, 1382U},
      {OutputBoundaryKind::Character, 0x08809094U, 0x088052f0U, 1385U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805364U, 1462U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x088053d8U, 1539U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x0880544cU, 1616U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x088054c0U, 1693U},
      {OutputBoundaryKind::Character, 0x08809094U, 0x088054ccU, 1696U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805520U, 1734U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x0880554cU, 1760U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805578U, 1786U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x088055a4U, 1812U},
      {OutputBoundaryKind::Character, 0x08809094U, 0x088055b0U, 1815U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x088055dcU, 1841U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805608U, 1867U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805634U, 1893U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805660U, 1919U},
      {OutputBoundaryKind::Character, 0x08809094U, 0x0880566cU, 1922U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x088056e0U, 1999U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805754U, 2076U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x088057c8U, 2153U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x0880583cU, 2230U},
      {OutputBoundaryKind::Character, 0x08809094U, 0x08805848U, 2233U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x088058bcU, 2310U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805930U, 2387U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x088059a4U, 2464U},
      {OutputBoundaryKind::Format, 0x08809000U, 0x08805a18U, 2541U},
      {OutputBoundaryKind::Character, 0x08809094U, 0x08805a24U, 2544U},
  };
  return fixture;
}

FixtureDescriptor cpu_alu_fixture() {
  FixtureDescriptor fixture;
  fixture.artifact_id = "pspautotests/cpu/cpu_alu/cpu_alu.prx";
  fixture.artifact_sha256 =
      "352c0741f3b0fbf9ea286c5367b771ee834047a8175cbf9facdc68db7c40a6c3";
  fixture.relocated_image_digest =
      "sha256:relocated-image-v1:86886a7cd75663ab43488504798566ad411933ac7b9f2f3bc7dee54b60660a0c";
  fixture.artifact_size = 168250U;
  fixture.load_address = 0x08804000U;
  fixture.test_main_relative_address = 0x20e8U;
  fixture.semihost_output_relative_address = 0x8da8U;
  fixture.semihost_putchar_relative_address = 0x8e3cU;
  fixture.test_main_fingerprint = {
      0x20e8U, {{0x27bdff40U, 0xafbf00bcU, 0xafbe00b8U, 0x03a0f021U}}};
  fixture.semihost_output_fingerprint = {
      0x8da8U, {{0x27bdffd0U, 0xafa60018U, 0x00803021U, 0x3c040882U}}};
  fixture.semihost_putchar_fingerprint = {
      0x8e3cU, {{0x00802821U, 0x3c040882U, 0x8c84305cU, 0x0a20508fU}}};
  fixture.has_putchar = true;
  fixture.maximum_format_bytes = 32U;
  fixture.maximum_transcript_bytes = 33489U;
  fixture.formats = {
      lower_rule(0x1cb20U, "%08x\n"),
      decimal64_rule(0x1cb28U, "%llu\n"),
      lower_rule(0x1cc10U, "test_ins: %08x\n"),
      lower_rule(0x1cc20U, "test_ext: %08x\n"),
      decimal64_rule(0x1cc30U, "test_madd: %llu\n"),
      decimal64_rule(0x1cc44U, "test_maddu: %llu\n"),
      decimal64_rule(0x1cc58U, "test_msub: %llu\n"),
      decimal64_rule(0x1cc6cU, "test_msubu: %llu\n"),
      static_string_rule(0x1cc80U, "%-8s: "),
      upper_rule(0x1cc90U, "0x%08X, ", 1U),
      hex64_rule(0x1cd48U, "test_div: %016llx\n"),
      hex64_rule(0x1cd5cU, "test_divu: %016llx\n"),
  };
  fixture.static_strings = {
      {0x1cc88U, "addu"},   {0x1cc9cU, "subu"},
      {0x1cca4U, "addiu"},  {0x1ccacU, "and"},
      {0x1ccb0U, "or"},     {0x1ccb4U, "xor"},
      {0x1ccb8U, "nor"},    {0x1ccbcU, "andi"},
      {0x1ccc4U, "ori"},    {0x1ccc8U, "xori"},
      {0x1ccd0U, "sll"},    {0x1ccd4U, "sra"},
      {0x1ccd8U, "srl"},    {0x1ccdcU, "ror"},
      {0x1cce0U, "sllv"},   {0x1cce8U, "srav"},
      {0x1ccf0U, "rotrv"},  {0x1ccf8U, "slt"},
      {0x1ccfcU, "sltu"},   {0x1cd04U, "slti"},
      {0x1cd0cU, "sltiu"},  {0x1cd14U, "lui"},
      {0x1cd18U, "seb"},    {0x1cd1cU, "seh"},
      {0x1cd20U, "bitrev"}, {0x1cd28U, "max"},
      {0x1cd2cU, "min"},    {0x1cd30U, "clo"},
      {0x1cd34U, "clz"},    {0x1cd38U, "wsbh"},
      {0x1cd40U, "wsbw"},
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
  // This is the complete cpu_branch receipt sequence. Every entry is a
  // test-owned interception of the PRX's own formatting helper, never an
  // import or claimed PSP service implementation.
  fixture.expected_output_boundaries = {
      {OutputBoundaryKind::Format, 0x08808028U, 0x08804398U, 27U},
      {OutputBoundaryKind::Format, 0x08808028U, 0x08804404U, 54U},
      {OutputBoundaryKind::Format, 0x08808028U, 0x08804448U, 69U},
      {OutputBoundaryKind::Format, 0x08808028U, 0x0880448cU, 84U},
      {OutputBoundaryKind::Format, 0x08808028U, 0x088044d4U, 99U},
      {OutputBoundaryKind::Format, 0x08808028U, 0x0880453cU, 125U},
      {OutputBoundaryKind::Format, 0x08808028U, 0x08804580U, 139U},
      {OutputBoundaryKind::Format, 0x08808028U, 0x088045e8U, 165U},
      {OutputBoundaryKind::Format, 0x08808028U, 0x0880462cU, 179U},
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
  fixture.fourth_compiled_block_relative_address = 0x0398U;
  fixture.fourth_compiled_block_words = {
      0x8fbf000cU, 0x8fbe0008U, 0x27bd0010U, 0x03e00008U, 0x27bdfff0U,
  };
  fixture.fifth_compiled_block_relative_address = 0x065cU;
  fixture.fifth_compiled_block_words = {
      0x0e2010eaU, 0x00000000U,
  };
  fixture.sixth_compiled_block_relative_address = 0x03a8U;
  fixture.sixth_compiled_block_words = {
      0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
      0x2402ffffU, 0xafc20000U, 0x8fc20000U, 0x03e05021U,
      0x3c080880U, 0x250843e4U, 0x0100f809U, 0x241f0002U,
  };
  fixture.seventh_compiled_block_relative_address = 0x03e4U;
  fixture.seventh_compiled_block_words = {
      0x03e01021U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bb38U, 0x8fc50000U, 0x0e20200aU, 0x2402ffffU,
  };
  fixture.eighth_compiled_block_relative_address = 0x0404U;
  fixture.eighth_compiled_block_words = {
      0xafc20000U, 0x8fc20000U, 0x03e05021U, 0x3c090880U,
      0x25294428U, 0x01201009U, 0x00000000U,
  };
  fixture.ninth_compiled_block_relative_address = 0x0428U;
  fixture.ninth_compiled_block_words = {
      0x00000000U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bb50U, 0x8fc50000U, 0x0e20200aU, 0x2402ffffU,
  };
  fixture.tenth_compiled_block_relative_address = 0x0448U;
  fixture.tenth_compiled_block_words = {
      0xafc20000U, 0x8fc20000U, 0x03e05021U, 0x3c090880U,
      0x2529446cU, 0x01201009U, 0x24020001U,
  };
  fixture.eleventh_compiled_block_relative_address = 0x046cU;
  fixture.eleventh_compiled_block_words = {
      0x00000000U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bb64U, 0x8fc50000U, 0x0e20200aU, 0x2402ffffU,
  };
  fixture.twelfth_compiled_block_relative_address = 0x048cU;
  fixture.twelfth_compiled_block_words = {
      0xafc20000U, 0x8fc20000U, 0x03e05021U, 0x3c080880U,
      0x250844b4U, 0x01004009U, 0x00000000U,
  };
  fixture.thirteenth_compiled_block_relative_address = 0x04b4U;
  fixture.thirteenth_compiled_block_words = {
      0x24020002U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bb80U, 0x8fc50000U, 0x0e20200aU, 0x03c0e821U,
  };
  fixture.fourteenth_compiled_block_relative_address = 0x04d4U;
  fixture.fourteenth_compiled_block_words = {
      0x8fbf000cU, 0x8fbe0008U, 0x27bd0010U, 0x03e00008U, 0x27bdfff0U,
  };
  fixture.fifteenth_compiled_block_relative_address = 0x0664U;
  fixture.fifteenth_compiled_block_words = {
      0x0e201139U, 0x00000000U,
  };
  fixture.sixteenth_compiled_block_relative_address = 0x04e4U;
  fixture.sixteenth_compiled_block_words = {
      0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
      0x2402ffffU, 0xafc20000U, 0x8fc20000U, 0x03e05021U,
      0x2408ffffU, 0x05100004U, 0x241f0002U,
  };
  fixture.seventeenth_compiled_block_relative_address = 0x051cU;
  fixture.seventeenth_compiled_block_words = {
      0x03e01021U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bb9cU, 0x8fc50000U, 0x0e20200aU, 0x2402ffffU,
  };
  fixture.eighteenth_compiled_block_relative_address = 0x053cU;
  fixture.eighteenth_compiled_block_words = {
      0xafc20000U, 0x8fc20000U, 0x03e05021U,
      0x2408ffffU, 0x05120004U, 0x241f0002U,
  };
  fixture.nineteenth_compiled_block_relative_address = 0x0560U;
  fixture.nineteenth_compiled_block_words = {
      0x03e01021U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bbb4U, 0x8fc50000U, 0x0e20200aU, 0x03c0e821U,
  };
  fixture.twentieth_compiled_block_relative_address = 0x0580U;
  fixture.twentieth_compiled_block_words = {
      0x8fbf000cU, 0x8fbe0008U, 0x27bd0010U, 0x03e00008U, 0x27bdfff0U,
  };
  fixture.twenty_first_compiled_block_relative_address = 0x066cU;
  fixture.twenty_first_compiled_block_words = {
      0x0e201164U, 0x00000000U,
  };
  fixture.twenty_second_compiled_block_relative_address = 0x0590U;
  fixture.twenty_second_compiled_block_words = {
      0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U,
      0x2402ffffU, 0xafc20000U, 0x8fc20000U, 0x03e05021U,
      0x24080000U, 0x05110004U, 0x241f0002U,
  };
  fixture.twenty_third_compiled_block_relative_address = 0x05c8U;
  fixture.twenty_third_compiled_block_words = {
      0x03e01021U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bbd0U, 0x8fc50000U, 0x0e20200aU, 0x2402ffffU,
  };
  fixture.twenty_fourth_compiled_block_relative_address = 0x05e8U;
  fixture.twenty_fourth_compiled_block_words = {
      0xafc20000U, 0x8fc20000U, 0x03e05021U,
      0x24080000U, 0x05130004U, 0x241f0002U,
  };
  fixture.twenty_fifth_compiled_block_relative_address = 0x060cU;
  fixture.twenty_fifth_compiled_block_words = {
      0x03e01021U, 0x0140f821U, 0xafc20000U, 0x3c020882U,
      0x2444bbe8U, 0x8fc50000U, 0x0e20200aU, 0x03c0e821U,
  };
  fixture.twenty_sixth_compiled_block_relative_address = 0x062cU;
  fixture.twenty_sixth_compiled_block_words = {
      0x8fbf000cU, 0x8fbe0008U, 0x27bd0010U, 0x03e00008U, 0x27bdfff0U,
  };
  fixture.twenty_seventh_compiled_block_relative_address = 0x0674U;
  fixture.twenty_seventh_compiled_block_words = {
      0x00001021U, 0x03c0e821U, 0x8fbf000cU, 0x8fbe0008U,
      0x27bd0010U, 0x03e00008U, 0x00000000U,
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
      fixture.maximum_transcript_bytes == 0U || fixture.formats.empty() ||
      fixture.test_main_fingerprint.relative_address !=
          fixture.test_main_relative_address ||
      fixture.semihost_output_fingerprint.relative_address !=
          fixture.semihost_output_relative_address ||
      (fixture.has_putchar &&
       fixture.semihost_putchar_fingerprint.relative_address !=
           fixture.semihost_putchar_relative_address) ||
      (!fixture.has_putchar &&
       (fixture.semihost_putchar_relative_address != 0U ||
        fixture.semihost_putchar_fingerprint.relative_address != 0U)) ||
      (fixture.has_puts &&
       fixture.semihost_puts_fingerprint.relative_address !=
           fixture.semihost_puts_relative_address) ||
      (!fixture.has_puts &&
       (fixture.semihost_puts_relative_address != 0U ||
        fixture.semihost_puts_fingerprint.relative_address != 0U ||
        !fixture.puts_strings.empty()))) {
    return false;
  }
  std::uint64_t prior_output_cycle = 0U;
  for (const auto& expected : fixture.expected_output_boundaries) {
    if ((expected.pc & 3U) != 0U || (expected.return_pc & 3U) != 0U ||
        expected.pc == 0U || expected.return_pc == 0U ||
        expected.cycle == 0U || expected.cycle <= prior_output_cycle) {
      return false;
    }
    switch (expected.kind) {
      case OutputBoundaryKind::Format:
      case OutputBoundaryKind::Character:
      case OutputBoundaryKind::String:
        break;
      default:
        return false;
    }
    prior_output_cycle = expected.cycle;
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
  if (fixture.fourth_compiled_block_words.empty()) {
    if (fixture.fourth_compiled_block_relative_address != 0U) return false;
  } else if (fixture.fourth_compiled_block_words.size() != 5U ||
             (fixture.fourth_compiled_block_relative_address & 3U) != 0U ||
             fixture.fourth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 20U) {
    return false;
  }
  if (fixture.fifth_compiled_block_words.empty()) {
    if (fixture.fifth_compiled_block_relative_address != 0U) return false;
  } else if (fixture.fifth_compiled_block_words.size() != 2U ||
             (fixture.fifth_compiled_block_relative_address & 3U) != 0U ||
             fixture.fifth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 8U) {
    return false;
  }
  if (fixture.sixth_compiled_block_words.empty()) {
    if (fixture.sixth_compiled_block_relative_address != 0U) return false;
  } else if (fixture.sixth_compiled_block_words.size() != 12U ||
             (fixture.sixth_compiled_block_relative_address & 3U) != 0U ||
             fixture.sixth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 48U) {
    return false;
  }
  if (fixture.seventh_compiled_block_words.empty()) {
    if (fixture.seventh_compiled_block_relative_address != 0U) return false;
  } else if (fixture.seventh_compiled_block_words.size() != 8U ||
             (fixture.seventh_compiled_block_relative_address & 3U) != 0U ||
             fixture.seventh_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 32U) {
    return false;
  }
  if (fixture.eighth_compiled_block_words.empty()) {
    if (fixture.eighth_compiled_block_relative_address != 0U) return false;
  } else if (fixture.eighth_compiled_block_words.size() != 7U ||
             (fixture.eighth_compiled_block_relative_address & 3U) != 0U ||
             fixture.eighth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 28U) {
    return false;
  }
  if (fixture.ninth_compiled_block_words.empty()) {
    if (fixture.ninth_compiled_block_relative_address != 0U) return false;
  } else if (fixture.ninth_compiled_block_words.size() != 8U ||
             (fixture.ninth_compiled_block_relative_address & 3U) != 0U ||
             fixture.ninth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 32U) {
    return false;
  }
  if (fixture.tenth_compiled_block_words.empty()) {
    if (fixture.tenth_compiled_block_relative_address != 0U) return false;
  } else if (fixture.tenth_compiled_block_words.size() != 7U ||
             (fixture.tenth_compiled_block_relative_address & 3U) != 0U ||
             fixture.tenth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 28U) {
    return false;
  }
  if (fixture.eleventh_compiled_block_words.empty()) {
    if (fixture.eleventh_compiled_block_relative_address != 0U) return false;
  } else if (fixture.eleventh_compiled_block_words.size() != 8U ||
             (fixture.eleventh_compiled_block_relative_address & 3U) != 0U ||
             fixture.eleventh_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 32U) {
    return false;
  }
  if (fixture.twelfth_compiled_block_words.empty()) {
    if (fixture.twelfth_compiled_block_relative_address != 0U) return false;
  } else if (fixture.twelfth_compiled_block_words.size() != 7U ||
             (fixture.twelfth_compiled_block_relative_address & 3U) != 0U ||
             fixture.twelfth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 28U) {
    return false;
  }
  if (fixture.thirteenth_compiled_block_words.empty()) {
    if (fixture.thirteenth_compiled_block_relative_address != 0U) return false;
  } else if (fixture.thirteenth_compiled_block_words.size() != 8U ||
             (fixture.thirteenth_compiled_block_relative_address & 3U) != 0U ||
             fixture.thirteenth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 32U) {
    return false;
  }
  if (fixture.fourteenth_compiled_block_words.empty()) {
    if (fixture.fourteenth_compiled_block_relative_address != 0U) return false;
  } else if (fixture.fourteenth_compiled_block_words.size() != 5U ||
             (fixture.fourteenth_compiled_block_relative_address & 3U) != 0U ||
             fixture.fourteenth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 20U) {
    return false;
  }
  if (fixture.fifteenth_compiled_block_words.empty()) {
    if (fixture.fifteenth_compiled_block_relative_address != 0U) return false;
  } else if (fixture.fifteenth_compiled_block_words.size() != 2U ||
             (fixture.fifteenth_compiled_block_relative_address & 3U) != 0U ||
             fixture.fifteenth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 8U) {
    return false;
  }
  if (fixture.sixteenth_compiled_block_words.empty()) {
    if (fixture.sixteenth_compiled_block_relative_address != 0U) return false;
  } else if (fixture.sixteenth_compiled_block_words.size() != 11U ||
             (fixture.sixteenth_compiled_block_relative_address & 3U) != 0U ||
             fixture.sixteenth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 44U) {
    return false;
  }
  if (fixture.seventeenth_compiled_block_words.empty()) {
    if (fixture.seventeenth_compiled_block_relative_address != 0U) {
      return false;
    }
  } else if (fixture.seventeenth_compiled_block_words.size() != 8U ||
             (fixture.seventeenth_compiled_block_relative_address & 3U) != 0U ||
             fixture.seventeenth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 32U) {
    return false;
  }
  if (fixture.eighteenth_compiled_block_words.empty()) {
    if (fixture.eighteenth_compiled_block_relative_address != 0U) {
      return false;
    }
  } else if (fixture.eighteenth_compiled_block_words.size() != 6U ||
             (fixture.eighteenth_compiled_block_relative_address & 3U) != 0U ||
             fixture.eighteenth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 24U) {
    return false;
  }
  if (fixture.nineteenth_compiled_block_words.empty()) {
    if (fixture.nineteenth_compiled_block_relative_address != 0U) {
      return false;
    }
  } else if (fixture.nineteenth_compiled_block_words.size() != 8U ||
             (fixture.nineteenth_compiled_block_relative_address & 3U) != 0U ||
             fixture.nineteenth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 32U) {
    return false;
  }
  if (fixture.twentieth_compiled_block_words.empty()) {
    if (fixture.twentieth_compiled_block_relative_address != 0U) return false;
  } else if (fixture.twentieth_compiled_block_words.size() != 5U ||
             (fixture.twentieth_compiled_block_relative_address & 3U) != 0U ||
             fixture.twentieth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 20U) {
    return false;
  }
  if (fixture.twenty_first_compiled_block_words.empty()) {
    if (fixture.twenty_first_compiled_block_relative_address != 0U) {
      return false;
    }
  } else if (fixture.twenty_first_compiled_block_words.size() != 2U ||
             (fixture.twenty_first_compiled_block_relative_address & 3U) !=
                 0U ||
             fixture.twenty_first_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 8U) {
    return false;
  }
  if (fixture.twenty_second_compiled_block_words.empty()) {
    if (fixture.twenty_second_compiled_block_relative_address != 0U) {
      return false;
    }
  } else if (fixture.twenty_second_compiled_block_words.size() != 11U ||
             (fixture.twenty_second_compiled_block_relative_address & 3U) !=
                 0U ||
             fixture.twenty_second_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 44U) {
    return false;
  }
  if (fixture.twenty_third_compiled_block_words.empty()) {
    if (fixture.twenty_third_compiled_block_relative_address != 0U) {
      return false;
    }
  } else if (fixture.twenty_third_compiled_block_words.size() != 8U ||
             (fixture.twenty_third_compiled_block_relative_address & 3U) !=
                 0U ||
             fixture.twenty_third_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 32U) {
    return false;
  }
  if (fixture.twenty_fourth_compiled_block_words.empty()) {
    if (fixture.twenty_fourth_compiled_block_relative_address != 0U) {
      return false;
    }
  } else if (fixture.twenty_fourth_compiled_block_words.size() != 6U ||
             (fixture.twenty_fourth_compiled_block_relative_address & 3U) !=
                 0U ||
             fixture.twenty_fourth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 24U) {
    return false;
  }
  if (fixture.twenty_fifth_compiled_block_words.empty()) {
    if (fixture.twenty_fifth_compiled_block_relative_address != 0U) {
      return false;
    }
  } else if (fixture.twenty_fifth_compiled_block_words.size() != 8U ||
             (fixture.twenty_fifth_compiled_block_relative_address & 3U) !=
                 0U ||
             fixture.twenty_fifth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 32U) {
    return false;
  }
  if (fixture.twenty_sixth_compiled_block_words.empty()) {
    if (fixture.twenty_sixth_compiled_block_relative_address != 0U) {
      return false;
    }
  } else if (fixture.twenty_sixth_compiled_block_words.size() != 5U ||
             (fixture.twenty_sixth_compiled_block_relative_address & 3U) !=
                 0U ||
             fixture.twenty_sixth_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 20U) {
    return false;
  }
  if (fixture.twenty_seventh_compiled_block_words.empty()) {
    if (fixture.twenty_seventh_compiled_block_relative_address != 0U) {
      return false;
    }
  } else if (fixture.twenty_seventh_compiled_block_words.size() != 7U ||
             (fixture.twenty_seventh_compiled_block_relative_address & 3U) !=
                 0U ||
             fixture.twenty_seventh_compiled_block_relative_address >
                 std::numeric_limits<std::uint32_t>::max() - 28U) {
    return false;
  }
  bool needs_static_strings = false;
  for (std::size_t index = 0; index < fixture.formats.size(); ++index) {
    const auto& rule = fixture.formats[index];
    if (rule.bytes.empty() || rule.bytes.size() + 1U >
                                  fixture.maximum_format_bytes ||
        rule.argument_count > 4U) {
      return false;
    }
    for (const auto byte : rule.bytes) {
      if (byte == '\0') return false;
    }
    if (rule.kind == FormatKind::Hex32) {
      std::size_t parsed_arguments = 0U;
      for (std::size_t byte = 0; byte < rule.bytes.size(); ++byte) {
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
    } else if (rule.kind == FormatKind::GenericTokens) {
      if (rule.argument_count == 0U || rule.argument_count > 4U) return false;
      std::size_t parsed_arguments = 0U;
      for (std::size_t byte = 0; byte < rule.bytes.size(); ++byte) {
        if (rule.bytes[byte] != '%') continue;
        if (byte + 1U >= rule.bytes.size()) return false;
        const auto token = rule.bytes[byte + 1U];
        if (token != 's' && token != 'd' && token != 'i' && token != 'f' &&
            token != 'g') {
          return false;
        }
        if (token == 's') needs_static_strings = true;
        ++parsed_arguments;
        ++byte;
      }
      if (parsed_arguments != rule.argument_count) return false;
    } else {
      const char* token = nullptr;
      if (rule.kind == FormatKind::LeftAlignedStaticString8) {
        token = "%-8s";
        needs_static_strings = true;
      } else if (rule.kind == FormatKind::Unsigned64Decimal) {
        token = "%llu";
      } else if (rule.kind == FormatKind::Hex64Lower16) {
        token = "%016llx";
      }
      if (token == nullptr || rule.argument_count != 1U) return false;
      const auto token_at = rule.bytes.find(token);
      if (token_at == std::string::npos ||
          rule.bytes.find('%') != token_at ||
          rule.bytes.find('%', token_at + std::strlen(token)) !=
              std::string::npos) {
        return false;
      }
    }
    for (std::size_t other = index + 1U; other < fixture.formats.size();
         ++other) {
      if (fixture.formats[other].relative_address == rule.relative_address) {
        return false;
      }
    }
  }
  if (needs_static_strings != !fixture.static_strings.empty()) return false;
  for (std::size_t index = 0U; index < fixture.static_strings.size(); ++index) {
    const auto& rule = fixture.static_strings[index];
    if (rule.bytes.empty() || rule.bytes.size() + 1U >
                                  fixture.maximum_format_bytes) {
      return false;
    }
    for (const auto byte : rule.bytes) {
      if (byte == '\0') return false;
    }
    for (std::size_t other = index + 1U;
         other < fixture.static_strings.size(); ++other) {
      if (fixture.static_strings[other].relative_address ==
          rule.relative_address) {
        return false;
      }
    }
  }
  if (!fixture.has_puts && !fixture.puts_strings.empty()) return false;
  for (std::size_t index = 0U; index < fixture.puts_strings.size(); ++index) {
    const auto& rule = fixture.puts_strings[index];
    if (rule.bytes.empty() ||
        rule.bytes.size() + 1U > fixture.maximum_format_bytes) {
      return false;
    }
    for (const auto byte : rule.bytes) {
      if (byte == '\0') return false;
    }
    for (std::size_t other = index + 1U; other < fixture.puts_strings.size();
         ++other) {
      if (fixture.puts_strings[other].relative_address ==
          rule.relative_address) {
        return false;
      }
    }
  }
  return true;
}

FixtureDescriptor cpu_branch2_fixture() {
  FixtureDescriptor fixture;
  fixture.artifact_id = "pspautotests/cpu/cpu_alu/cpu_branch2.prx";
  fixture.artifact_sha256 =
      "f10654c472a9fe49c21c8042c3920f3895fb968885d30822a28de9bffde00464";
  fixture.relocated_image_digest =
      "sha256:relocated-image-v1:323880508c252d146cb3d3a2d02c4f3249751af673da553f169f4676af0e16d1";
  fixture.artifact_size = 194290U;
  fixture.load_address = 0x08804000U;
  fixture.test_main_relative_address = 0x8cd0U;
  fixture.semihost_output_relative_address = 0xcd08U;
  fixture.semihost_putchar_relative_address = 0xcd9cU;
  fixture.test_main_fingerprint = {
      0x8cd0U, {{0x27bdfff0U, 0xafbf000cU, 0xafbe0008U, 0x03a0f021U}}};
  fixture.semihost_output_fingerprint = {
      0xcd08U, {{0x27bdffd0U, 0xafa60018U, 0x00803021U, 0x3c040882U}}};
  fixture.semihost_putchar_fingerprint = {
      0xcd9cU, {{0x00802821U, 0x3c040882U, 0x8c846f7cU, 0x0a206067U}}};
  fixture.has_putchar = true;
  fixture.maximum_format_bytes = 32U;
  fixture.maximum_transcript_bytes = 16459U;
  fixture.formats = {
      tokens_rule(0x20accU, "%s:\n", 1U),
      tokens_rule(0x20af8U, "  %s %d, %d: ", 3U),
      tokens_rule(0x20a68U, "%s, ", 1U),
      tokens_rule(0x20ac8U, "%s", 1U),
      tokens_rule(0x20ad8U, "  %s: ", 1U),
      tokens_rule(0x20b08U, "  %s %s, %s: ", 3U),
      tokens_rule(0x20b88U, "  %s %d: ", 2U),
      tokens_rule(0x20b94U, "  %s %s: ", 2U),
  };
  fixture.static_strings = {
      {0x20a54U, "followed"},           {0x20a60U, "skipped"},
      {0x20a70U, "set ra"},             {0x20a78U, "ignored ra"},
      {0x20a84U, "ran delay slot"},     {0x20a94U, "skipped delay slot"},
      {0x20aa8U, "used delay ra"},      {0x20ab8U, "used link ra"},
      {0x20ad4U, "jr"},                 {0x20ae0U, "jalr"},
      {0x20ae8U, "jal"},                {0x20aecU, "j"},
      {0x20af0U, "bnel"},               {0x20b18U, "C_ZERO"},
      {0x20b20U, "C_ONE"},              {0x20b28U, "C_NEGONE"},
      {0x20b34U, "C_S16_MAX"},          {0x20b40U, "C_S16_MIN"},
      {0x20b4cU, "C_S32_MAX"},          {0x20b58U, "C_S32_MIN"},
      {0x20b64U, "C_GARBAGE1"},         {0x20b70U, "C_GARBAGE2"},
      {0x20b7cU, "bne"},                {0x20b80U, "bltzall"},
      {0x20ba0U, "bltzal"},             {0x20ba8U, "bltzl"},
      {0x20bb0U, "bltz"},               {0x20bb8U, "blezl"},
      {0x20bc0U, "blez"},               {0x20bc8U, "bgtzl"},
      {0x20bd0U, "bgtz"},               {0x20bd8U, "bgezall"},
      {0x20be0U, "bgezal"},             {0x20be8U, "bgez"},
      {0x20bf0U, "beql"},               {0x20bf8U, "beq"},
  };
  return fixture;
}

// The fifth registered fixture: pspautotests/cpu/fpu/fpu.prx. Every constant
// below is measured live from the free-running interpreter (test_main at
// PRX-relative 0xf10, confirmed by disassembling its prologue; the three
// semihost boundaries confirmed the same way) plus the stack-spill fix
// above (see the GenericTokens comment block): with it in place the
// transcript is byte-exact against fpu.expected (62,630/62,630 bytes,
// 916,796 instructions executed, 3,312 output calls, return sentinel
// reached). `formats`/`static_strings`/`puts_strings` are the exhaustive set
// observed across that entire run -- not a partial sample -- gathered by
// caching every unique format/string address the free run actually visited.
FixtureDescriptor fpu_fixture() {
  FixtureDescriptor fixture;
  fixture.artifact_id = "pspautotests/cpu/fpu/fpu.prx";
  fixture.artifact_sha256 =
      "8f16045280142c31e8f68ab3bfccb24d726650face603dc6511faa5f5b081093";
  fixture.relocated_image_digest =
      "sha256:relocated-image-v1:9a2bf8fd3c8063a07ce4d9cfdf91a8df6c4cfb5449a8010378c59c40c1acbd56";
  fixture.artifact_size = 119698U;
  fixture.load_address = 0x08804000U;
  fixture.test_main_relative_address = 0xf10U;
  fixture.semihost_output_relative_address = 0x3dd8U;
  fixture.semihost_putchar_relative_address = 0x3e6cU;
  fixture.semihost_puts_relative_address = 0x3f48U;
  fixture.test_main_fingerprint = {
      0xf10U, {{0x27bdff68U, 0xafbf0094U, 0xafbe0090U, 0xafb1008cU}}};
  fixture.semihost_output_fingerprint = {
      0x3dd8U, {{0x27bdffd0U, 0xafa60018U, 0x00803021U, 0x3c040882U}}};
  fixture.semihost_putchar_fingerprint = {
      0x3e6cU, {{0x00802821U, 0x3c040882U, 0x8c84a55cU, 0x0a203aa9U}}};
  fixture.semihost_puts_fingerprint = {
      0x3f48U, {{0x00802821U, 0x3c040882U, 0x8c84a55cU, 0x0a201fa2U}}};
  fixture.has_putchar = true;
  fixture.has_puts = true;
  fixture.maximum_format_bytes = 40U;
  fixture.maximum_transcript_bytes = 62630U;
  // formats.front() is deliberately the very first format string the real
  // run reaches (measured live: "%s.s:\n" at instruction 27, the first
  // semihost call test_main makes) so the policy-rejection tests below can
  // pin its rejection at that same minimal instruction count, mirroring
  // cpu_branch2's own front()-targeted rejection tests.
  fixture.formats = {
      tokens_rule(0x1450cU, "%s.s:\n", 1U),
      tokens_rule(0x14464U, "mul.s %f * %f, %s = %f\n", 4U),
      tokens_rule(0x144c0U, "=== Comparing %f, %f ===\n", 2U),
      tokens_rule(0x144e4U, "%f %f %s: %s\n", 4U),
      tokens_rule(0x14514U, "%f, %f => ", 2U),
      tokens_rule(0x14520U, "%f\n", 1U),
      tokens_rule(0x14530U, "%f => ", 1U),
      tokens_rule(0x14538U, "mul.s 1.1754944e-38, 0.5 (FS=%d) => %g\n", 2U),
      tokens_rule(0x145d8U, "cvt.w.s %f, RINT_0: %i\n", 2U),
      tokens_rule(0x145f0U, "cvt.w.s %f, CAST_1: %i\n", 2U),
      tokens_rule(0x14608U, "cvt.w.s %f, CEIL_2: %i\n", 2U),
      tokens_rule(0x14620U, "cvt.w.s %f, FLOOR_3: %i\n", 2U),
      tokens_rule(0x1463cU, "trunc.w.s %f: %i\n", 2U),
      tokens_rule(0x14650U, "floor.w.s %f: %i\n", 2U),
      tokens_rule(0x14664U, "ceil.w.s %f: %i\n", 2U),
  };
  // static_strings.front() is deliberately "add" (0x144fc): the very first
  // static string the real run reads, as the %s argument of the very first
  // format call above (measured live: also at instruction 27), so its
  // rejection test pins the same minimal instruction count.
  fixture.static_strings = {
      {0x144fcU, "add"},   {0x1447cU, "f"},    {0x14480U, "un"},
      {0x14484U, "eq"},    {0x14488U, "ueq"},  {0x1448cU, "olt"},
      {0x14490U, "ult"},   {0x14494U, "ole"},  {0x14498U, "ule"},
      {0x1449cU, "sf"},    {0x144a0U, "ngle"}, {0x144a8U, "seq"},
      {0x144acU, "ngl"},   {0x144b0U, "lt"},   {0x144b4U, "nge"},
      {0x144b8U, "le"},    {0x144bcU, "ngt"},  {0x144dcU, "T"},
      {0x144e0U, "F"},     {0x144f4U, "sqrt"}, {0x14500U, "sub"},
      {0x14504U, "mul"},   {0x14508U, "div"},  {0x145d0U, "abs"},
      {0x145d4U, "neg"},   {0x14698U, "RINT_0"}, {0x146a0U, "CAST_1"},
      {0x146a8U, "CEIL_2"}, {0x146b0U, "FLOOR_3"},
  };
  fixture.puts_strings = {
      {0x14524U, "SKIPPED"},
      {0x1452cU, "\n"},
      {0x14678U, "\n\nRounding modes with multiply:"},
      {0x146b8U, "\n\nFlush-to-zero mode (FCR31.FS):"},
  };
  return fixture;
}

std::optional<FixtureDescriptor> registered_fixture(
    const std::string& artifact_id) {
  if (artifact_id == "pspautotests/cpu/lsu/lsu.prx") return lsu_fixture();
  if (artifact_id == "pspautotests/cpu/cpu_alu/cpu_alu.prx") {
    return cpu_alu_fixture();
  }
  if (artifact_id == "pspautotests/cpu/cpu_alu/cpu_branch.prx") {
    return cpu_branch_fixture();
  }
  if (artifact_id == "pspautotests/cpu/cpu_alu/cpu_branch2.prx") {
    return cpu_branch2_fixture();
  }
  if (artifact_id == "pspautotests/cpu/fpu/fpu.prx") return fpu_fixture();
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
  std::uint32_t puts{};
  std::vector<std::uint32_t> first_compiled_block_words;
  std::uint32_t second_compiled_block{};
  std::vector<std::uint32_t> second_compiled_block_words;
  std::uint32_t third_compiled_block{};
  std::vector<std::uint32_t> third_compiled_block_words;
  std::uint32_t fourth_compiled_block{};
  std::vector<std::uint32_t> fourth_compiled_block_words;
  std::uint32_t fifth_compiled_block{};
  std::vector<std::uint32_t> fifth_compiled_block_words;
  std::uint32_t sixth_compiled_block{};
  std::vector<std::uint32_t> sixth_compiled_block_words;
  std::uint32_t seventh_compiled_block{};
  std::vector<std::uint32_t> seventh_compiled_block_words;
  std::uint32_t eighth_compiled_block{};
  std::vector<std::uint32_t> eighth_compiled_block_words;
  std::uint32_t ninth_compiled_block{};
  std::vector<std::uint32_t> ninth_compiled_block_words;
  std::uint32_t tenth_compiled_block{};
  std::vector<std::uint32_t> tenth_compiled_block_words;
  std::uint32_t eleventh_compiled_block{};
  std::vector<std::uint32_t> eleventh_compiled_block_words;
  std::uint32_t twelfth_compiled_block{};
  std::vector<std::uint32_t> twelfth_compiled_block_words;
  std::uint32_t thirteenth_compiled_block{};
  std::vector<std::uint32_t> thirteenth_compiled_block_words;
  std::uint32_t fourteenth_compiled_block{};
  std::vector<std::uint32_t> fourteenth_compiled_block_words;
  std::uint32_t fifteenth_compiled_block{};
  std::vector<std::uint32_t> fifteenth_compiled_block_words;
  std::uint32_t sixteenth_compiled_block{};
  std::vector<std::uint32_t> sixteenth_compiled_block_words;
  std::uint32_t seventeenth_compiled_block{};
  std::vector<std::uint32_t> seventeenth_compiled_block_words;
  std::uint32_t eighteenth_compiled_block{};
  std::vector<std::uint32_t> eighteenth_compiled_block_words;
  std::uint32_t nineteenth_compiled_block{};
  std::vector<std::uint32_t> nineteenth_compiled_block_words;
  std::uint32_t twentieth_compiled_block{};
  std::vector<std::uint32_t> twentieth_compiled_block_words;
  std::uint32_t twenty_first_compiled_block{};
  std::vector<std::uint32_t> twenty_first_compiled_block_words;
  std::uint32_t twenty_second_compiled_block{};
  std::vector<std::uint32_t> twenty_second_compiled_block_words;
  std::uint32_t twenty_third_compiled_block{};
  std::vector<std::uint32_t> twenty_third_compiled_block_words;
  std::uint32_t twenty_fourth_compiled_block{};
  std::vector<std::uint32_t> twenty_fourth_compiled_block_words;
  std::uint32_t twenty_fifth_compiled_block{};
  std::vector<std::uint32_t> twenty_fifth_compiled_block_words;
  std::uint32_t twenty_sixth_compiled_block{};
  std::vector<std::uint32_t> twenty_sixth_compiled_block_words;
  std::uint32_t twenty_seventh_compiled_block{};
  std::vector<std::uint32_t> twenty_seventh_compiled_block_words;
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
  std::uint32_t puts = 0U;
  std::uint32_t second_compiled_block = 0U;
  std::uint32_t third_compiled_block = 0U;
  std::uint32_t fourth_compiled_block = 0U;
  std::uint32_t fifth_compiled_block = 0U;
  std::uint32_t sixth_compiled_block = 0U;
  std::uint32_t seventh_compiled_block = 0U;
  std::uint32_t eighth_compiled_block = 0U;
  std::uint32_t ninth_compiled_block = 0U;
  std::uint32_t tenth_compiled_block = 0U;
  std::uint32_t eleventh_compiled_block = 0U;
  std::uint32_t twelfth_compiled_block = 0U;
  std::uint32_t thirteenth_compiled_block = 0U;
  std::uint32_t fourteenth_compiled_block = 0U;
  std::uint32_t fifteenth_compiled_block = 0U;
  std::uint32_t sixteenth_compiled_block = 0U;
  std::uint32_t seventeenth_compiled_block = 0U;
  std::uint32_t eighteenth_compiled_block = 0U;
  std::uint32_t nineteenth_compiled_block = 0U;
  std::uint32_t twentieth_compiled_block = 0U;
  std::uint32_t twenty_first_compiled_block = 0U;
  std::uint32_t twenty_second_compiled_block = 0U;
  std::uint32_t twenty_third_compiled_block = 0U;
  std::uint32_t twenty_fourth_compiled_block = 0U;
  std::uint32_t twenty_fifth_compiled_block = 0U;
  std::uint32_t twenty_sixth_compiled_block = 0U;
  std::uint32_t twenty_seventh_compiled_block = 0U;
  if (!checked_add(fixture.load_address,
                   fixture.test_main_relative_address, test_main) ||
      !checked_add(fixture.load_address,
                   fixture.semihost_output_relative_address, output) ||
      (fixture.has_putchar &&
       !checked_add(fixture.load_address,
                    fixture.semihost_putchar_relative_address, putchar)) ||
      (fixture.has_puts &&
       !checked_add(fixture.load_address,
                    fixture.semihost_puts_relative_address, puts)) ||
      (!fixture.second_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.second_compiled_block_relative_address,
                    second_compiled_block)) ||
      (!fixture.third_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.third_compiled_block_relative_address,
                    third_compiled_block)) ||
      (!fixture.fourth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.fourth_compiled_block_relative_address,
                    fourth_compiled_block)) ||
      (!fixture.fifth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.fifth_compiled_block_relative_address,
                    fifth_compiled_block)) ||
      (!fixture.sixth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.sixth_compiled_block_relative_address,
                    sixth_compiled_block)) ||
      (!fixture.seventh_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.seventh_compiled_block_relative_address,
                    seventh_compiled_block)) ||
      (!fixture.eighth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.eighth_compiled_block_relative_address,
                    eighth_compiled_block)) ||
      (!fixture.ninth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.ninth_compiled_block_relative_address,
                    ninth_compiled_block)) ||
      (!fixture.tenth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.tenth_compiled_block_relative_address,
                    tenth_compiled_block)) ||
      (!fixture.eleventh_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.eleventh_compiled_block_relative_address,
                    eleventh_compiled_block)) ||
      (!fixture.twelfth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.twelfth_compiled_block_relative_address,
                    twelfth_compiled_block)) ||
      (!fixture.thirteenth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.thirteenth_compiled_block_relative_address,
                    thirteenth_compiled_block)) ||
      (!fixture.fourteenth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.fourteenth_compiled_block_relative_address,
                    fourteenth_compiled_block)) ||
      (!fixture.fifteenth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.fifteenth_compiled_block_relative_address,
                    fifteenth_compiled_block)) ||
      (!fixture.sixteenth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.sixteenth_compiled_block_relative_address,
                    sixteenth_compiled_block)) ||
      (!fixture.seventeenth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.seventeenth_compiled_block_relative_address,
                    seventeenth_compiled_block)) ||
      (!fixture.eighteenth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.eighteenth_compiled_block_relative_address,
                    eighteenth_compiled_block)) ||
      (!fixture.nineteenth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.nineteenth_compiled_block_relative_address,
                    nineteenth_compiled_block)) ||
      (!fixture.twentieth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.twentieth_compiled_block_relative_address,
                    twentieth_compiled_block)) ||
      (!fixture.twenty_first_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.twenty_first_compiled_block_relative_address,
                    twenty_first_compiled_block)) ||
      (!fixture.twenty_second_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.twenty_second_compiled_block_relative_address,
                    twenty_second_compiled_block)) ||
      (!fixture.twenty_third_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.twenty_third_compiled_block_relative_address,
                    twenty_third_compiled_block)) ||
      (!fixture.twenty_fourth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.twenty_fourth_compiled_block_relative_address,
                    twenty_fourth_compiled_block)) ||
      (!fixture.twenty_fifth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.twenty_fifth_compiled_block_relative_address,
                    twenty_fifth_compiled_block)) ||
      (!fixture.twenty_sixth_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.twenty_sixth_compiled_block_relative_address,
                    twenty_sixth_compiled_block)) ||
      (!fixture.twenty_seventh_compiled_block_words.empty() &&
       !checked_add(fixture.load_address,
                    fixture.twenty_seventh_compiled_block_relative_address,
                    twenty_seventh_compiled_block)) ||
      (fixture.load_address & 3U) != 0U || (test_main & 3U) != 0U ||
      (output & 3U) != 0U ||
      (fixture.has_putchar && (putchar & 3U) != 0U) ||
      (fixture.has_puts && (puts & 3U) != 0U) ||
      (fixture.initial_stack_pointer & 7U) != 0U ||
      (fixture.return_sentinel & 3U) != 0U ||
      fixture.return_sentinel >
          std::numeric_limits<std::uint32_t>::max() - 4U ||
      fixture.return_sentinel == test_main ||
      fixture.return_sentinel == output ||
      (fixture.has_putchar &&
       (fixture.return_sentinel == putchar || output == putchar ||
        putchar == test_main)) ||
      (fixture.has_puts &&
       (fixture.return_sentinel == puts || output == puts ||
        puts == test_main ||
        (fixture.has_putchar && puts == putchar))) ||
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
                   fixture.third_compiled_block_words.size() * 4U)) ||
      (!fixture.fourth_compiled_block_words.empty() &&
       fourth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.fourth_compiled_block_words.size() * 4U)) ||
      (!fixture.fifth_compiled_block_words.empty() &&
       fifth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.fifth_compiled_block_words.size() * 4U)) ||
      (!fixture.sixth_compiled_block_words.empty() &&
       sixth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.sixth_compiled_block_words.size() * 4U)) ||
      (!fixture.seventh_compiled_block_words.empty() &&
       seventh_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.seventh_compiled_block_words.size() * 4U)) ||
      (!fixture.eighth_compiled_block_words.empty() &&
       eighth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.eighth_compiled_block_words.size() * 4U)) ||
      (!fixture.ninth_compiled_block_words.empty() &&
       ninth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.ninth_compiled_block_words.size() * 4U)) ||
      (!fixture.tenth_compiled_block_words.empty() &&
       tenth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.tenth_compiled_block_words.size() * 4U)) ||
      (!fixture.eleventh_compiled_block_words.empty() &&
       eleventh_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.eleventh_compiled_block_words.size() * 4U)) ||
      (!fixture.twelfth_compiled_block_words.empty() &&
       twelfth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.twelfth_compiled_block_words.size() * 4U)) ||
      (!fixture.thirteenth_compiled_block_words.empty() &&
       thirteenth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.thirteenth_compiled_block_words.size() * 4U)) ||
      (!fixture.fourteenth_compiled_block_words.empty() &&
       fourteenth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.fourteenth_compiled_block_words.size() * 4U)) ||
      (!fixture.fifteenth_compiled_block_words.empty() &&
       fifteenth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.fifteenth_compiled_block_words.size() * 4U)) ||
      (!fixture.sixteenth_compiled_block_words.empty() &&
       sixteenth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.sixteenth_compiled_block_words.size() * 4U)) ||
      (!fixture.seventeenth_compiled_block_words.empty() &&
       seventeenth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.seventeenth_compiled_block_words.size() * 4U)) ||
      (!fixture.eighteenth_compiled_block_words.empty() &&
       eighteenth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.eighteenth_compiled_block_words.size() * 4U)) ||
      (!fixture.nineteenth_compiled_block_words.empty() &&
       nineteenth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.nineteenth_compiled_block_words.size() * 4U)) ||
      (!fixture.twentieth_compiled_block_words.empty() &&
       twentieth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.twentieth_compiled_block_words.size() * 4U)) ||
      (!fixture.twenty_first_compiled_block_words.empty() &&
       twenty_first_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.twenty_first_compiled_block_words.size() * 4U)) ||
      (!fixture.twenty_second_compiled_block_words.empty() &&
       twenty_second_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.twenty_second_compiled_block_words.size() * 4U)) ||
      (!fixture.twenty_third_compiled_block_words.empty() &&
       twenty_third_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.twenty_third_compiled_block_words.size() * 4U)) ||
      (!fixture.twenty_fourth_compiled_block_words.empty() &&
       twenty_fourth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.twenty_fourth_compiled_block_words.size() * 4U)) ||
      (!fixture.twenty_fifth_compiled_block_words.empty() &&
       twenty_fifth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.twenty_fifth_compiled_block_words.size() * 4U)) ||
      (!fixture.twenty_sixth_compiled_block_words.empty() &&
       twenty_sixth_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.twenty_sixth_compiled_block_words.size() * 4U)) ||
      (!fixture.twenty_seventh_compiled_block_words.empty() &&
       twenty_seventh_compiled_block >
           std::numeric_limits<std::uint32_t>::max() -
               static_cast<std::uint32_t>(
                   fixture.twenty_seventh_compiled_block_words.size() * 4U))) {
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
      (fixture.has_putchar && !range_inside_segment(loaded, putchar, 16U)) ||
      (fixture.has_puts && !range_inside_segment(loaded, puts, 16U))) {
    return reject_preparation(
        "corpus executable boundary is outside its image");
  }
  if (in_import_stub(loaded, output) ||
      (fixture.has_putchar && in_import_stub(loaded, putchar)) ||
      (fixture.has_puts && in_import_stub(loaded, puts))) {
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
  for (const auto& rule : fixture.static_strings) {
    std::uint32_t string_address = 0U;
    if (!checked_add(fixture.load_address, rule.relative_address,
                     string_address) ||
        !range_inside_segment(
            loaded, string_address,
            static_cast<std::uint32_t>(rule.bytes.size() + 1U))) {
      return reject_preparation(
          "registered static string is outside the corpus image");
    }
  }
  for (const auto& rule : fixture.puts_strings) {
    std::uint32_t string_address = 0U;
    if (!checked_add(fixture.load_address, rule.relative_address,
                     string_address) ||
        !range_inside_segment(
            loaded, string_address,
            static_cast<std::uint32_t>(rule.bytes.size() + 1U))) {
      return reject_preparation(
          "registered puts string is outside the corpus image");
    }
  }

  const auto post_relocation_identity =
      pb::relocated_prx_image_identity(loaded);
  if (!post_relocation_identity.succeeded() ||
      post_relocation_identity.digest != fixture.relocated_image_digest) {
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
  std::vector<std::uint32_t> fourth_compiled_block_words;
  fourth_compiled_block_words.reserve(
      fixture.fourth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.fourth_compiled_block_words.size(); ++index) {
    const auto address =
        fourth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.fourth_compiled_block_words[index]) {
      return reject_preparation(
          "registered fourth compiled block changed after relocation");
    }
    fourth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> fifth_compiled_block_words;
  fifth_compiled_block_words.reserve(
      fixture.fifth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.fifth_compiled_block_words.size(); ++index) {
    const auto address =
        fifth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.fifth_compiled_block_words[index]) {
      return reject_preparation(
          "registered fifth compiled block changed after relocation");
    }
    fifth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> sixth_compiled_block_words;
  sixth_compiled_block_words.reserve(
      fixture.sixth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.sixth_compiled_block_words.size(); ++index) {
    const auto address =
        sixth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.sixth_compiled_block_words[index]) {
      return reject_preparation(
          "registered sixth compiled block changed after relocation");
    }
    sixth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> seventh_compiled_block_words;
  seventh_compiled_block_words.reserve(
      fixture.seventh_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.seventh_compiled_block_words.size(); ++index) {
    const auto address =
        seventh_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.seventh_compiled_block_words[index]) {
      return reject_preparation(
          "registered seventh compiled block changed after relocation");
    }
    seventh_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> eighth_compiled_block_words;
  eighth_compiled_block_words.reserve(
      fixture.eighth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.eighth_compiled_block_words.size(); ++index) {
    const auto address =
        eighth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.eighth_compiled_block_words[index]) {
      return reject_preparation(
          "registered eighth compiled block changed after relocation");
    }
    eighth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> ninth_compiled_block_words;
  ninth_compiled_block_words.reserve(
      fixture.ninth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.ninth_compiled_block_words.size(); ++index) {
    const auto address =
        ninth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.ninth_compiled_block_words[index]) {
      return reject_preparation(
          "registered ninth compiled block changed after relocation");
    }
    ninth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> tenth_compiled_block_words;
  tenth_compiled_block_words.reserve(
      fixture.tenth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.tenth_compiled_block_words.size(); ++index) {
    const auto address =
        tenth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.tenth_compiled_block_words[index]) {
      return reject_preparation(
          "registered tenth compiled block changed after relocation");
    }
    tenth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> eleventh_compiled_block_words;
  eleventh_compiled_block_words.reserve(
      fixture.eleventh_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.eleventh_compiled_block_words.size(); ++index) {
    const auto address =
        eleventh_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.eleventh_compiled_block_words[index]) {
      return reject_preparation(
          "registered eleventh compiled block changed after relocation");
    }
    eleventh_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> twelfth_compiled_block_words;
  twelfth_compiled_block_words.reserve(
      fixture.twelfth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.twelfth_compiled_block_words.size(); ++index) {
    const auto address =
        twelfth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.twelfth_compiled_block_words[index]) {
      return reject_preparation(
          "registered twelfth compiled block changed after relocation");
    }
    twelfth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> thirteenth_compiled_block_words;
  thirteenth_compiled_block_words.reserve(
      fixture.thirteenth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.thirteenth_compiled_block_words.size(); ++index) {
    const auto address =
        thirteenth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.thirteenth_compiled_block_words[index]) {
      return reject_preparation(
          "registered thirteenth compiled block changed after relocation");
    }
    thirteenth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> fourteenth_compiled_block_words;
  fourteenth_compiled_block_words.reserve(
      fixture.fourteenth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.fourteenth_compiled_block_words.size(); ++index) {
    const auto address =
        fourteenth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.fourteenth_compiled_block_words[index]) {
      return reject_preparation(
          "registered fourteenth compiled block changed after relocation");
    }
    fourteenth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> fifteenth_compiled_block_words;
  fifteenth_compiled_block_words.reserve(
      fixture.fifteenth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.fifteenth_compiled_block_words.size(); ++index) {
    const auto address =
        fifteenth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.fifteenth_compiled_block_words[index]) {
      return reject_preparation(
          "registered fifteenth compiled block changed after relocation");
    }
    fifteenth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> sixteenth_compiled_block_words;
  sixteenth_compiled_block_words.reserve(
      fixture.sixteenth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.sixteenth_compiled_block_words.size(); ++index) {
    const auto address =
        sixteenth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.sixteenth_compiled_block_words[index]) {
      return reject_preparation(
          "registered sixteenth compiled block changed after relocation");
    }
    sixteenth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> seventeenth_compiled_block_words;
  seventeenth_compiled_block_words.reserve(
      fixture.seventeenth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.seventeenth_compiled_block_words.size(); ++index) {
    const auto address =
        seventeenth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.seventeenth_compiled_block_words[index]) {
      return reject_preparation(
          "registered seventeenth compiled block changed after relocation");
    }
    seventeenth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> eighteenth_compiled_block_words;
  eighteenth_compiled_block_words.reserve(
      fixture.eighteenth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.eighteenth_compiled_block_words.size(); ++index) {
    const auto address =
        eighteenth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.eighteenth_compiled_block_words[index]) {
      return reject_preparation(
          "registered eighteenth compiled block changed after relocation");
    }
    eighteenth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> nineteenth_compiled_block_words;
  nineteenth_compiled_block_words.reserve(
      fixture.nineteenth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.nineteenth_compiled_block_words.size(); ++index) {
    const auto address =
        nineteenth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.nineteenth_compiled_block_words[index]) {
      return reject_preparation(
          "registered nineteenth compiled block changed after relocation");
    }
    nineteenth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> twentieth_compiled_block_words;
  twentieth_compiled_block_words.reserve(
      fixture.twentieth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.twentieth_compiled_block_words.size(); ++index) {
    const auto address =
        twentieth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.twentieth_compiled_block_words[index]) {
      return reject_preparation(
          "registered twentieth compiled block changed after relocation");
    }
    twentieth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> twenty_first_compiled_block_words;
  twenty_first_compiled_block_words.reserve(
      fixture.twenty_first_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.twenty_first_compiled_block_words.size(); ++index) {
    const auto address =
        twenty_first_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.twenty_first_compiled_block_words[index]) {
      return reject_preparation(
          "registered twenty-first compiled block changed after relocation");
    }
    twenty_first_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> twenty_second_compiled_block_words;
  twenty_second_compiled_block_words.reserve(
      fixture.twenty_second_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.twenty_second_compiled_block_words.size(); ++index) {
    const auto address =
        twenty_second_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.twenty_second_compiled_block_words[index]) {
      return reject_preparation(
          "registered twenty-second compiled block changed after relocation");
    }
    twenty_second_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> twenty_third_compiled_block_words;
  twenty_third_compiled_block_words.reserve(
      fixture.twenty_third_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.twenty_third_compiled_block_words.size(); ++index) {
    const auto address =
        twenty_third_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.twenty_third_compiled_block_words[index]) {
      return reject_preparation(
          "registered twenty-third compiled block changed after relocation");
    }
    twenty_third_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> twenty_fourth_compiled_block_words;
  twenty_fourth_compiled_block_words.reserve(
      fixture.twenty_fourth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.twenty_fourth_compiled_block_words.size(); ++index) {
    const auto address =
        twenty_fourth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.twenty_fourth_compiled_block_words[index]) {
      return reject_preparation(
          "registered twenty-fourth compiled block changed after relocation");
    }
    twenty_fourth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> twenty_fifth_compiled_block_words;
  twenty_fifth_compiled_block_words.reserve(
      fixture.twenty_fifth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.twenty_fifth_compiled_block_words.size(); ++index) {
    const auto address =
        twenty_fifth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.twenty_fifth_compiled_block_words[index]) {
      return reject_preparation(
          "registered twenty-fifth compiled block changed after relocation");
    }
    twenty_fifth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> twenty_sixth_compiled_block_words;
  twenty_sixth_compiled_block_words.reserve(
      fixture.twenty_sixth_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.twenty_sixth_compiled_block_words.size(); ++index) {
    const auto address =
        twenty_sixth_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.twenty_sixth_compiled_block_words[index]) {
      return reject_preparation(
          "registered twenty-sixth compiled block changed after relocation");
    }
    twenty_sixth_compiled_block_words.push_back(actual);
  }
  std::vector<std::uint32_t> twenty_seventh_compiled_block_words;
  twenty_seventh_compiled_block_words.reserve(
      fixture.twenty_seventh_compiled_block_words.size());
  for (std::size_t index = 0U;
       index < fixture.twenty_seventh_compiled_block_words.size(); ++index) {
    const auto address =
        twenty_seventh_compiled_block + static_cast<std::uint32_t>(index * 4U);
    std::uint32_t actual = 0U;
    if (!read_unattached_image_word(loaded, address, actual) ||
        actual != fixture.twenty_seventh_compiled_block_words[index]) {
      return reject_preparation(
          "registered twenty-seventh compiled block changed after relocation");
    }
    twenty_seventh_compiled_block_words.push_back(actual);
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
                     post_relocation_identity.digest,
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
                           verification_detail)) ||
      (fixture.has_puts &&
       !verify_fingerprint(*memory, main, fixture.load_address,
                           fixture.semihost_puts_fingerprint,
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
  prepared->puts = puts;
  prepared->first_compiled_block_words =
      std::move(first_compiled_block_words);
  prepared->second_compiled_block = second_compiled_block;
  prepared->second_compiled_block_words =
      std::move(second_compiled_block_words);
  prepared->third_compiled_block = third_compiled_block;
  prepared->third_compiled_block_words =
      std::move(third_compiled_block_words);
  prepared->fourth_compiled_block = fourth_compiled_block;
  prepared->fourth_compiled_block_words =
      std::move(fourth_compiled_block_words);
  prepared->fifth_compiled_block = fifth_compiled_block;
  prepared->fifth_compiled_block_words =
      std::move(fifth_compiled_block_words);
  prepared->sixth_compiled_block = sixth_compiled_block;
  prepared->sixth_compiled_block_words =
      std::move(sixth_compiled_block_words);
  prepared->seventh_compiled_block = seventh_compiled_block;
  prepared->seventh_compiled_block_words =
      std::move(seventh_compiled_block_words);
  prepared->eighth_compiled_block = eighth_compiled_block;
  prepared->eighth_compiled_block_words =
      std::move(eighth_compiled_block_words);
  prepared->ninth_compiled_block = ninth_compiled_block;
  prepared->ninth_compiled_block_words =
      std::move(ninth_compiled_block_words);
  prepared->tenth_compiled_block = tenth_compiled_block;
  prepared->tenth_compiled_block_words =
      std::move(tenth_compiled_block_words);
  prepared->eleventh_compiled_block = eleventh_compiled_block;
  prepared->eleventh_compiled_block_words =
      std::move(eleventh_compiled_block_words);
  prepared->twelfth_compiled_block = twelfth_compiled_block;
  prepared->twelfth_compiled_block_words =
      std::move(twelfth_compiled_block_words);
  prepared->thirteenth_compiled_block = thirteenth_compiled_block;
  prepared->thirteenth_compiled_block_words =
      std::move(thirteenth_compiled_block_words);
  prepared->fourteenth_compiled_block = fourteenth_compiled_block;
  prepared->fourteenth_compiled_block_words =
      std::move(fourteenth_compiled_block_words);
  prepared->fifteenth_compiled_block = fifteenth_compiled_block;
  prepared->fifteenth_compiled_block_words =
      std::move(fifteenth_compiled_block_words);
  prepared->sixteenth_compiled_block = sixteenth_compiled_block;
  prepared->sixteenth_compiled_block_words =
      std::move(sixteenth_compiled_block_words);
  prepared->seventeenth_compiled_block = seventeenth_compiled_block;
  prepared->seventeenth_compiled_block_words =
      std::move(seventeenth_compiled_block_words);
  prepared->eighteenth_compiled_block = eighteenth_compiled_block;
  prepared->eighteenth_compiled_block_words =
      std::move(eighteenth_compiled_block_words);
  prepared->nineteenth_compiled_block = nineteenth_compiled_block;
  prepared->nineteenth_compiled_block_words =
      std::move(nineteenth_compiled_block_words);
  prepared->twentieth_compiled_block = twentieth_compiled_block;
  prepared->twentieth_compiled_block_words =
      std::move(twentieth_compiled_block_words);
  prepared->twenty_first_compiled_block = twenty_first_compiled_block;
  prepared->twenty_first_compiled_block_words =
      std::move(twenty_first_compiled_block_words);
  prepared->twenty_second_compiled_block = twenty_second_compiled_block;
  prepared->twenty_second_compiled_block_words =
      std::move(twenty_second_compiled_block_words);
  prepared->twenty_third_compiled_block = twenty_third_compiled_block;
  prepared->twenty_third_compiled_block_words =
      std::move(twenty_third_compiled_block_words);
  prepared->twenty_fourth_compiled_block = twenty_fourth_compiled_block;
  prepared->twenty_fourth_compiled_block_words =
      std::move(twenty_fourth_compiled_block_words);
  prepared->twenty_fifth_compiled_block = twenty_fifth_compiled_block;
  prepared->twenty_fifth_compiled_block_words =
      std::move(twenty_fifth_compiled_block_words);
  prepared->twenty_sixth_compiled_block = twenty_sixth_compiled_block;
  prepared->twenty_sixth_compiled_block_words =
      std::move(twenty_sixth_compiled_block_words);
  prepared->twenty_seventh_compiled_block = twenty_seventh_compiled_block;
  prepared->twenty_seventh_compiled_block_words =
      std::move(twenty_seventh_compiled_block_words);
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
      const std::uint32_t first_resume_address,
      const std::uint32_t second_format_address,
      const std::uint32_t second_resume_address,
      const std::uint32_t third_format_address,
      const std::uint32_t third_resume_address,
      const std::uint32_t fourth_format_address,
      const std::uint32_t fourth_resume_address,
      const std::uint32_t fifth_format_address,
      const std::uint32_t fifth_resume_address,
      const std::uint32_t sixth_format_address,
      const std::uint32_t sixth_resume_address,
      const std::uint32_t seventh_format_address,
      const std::uint32_t seventh_resume_address,
      const std::uint32_t eighth_format_address,
      const std::uint32_t eighth_resume_address,
      const std::uint32_t ninth_format_address,
      const std::uint32_t ninth_resume_address)
      : memory(std::move(machine_memory)),
        loaded(std::move(image)),
        installation_owner(loaded.memory.get()),
        fixture(std::move(registered_fixture)),
        provenance(std::move(registered_provenance)),
        output(output_address),
        first_format(first_format_address),
        first_resume(first_resume_address),
        second_format(second_format_address),
        second_resume(second_resume_address),
        third_format(third_format_address),
        third_resume(third_resume_address),
        fourth_format(fourth_format_address),
        fourth_resume(fourth_resume_address),
        fifth_format(fifth_format_address),
        fifth_resume(fifth_resume_address),
        sixth_format(sixth_format_address),
        sixth_resume(sixth_resume_address),
        seventh_format(seventh_format_address),
        seventh_resume(seventh_resume_address),
        eighth_format(eighth_format_address),
        eighth_resume(eighth_resume_address),
        ninth_format(ninth_format_address),
        ninth_resume(ninth_resume_address),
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
  std::uint32_t first_resume{};
  std::uint32_t second_format{};
  std::uint32_t second_resume{};
  std::uint32_t third_format{};
  std::uint32_t third_resume{};
  std::uint32_t fourth_format{};
  std::uint32_t fourth_resume{};
  std::uint32_t fifth_format{};
  std::uint32_t fifth_resume{};
  std::uint32_t sixth_format{};
  std::uint32_t sixth_resume{};
  std::uint32_t seventh_format{};
  std::uint32_t seventh_resume{};
  std::uint32_t eighth_format{};
  std::uint32_t eighth_resume{};
  std::uint32_t ninth_format{};
  std::uint32_t ninth_resume{};
  StrictBoundary boundary;
  bool first_serviced{};
  bool second_serviced{};
  bool third_serviced{};
  bool fourth_serviced{};
  bool fifth_serviced{};
  bool sixth_serviced{};
  bool seventh_serviced{};
  bool eighth_serviced{};
  bool ninth_serviced{};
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
    result.fourth_begin_pc = prepared->fourth_compiled_block;
    result.fourth_end_pc = prepared->fourth_compiled_block +
                           static_cast<std::uint32_t>(
                               prepared->fourth_compiled_block_words.size() *
                               4U);
    result.fourth_words =
        std::move(prepared->fourth_compiled_block_words);
    result.fifth_begin_pc = prepared->fifth_compiled_block;
    result.fifth_end_pc = prepared->fifth_compiled_block +
                          static_cast<std::uint32_t>(
                              prepared->fifth_compiled_block_words.size() *
                              4U);
    result.fifth_words =
        std::move(prepared->fifth_compiled_block_words);
    result.sixth_begin_pc = prepared->sixth_compiled_block;
    result.sixth_end_pc = prepared->sixth_compiled_block +
                          static_cast<std::uint32_t>(
                              prepared->sixth_compiled_block_words.size() *
                              4U);
    result.sixth_words =
        std::move(prepared->sixth_compiled_block_words);
    result.seventh_begin_pc = prepared->seventh_compiled_block;
    result.seventh_end_pc = prepared->seventh_compiled_block +
                            static_cast<std::uint32_t>(
                                prepared->seventh_compiled_block_words.size() *
                                4U);
    result.seventh_words =
        std::move(prepared->seventh_compiled_block_words);
    result.eighth_begin_pc = prepared->eighth_compiled_block;
    result.eighth_end_pc = prepared->eighth_compiled_block +
                           static_cast<std::uint32_t>(
                               prepared->eighth_compiled_block_words.size() *
                               4U);
    result.eighth_words =
        std::move(prepared->eighth_compiled_block_words);
    result.ninth_begin_pc = prepared->ninth_compiled_block;
    result.ninth_end_pc = prepared->ninth_compiled_block +
                          static_cast<std::uint32_t>(
                              prepared->ninth_compiled_block_words.size() *
                              4U);
    result.ninth_words =
        std::move(prepared->ninth_compiled_block_words);
    result.tenth_begin_pc = prepared->tenth_compiled_block;
    result.tenth_end_pc = prepared->tenth_compiled_block +
                          static_cast<std::uint32_t>(
                              prepared->tenth_compiled_block_words.size() *
                              4U);
    result.tenth_words =
        std::move(prepared->tenth_compiled_block_words);
    result.eleventh_begin_pc = prepared->eleventh_compiled_block;
    result.eleventh_end_pc = prepared->eleventh_compiled_block +
                             static_cast<std::uint32_t>(
                                 prepared->eleventh_compiled_block_words.size() *
                                 4U);
    result.eleventh_words =
        std::move(prepared->eleventh_compiled_block_words);
    result.twelfth_begin_pc = prepared->twelfth_compiled_block;
    result.twelfth_end_pc = prepared->twelfth_compiled_block +
                            static_cast<std::uint32_t>(
                                prepared->twelfth_compiled_block_words.size() *
                                4U);
    result.twelfth_words =
        std::move(prepared->twelfth_compiled_block_words);
    result.thirteenth_begin_pc = prepared->thirteenth_compiled_block;
    result.thirteenth_end_pc =
        prepared->thirteenth_compiled_block +
        static_cast<std::uint32_t>(
            prepared->thirteenth_compiled_block_words.size() * 4U);
    result.thirteenth_words =
        std::move(prepared->thirteenth_compiled_block_words);
    result.fourteenth_begin_pc = prepared->fourteenth_compiled_block;
    result.fourteenth_end_pc =
        prepared->fourteenth_compiled_block +
        static_cast<std::uint32_t>(
            prepared->fourteenth_compiled_block_words.size() * 4U);
    result.fourteenth_words =
        std::move(prepared->fourteenth_compiled_block_words);
    result.fifteenth_begin_pc = prepared->fifteenth_compiled_block;
    result.fifteenth_end_pc =
        prepared->fifteenth_compiled_block +
        static_cast<std::uint32_t>(
            prepared->fifteenth_compiled_block_words.size() * 4U);
    result.fifteenth_words =
        std::move(prepared->fifteenth_compiled_block_words);
    result.sixteenth_begin_pc = prepared->sixteenth_compiled_block;
    result.sixteenth_end_pc =
        prepared->sixteenth_compiled_block +
        static_cast<std::uint32_t>(
            prepared->sixteenth_compiled_block_words.size() * 4U);
    result.sixteenth_words =
        std::move(prepared->sixteenth_compiled_block_words);
    result.seventeenth_begin_pc = prepared->seventeenth_compiled_block;
    result.seventeenth_end_pc =
        prepared->seventeenth_compiled_block +
        static_cast<std::uint32_t>(
            prepared->seventeenth_compiled_block_words.size() * 4U);
    result.seventeenth_words =
        std::move(prepared->seventeenth_compiled_block_words);
    result.eighteenth_begin_pc = prepared->eighteenth_compiled_block;
    result.eighteenth_end_pc =
        prepared->eighteenth_compiled_block +
        static_cast<std::uint32_t>(
            prepared->eighteenth_compiled_block_words.size() * 4U);
    result.eighteenth_words =
        std::move(prepared->eighteenth_compiled_block_words);
    result.nineteenth_begin_pc = prepared->nineteenth_compiled_block;
    result.nineteenth_end_pc =
        prepared->nineteenth_compiled_block +
        static_cast<std::uint32_t>(
            prepared->nineteenth_compiled_block_words.size() * 4U);
    result.nineteenth_words =
        std::move(prepared->nineteenth_compiled_block_words);
    result.twentieth_begin_pc = prepared->twentieth_compiled_block;
    result.twentieth_end_pc =
        prepared->twentieth_compiled_block +
        static_cast<std::uint32_t>(
            prepared->twentieth_compiled_block_words.size() * 4U);
    result.twentieth_words =
        std::move(prepared->twentieth_compiled_block_words);
    result.twenty_first_begin_pc = prepared->twenty_first_compiled_block;
    result.twenty_first_end_pc =
        prepared->twenty_first_compiled_block +
        static_cast<std::uint32_t>(
            prepared->twenty_first_compiled_block_words.size() * 4U);
    result.twenty_first_words =
        std::move(prepared->twenty_first_compiled_block_words);
    result.twenty_second_begin_pc = prepared->twenty_second_compiled_block;
    result.twenty_second_end_pc =
        prepared->twenty_second_compiled_block +
        static_cast<std::uint32_t>(
            prepared->twenty_second_compiled_block_words.size() * 4U);
    result.twenty_second_words =
        std::move(prepared->twenty_second_compiled_block_words);
    result.twenty_third_begin_pc = prepared->twenty_third_compiled_block;
    result.twenty_third_end_pc =
        prepared->twenty_third_compiled_block +
        static_cast<std::uint32_t>(
            prepared->twenty_third_compiled_block_words.size() * 4U);
    result.twenty_third_words =
        std::move(prepared->twenty_third_compiled_block_words);
    result.twenty_fourth_begin_pc = prepared->twenty_fourth_compiled_block;
    result.twenty_fourth_end_pc =
        prepared->twenty_fourth_compiled_block +
        static_cast<std::uint32_t>(
            prepared->twenty_fourth_compiled_block_words.size() * 4U);
    result.twenty_fourth_words =
        std::move(prepared->twenty_fourth_compiled_block_words);
    result.twenty_fifth_begin_pc = prepared->twenty_fifth_compiled_block;
    result.twenty_fifth_end_pc =
        prepared->twenty_fifth_compiled_block +
        static_cast<std::uint32_t>(
            prepared->twenty_fifth_compiled_block_words.size() * 4U);
    result.twenty_fifth_words =
        std::move(prepared->twenty_fifth_compiled_block_words);
    result.twenty_sixth_begin_pc = prepared->twenty_sixth_compiled_block;
    result.twenty_sixth_end_pc =
        prepared->twenty_sixth_compiled_block +
        static_cast<std::uint32_t>(
            prepared->twenty_sixth_compiled_block_words.size() * 4U);
    result.twenty_sixth_words =
        std::move(prepared->twenty_sixth_compiled_block_words);
    result.twenty_seventh_begin_pc = prepared->twenty_seventh_compiled_block;
    result.twenty_seventh_end_pc =
        prepared->twenty_seventh_compiled_block +
        static_cast<std::uint32_t>(
            prepared->twenty_seventh_compiled_block_words.size() * 4U);
    result.twenty_seventh_words =
        std::move(prepared->twenty_seventh_compiled_block_words);
    std::uint32_t first_format = 0U;
    std::uint32_t second_format = 0U;
    std::uint32_t third_format = 0U;
    std::uint32_t fourth_format = 0U;
    std::uint32_t fifth_format = 0U;
    std::uint32_t sixth_format = 0U;
    std::uint32_t seventh_format = 0U;
    std::uint32_t eighth_format = 0U;
    std::uint32_t ninth_format = 0U;
    if (descriptor.formats.size() < 9U ||
        !checked_add(descriptor.load_address,
                     descriptor.formats.front().relative_address,
                     first_format) ||
        !checked_add(descriptor.load_address,
                     descriptor.formats[1U].relative_address,
                     second_format) ||
        !checked_add(descriptor.load_address,
                     descriptor.formats[2U].relative_address,
                     third_format) ||
        !checked_add(descriptor.load_address,
                     descriptor.formats[3U].relative_address,
                     fourth_format) ||
        !checked_add(descriptor.load_address,
                     descriptor.formats[4U].relative_address,
                     fifth_format) ||
        !checked_add(descriptor.load_address,
                     descriptor.formats[5U].relative_address,
                     sixth_format) ||
        !checked_add(descriptor.load_address,
                     descriptor.formats[6U].relative_address,
                     seventh_format) ||
        !checked_add(descriptor.load_address,
                     descriptor.formats[7U].relative_address,
                     eighth_format) ||
        !checked_add(descriptor.load_address,
                     descriptor.formats[8U].relative_address,
                     ninth_format)) {
      throw std::logic_error(
          "registered cpu_branch first-output policy is inconsistent");
    }
    const auto first_resume = result.third_end_pc;
    const auto second_resume = result.seventh_end_pc;
    const auto third_resume = result.ninth_end_pc;
    const auto fourth_resume = result.eleventh_end_pc;
    const auto fifth_resume = result.thirteenth_end_pc;
    const auto sixth_resume = result.seventeenth_end_pc;
    const auto seventh_resume = result.nineteenth_end_pc;
    const auto eighth_resume = result.twenty_third_end_pc;
    const auto ninth_resume = result.twenty_fifth_end_pc;
    auto authority = std::make_shared<PreparedCpuBranchAuthority>(
        std::move(prepared->loaded), prepared->memory, descriptor,
        prepared->main.provenance, prepared->output, first_format,
        first_resume, second_format, second_resume, third_format,
        third_resume, fourth_format, fourth_resume, fifth_format,
        fifth_resume, sixth_format, sixth_resume, seventh_format,
        seventh_resume, eighth_format, eighth_resume, ninth_format,
        ninth_resume);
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
    if (authority->first_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::AlreadyServiced,
                    "cpu_branch first output was already serviced");
    }
    if (!authority->boundary.consume_observation(
            BoundaryKind::FormatOutput, prepared.main, 27U)) {
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch first output lacks an exact scheduler "
                    "observation receipt");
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
    constexpr std::uint64_t kFirstOutputCycle = 27U;
    if (!coherent_frontier(prepared.main, authority->output) ||
        prepared.main.retired_cycles != kFirstOutputCycle ||
        prepared.main.read_gpr(31U) != authority->first_resume ||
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
        staged_state.pc != authority->first_resume ||
        staged_state.next_pc != authority->first_resume + 4U ||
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
    authority->first_serviced = true;
    return result;
  } catch (const std::exception& error) {
    return reject(CpuBranchFirstOutputStatus::HostFailure, error.what());
  } catch (...) {
    return reject(CpuBranchFirstOutputStatus::HostFailure,
                  "unknown host exception during cpu_branch output service");
  }
}

CpuBranchFirstOutputResult service_cpu_branch_second_output(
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
                    "cpu_branch second-output authority is not ready");
    }
    if (!authority->first_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch second output precedes the first service");
    }
    if (authority->second_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::AlreadyServiced,
                    "cpu_branch second output was already serviced");
    }
    if (!authority->boundary.consume_observation(
            BoundaryKind::FormatOutput, prepared.main, 54U)) {
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch second output lacks an exact scheduler "
                    "observation receipt");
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
                    "cpu_branch second-output prepared identity changed");
    }
    constexpr std::uint64_t kSecondOutputCycle = 54U;
    if (!coherent_frontier(prepared.main, authority->output) ||
        prepared.main.retired_cycles != kSecondOutputCycle ||
        prepared.main.read_gpr(31U) != authority->second_resume ||
        prepared.main.read_gpr(4U) != authority->second_format) {
      return reject(CpuBranchFirstOutputStatus::OutputRejected,
                    "cpu_branch second output frontier is not the pinned call");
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
    constexpr std::size_t kSecondOutputBytes = 25U;
    if (!format_output_call(*authority->memory, staged_state,
                            authority->loaded, authority->fixture,
                            authority->output, 0U, kSecondOutputBytes,
                            staged_transcript, detail) ||
        staged_transcript.size() != kSecondOutputBytes ||
        staged_state.pc != authority->second_resume ||
        staged_state.next_pc != authority->second_resume + 4U ||
        staged_state.in_delay_slot ||
        staged_state.delay_slot_owner_pc != 0U ||
        staged_state.read_gpr(2U) !=
            static_cast<std::uint32_t>(kSecondOutputBytes)) {
      if (detail.empty()) {
        detail = "cpu_branch second output violated its fixed service policy";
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
    authority->second_serviced = true;
    return result;
  } catch (const std::exception& error) {
    return reject(CpuBranchFirstOutputStatus::HostFailure, error.what());
  } catch (...) {
    return reject(CpuBranchFirstOutputStatus::HostFailure,
                  "unknown host exception during cpu_branch output service");
  }
}

CpuBranchFirstOutputResult service_cpu_branch_third_output(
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
                    "cpu_branch third-output authority is not ready");
    }
    if (!authority->first_serviced || !authority->second_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch third output precedes an earlier service");
    }
    if (authority->third_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::AlreadyServiced,
                    "cpu_branch third output was already serviced");
    }
    if (!authority->boundary.consume_observation(
            BoundaryKind::FormatOutput, prepared.main, 69U)) {
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch third output lacks an exact scheduler "
                    "observation receipt");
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
                    "cpu_branch third-output prepared identity changed");
    }
    constexpr std::uint64_t kThirdOutputCycle = 69U;
    if (!coherent_frontier(prepared.main, authority->output) ||
        prepared.main.retired_cycles != kThirdOutputCycle ||
        prepared.main.read_gpr(31U) != authority->third_resume ||
        prepared.main.read_gpr(4U) != authority->third_format) {
      return reject(CpuBranchFirstOutputStatus::OutputRejected,
                    "cpu_branch third output frontier is not the pinned call");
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
    constexpr std::size_t kThirdOutputBytes = 23U;
    if (!format_output_call(*authority->memory, staged_state,
                            authority->loaded, authority->fixture,
                            authority->output, 0U, kThirdOutputBytes,
                            staged_transcript, detail) ||
        staged_transcript.size() != kThirdOutputBytes ||
        staged_state.pc != authority->third_resume ||
        staged_state.next_pc != authority->third_resume + 4U ||
        staged_state.in_delay_slot ||
        staged_state.delay_slot_owner_pc != 0U ||
        staged_state.read_gpr(2U) !=
            static_cast<std::uint32_t>(kThirdOutputBytes)) {
      if (detail.empty()) {
        detail = "cpu_branch third output violated its fixed service policy";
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
    authority->third_serviced = true;
    return result;
  } catch (const std::exception& error) {
    return reject(CpuBranchFirstOutputStatus::HostFailure, error.what());
  } catch (...) {
    return reject(CpuBranchFirstOutputStatus::HostFailure,
                  "unknown host exception during cpu_branch output service");
  }
}

CpuBranchFirstOutputResult service_cpu_branch_fourth_output(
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
                    "cpu_branch fourth-output authority is not ready");
    }
    if (!authority->first_serviced || !authority->second_serviced ||
        !authority->third_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch fourth output precedes an earlier service");
    }
    if (authority->fourth_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::AlreadyServiced,
                    "cpu_branch fourth output was already serviced");
    }
    if (!authority->boundary.consume_observation(
            BoundaryKind::FormatOutput, prepared.main, 84U)) {
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch fourth output lacks an exact scheduler "
                    "observation receipt");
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
                    "cpu_branch fourth-output prepared identity changed");
    }
    constexpr std::uint64_t kFourthOutputCycle = 84U;
    if (!coherent_frontier(prepared.main, authority->output) ||
        prepared.main.retired_cycles != kFourthOutputCycle ||
        prepared.main.read_gpr(31U) != authority->fourth_resume ||
        prepared.main.read_gpr(4U) != authority->fourth_format) {
      return reject(CpuBranchFirstOutputStatus::OutputRejected,
                    "cpu_branch fourth output frontier is not the pinned call");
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
    constexpr std::size_t kFourthOutputBytes = 29U;
    if (!format_output_call(*authority->memory, staged_state,
                            authority->loaded, authority->fixture,
                            authority->output, 0U, kFourthOutputBytes,
                            staged_transcript, detail) ||
        staged_transcript.size() != kFourthOutputBytes ||
        staged_state.pc != authority->fourth_resume ||
        staged_state.next_pc != authority->fourth_resume + 4U ||
        staged_state.in_delay_slot ||
        staged_state.delay_slot_owner_pc != 0U ||
        staged_state.read_gpr(2U) !=
            static_cast<std::uint32_t>(kFourthOutputBytes)) {
      if (detail.empty()) {
        detail = "cpu_branch fourth output violated its fixed service policy";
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
    authority->fourth_serviced = true;
    return result;
  } catch (const std::exception& error) {
    return reject(CpuBranchFirstOutputStatus::HostFailure, error.what());
  } catch (...) {
    return reject(CpuBranchFirstOutputStatus::HostFailure,
                  "unknown host exception during cpu_branch output service");
  }
}

CpuBranchFirstOutputResult service_cpu_branch_fifth_output(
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
                    "cpu_branch fifth-output authority is not ready");
    }
    if (!authority->first_serviced || !authority->second_serviced ||
        !authority->third_serviced || !authority->fourth_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch fifth output precedes an earlier service");
    }
    if (authority->fifth_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::AlreadyServiced,
                    "cpu_branch fifth output was already serviced");
    }
    if (!authority->boundary.consume_observation(
            BoundaryKind::FormatOutput, prepared.main, 99U)) {
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch fifth output lacks an exact scheduler "
                    "observation receipt");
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
                    "cpu_branch fifth-output prepared identity changed");
    }
    constexpr std::uint64_t kFifthOutputCycle = 99U;
    if (!coherent_frontier(prepared.main, authority->output) ||
        prepared.main.retired_cycles != kFifthOutputCycle ||
        prepared.main.read_gpr(31U) != authority->fifth_resume ||
        prepared.main.read_gpr(4U) != authority->fifth_format ||
        prepared.main.read_gpr(5U) != 2U) {
      return reject(CpuBranchFirstOutputStatus::OutputRejected,
                    "cpu_branch fifth output frontier is not the pinned call");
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
    constexpr std::size_t kFifthOutputBytes = 28U;
    if (!format_output_call(*authority->memory, staged_state,
                            authority->loaded, authority->fixture,
                            authority->output, 0U, kFifthOutputBytes,
                            staged_transcript, detail) ||
        staged_transcript.size() != kFifthOutputBytes ||
        staged_transcript != "jalr: rs/rd match: 00000002\n" ||
        staged_state.pc != authority->fifth_resume ||
        staged_state.next_pc != authority->fifth_resume + 4U ||
        staged_state.in_delay_slot ||
        staged_state.delay_slot_owner_pc != 0U ||
        staged_state.read_gpr(2U) !=
            static_cast<std::uint32_t>(kFifthOutputBytes)) {
      if (detail.empty()) {
        detail = "cpu_branch fifth output violated its fixed service policy";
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
    authority->fifth_serviced = true;
    return result;
  } catch (const std::exception& error) {
    return reject(CpuBranchFirstOutputStatus::HostFailure, error.what());
  } catch (...) {
    return reject(CpuBranchFirstOutputStatus::HostFailure,
                  "unknown host exception during cpu_branch output service");
  }
}

CpuBranchFirstOutputResult service_cpu_branch_sixth_output(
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
                    "cpu_branch sixth-output authority is not ready");
    }
    if (!authority->first_serviced || !authority->second_serviced ||
        !authority->third_serviced || !authority->fourth_serviced ||
        !authority->fifth_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch sixth output precedes an earlier service");
    }
    if (authority->sixth_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::AlreadyServiced,
                    "cpu_branch sixth output was already serviced");
    }
    if (!authority->boundary.consume_observation(
            BoundaryKind::FormatOutput, prepared.main, 125U)) {
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch sixth output lacks an exact scheduler "
                    "observation receipt");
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
                    "cpu_branch sixth-output prepared identity changed");
    }
    constexpr std::uint64_t kSixthOutputCycle = 125U;
    if (!coherent_frontier(prepared.main, authority->output) ||
        prepared.main.retired_cycles != kSixthOutputCycle ||
        prepared.main.read_gpr(31U) != authority->sixth_resume ||
        prepared.main.read_gpr(4U) != authority->sixth_format ||
        prepared.main.read_gpr(5U) != 2U) {
      return reject(CpuBranchFirstOutputStatus::OutputRejected,
                    "cpu_branch sixth output frontier is not the pinned call");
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
    constexpr std::size_t kSixthOutputBytes = 27U;
    if (!format_output_call(*authority->memory, staged_state,
                            authority->loaded, authority->fixture,
                            authority->output, 0U, kSixthOutputBytes,
                            staged_transcript, detail) ||
        staged_transcript.size() != kSixthOutputBytes ||
        staged_transcript != "bltzal: ra order: 00000002\n" ||
        staged_state.pc != authority->sixth_resume ||
        staged_state.next_pc != authority->sixth_resume + 4U ||
        staged_state.in_delay_slot ||
        staged_state.delay_slot_owner_pc != 0U ||
        staged_state.read_gpr(2U) !=
            static_cast<std::uint32_t>(kSixthOutputBytes)) {
      if (detail.empty()) {
        detail = "cpu_branch sixth output violated its fixed service policy";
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
    authority->sixth_serviced = true;
    return result;
  } catch (const std::exception& error) {
    return reject(CpuBranchFirstOutputStatus::HostFailure, error.what());
  } catch (...) {
    return reject(CpuBranchFirstOutputStatus::HostFailure,
                  "unknown host exception during cpu_branch output service");
  }
}

CpuBranchFirstOutputResult service_cpu_branch_seventh_output(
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
                    "cpu_branch seventh-output authority is not ready");
    }
    if (!authority->first_serviced || !authority->second_serviced ||
        !authority->third_serviced || !authority->fourth_serviced ||
        !authority->fifth_serviced || !authority->sixth_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch seventh output precedes an earlier service");
    }
    if (authority->seventh_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::AlreadyServiced,
                    "cpu_branch seventh output was already serviced");
    }
    if (!authority->boundary.consume_observation(
            BoundaryKind::FormatOutput, prepared.main, 139U)) {
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch seventh output lacks an exact scheduler "
                    "observation receipt");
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
                    "cpu_branch seventh-output prepared identity changed");
    }
    constexpr std::uint64_t kSeventhOutputCycle = 139U;
    if (!coherent_frontier(prepared.main, authority->output) ||
        prepared.main.retired_cycles != kSeventhOutputCycle ||
        prepared.main.read_gpr(2U) != 0x08820000U ||
        prepared.main.read_gpr(31U) != authority->seventh_resume ||
        prepared.main.read_gpr(4U) != authority->seventh_format ||
        prepared.main.read_gpr(5U) != 2U) {
      return reject(CpuBranchFirstOutputStatus::OutputRejected,
                    "cpu_branch seventh output frontier is not the pinned call");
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
    constexpr std::size_t kSeventhOutputBytes = 28U;
    if (!format_output_call(*authority->memory, staged_state,
                            authority->loaded, authority->fixture,
                            authority->output, 0U, kSeventhOutputBytes,
                            staged_transcript, detail) ||
        staged_transcript.size() != kSeventhOutputBytes ||
        staged_transcript != "bltzall: ra order: 00000002\n" ||
        staged_state.pc != authority->seventh_resume ||
        staged_state.next_pc != authority->seventh_resume + 4U ||
        staged_state.in_delay_slot ||
        staged_state.delay_slot_owner_pc != 0U ||
        staged_state.read_gpr(2U) !=
            static_cast<std::uint32_t>(kSeventhOutputBytes)) {
      if (detail.empty()) {
        detail = "cpu_branch seventh output violated its fixed service policy";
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
    authority->seventh_serviced = true;
    return result;
  } catch (const std::exception& error) {
    return reject(CpuBranchFirstOutputStatus::HostFailure, error.what());
  } catch (...) {
    return reject(CpuBranchFirstOutputStatus::HostFailure,
                  "unknown host exception during cpu_branch output service");
  }
}

CpuBranchFirstOutputResult service_cpu_branch_eighth_output(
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
                    "cpu_branch eighth-output authority is not ready");
    }
    if (!authority->first_serviced || !authority->second_serviced ||
        !authority->third_serviced || !authority->fourth_serviced ||
        !authority->fifth_serviced || !authority->sixth_serviced ||
        !authority->seventh_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch eighth output precedes an earlier service");
    }
    if (authority->eighth_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::AlreadyServiced,
                    "cpu_branch eighth output was already serviced");
    }
    if (!authority->boundary.consume_observation(
            BoundaryKind::FormatOutput, prepared.main, 165U)) {
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch eighth output lacks an exact scheduler "
                    "observation receipt");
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
                    "cpu_branch eighth-output prepared identity changed");
    }
    constexpr std::uint64_t kEighthOutputCycle = 165U;
    if (!coherent_frontier(prepared.main, authority->output) ||
        prepared.main.retired_cycles != kEighthOutputCycle ||
        prepared.main.read_gpr(2U) != 0xffffffffU ||
        prepared.main.read_gpr(31U) != authority->eighth_resume ||
        prepared.main.read_gpr(4U) != authority->eighth_format ||
        prepared.main.read_gpr(5U) != 2U) {
      return reject(CpuBranchFirstOutputStatus::OutputRejected,
                    "cpu_branch eighth output frontier is not the pinned call");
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
    constexpr std::size_t kEighthOutputBytes = 27U;
    if (!format_output_call(*authority->memory, staged_state,
                            authority->loaded, authority->fixture,
                            authority->output, 0U, kEighthOutputBytes,
                            staged_transcript, detail) ||
        staged_transcript.size() != kEighthOutputBytes ||
        staged_transcript != "bgezal: ra order: 00000002\n" ||
        staged_state.pc != authority->eighth_resume ||
        staged_state.next_pc != authority->eighth_resume + 4U ||
        staged_state.in_delay_slot ||
        staged_state.delay_slot_owner_pc != 0U ||
        staged_state.read_gpr(2U) !=
            static_cast<std::uint32_t>(kEighthOutputBytes)) {
      if (detail.empty()) {
        detail = "cpu_branch eighth output violated its fixed service policy";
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
    authority->eighth_serviced = true;
    return result;
  } catch (const std::exception& error) {
    return reject(CpuBranchFirstOutputStatus::HostFailure, error.what());
  } catch (...) {
    return reject(CpuBranchFirstOutputStatus::HostFailure,
                  "unknown host exception during cpu_branch output service");
  }
}

CpuBranchFirstOutputResult service_cpu_branch_ninth_output(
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
                    "cpu_branch ninth-output authority is not ready");
    }
    if (!authority->first_serviced || !authority->second_serviced ||
        !authority->third_serviced || !authority->fourth_serviced ||
        !authority->fifth_serviced || !authority->sixth_serviced ||
        !authority->seventh_serviced || !authority->eighth_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch ninth output precedes an earlier service");
    }
    if (authority->ninth_serviced) {
      authority->boundary.discard_observation();
      return reject(CpuBranchFirstOutputStatus::AlreadyServiced,
                    "cpu_branch ninth output was already serviced");
    }
    if (!authority->boundary.consume_observation(
            BoundaryKind::FormatOutput, prepared.main, 179U)) {
      return reject(CpuBranchFirstOutputStatus::BoundaryNotObserved,
                    "cpu_branch ninth output lacks an exact scheduler "
                    "observation receipt");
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
                    "cpu_branch ninth-output prepared identity changed");
    }
    constexpr std::uint64_t kNinthOutputCycle = 179U;
    if (!coherent_frontier(prepared.main, authority->output) ||
        prepared.main.retired_cycles != kNinthOutputCycle ||
        prepared.main.read_gpr(2U) != 0x08820000U ||
        prepared.main.read_gpr(31U) != authority->ninth_resume ||
        prepared.main.read_gpr(4U) != authority->ninth_format ||
        prepared.main.read_gpr(5U) != 2U) {
      return reject(CpuBranchFirstOutputStatus::OutputRejected,
                    "cpu_branch ninth output frontier is not the pinned call");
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
    constexpr std::size_t kNinthOutputBytes = 28U;
    if (!format_output_call(*authority->memory, staged_state,
                            authority->loaded, authority->fixture,
                            authority->output, 0U, kNinthOutputBytes,
                            staged_transcript, detail) ||
        staged_transcript.size() != kNinthOutputBytes ||
        staged_transcript != "bgezall: ra order: 00000002\n" ||
        staged_state.pc != authority->ninth_resume ||
        staged_state.next_pc != authority->ninth_resume + 4U ||
        staged_state.in_delay_slot ||
        staged_state.delay_slot_owner_pc != 0U ||
        staged_state.read_gpr(2U) !=
            static_cast<std::uint32_t>(kNinthOutputBytes)) {
      if (detail.empty()) {
        detail = "cpu_branch ninth output violated its fixed service policy";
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
    authority->ninth_serviced = true;
    return result;
  } catch (const std::exception& error) {
    return reject(CpuBranchFirstOutputStatus::HostFailure, error.what());
  } catch (...) {
    return reject(CpuBranchFirstOutputStatus::HostFailure,
                  "unknown host exception during cpu_branch output service");
  }
}

namespace {

FormatKindView format_kind_view(const FormatKind kind,
                                const HexCase hex_case) noexcept {
  switch (kind) {
    case FormatKind::Hex32:
      return hex_case == HexCase::Upper ? FormatKindView::Hex32Upper
                                        : FormatKindView::Hex32Lower;
    case FormatKind::LeftAlignedStaticString8:
      return FormatKindView::LeftAlignedStaticString8;
    case FormatKind::Unsigned64Decimal:
      return FormatKindView::Unsigned64Decimal;
    case FormatKind::Hex64Lower16:
      return FormatKindView::Hex64Lower16;
    case FormatKind::GenericTokens:
      return FormatKindView::GenericTokens;
  }
  return FormatKindView::GenericTokens;
}

}  // namespace

// A read-only projection of the compiled-in registry, exposed so the offline
// DEV_ORACLE fixture-measurement tool (tools/fixture_measure) can be checked
// against the hand-registered constants without either duplicating them by
// hand in a second source location or exporting the registry's mutable
// FixtureDescriptor type itself.
FixtureDescriptorView registered_fixture_view(
    const std::string& canonical_artifact_id) {
  FixtureDescriptorView view;
  const auto fixture = registered_fixture(canonical_artifact_id);
  if (!fixture) return view;
  view.found = true;
  view.artifact_id = fixture->artifact_id;
  view.artifact_sha256 = fixture->artifact_sha256;
  view.relocated_image_digest = fixture->relocated_image_digest;
  view.artifact_size = fixture->artifact_size;
  view.load_address = fixture->load_address;
  view.test_main_relative_address = fixture->test_main_relative_address;
  view.test_main_fingerprint_words = fixture->test_main_fingerprint.words;
  view.semihost_output_relative_address =
      fixture->semihost_output_relative_address;
  view.semihost_output_fingerprint_words =
      fixture->semihost_output_fingerprint.words;
  view.has_putchar = fixture->has_putchar;
  view.semihost_putchar_relative_address =
      fixture->semihost_putchar_relative_address;
  view.semihost_putchar_fingerprint_words =
      fixture->semihost_putchar_fingerprint.words;
  view.semihost_putchar_value = fixture->semihost_putchar_value;
  view.has_puts = fixture->has_puts;
  view.semihost_puts_relative_address =
      fixture->semihost_puts_relative_address;
  view.semihost_puts_fingerprint_words =
      fixture->semihost_puts_fingerprint.words;
  view.puts_strings.reserve(fixture->puts_strings.size());
  for (const auto& rule : fixture->puts_strings) {
    view.puts_strings.push_back(
        StaticStringRuleView{rule.relative_address, rule.bytes});
  }
  view.maximum_format_bytes = fixture->maximum_format_bytes;
  view.maximum_transcript_bytes = fixture->maximum_transcript_bytes;
  view.formats.reserve(fixture->formats.size());
  for (const auto& rule : fixture->formats) {
    view.formats.push_back(FormatRuleView{
        rule.relative_address, rule.bytes,
        format_kind_view(rule.kind, rule.hex_case), rule.argument_count});
  }
  view.static_strings.reserve(fixture->static_strings.size());
  for (const auto& rule : fixture->static_strings) {
    view.static_strings.push_back(
        StaticStringRuleView{rule.relative_address, rule.bytes});
  }
  return view;
}

static RunResult run_internal(const std::string& artifact_path,
                               const FixtureDescriptor& fixture,
                               const std::size_t instruction_budget,
                               const std::size_t transcript_budget,
                               const bool stop_at_rejection_pre_effect = false) {
  if (transcript_budget == 0U ||
      transcript_budget > fixture.maximum_transcript_bytes) {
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
  const auto puts = prepared->puts;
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
  if (fixture.inject_unsupported_live_instruction) {
    std::uint32_t original = 0U;
    pc::MemoryFault fault;
    if (!fetch_word(*memory, main, prepared->test_main, original,
                    verification_detail) ||
        !memory->cpu_write(main, prepared->test_main, UINT32_C(0xffffffff),
                           4U, fault) ||
        !memory->cache_operation(
            main, pmm::CacheOperation::DataWritebackInvalidate,
            prepared->test_main, 4U, fault) ||
        !memory->cache_operation(main,
                                 pmm::CacheOperation::InstructionInvalidate,
                                 prepared->test_main, 4U, fault)) {
      return reject_manifest(
          "live unsupported-instruction probe could not expose changed code");
    }
  }

  pc::Interpreter interpreter;
  pc::InstructionTiming timing;
  pc::CooperativeScheduler scheduler;
  RejectingSchedulerHooks rejecting_hooks;
  pc::SchedulerHooks* hooks = nullptr;
  if (fixture.inject_scheduler_event_rejection) {
    scheduler.schedule(0U, pc::CoreId::Main, UINT32_C(1));
    hooks = &rejecting_hooks;
  }
  if (fixture.inject_scheduler_interrupt_rejection) {
    constexpr std::uint32_t kInterruptEnable = UINT32_C(1);
    constexpr std::uint32_t kIp2 = UINT32_C(1) << 10U;
    main.cop0.status |= kInterruptEnable | kIp2;
    main.cop0.cause |= kIp2;
    main.interrupt_control_valid = true;
    main.interrupt_control_enabled = true;
    hooks = &rejecting_hooks;
  }
  if (stop_at_rejection_pre_effect &&
      fixture.inject_unsupported_live_instruction) {
    // Match the instruction-cache observation that the actual interpreter
    // fetch will perform, but stop before scheduler dispatch/decode. The
    // baseline contains no synthetic CPU fault; the test independently
    // verifies the real interpreter fault delta below.
    std::uint32_t injected = 0U;
    if (!fetch_word(*memory, main, prepared->test_main, injected,
                    verification_detail) ||
        injected != UINT32_C(0xffffffff)) {
      return reject_manifest(
          "live unsupported-instruction baseline did not observe changed code");
    }
  }
  StrictBoundary boundary(loaded, output, putchar, fixture.has_putchar,
                          fixture.return_sentinel, puts, fixture.has_puts);
  RunResult result;
  result.final_state = main;
  if (stop_at_rejection_pre_effect &&
      (fixture.inject_scheduler_event_rejection ||
       fixture.inject_scheduler_interrupt_rejection ||
       fixture.inject_unsupported_live_instruction)) {
    result.status = RunStatus::InstructionBudget;
    result.detail = "fixed rejection baseline stopped before scheduler dispatch";
  }
  while (result.status == RunStatus::ManifestMismatch &&
         result.instructions < instruction_budget) {
    const auto remaining = instruction_budget - result.instructions;
    const auto summary = scheduler.run(main, media_engine, *memory, interpreter,
                                       remaining, timing, hooks, &boundary);
    result.instructions += summary.instructions;
    result.cycle = summary.cycle;
    result.boundary_pc = main.pc;
    if (summary.reason == pc::StopReason::CpuFault) {
      result.status = RunStatus::CpuFault;
      result.detail = main.fault.message;
      break;
    }
    if (summary.reason == pc::StopReason::BarrierRejected) {
      result.status = RunStatus::SchedulerRejected;
      result.detail = "test-owned scheduler hook rejected a pending "
                      "event or interrupt before delivery";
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
      } else if (!range_inside_segment(loaded, main.pc, 4U)) {
        // Fail-closed escape detection. This check runs once per scheduler
        // slice (here, only at the instruction-budget frontier -- every
        // other stop reason above already lands at a registered boundary or
        // sentinel by construction of StrictBoundary::classify), not per
        // instruction: the scheduler already free-ran the whole slice, and
        // this only inspects where it landed. A pc outside every loaded
        // segment at that frontier means the CPU is executing bytes that
        // were never part of the image (e.g. spinning on a zero-initialized
        // exception vector after an unhandled coprocessor-unusable
        // exception) instead of legitimately exhausting its budget inside
        // real code.
        result.status = RunStatus::EscapedImage;
        result.detail = "corpus execution escaped the loaded image: pc=0x" +
                        to_hex32(main.pc);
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
        boundary.kind() != BoundaryKind::CharacterOutput &&
        boundary.kind() != BoundaryKind::StringOutput) {
      result.status = RunStatus::OutputRejected;
      result.detail = "scheduler reported an unclassified corpus boundary";
      break;
    }
    verification_detail.clear();
    const auto& live_fingerprint =
        boundary.kind() == BoundaryKind::FormatOutput
            ? fixture.semihost_output_fingerprint
            : boundary.kind() == BoundaryKind::CharacterOutput
                  ? fixture.semihost_putchar_fingerprint
                  : fixture.semihost_puts_fingerprint;
    if (!verify_fingerprint(*memory, main, fixture.load_address,
                            live_fingerprint, verification_detail)) {
      result.status = RunStatus::ManifestMismatch;
      result.detail = "live semihost " + verification_detail;
      break;
    }
    const auto observed_kind = output_boundary_kind(boundary.kind());
    if (!observed_kind.has_value()) {
      result.status = RunStatus::OutputRejected;
      result.detail = "scheduler output boundary has no receipt kind";
      break;
    }
    const auto ordinal = result.output_receipts.size();
    const auto observed_pc = main.pc;
    const auto observed_return_pc = main.read_gpr(31U);
    if (stop_at_rejection_pre_effect) {
      result.status = RunStatus::InstructionBudget;
      result.detail = "fixed rejection baseline stopped at the first output "
                      "frontier before receipt rejection or helper service";
      break;
    }
    if (!fixture.expected_output_boundaries.empty()) {
      if (ordinal >= fixture.expected_output_boundaries.size()) {
        result.status = RunStatus::OutputRejected;
        result.detail = "output boundary receipt exceeded the fixed policy";
        break;
      }
      const auto& expected = fixture.expected_output_boundaries[ordinal];
      if (*observed_kind != expected.kind || observed_pc != expected.pc ||
          observed_return_pc != expected.return_pc ||
          summary.cycle != expected.cycle) {
        result.status = RunStatus::OutputRejected;
        result.detail = "output boundary receipt does not match its fixed "
                        "ordinal/frontier";
        break;
      }
    }
    bool output_ok = false;
    if (boundary.kind() == BoundaryKind::FormatOutput) {
      output_ok = format_output_call(*memory, main, loaded, fixture, output,
                                     putchar, transcript_budget,
                                     result.transcript, result.detail,
                                     fixture.has_puts
                                         ? std::optional<std::uint32_t>(puts)
                                         : std::nullopt);
    } else if (boundary.kind() == BoundaryKind::CharacterOutput) {
      output_ok = append_character_call(*memory, main, loaded, fixture,
                                        putchar, output, transcript_budget,
                                        result.transcript, result.detail,
                                        fixture.has_puts
                                            ? std::optional<std::uint32_t>(puts)
                                            : std::nullopt);
    } else {
      output_ok = append_string_call(*memory, main, loaded, fixture, puts,
                                     output, putchar, transcript_budget,
                                     result.transcript, result.detail);
    }
    if (!output_ok) {
      result.status = RunStatus::OutputRejected;
      break;
    }
    result.output_receipts.push_back(
        {ordinal, *observed_kind, observed_pc, observed_return_pc,
         summary.cycle});
    ++result.output_calls;
  }
  if (result.instructions == instruction_budget &&
      result.status == RunStatus::ManifestMismatch) {
    result.status = RunStatus::InstructionBudget;
    result.detail = "corpus instruction budget exhausted";
  }
  result.final_state = main;
  result.boundary_pc = main.pc;
  result.canonical_memory_digest =
      memory->cosim_checkpoint().aggregate_digest.lower_hex();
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
      if (fixture.artifact_id == "pspautotests/cpu/lsu/lsu.prx") {
        fixture.test_main_relative_address = 0x15624U;
      } else if (fixture.artifact_id ==
                 "pspautotests/cpu/cpu_alu/cpu_alu.prx") {
        fixture.test_main_relative_address = 0x1c5e4U;
      } else {
        fixture.test_main_relative_address = 0x175e8U;
      }
      fixture.test_main_fingerprint = {
          fixture.test_main_relative_address,
          {{0x03e00008U, 0x00000000U, 0x03e00008U, 0x00000000U}}};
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
      fixture.formats.front().bytes.back() ^= 1;
      return true;
    case RejectionProbe::FormatGrammarMismatch:
      if (fixture.formats.empty()) return false;
      fixture.formats.front().kind = FormatKind::Hex64Lower16;
      return true;
    case RejectionProbe::DisallowedStaticStringAddress:
      if (fixture.static_strings.empty()) return false;
      fixture.static_strings.erase(fixture.static_strings.begin());
      return true;
    case RejectionProbe::StaticStringContentMismatch:
      if (fixture.static_strings.empty() ||
          fixture.static_strings.front().bytes.empty()) {
        return false;
      }
      fixture.static_strings.front().bytes.front() ^= 1;
      return true;
    case RejectionProbe::DisallowedPutsStringAddress:
      if (!fixture.has_puts || fixture.puts_strings.empty()) return false;
      fixture.puts_strings.erase(fixture.puts_strings.begin());
      return true;
    case RejectionProbe::PutsStringContentMismatch:
      if (!fixture.has_puts || fixture.puts_strings.empty() ||
          fixture.puts_strings.front().bytes.empty()) {
        return false;
      }
      fixture.puts_strings.front().bytes.front() ^= 1;
      return true;
    case RejectionProbe::InvalidPutcharValue:
      if (!fixture.has_putchar) return false;
      fixture.semihost_putchar_value = '\r';
      return true;
    case RejectionProbe::OutputAtImport:
      if (fixture.artifact_id == "pspautotests/cpu/lsu/lsu.prx") {
        fixture.semihost_output_relative_address = 0x15624U;
      } else if (fixture.artifact_id ==
                 "pspautotests/cpu/cpu_alu/cpu_alu.prx") {
        fixture.semihost_output_relative_address = 0x1c5e4U;
      } else {
        fixture.semihost_output_relative_address = 0x175e8U;
      }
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
    case RejectionProbe::SchedulerEventRejected:
      fixture.inject_scheduler_event_rejection = true;
      return true;
    case RejectionProbe::SchedulerInterruptRejected:
      fixture.inject_scheduler_interrupt_rejection = true;
      return true;
    case RejectionProbe::UnsupportedLiveInstruction:
      if (fixture.artifact_id != "pspautotests/cpu/lsu/lsu.prx" &&
          fixture.artifact_id !=
              "pspautotests/cpu/cpu_alu/cpu_branch.prx") {
        return false;
      }
      fixture.inject_unsupported_live_instruction = true;
      return true;
    case RejectionProbe::OutputOrderMismatch:
      if (fixture.expected_output_boundaries.size() < 2U) return false;
      // Preserve descriptor shape so the runner reaches the first observed
      // output and proves receipt matching, instead of failing only the
      // descriptor's monotonic-cycle validation.
      fixture.expected_output_boundaries[0].return_pc =
          fixture.expected_output_boundaries[1].return_pc;
      return true;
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

RunResult run_rejection_probe_pre_effect_baseline(
    const std::string& artifact_path, const std::string& canonical_artifact_id,
    const std::size_t instruction_budget, const RejectionProbe probe,
    const std::size_t transcript_budget) {
  switch (probe) {
    case RejectionProbe::SchedulerEventRejected:
    case RejectionProbe::SchedulerInterruptRejected:
    case RejectionProbe::UnsupportedLiveInstruction:
    case RejectionProbe::OutputOrderMismatch:
      break;
    default:
      return reject_manifest("pre-effect baseline is unavailable for this probe");
  }
  try {
    auto fixture = registered_fixture(canonical_artifact_id);
    if (!fixture) {
      return unknown_fixture("corpus artifact ID is not registered");
    }
    if (!apply_rejection_probe(*fixture, probe)) {
      return reject_manifest("rejection probe is unavailable for this fixture");
    }
    return run_internal(artifact_path, *fixture, instruction_budget,
                        transcript_budget, true);
  } catch (const std::exception& error) {
    return host_failure(std::string("corpus host failure: ") + error.what());
  } catch (...) {
    return host_failure("corpus host failure: unknown exception");
  }
}

CompiledCpuBranchPairResult run_cpu_branch_compiled_pair(
    const std::string& artifact_path,
    dispatch::CompiledProgramAdapter& generated_program,
    const std::size_t instruction_budget) {
  CompiledCpuBranchPairResult result;
  const auto reject_manifest = [&result](const std::string& detail) {
    result.interpreter.status = RunStatus::ManifestMismatch;
    result.compiled.status = RunStatus::ManifestMismatch;
    result.status = CompiledCpuBranchPairStatus::ManifestMismatch;
    result.detail = detail;
    return result;
  };
  const auto reject_host = [&result](const std::string& detail) {
    result.interpreter.status = RunStatus::HostFailure;
    result.compiled.status = RunStatus::HostFailure;
    result.status = CompiledCpuBranchPairStatus::HostFailure;
    result.detail = detail;
    return result;
  };
  const auto finalize = [](RunResult& run,
                           PreparedCpuBranchFirstBlock& prepared) {
    run.final_state = prepared.main;
    run.boundary_pc = prepared.main.pc;
    if (prepared.memory != nullptr) {
      run.memory_digest = prepared.memory->drain_and_snapshot();
    }
  };
  const auto completed_frontier = [](const cpu::CpuState& state) noexcept {
    constexpr std::uint32_t kReturnSentinel = 0x0badf00cU;
    return state.pc == kReturnSentinel &&
           state.next_pc == kReturnSentinel + 4U && !state.in_delay_slot &&
           state.delay_slot_owner_pc == 0U;
  };
  try {
    const auto* manifest = generated_program.manifest();
    if (manifest == nullptr) {
      return reject_manifest("generated cpu_branch program has no manifest");
    }
    dispatch::CompiledBlockRegistry registry(
        dispatch::import_compiled_program_manifest(*manifest));

    auto interpreted = prepare_cpu_branch_first_block(artifact_path);
    auto compiled = prepare_cpu_branch_first_block(artifact_path);
    if (interpreted.status == PreparationStatus::HostFailure ||
        compiled.status == PreparationStatus::HostFailure) {
      return reject_host(
          "hash-pinned cpu_branch preparation host failure: " +
          (interpreted.status == PreparationStatus::HostFailure
               ? interpreted.detail
               : compiled.detail));
    }
    if (!interpreted.ready() || !compiled.ready()) {
      return reject_manifest(
          "hash-pinned cpu_branch preparation failed: " +
          (!interpreted.ready() ? interpreted.detail : compiled.detail));
    }

    // The generated manifest must describe this prepared artifact exactly,
    // rather than merely being internally self-consistent.  This protects the
    // runner from an adapter that switches to another valid generated image.
    const auto* artifact = registry.artifact_at(0U);
    const auto initial_selection = registry.select(compiled.main);
    if (registry.artifact_count() != 1U || registry.entry_count() != 27U ||
        artifact == nullptr ||
        artifact->artifact_id != compiled.main.provenance.module ||
        artifact->core != cpu::CoreId::Main ||
        artifact->provenance.module != compiled.main.provenance.module ||
        artifact->provenance.segment != compiled.main.provenance.segment ||
        artifact->provenance.edge != compiled.main.provenance.edge ||
        artifact->provenance.post_relocation_digest !=
            compiled.main.provenance.post_relocation_digest ||
        artifact->provenance.last_executable_writer !=
            compiled.main.provenance.last_executable_writer ||
        artifact->provenance.instruction_visibility_epoch !=
            compiled.main.provenance.instruction_visibility_epoch ||
        !initial_selection.found() ||
        initial_selection.implementation_id != 301U) {
      finalize(result.interpreter, interpreted);
      finalize(result.compiled, compiled);
      return reject_manifest(
          "generated cpu_branch manifest does not match the prepared entry");
    }

    dispatch::SingleMainCompiledDispatcher dispatcher(registry,
                                                       generated_program);
    cpu::CooperativeScheduler interpreted_scheduler;
    cpu::CooperativeScheduler compiled_scheduler;
    const cpu::Interpreter interpreter_engine;
    const cpu::InstructionTiming timing;
    auto* interpreted_boundary = cpu_branch_first_output_boundary(interpreted);
    auto* compiled_boundary = cpu_branch_first_output_boundary(compiled);
    if (interpreted_boundary == nullptr || compiled_boundary == nullptr) {
      finalize(result.interpreter, interpreted);
      finalize(result.compiled, compiled);
      return reject_manifest("cpu_branch output boundary is unavailable");
    }

    using Service = CpuBranchFirstOutputResult (*) (
        PreparedCpuBranchFirstBlock&) noexcept;
    const std::array<Service, 9U> services{{
        service_cpu_branch_first_output, service_cpu_branch_second_output,
        service_cpu_branch_third_output, service_cpu_branch_fourth_output,
        service_cpu_branch_fifth_output, service_cpu_branch_sixth_output,
        service_cpu_branch_seventh_output, service_cpu_branch_eighth_output,
        service_cpu_branch_ninth_output,
    }};

    cosim::Protocol protocol;
    std::size_t service_index = 0U;
    // A zero budget is still a real no-effect frontier: execute the two
    // schedulers once so the initial structured checkpoint is compared rather
    // than accidentally reporting equality from default-initialized results.
    bool needs_initial_checkpoint = true;
    while (needs_initial_checkpoint ||
           result.interpreter.instructions < instruction_budget) {
      needs_initial_checkpoint = false;
      const auto remaining = instruction_budget - result.interpreter.instructions;
      const auto interpreter_summary = interpreted_scheduler.run(
          interpreted.main, interpreted.media_engine, *interpreted.memory,
          interpreter_engine, remaining, timing, nullptr, interpreted_boundary);
      const auto compiled_summary = dispatcher.run(
          compiled.main, compiled.media_engine, *compiled.memory,
          interpreter_engine, compiled_scheduler, remaining, timing, nullptr,
          compiled_boundary);
      result.interpreter.instructions += interpreter_summary.instructions;
      result.compiled.instructions += compiled_summary.instructions;
      result.interpreter.cycle = interpreter_summary.cycle;
      result.compiled.cycle = compiled_summary.cycle;
      result.interpreter.boundary_pc = interpreted.main.pc;
      result.compiled.boundary_pc = compiled.main.pc;

      const auto interpreter_checkpoint = cosim::make_checkpoint(
          result.checkpoint_count, interpreter_summary.cycle, interpreted.main,
          interpreted.media_engine, *interpreted.memory);
      if (!protocol.submit(cosim::Engine::Interpreter, interpreter_checkpoint)
               .waiting()) {
        result.detail = "compiled cpu_branch checkpoint protocol rejected "
                        "the interpreter frontier";
        break;
      }
      const auto comparison = protocol.submit(
          cosim::Engine::Compiled,
          cosim::make_checkpoint(result.checkpoint_count, compiled_summary.cycle,
                                 compiled.main, compiled.media_engine,
                                 *compiled.memory));
      ++result.checkpoint_count;
      if (!comparison.equal() || protocol.failed()) {
        result.detail = "compiled cpu_branch diverged at " + comparison.field;
        break;
      }

      const bool both_boundaries =
          interpreter_summary.reason == cpu::StopReason::InstructionBoundary &&
          compiled_summary.reason ==
              dispatch::CompiledDispatchStopReason::InstructionBoundary;
      if (both_boundaries) {
        if (service_index >= services.size()) {
          result.detail = "cpu_branch reached an unexpected tenth output boundary";
          break;
        }
        const auto interpreter_output = services[service_index](interpreted);
        const auto compiled_output = services[service_index](compiled);
        if (!interpreter_output.serviced() || !compiled_output.serviced() ||
            interpreter_output.output_calls != 1U ||
            compiled_output.output_calls != 1U ||
            interpreter_output.transcript != compiled_output.transcript ||
            !cpu::same_cpu_state(interpreted.main, compiled.main) ||
            interpreted.memory->cosim_checkpoint() !=
                compiled.memory->cosim_checkpoint()) {
          result.detail = "cpu_branch sealed output service diverged at index " +
                          std::to_string(service_index);
          break;
        }
        result.interpreter.transcript += interpreter_output.transcript;
        result.compiled.transcript += compiled_output.transcript;
        ++result.interpreter.output_calls;
        ++result.compiled.output_calls;
        ++service_index;
        continue;
      }

      if (interpreter_summary.reason != cpu::StopReason::InstructionBudget ||
          compiled_summary.reason !=
              dispatch::CompiledDispatchStopReason::InstructionBudget) {
        result.interpreter.status =
            interpreter_summary.reason == cpu::StopReason::NoRunnableCpu
                ? RunStatus::NoRunnableCpu
                : RunStatus::CpuFault;
        result.compiled.status =
            compiled_summary.reason ==
                    dispatch::CompiledDispatchStopReason::NoRunnableCpu
                ? RunStatus::NoRunnableCpu
                : compiled_summary.reason ==
                          dispatch::CompiledDispatchStopReason::HostException
                      ? RunStatus::HostFailure
                      : RunStatus::CpuFault;
        result.detail = "interpreter/compiled dispatcher stop mismatch";
        break;
      }

      result.interpreter.status = completed_frontier(interpreted.main)
                                      ? RunStatus::HarnessAssistedComplete
                                      : RunStatus::InstructionBudget;
      result.compiled.status = completed_frontier(compiled.main)
                                   ? RunStatus::HarnessAssistedComplete
                                   : RunStatus::InstructionBudget;
      break;
    }

    if (result.detail.empty() &&
        result.interpreter.instructions == instruction_budget &&
        result.interpreter.status == RunStatus::ManifestMismatch) {
      result.interpreter.status = RunStatus::InstructionBudget;
      result.compiled.status = RunStatus::InstructionBudget;
    }
    if (result.detail.empty() &&
        result.interpreter.status == RunStatus::HarnessAssistedComplete &&
        result.compiled.status == RunStatus::HarnessAssistedComplete &&
        service_index != services.size()) {
      result.detail = "cpu_branch reached its return frontier without all "
                      "sealed output services";
    }
    if (!result.detail.empty() &&
        result.status == CompiledCpuBranchPairStatus::Pending) {
      result.status = CompiledCpuBranchPairStatus::Diverged;
      if (result.interpreter.status == RunStatus::ManifestMismatch &&
          result.compiled.status == RunStatus::ManifestMismatch) {
        result.interpreter.status = RunStatus::ExecutionDivergence;
        result.compiled.status = RunStatus::ExecutionDivergence;
      }
    }
    finalize(result.interpreter, interpreted);
    finalize(result.compiled, compiled);
    result.checkpoints_equal = result.detail.empty() &&
                               result.interpreter.status == result.compiled.status &&
                               result.interpreter.instructions ==
                                   result.compiled.instructions &&
                               result.interpreter.cycle == result.compiled.cycle &&
                               cpu::same_cpu_state(result.interpreter.final_state,
                                                   result.compiled.final_state) &&
                               result.interpreter.memory_digest ==
                                   result.compiled.memory_digest &&
                               result.interpreter.transcript ==
                                   result.compiled.transcript;
    if (result.checkpoints_equal) {
      result.status = CompiledCpuBranchPairStatus::Equal;
    } else if (result.status == CompiledCpuBranchPairStatus::Pending) {
      result.status = CompiledCpuBranchPairStatus::Diverged;
      result.interpreter.status = RunStatus::ExecutionDivergence;
      result.compiled.status = RunStatus::ExecutionDivergence;
      result.detail = "compiled cpu_branch final comparison diverged";
    }
    return result;
  } catch (const dispatch::ManifestImportError& error) {
    result.interpreter.status = RunStatus::ManifestMismatch;
    result.compiled.status = RunStatus::ManifestMismatch;
    result.status = CompiledCpuBranchPairStatus::ManifestMismatch;
    result.detail = "generated cpu_branch manifest rejected: " +
                    std::to_string(static_cast<unsigned int>(error.kind()));
    return result;
  } catch (const dispatch::RegistryBuildError& error) {
    result.interpreter.status = RunStatus::ManifestMismatch;
    result.compiled.status = RunStatus::ManifestMismatch;
    result.status = CompiledCpuBranchPairStatus::ManifestMismatch;
    result.detail = "generated cpu_branch registry rejected: " +
                    std::to_string(static_cast<unsigned int>(error.kind()));
    return result;
  } catch (const std::exception& error) {
    result.interpreter.status = RunStatus::HostFailure;
    result.compiled.status = RunStatus::HostFailure;
    result.status = CompiledCpuBranchPairStatus::HostFailure;
    result.detail = std::string("compiled cpu_branch bridge host failure: ") +
                    error.what();
    return result;
  } catch (...) {
    result.interpreter.status = RunStatus::HostFailure;
    result.compiled.status = RunStatus::HostFailure;
    result.status = CompiledCpuBranchPairStatus::HostFailure;
    result.detail = "compiled cpu_branch bridge host failure: unknown";
    return result;
  }
}

}  // namespace psprecomp::corpus
