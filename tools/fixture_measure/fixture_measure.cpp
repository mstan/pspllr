#include "fixture_measure.hpp"

#include "cpu_state.hpp"
#include "interpreter.hpp"
#include "machine_memory.hpp"
#include "memory_adapter.hpp"
#include "profile.hpp"
#include "prx_image_identity.hpp"
#include "prx_loader.hpp"
#include "scheduler.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace psprecomp::fixture_measure {
namespace {

namespace pb = psprecomp::baremetal;
namespace pc = psprecomp::cpu;
namespace pl = psprecomp::loadcore;
namespace pm = psprecomp::machine;
namespace pmm = psprecomp::memory;
namespace pcrypto = psprecomp::crypto;

// Fixed harness convention shared by every registered corpus fixture (see
// FixtureDescriptor's defaults and probe/driver.cpp): not a per-artifact
// measured value, but the address the real corpus runner always loads at,
// the stack it always hands test_main, and the sentinel it always links ra
// to so a normal `jr ra` return is externally observable.
constexpr std::uint32_t kLoadAddress = 0x08804000U;
constexpr std::uint32_t kStackPointer = 0x09fff000U;
constexpr std::uint32_t kReturnSentinel = 0x0badf00cU;
constexpr std::size_t kMaxStringBytes = 512U;

std::vector<std::uint8_t> read_file(const std::string& path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) throw std::runtime_error("could not open " + path);
  std::vector<std::uint8_t> bytes(
      (std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
  if (stream.bad()) throw std::runtime_error("could not read " + path);
  return bytes;
}

std::uint32_t word_at(const std::vector<std::uint8_t>& bytes, std::size_t offset) {
  return static_cast<std::uint32_t>(bytes[offset]) |
         (static_cast<std::uint32_t>(bytes[offset + 1U]) << 8U) |
         (static_cast<std::uint32_t>(bytes[offset + 2U]) << 16U) |
         (static_cast<std::uint32_t>(bytes[offset + 3U]) << 24U);
}

// A flat, relative-address-indexed view of every relocated segment. Used
// only for static candidate discovery (fingerprint scans); nothing measured
// through this view is trusted until live execution confirms it.
struct FlatImage final {
  std::vector<std::uint8_t> bytes;
  std::vector<bool> present;

  [[nodiscard]] std::uint32_t size() const {
    return static_cast<std::uint32_t>(bytes.size());
  }

  [[nodiscard]] bool words_match(
      const std::uint32_t rel,
      const std::vector<std::uint32_t>& expected) const {
    for (std::size_t index = 0U; index < expected.size(); ++index) {
      const auto offset = static_cast<std::size_t>(rel) + index * 4U;
      if (offset + 4U > bytes.size()) return false;
      for (std::size_t byte = 0U; byte < 4U; ++byte) {
        if (!present[offset + byte]) return false;
      }
      if (word_at(bytes, offset) != expected[index]) return false;
    }
    return true;
  }
};

FlatImage build_flat_image(const pb::LoadedPrx& image) {
  std::uint32_t end = kLoadAddress;
  for (const auto& segment : image.segments) {
    const auto segment_end =
        segment.runtime_address + static_cast<std::uint32_t>(segment.bytes.size());
    if (segment_end > end) end = segment_end;
  }
  FlatImage flat;
  flat.bytes.assign(end - kLoadAddress, 0U);
  flat.present.assign(flat.bytes.size(), false);
  for (const auto& segment : image.segments) {
    if (segment.runtime_address < kLoadAddress) continue;
    const auto base = segment.runtime_address - kLoadAddress;
    for (std::size_t index = 0U; index < segment.bytes.size(); ++index) {
      flat.bytes[base + index] = segment.bytes[index];
      flat.present[base + index] = true;
    }
  }
  return flat;
}

std::vector<std::uint32_t> scan_matches(const FlatImage& flat,
                                        const std::vector<std::uint32_t>& pattern) {
  std::vector<std::uint32_t> matches;
  for (std::uint32_t rel = 0U;
       rel + pattern.size() * 4U <= flat.size(); rel += 4U) {
    if (flat.words_match(rel, pattern)) matches.push_back(rel);
  }
  return matches;
}

// Every test_main entry in this corpus opens with `addiu sp,sp,-N; sw
// ra,M(sp); sw fp,M-4(sp); or fp,ra,zero`, but N and M (the stack frame size)
// vary with how many locals test_main has -- lsu/cpu_branch/cpu_branch2 use a
// 16-byte frame, cpu_alu a 192-byte one. A fixed 4-word constant therefore
// matches some test_mains and silently misses others (measured: it missed
// cpu_alu's), so the scan matches the instruction *shape* (opcode and
// register fields) and leaves the frame-size immediate free, while still
// requiring the fourth word -- `or fp,ra,zero`, 0x03a0f021 -- to match
// exactly, since that word carries no per-function immediate and is
// identical in every known fixture.
bool test_main_prologue_matches(const FlatImage& flat, const std::uint32_t rel) {
  if (static_cast<std::size_t>(rel) + 16U > flat.bytes.size()) return false;
  for (std::size_t byte = 0U; byte < 16U; ++byte) {
    if (!flat.present[static_cast<std::size_t>(rel) + byte]) return false;
  }
  const auto w0 = word_at(flat.bytes, rel);
  const auto w1 = word_at(flat.bytes, static_cast<std::size_t>(rel) + 4U);
  const auto w2 = word_at(flat.bytes, static_cast<std::size_t>(rel) + 8U);
  const auto w3 = word_at(flat.bytes, static_cast<std::size_t>(rel) + 12U);
  const auto opcode = [](const std::uint32_t word) { return (word >> 26U) & 0x3fU; };
  const auto rs = [](const std::uint32_t word) { return (word >> 21U) & 0x1fU; };
  const auto rt = [](const std::uint32_t word) { return (word >> 16U) & 0x1fU; };
  constexpr std::uint32_t kAddiu = 0x09U;
  constexpr std::uint32_t kSw = 0x2bU;
  constexpr std::uint32_t kSp = 29U;
  constexpr std::uint32_t kRa = 31U;
  constexpr std::uint32_t kFp = 30U;
  return opcode(w0) == kAddiu && rs(w0) == kSp && rt(w0) == kSp &&
        opcode(w1) == kSw && rs(w1) == kSp && rt(w1) == kRa &&
        opcode(w2) == kSw && rs(w2) == kSp && rt(w2) == kFp &&
        w3 == 0x03a0f021U;
}

std::vector<std::uint32_t> scan_test_main_prologue(const FlatImage& flat) {
  std::vector<std::uint32_t> matches;
  for (std::uint32_t rel = 0U; rel + 16U <= flat.size(); rel += 4U) {
    if (test_main_prologue_matches(flat, rel)) matches.push_back(rel);
  }
  return matches;
}

std::string sha256_hex(const std::vector<std::uint8_t>& bytes) {
  return pcrypto::sha256(bytes).lower_hex();
}

std::string sha256_hex(const std::string& bytes) {
  return sha256_hex(std::vector<std::uint8_t>(bytes.begin(), bytes.end()));
}

struct MeasurementFailure final {
  explicit MeasurementFailure(std::string detail) : detail(std::move(detail)) {}
  std::string detail;
};

[[noreturn]] void fail(const std::string& detail) {
  throw MeasurementFailure(detail);
}

// ---- format-string classification -----------------------------------------

enum class Token : std::uint8_t { HexUpper, HexLower, Str, Dec };

bool classify_format(const std::string& bytes, MeasuredFormatKind& kind_out,
                     std::uint8_t& count_out) {
  const auto percent_count =
      std::count(bytes.begin(), bytes.end(), '%');
  if (percent_count == 1 && bytes.find("%-8s") != std::string::npos) {
    kind_out = MeasuredFormatKind::LeftAlignedStaticString8;
    count_out = 1U;
    return true;
  }
  if (percent_count == 1 && bytes.find("%llu") != std::string::npos) {
    kind_out = MeasuredFormatKind::Unsigned64Decimal;
    count_out = 1U;
    return true;
  }
  if (percent_count == 1 && bytes.find("%016llx") != std::string::npos) {
    kind_out = MeasuredFormatKind::Hex64Lower16;
    count_out = 1U;
    return true;
  }
  std::vector<Token> tokens;
  for (std::size_t index = 0U; index < bytes.size(); ++index) {
    if (bytes[index] != '%') continue;
    if (bytes.compare(index, 4U, "%08X") == 0) {
      tokens.push_back(Token::HexUpper);
      index += 3U;
      continue;
    }
    if (bytes.compare(index, 4U, "%08x") == 0) {
      tokens.push_back(Token::HexLower);
      index += 3U;
      continue;
    }
    if (bytes.compare(index, 2U, "%s") == 0) {
      tokens.push_back(Token::Str);
      index += 1U;
      continue;
    }
    if (bytes.compare(index, 2U, "%d") == 0) {
      tokens.push_back(Token::Dec);
      index += 1U;
      continue;
    }
    return false;  // unrecognized token grammar: never invent a kind
  }
  if (tokens.empty() || tokens.size() > 4U) return false;
  const bool all_hex_upper =
      std::all_of(tokens.begin(), tokens.end(),
                 [](const Token t) { return t == Token::HexUpper; });
  const bool all_hex_lower =
      std::all_of(tokens.begin(), tokens.end(),
                 [](const Token t) { return t == Token::HexLower; });
  const bool all_generic =
      std::all_of(tokens.begin(), tokens.end(), [](const Token t) {
        return t == Token::Str || t == Token::Dec;
      });
  if (all_hex_upper) {
    kind_out = MeasuredFormatKind::Hex32Upper;
    count_out = static_cast<std::uint8_t>(tokens.size());
    return true;
  }
  if (all_hex_lower) {
    kind_out = MeasuredFormatKind::Hex32Lower;
    count_out = static_cast<std::uint8_t>(tokens.size());
    return true;
  }
  if (all_generic) {
    kind_out = MeasuredFormatKind::GenericTokens;
    count_out = static_cast<std::uint8_t>(tokens.size());
    return true;
  }
  return false;
}

// ---- rendering (mirrors corpus_runner.cpp's format_output_call exactly) ---

std::string render_hex8(const std::uint32_t value, const bool upper) {
  static constexpr char kUpper[] = "0123456789ABCDEF";
  static constexpr char kLower[] = "0123456789abcdef";
  const auto* digits = upper ? kUpper : kLower;
  std::string out;
  for (int shift = 28; shift >= 0; shift -= 4) {
    out.push_back(digits[(value >> shift) & 0xfU]);
  }
  return out;
}

std::string render_hex16_lower(const std::uint64_t value) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  for (int shift = 60; shift >= 0; shift -= 4) {
    out.push_back(kDigits[(value >> shift) & 0xfULL]);
  }
  return out;
}

std::string render_unsigned_decimal(std::uint64_t value) {
  if (value == 0U) return "0";
  std::string reversed;
  while (value != 0U) {
    reversed.push_back(static_cast<char>('0' + value % 10U));
    value /= 10U;
  }
  std::reverse(reversed.begin(), reversed.end());
  return reversed;
}

std::string render_signed_decimal32(const std::uint32_t raw) {
  const auto value = static_cast<std::int32_t>(raw);
  if (value == std::numeric_limits<std::int32_t>::min()) return "-2147483648";
  const bool negative = value < 0;
  auto magnitude = negative ? static_cast<std::uint32_t>(-value)
                           : static_cast<std::uint32_t>(value);
  return (negative ? "-" : "") + render_unsigned_decimal(magnitude);
}

// ---- live measurement engine -----------------------------------------------

// The outcome of one free-run attempt from test_main. `faulted` and
// `completed` are mutually exclusive; `other_failure` is set for any other
// non-fault termination (unrunnable CPU, exhausted budget, unrecognized
// boundary) that is never worth a second attempt.
struct AttemptOutcome final {
  bool completed{};
  bool faulted{};
  std::uint32_t fault_pc{};
  // Set when the interpreter free-ran past the instruction budget without
  // ever reaching a registered boundary AND its final pc lands outside the
  // relocated image entirely -- the fail-closed signature of a silent
  // escape (e.g. an unhandled exception vectoring to an uninitialized,
  // all-zero exception base that decodes as an infinite NOP run) rather
  // than an ordinary "just needs a bigger budget" case. This candidate is
  // classified as failed, never reported as a plain budget exhaustion.
  bool escaped{};
  std::uint32_t escape_pc{};
  std::string other_failure;
  std::size_t instructions{};
  std::size_t output_calls{};
  std::vector<MeasuredFormat> formats;
  std::vector<MeasuredStaticString> static_strings;
  std::string transcript;
};

class StopAtTargets final : public pc::InstructionBoundary {
 public:
  StopAtTargets(const std::uint32_t output, const std::uint32_t putchar,
               const bool has_putchar, const std::uint32_t sentinel) noexcept
      : output_(output), putchar_(putchar), has_putchar_(has_putchar),
        sentinel_(sentinel) {}

  bool stop_before(const pc::CoreId core, const pc::CpuState& state) noexcept override {
    if (core != pc::CoreId::Main) return false;
    return state.pc == output_ || (has_putchar_ && state.pc == putchar_) ||
          state.pc == sentinel_;
  }

 private:
  std::uint32_t output_{};
  std::uint32_t putchar_{};
  bool has_putchar_{};
  std::uint32_t sentinel_{};
};

std::string read_c_string(pmm::MachineMemory& memory, const pc::CpuState& state,
                          const std::uint32_t address, const char* what) {
  std::string result;
  for (std::size_t index = 0U; index < kMaxStringBytes; ++index) {
    pc::MemoryFault fault;
    std::uint32_t word = 0U;
    if (!memory.cpu_read(state, pmm::CpuReadKind::Data,
                         address + static_cast<std::uint32_t>(index), 1U, word,
                         fault)) {
      fail(std::string("unterminated ") + what + " at 0x" +
          [&] {
            std::ostringstream stream;
            stream << std::hex << address;
            return stream.str();
          }() + ": " + fault.message);
    }
    const auto byte = static_cast<std::uint8_t>(word);
    if (byte == 0U) return result;
    result.push_back(static_cast<char>(byte));
  }
  fail(std::string(what) + " exceeded the measurement's byte cap");
}

}  // namespace

MeasuredFixture measure_fixture(const std::string& prx_path,
                                const std::string& expected_path,
                                const std::string& artifact_id,
                                const std::size_t instruction_budget) {
  MeasuredFixture out;
  out.artifact_id = artifact_id;
  try {
    const auto file_bytes = read_file(prx_path);
    out.artifact_size = file_bytes.size();
    out.artifact_sha256 = sha256_hex(file_bytes);

    pb::LoadedPrx loaded;
    try {
      loaded = pb::PrxImage::parse(file_bytes).load(kLoadAddress);
    } catch (const std::exception& error) {
      fail(std::string("PRX rejected: ") + error.what());
    }
    out.load_address = kLoadAddress;

    const auto identity = pb::relocated_prx_image_identity(loaded);
    if (!identity.succeeded()) {
      fail("relocated-image identity failed: " + identity.diagnostic);
    }
    out.relocated_image_digest = identity.digest;

    const auto flat = build_flat_image(loaded);

    // --- candidate discovery (static; confirmed live below) ---
    static const std::vector<std::uint32_t> kSemihostOutputPattern = {
        0x27bdffd0U, 0xafa60018U, 0x00803021U, 0x3c040882U};
    // The two-word semihost_putchar prefix (`or a1,zero,zero` / `lui
    // a0,0x0882`) alone recurs at dozens of unrelated call sites throughout
    // the image that merely happen to build the same page-relative pointer,
    // so it cannot disambiguate a candidate by itself. What does: in every
    // known fixture that registers a putchar boundary, putchar is located at
    // a fixed offset from semihost_output -- exactly +0x94 bytes, the two
    // routines' own shared linker layout, not a per-artifact coincidence (see
    // lsu +0x94, cpu_alu +0x94, cpu_branch2 +0x94 in corpus_runner.cpp). This
    // one candidate is still verified structurally below before being
    // trusted, and confirmed live if the run actually exercises it.
    static const std::vector<std::uint32_t> kSemihostPutcharPrefix = {
        0x00802821U, 0x3c040882U};
    constexpr std::uint32_t kPutcharOutputSpacing = 0x94U;

    const auto test_main_candidates = scan_test_main_prologue(flat);
    if (test_main_candidates.empty()) {
      fail("no test_main prologue candidate found in the relocated image");
    }

    const auto output_candidates = scan_matches(flat, kSemihostOutputPattern);
    if (output_candidates.size() != 1U) {
      fail("semihost_output candidate is not unique: " +
          std::to_string(output_candidates.size()) + " matches");
    }
    out.semihost_output_relative_address = output_candidates.front();

    const auto putchar_candidate_rel =
        out.semihost_output_relative_address + kPutcharOutputSpacing;
    out.has_putchar = flat.words_match(putchar_candidate_rel,
                                       kSemihostPutcharPrefix);
    if (out.has_putchar) {
      out.semihost_putchar_relative_address = putchar_candidate_rel;
    }

    const auto output_abs = kLoadAddress + out.semihost_output_relative_address;
    const auto putchar_abs =
        kLoadAddress + out.semihost_putchar_relative_address;

    // --- live confirmation and measurement ---
    //
    // test_main's prologue shape is shared by every function in the corpus,
    // so which candidate is genuinely test_main is decided by live execution,
    // not by any further static heuristic: each candidate is free-run in
    // turn (with the already-confirmed output/putchar boundaries armed), and
    // whichever run both reaches the return sentinel AND drives the most
    // output calls is test_main -- by construction, test_main is the one
    // function in these corpora that dispatches every test_XX helper in
    // sequence, so no other candidate (a single test_XX, a library routine,
    // a dispatch shim) can match its output volume.
    auto run_attempt = [&](const std::uint32_t candidate_test_main_abs)
        -> AttemptOutcome {
      AttemptOutcome result;
      auto attempt_memory = std::make_shared<pmm::MachineMemory>(
          pm::MachineProfile::locked_01g_661(0U));
      auto attempt_adapter = pl::MemoryAdapter::create(attempt_memory);
      auto attempt_image =
          pb::PrxImage::parse(std::vector<std::uint8_t>(file_bytes))
              .load(kLoadAddress);
      attempt_adapter->attach(attempt_image);
      attempt_adapter->seal();

      pc::CpuState main(pc::CoreId::Main, candidate_test_main_abs,
                        pc::EntryContext::PspProcess);
      main.write_gpr(4U, 0U);
      main.write_gpr(5U, 0U);
      main.write_gpr(29U, kStackPointer);
      main.write_gpr(31U, kReturnSentinel);
      pc::CpuState media_engine(pc::CoreId::MediaEngine);
      media_engine.runnable = false;

      pc::Interpreter interpreter;
      pc::InstructionTiming timing;
      pc::CooperativeScheduler scheduler;
      StopAtTargets boundary(output_abs, putchar_abs, out.has_putchar,
                             kReturnSentinel);

      std::map<std::uint32_t, std::string> known_static_strings;
      std::map<std::uint32_t, std::size_t> format_index_by_relative;
      std::string transcript;
      bool reached_sentinel = false;

      while (result.instructions < instruction_budget) {
        const auto remaining = instruction_budget - result.instructions;
        const auto summary =
            scheduler.run(main, media_engine, *attempt_memory, interpreter,
                         remaining, timing, nullptr, &boundary);
        result.instructions += summary.instructions;
        if (summary.reason == pc::StopReason::CpuFault) {
          result.faulted = true;
          result.fault_pc = main.pc;
          return result;
        }
        if (summary.reason == pc::StopReason::NoRunnableCpu) {
          result.other_failure =
              "main CPU became unrunnable before reaching the return "
              "sentinel";
          return result;
        }
        if (summary.reason == pc::StopReason::InstructionBudget) {
          if (main.pc == kReturnSentinel) {
            reached_sentinel = true;
          } else if (main.pc < kLoadAddress ||
                     main.pc - kLoadAddress >= flat.present.size() ||
                     !flat.present[main.pc - kLoadAddress]) {
            // Same fail-closed escape check as corpus_runner.cpp's
            // run_internal: this candidate's pc landed outside the
            // relocated image at the budget frontier instead of at the
            // return sentinel or a registered semihost boundary (the only
            // other ways this loop exits below). One range check per
            // scheduler slice, not per instruction.
            result.escaped = true;
            result.escape_pc = main.pc;
          }
          break;
        }
        if (main.pc == kReturnSentinel) {
          reached_sentinel = true;
          break;
        }
        if (main.pc == output_abs) {
          const auto format_address = main.read_gpr(4U);
          if (format_address < kLoadAddress) {
            fail("format string address 0x" +
                [&] {
                  std::ostringstream stream;
                  stream << std::hex << format_address;
                  return stream.str();
                }() + " is below the load address");
          }
          const auto relative = format_address - kLoadAddress;
          std::size_t format_index;
          const auto known = format_index_by_relative.find(relative);
          if (known == format_index_by_relative.end()) {
            const auto bytes = read_c_string(*attempt_memory, main,
                                             format_address, "format string");
            MeasuredFormatKind kind{};
            std::uint8_t argument_count = 0U;
            if (!classify_format(bytes, kind, argument_count)) {
              fail("format string at relative 0x" +
                  [&] {
                    std::ostringstream stream;
                    stream << std::hex << relative;
                    return stream.str();
                  }() + " does not match any known token grammar: \"" +
                  bytes + "\"");
            }
            format_index = result.formats.size();
            result.formats.push_back(
                MeasuredFormat{relative, bytes, kind, argument_count});
            format_index_by_relative.emplace(relative, format_index);
          } else {
            format_index = known->second;
          }
          const auto& rule = result.formats[format_index];
          const std::array<std::uint32_t, 4> slots = {
              main.read_gpr(5U), main.read_gpr(6U), main.read_gpr(7U),
              main.read_gpr(8U)};
          auto resolve_string = [&](const std::uint32_t address) -> std::string {
            if (address < kLoadAddress) {
              fail("static string argument 0x" +
                  [&] {
                    std::ostringstream stream;
                    stream << std::hex << address;
                    return stream.str();
                  }() + " is below the load address");
            }
            const auto string_relative = address - kLoadAddress;
            const auto cached = known_static_strings.find(string_relative);
            if (cached != known_static_strings.end()) return cached->second;
            const auto bytes =
                read_c_string(*attempt_memory, main, address, "static string");
            known_static_strings.emplace(string_relative, bytes);
            result.static_strings.push_back(
                MeasuredStaticString{string_relative, bytes});
            return bytes;
          };
          std::string staged;
          std::size_t argument = 0U;
          switch (rule.kind) {
            case MeasuredFormatKind::Hex32Upper:
            case MeasuredFormatKind::Hex32Lower: {
              const bool upper = rule.kind == MeasuredFormatKind::Hex32Upper;
              for (std::size_t index = 0U; index < rule.bytes.size(); ++index) {
                if (rule.bytes[index] != '%') {
                  staged.push_back(rule.bytes[index]);
                  continue;
                }
                staged += render_hex8(slots[argument], upper);
                argument += 1U;
                index += 3U;
              }
              break;
            }
            case MeasuredFormatKind::LeftAlignedStaticString8: {
              const auto token = rule.bytes.find("%-8s");
              const auto string_value = resolve_string(slots[0]);
              staged = rule.bytes.substr(0U, token);
              staged += string_value;
              for (std::size_t width = string_value.size(); width < 8U;
                   ++width) {
                staged.push_back(' ');
              }
              staged += rule.bytes.substr(token + 4U);
              argument = 1U;
              break;
            }
            case MeasuredFormatKind::Unsigned64Decimal: {
              const auto token = rule.bytes.find("%llu");
              const auto value = static_cast<std::uint64_t>(slots[1]) |
                                 (static_cast<std::uint64_t>(slots[2]) << 32U);
              staged = rule.bytes.substr(0U, token) +
                      render_unsigned_decimal(value) +
                      rule.bytes.substr(token + 4U);
              argument = 1U;
              break;
            }
            case MeasuredFormatKind::Hex64Lower16: {
              const auto token = rule.bytes.find("%016llx");
              const auto value = static_cast<std::uint64_t>(slots[1]) |
                                 (static_cast<std::uint64_t>(slots[2]) << 32U);
              staged = rule.bytes.substr(0U, token) +
                      render_hex16_lower(value) +
                      rule.bytes.substr(token + 7U);
              argument = 1U;
              break;
            }
            case MeasuredFormatKind::GenericTokens: {
              for (std::size_t index = 0U; index < rule.bytes.size(); ++index) {
                if (rule.bytes[index] != '%') {
                  staged.push_back(rule.bytes[index]);
                  continue;
                }
                const auto token = rule.bytes[index + 1U];
                if (token == 's') {
                  staged += resolve_string(slots[argument]);
                } else {
                  staged += render_signed_decimal32(slots[argument]);
                }
                argument += 1U;
                index += 1U;
              }
              break;
            }
          }
          if (argument != rule.argument_count) {
            fail("format string argument count changed between observations");
          }
          transcript += staged;
          const auto resume = main.read_gpr(31U);
          main.write_gpr(2U, static_cast<std::uint32_t>(staged.size()));
          main.pc = resume;
          main.next_pc = resume + 4U;
          main.in_delay_slot = false;
          main.delay_slot_owner_pc = 0U;
          result.output_calls += 1U;
          continue;
        }
        if (out.has_putchar && main.pc == putchar_abs) {
          const auto value = main.read_gpr(4U);
          transcript.push_back(
              static_cast<char>(static_cast<std::uint8_t>(value)));
          const auto resume = main.read_gpr(31U);
          main.write_gpr(2U, value);
          main.pc = resume;
          main.next_pc = resume + 4U;
          main.in_delay_slot = false;
          main.delay_slot_owner_pc = 0U;
          result.output_calls += 1U;
          continue;
        }
        fail("scheduler stopped at an unrecognized boundary pc=0x" +
            [&] {
              std::ostringstream stream;
              stream << std::hex << main.pc;
              return stream.str();
            }());
      }
      if (!reached_sentinel) {
        if (result.escaped) {
          result.other_failure =
              "live execution escaped the loaded image (pc=0x" +
              [&] {
                std::ostringstream stream;
                stream << std::hex << result.escape_pc;
                return stream.str();
              }() +
              ") instead of reaching the return sentinel";
        } else {
          result.other_failure =
              "live execution did not reach the return sentinel within " +
              std::to_string(instruction_budget) + " instructions";
        }
        return result;
      }
      result.completed = true;
      result.transcript = std::move(transcript);
      return result;
    };

    std::optional<AttemptOutcome> best;
    std::optional<std::uint32_t> best_candidate;
    bool tie_at_best = false;
    for (const auto candidate : test_main_candidates) {
      AttemptOutcome attempt;
      try {
        attempt = run_attempt(kLoadAddress + candidate);
      } catch (const MeasurementFailure&) {
        continue;  // this candidate is not a viable test_main; try the next
      }
      if (!attempt.completed) continue;
      if (!best || attempt.output_calls > best->output_calls) {
        best = std::move(attempt);
        best_candidate = candidate;
        tie_at_best = false;
      } else if (attempt.output_calls == best->output_calls) {
        tie_at_best = true;
      }
    }
    if (!best) {
      fail("no test_main candidate (of " +
          std::to_string(test_main_candidates.size()) +
          " prologue matches) completed a live run to the return sentinel");
    }
    if (tie_at_best) {
      fail("test_main candidate is ambiguous: multiple candidates complete "
          "with the same maximal output-call count");
    }
    out.test_main_relative_address = *best_candidate;
    auto& attempt = *best;

    out.instructions_executed = attempt.instructions;
    out.output_calls = attempt.output_calls;
    out.formats = std::move(attempt.formats);
    out.static_strings = std::move(attempt.static_strings);
    const auto& transcript = attempt.transcript;

    auto read_fingerprint_from_flat = [&](const std::uint32_t relative)
        -> std::array<std::uint32_t, 4> {
      std::array<std::uint32_t, 4> words{};
      for (std::size_t index = 0U; index < words.size(); ++index) {
        const auto offset =
            static_cast<std::size_t>(relative) + index * 4U;
        if (offset + 4U > flat.bytes.size() || !flat.present[offset] ||
            !flat.present[offset + 1U] || !flat.present[offset + 2U] ||
            !flat.present[offset + 3U]) {
          fail("could not read relocated fingerprint at relative 0x" +
              [&] {
                std::ostringstream stream;
                stream << std::hex << relative;
                return stream.str();
              }());
        }
        words[index] = word_at(flat.bytes, offset);
      }
      return words;
    };
    out.test_main_fingerprint_words =
        read_fingerprint_from_flat(out.test_main_relative_address);
    out.semihost_output_fingerprint_words =
        read_fingerprint_from_flat(out.semihost_output_relative_address);
    if (out.has_putchar) {
      out.semihost_putchar_fingerprint_words =
          read_fingerprint_from_flat(out.semihost_putchar_relative_address);
    }

    out.transcript_bytes = transcript.size();
    out.transcript_sha256 = sha256_hex(transcript);
    out.divergence.identical = false;
    out.divergence.shape = "no .expected supplied for comparison";

    if (!expected_path.empty()) {
      const auto expected_bytes = read_file(expected_path);
      const std::string expected(expected_bytes.begin(), expected_bytes.end());
      out.expected_bytes_available = true;
      out.expected_size = expected_bytes.size();
      auto& divergence = out.divergence;
      if (transcript == expected) {
        divergence.identical = true;
        divergence.common_prefix_bytes = transcript.size();
        divergence.common_suffix_bytes = transcript.size();
        divergence.shape = "identical";
      } else {
        divergence.identical = false;
        const auto shortest = std::min(transcript.size(), expected.size());
        std::size_t prefix = 0U;
        while (prefix < shortest && transcript[prefix] == expected[prefix]) {
          ++prefix;
        }
        std::size_t suffix = 0U;
        while (suffix < shortest - prefix &&
              transcript[transcript.size() - 1U - suffix] ==
                  expected[expected.size() - 1U - suffix]) {
          ++suffix;
        }
        divergence.common_prefix_bytes = prefix;
        divergence.common_suffix_bytes = suffix;
        if (transcript.size() == expected.size() + 1U && prefix == expected.size() &&
            !transcript.empty() && transcript.back() == '\n') {
          divergence.shape = "measured equals expected plus one trailing LF byte";
        } else {
          std::ostringstream stream;
          stream << "diverges after " << prefix << " shared prefix byte(s) ("
                << transcript.size() << " measured vs " << expected.size()
                << " expected bytes)";
          divergence.shape = stream.str();
        }
      }
    }

    std::size_t longest_format = 0U;
    for (const auto& format : out.formats) {
      longest_format = std::max(longest_format, format.bytes.size() + 1U);
    }
    std::size_t recommended_format_bytes = 32U;
    while (recommended_format_bytes < longest_format) recommended_format_bytes *= 2U;
    out.recommended_maximum_format_bytes = recommended_format_bytes;
    out.recommended_maximum_transcript_bytes =
        std::max<std::size_t>(4096U, out.transcript_bytes);

    out.ok = true;
    return out;
  } catch (const MeasurementFailure& failure) {
    out.ok = false;
    out.diagnostic = failure.detail;
    return out;
  } catch (const std::exception& error) {
    out.ok = false;
    out.diagnostic = std::string("host failure: ") + error.what();
    return out;
  }
}

namespace {

void json_escape(std::ostringstream& stream, const std::string& text) {
  stream << '"';
  for (const unsigned char ch : text) {
    switch (ch) {
      case '"': stream << "\\\""; break;
      case '\\': stream << "\\\\"; break;
      case '\n': stream << "\\n"; break;
      case '\r': stream << "\\r"; break;
      case '\t': stream << "\\t"; break;
      default:
        if (ch < 0x20U) {
          stream << "\\u" << std::hex << std::uppercase;
          stream.width(4);
          stream.fill('0');
          stream << static_cast<unsigned int>(ch);
          stream << std::dec << std::nouppercase;
        } else {
          stream << static_cast<char>(ch);
        }
    }
  }
  stream << '"';
}

void json_hex32(std::ostringstream& stream, const std::uint32_t value) {
  stream << "\"0x";
  stream.width(8);
  stream.fill('0');
  stream << std::hex << value << std::dec << '"';
}

void json_fingerprint(std::ostringstream& stream,
                      const std::array<std::uint32_t, 4>& words) {
  stream << '[';
  for (std::size_t index = 0U; index < words.size(); ++index) {
    if (index != 0U) stream << ',';
    json_hex32(stream, words[index]);
  }
  stream << ']';
}

const char* format_kind_name(const MeasuredFormatKind kind) {
  switch (kind) {
    case MeasuredFormatKind::Hex32Upper: return "Hex32Upper";
    case MeasuredFormatKind::Hex32Lower: return "Hex32Lower";
    case MeasuredFormatKind::LeftAlignedStaticString8:
      return "LeftAlignedStaticString8";
    case MeasuredFormatKind::Unsigned64Decimal: return "Unsigned64Decimal";
    case MeasuredFormatKind::Hex64Lower16: return "Hex64Lower16";
    case MeasuredFormatKind::GenericTokens: return "GenericTokens";
  }
  return "Unknown";
}

}  // namespace

std::string to_json(const MeasuredFixture& fixture) {
  std::ostringstream stream;
  stream << "{\n";
  stream << "  \"ok\": " << (fixture.ok ? "true" : "false") << ",\n";
  stream << "  \"diagnostic\": ";
  json_escape(stream, fixture.diagnostic);
  stream << ",\n";
  stream << "  \"artifact_id\": ";
  json_escape(stream, fixture.artifact_id);
  stream << ",\n";
  if (!fixture.ok) {
    stream << "\n}\n";
    return stream.str();
  }
  stream << "  \"artifact_size\": " << fixture.artifact_size << ",\n";
  stream << "  \"artifact_sha256\": ";
  json_escape(stream, fixture.artifact_sha256);
  stream << ",\n";
  stream << "  \"relocated_image_digest\": ";
  json_escape(stream, fixture.relocated_image_digest);
  stream << ",\n";
  stream << "  \"load_address\": ";
  json_hex32(stream, fixture.load_address);
  stream << ",\n";
  stream << "  \"test_main_relative_address\": ";
  json_hex32(stream, fixture.test_main_relative_address);
  stream << ",\n";
  stream << "  \"test_main_fingerprint\": ";
  json_fingerprint(stream, fixture.test_main_fingerprint_words);
  stream << ",\n";
  stream << "  \"semihost_output_relative_address\": ";
  json_hex32(stream, fixture.semihost_output_relative_address);
  stream << ",\n";
  stream << "  \"semihost_output_fingerprint\": ";
  json_fingerprint(stream, fixture.semihost_output_fingerprint_words);
  stream << ",\n";
  stream << "  \"has_putchar\": " << (fixture.has_putchar ? "true" : "false")
        << ",\n";
  stream << "  \"semihost_putchar_relative_address\": ";
  json_hex32(stream, fixture.semihost_putchar_relative_address);
  stream << ",\n";
  stream << "  \"semihost_putchar_fingerprint\": ";
  json_fingerprint(stream, fixture.semihost_putchar_fingerprint_words);
  stream << ",\n";
  stream << "  \"formats\": [\n";
  for (std::size_t index = 0U; index < fixture.formats.size(); ++index) {
    const auto& format = fixture.formats[index];
    stream << "    {\"relative_address\": ";
    json_hex32(stream, format.relative_address);
    stream << ", \"bytes\": ";
    json_escape(stream, format.bytes);
    stream << ", \"kind\": \"" << format_kind_name(format.kind)
          << "\", \"argument_count\": "
          << static_cast<unsigned int>(format.argument_count) << "}";
    stream << (index + 1U < fixture.formats.size() ? ",\n" : "\n");
  }
  stream << "  ],\n";
  stream << "  \"static_strings\": [\n";
  for (std::size_t index = 0U; index < fixture.static_strings.size(); ++index) {
    const auto& entry = fixture.static_strings[index];
    stream << "    {\"relative_address\": ";
    json_hex32(stream, entry.relative_address);
    stream << ", \"bytes\": ";
    json_escape(stream, entry.bytes);
    stream << "}";
    stream << (index + 1U < fixture.static_strings.size() ? ",\n" : "\n");
  }
  stream << "  ],\n";
  stream << "  \"instructions_executed\": " << fixture.instructions_executed
        << ",\n";
  stream << "  \"output_calls\": " << fixture.output_calls << ",\n";
  stream << "  \"transcript_bytes\": " << fixture.transcript_bytes << ",\n";
  stream << "  \"transcript_sha256\": ";
  json_escape(stream, fixture.transcript_sha256);
  stream << ",\n";
  stream << "  \"expected_bytes_available\": "
        << (fixture.expected_bytes_available ? "true" : "false") << ",\n";
  stream << "  \"expected_size\": " << fixture.expected_size << ",\n";
  stream << "  \"transcript_matches_expected\": "
        << (fixture.divergence.identical ? "true" : "false") << ",\n";
  stream << "  \"transcript_divergence\": {\"common_prefix_bytes\": "
        << fixture.divergence.common_prefix_bytes
        << ", \"common_suffix_bytes\": " << fixture.divergence.common_suffix_bytes
        << ", \"shape\": ";
  json_escape(stream, fixture.divergence.shape);
  stream << "},\n";
  stream << "  \"recommended_maximum_format_bytes\": "
        << fixture.recommended_maximum_format_bytes << ",\n";
  stream << "  \"recommended_maximum_transcript_bytes\": "
        << fixture.recommended_maximum_transcript_bytes << "\n";
  stream << "}\n";
  return stream.str();
}

}  // namespace psprecomp::fixture_measure
