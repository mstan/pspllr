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
#include <cmath>
#include <cstdio>
#include <cstring>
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
// requiring an `or fp,ra,zero`, 0x03a0f021 -- to match exactly, since that
// word carries no per-function immediate and is identical in every known
// fixture.
//
// fpu.prx's test_main saves two additional callee-saved registers ($s1 then
// $s0) between the fp save and the or-instruction -- measured live: bytes at
// its entry (PRX-relative 0xf10) are `addiu sp,sp,-N; sw ra; sw fp; sw
// s1,0x8c(sp); sw s0,0x88(sp); or fp,ra,zero`, six words, not four. main()
// carries loop state across dozens of helper calls (runOperands/runOperand),
// unlike the four leaner existing fixtures' test_mains, so the compiler
// spills more callee-saved registers. The prior fixed-fourth-word shape
// silently excluded this candidate rather than reporting it (this file's own
// tie-break bug: with the true test_main never in the candidate set, several
// unrelated helper functions -- called with the harness's fixed a0=0/a1=0
// entry state -- returned early with zero output calls and topped out tied
// at that same zero, exactly the "candidate is ambiguous" symptom).
// The scan now tolerates zero or more intervening `sw $sN,off(sp)` words
// (opcode sw, base sp, register in $s0..$s7) between the fp save and the
// mandatory or-word, bounded to the eight MIPS o32 callee-saved integer
// registers so the scan cannot drift past a real prologue into unrelated
// code.
constexpr std::uint32_t kAddiu = 0x09U;
constexpr std::uint32_t kSw = 0x2bU;
constexpr std::uint32_t kSp = 29U;
constexpr std::uint32_t kRa = 31U;
constexpr std::uint32_t kFp = 30U;
constexpr std::uint32_t kS0 = 16U;
constexpr std::uint32_t kS7 = 23U;
constexpr std::size_t kMaxExtraCalleeSavedWords = 8U;

std::uint32_t decode_opcode(const std::uint32_t word) { return (word >> 26U) & 0x3fU; }
std::uint32_t decode_rs(const std::uint32_t word) { return (word >> 21U) & 0x1fU; }
std::uint32_t decode_rt(const std::uint32_t word) { return (word >> 16U) & 0x1fU; }

bool word_available(const FlatImage& flat, const std::size_t offset) {
  if (offset + 4U > flat.bytes.size()) return false;
  for (std::size_t byte = 0U; byte < 4U; ++byte) {
    if (!flat.present[offset + byte]) return false;
  }
  return true;
}

bool test_main_prologue_matches(const FlatImage& flat, const std::uint32_t rel) {
  if (!word_available(flat, rel) ||
      !word_available(flat, static_cast<std::size_t>(rel) + 4U) ||
      !word_available(flat, static_cast<std::size_t>(rel) + 8U)) {
    return false;
  }
  const auto w0 = word_at(flat.bytes, rel);
  const auto w1 = word_at(flat.bytes, static_cast<std::size_t>(rel) + 4U);
  const auto w2 = word_at(flat.bytes, static_cast<std::size_t>(rel) + 8U);
  if (!(decode_opcode(w0) == kAddiu && decode_rs(w0) == kSp && decode_rt(w0) == kSp &&
        decode_opcode(w1) == kSw && decode_rs(w1) == kSp && decode_rt(w1) == kRa &&
        decode_opcode(w2) == kSw && decode_rs(w2) == kSp && decode_rt(w2) == kFp)) {
    return false;
  }
  for (std::size_t extra = 0U; extra <= kMaxExtraCalleeSavedWords; ++extra) {
    const auto offset = static_cast<std::size_t>(rel) + 12U + extra * 4U;
    if (!word_available(flat, offset)) return false;
    const auto word = word_at(flat.bytes, offset);
    if (word == 0x03a0f021U) return true;
    if (decode_opcode(word) != kSw || decode_rs(word) != kSp) return false;
    const auto saved = decode_rt(word);
    if (saved < kS0 || saved > kS7) return false;
  }
  return false;
}

std::vector<std::uint32_t> scan_test_main_prologue(const FlatImage& flat) {
  std::vector<std::uint32_t> matches;
  for (std::uint32_t rel = 0U; rel + 12U <= flat.size(); rel += 4U) {
    if (test_main_prologue_matches(flat, rel)) matches.push_back(rel);
  }
  return matches;
}

// Structural candidate scan for the PSP libc "stdio trampoline" family that
// putchar itself belongs to (see kSemihostPutcharPrefix's own comment): each
// member opens with the fixed two-word page-relative pointer build (`or
// a1,zero,zero` / `lui $rt,0x0882`), loads a page-relative global through a
// free 16-bit immediate (`lw $a0,imm($a0)`), then tail-jumps (`j target`) into
// shared body code. The first two words alone are not unique (dozens of
// unrelated call sites share them), so every candidate here is a full 4-word
// structural match -- opcode and register fields fixed, only the lw immediate
// and j target free -- and is trusted only once live execution actually
// reaches it (see the puts-candidate handling in run_attempt below), exactly
// like test_main's own prologue-shape candidates.
constexpr std::uint32_t kLw = 0x23U;
constexpr std::uint32_t kJ = 0x2U;

bool stdio_trampoline_matches(const FlatImage& flat, const std::uint32_t rel,
                              std::uint32_t& target_out) {
  if (!word_available(flat, rel) ||
      !word_available(flat, static_cast<std::size_t>(rel) + 4U) ||
      !word_available(flat, static_cast<std::size_t>(rel) + 8U) ||
      !word_available(flat, static_cast<std::size_t>(rel) + 12U)) {
    return false;
  }
  const auto w0 = word_at(flat.bytes, rel);
  const auto w1 = word_at(flat.bytes, static_cast<std::size_t>(rel) + 4U);
  const auto w2 = word_at(flat.bytes, static_cast<std::size_t>(rel) + 8U);
  const auto w3 = word_at(flat.bytes, static_cast<std::size_t>(rel) + 12U);
  if (w0 != 0x00802821U || w1 != 0x3c040882U) return false;
  if (decode_opcode(w2) != kLw || decode_rs(w2) != 4U || decode_rt(w2) != 4U) {
    return false;
  }
  if (decode_opcode(w3) != kJ) return false;
  const auto imm26 = w3 & 0x3ffffffU;
  const auto instr_abs = kLoadAddress + rel + 12U;
  const auto delay_abs = instr_abs + 4U;
  const auto target = (delay_abs & 0xf0000000U) | (imm26 << 2U);
  if (target < kLoadAddress || target - kLoadAddress >= flat.size()) {
    return false;
  }
  target_out = target;
  return true;
}

std::vector<std::uint32_t> scan_stdio_trampoline_candidates(
    const FlatImage& flat) {
  std::vector<std::uint32_t> matches;
  for (std::uint32_t rel = 0U; rel + 16U <= flat.size(); rel += 4U) {
    std::uint32_t target = 0U;
    if (stdio_trampoline_matches(flat, rel, target)) matches.push_back(rel);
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

// Flt/FltG are both a `%f`-promoted-to-double vararg (a single-precision
// float widened to double by the C vararg promotion rule); they share the
// exact same ABI slot cost (see generic_token_*_register below) and differ
// only in text rendering (fixed six-decimal %f vs. variable-precision %g,
// see render_float/render_g). %i renders identically to %d (both signed
// 32-bit decimal); fpu.c's cvt.w.s/trunc.w.s/etc. prints use %i literally
// (measured from its own source), so the grammar accepts both spellings.
enum class Token : std::uint8_t { HexUpper, HexLower, Str, Dec, Flt, FltG };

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
    if (bytes.compare(index, 2U, "%d") == 0 ||
        bytes.compare(index, 2U, "%i") == 0) {
      tokens.push_back(Token::Dec);
      index += 1U;
      continue;
    }
    if (bytes.compare(index, 2U, "%f") == 0) {
      tokens.push_back(Token::Flt);
      index += 1U;
      continue;
    }
    if (bytes.compare(index, 2U, "%g") == 0) {
      tokens.push_back(Token::FltG);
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
        return t == Token::Str || t == Token::Dec || t == Token::Flt ||
               t == Token::FltG;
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

// ---- vararg slot layout for %f/%g/%s/%d mixed within one format string ----
//
// Measured live (not assumed) from fpu.prx's real call sites at PRX-relative
// 0x14a78 ("%f, %f => ", two floats) and 0x14538 ("... FS=%d => %g", an int
// then a float): the semihost trampoline packs varargs into general-purpose
// registers a1,a2,a3,t0,t1,t2,t3 in strict left-to-right order. `%s`/`%d`/
// `%i` each occupy one 32-bit slot. `%f`/`%g` are promoted to double by the
// vararg rule and occupy an 8-byte-aligned *pair* of consecutive slots -- so
// a double immediately after the format pointer skips a1 (byte offset 4
// from the format pointer at a0, not 8-aligned) and starts at a2:a3 (byte
// offset 8), matching the disassembled callsite (`or a2,s0,zero` /
// `or a3,s1,zero` copying a loop-cached double straight into the pair); a
// second double with no intervening 32-bit arg is already 8-aligned and
// lands at t0:t1 with no skip (confirmed by the same callsite: the
// freshly-promoted second float is moved into t0/t1 immediately before the
// printf jal). The low word of a double is the lower-numbered slot of the
// pair (PSP is little-endian). `cursor` is the byte offset counted from
// a0's own start (so a1 begins at cursor==4, matching its real position
// after the 4-byte format pointer) -- alignment is judged against that
// absolute offset, not against an offset relative to a1, so a lone double
// correctly lands on a2:a3 rather than a1:a2. GPR number is
// `4U + cursor / 4U` (a0 is GPR4 at cursor 0, a1 is GPR5 at cursor 4, a2 is
// GPR6 at cursor 8, ...).
//
// That register lane is exactly 8 words (a0..a3,t0..t3, cursor in
// [0, kGenericTokenRegisterWindowBytes)); it does not continue through the
// saved registers ($s0..$s7) or $t4+ -- measured live at fpu.prx's
// testRoundingMul callsite (absolute 0x8804400-0x8804460, format
// "mul.s %f * %f, %s = %f\n", the sole format string in fpu.c whose
// argument words exceed the 8-word lane; every other multi-argument printf
// in fpu.c -- the %f/%f/%s/%s comparison rows, the FS=%d/%g flush-to-zero
// row, the cvt.w.s %f/%i rows -- was audited and stays within it): the
// compiled code stores the FOURTH vararg (the mul.s "result", a promoted
// double landing at cursor==32 after alignment) directly to the CALLER's
// own stack with `sw $v0, 0($sp)` / `sw $v1, 4($sp)` at 0x880443C/0x8804440,
// two instructions before the `jal` to semihost_output -- it never touches
// $t4/$t5 (those hold unrelated stale values at the call boundary). Live at
// the first such call (title "RINT_0"): $sp == 0x9FFEF30, and guest memory
// at sp+0x00/sp+0x04 held 0xA0000000/0x403262F6 -- the IEEE-754 double bits
// for 18.386575994873046875, rendering as "18.386576" and matching
// fpu.expected line 1881 byte-for-byte.
//
// The measured rule: once `cursor` reaches kGenericTokenRegisterWindowBytes
// (32, one byte past $t3's slot), the slot is guest memory at
// `sp + (cursor - kGenericTokenRegisterWindowBytes)`, `sp` being the
// caller's own stack pointer read at the semihost boundary (gpr 29) -- the
// register window's own layout continued verbatim onto the stack.
constexpr std::uint32_t kGenericTokenBaseGpr = 4U;
constexpr std::uint32_t kGenericTokenRegisterWindowBytes = 32U;  // a0..t3.
// argument_count is capped at 4 (see the format-grammar validation in
// classify_format's callers); the widest realistic 4-argument shape is four
// 8-byte doubles with one alignment pad, so cursor cannot legitimately
// exceed 4 (initial) + 4*8 + 4 (one pad) = 40. Capped well above that, at a
// round 96 bytes, purely as a fail-closed backstop against a corrupted
// argument_count driving an unbounded stack scan.
constexpr std::uint32_t kGenericTokenMaxCursor = 96U;

// A resolved GenericTokens argument slot: either a GPR number or a guest
// data address (the low word, for a double slot -- the high word is always
// address+4).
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
    slot.reg = kGenericTokenBaseGpr + cursor / 4U;
  } else {
    slot.in_register = false;
    slot.address = sp + (cursor - kGenericTokenRegisterWindowBytes);
  }
  return slot;
}

bool advance_scalar_slot(std::uint32_t& cursor, const std::uint32_t sp,
                         GenericTokenSlot& slot) {
  if (cursor >= kGenericTokenMaxCursor) return false;
  slot = resolve_generic_token_slot(cursor, sp);
  cursor += 4U;
  return true;
}

bool advance_double_slot(std::uint32_t& cursor, const std::uint32_t sp,
                         GenericTokenSlot& low, GenericTokenSlot& high) {
  if (cursor % 8U != 0U) cursor += 4U;
  if (cursor >= kGenericTokenMaxCursor ||
      kGenericTokenMaxCursor - cursor < 8U) {
    return false;
  }
  low = resolve_generic_token_slot(cursor, sp);
  high = resolve_generic_token_slot(cursor + 4U, sp);
  if (low.in_register != high.in_register) return false;
  cursor += 8U;
  return true;
}

double bit_cast_double(const std::uint32_t low, const std::uint32_t high) {
  const auto bits = (static_cast<std::uint64_t>(high) << 32U) |
                    static_cast<std::uint64_t>(low);
  double value{};
  std::memcpy(&value, &bits, sizeof value);
  return value;
}

// Renders a promoted-double vararg exactly as the PSP corpus's own printf
// renders it: standard host libc %f/%g formatting on the live IEEE-754
// value (host rendering is corpus-equivalent for these values -- proven
// byte-exact against fpu.expected across every add/sub/mul/div/sqrt/abs/neg
// combination and the flush-to-zero %g lines), except NaN, which the PSP
// oracle always spells as a bare "nan" with no sign regardless of the
// operand's sign bit (measured: fpu.expected prints "nan" for both the NAN
// and -NAN operand rows, never "-nan"), unlike this host's libc which does
// print a leading '-' for a negative-signed NaN's %f. Infinity keeps its
// sign in both the oracle and the host libc, so it is left to snprintf.
std::string render_double_token(const double value, const bool general_g) {
  if (std::isnan(value)) return "nan";
  char buffer[64];
  const auto written = general_g
                           ? std::snprintf(buffer, sizeof buffer, "%g", value)
                           : std::snprintf(buffer, sizeof buffer, "%f", value);
  if (written < 0) fail("host snprintf failed while rendering a float token");
  return std::string(buffer, static_cast<std::size_t>(written));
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
  // Populated only if some structural stdio-trampoline candidate (see
  // scan_stdio_trampoline_candidates) was actually reached live and treated
  // as puts(); std::nullopt means this attempt never called anything shaped
  // like it.
  std::optional<std::uint32_t> puts_relative_address;
  std::vector<MeasuredStaticString> puts_strings;
};

class StopAtTargets final : public pc::InstructionBoundary {
 public:
  StopAtTargets(const std::uint32_t output, const std::uint32_t putchar,
               const bool has_putchar, const std::uint32_t sentinel,
               std::vector<std::uint32_t> puts_candidates = {}) noexcept
      : output_(output), putchar_(putchar), has_putchar_(has_putchar),
        sentinel_(sentinel), puts_candidates_(std::move(puts_candidates)) {}

  bool stop_before(const pc::CoreId core, const pc::CpuState& state) noexcept override {
    if (core != pc::CoreId::Main) return false;
    if (state.pc == output_ || (has_putchar_ && state.pc == putchar_) ||
        state.pc == sentinel_) {
      return true;
    }
    for (const auto candidate : puts_candidates_) {
      if (state.pc == candidate) return true;
    }
    return false;
  }

 private:
  std::uint32_t output_{};
  std::uint32_t putchar_{};
  bool has_putchar_{};
  std::uint32_t sentinel_{};
  std::vector<std::uint32_t> puts_candidates_;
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

// Reads one 32-bit data word from guest memory (the caller's own stack, for
// the GenericTokens spill lane below). Fails closed via `fail()` -- the same
// treatment as an unterminated string -- on any unreadable byte.
std::uint32_t read_data_word(pmm::MachineMemory& memory,
                             const pc::CpuState& state,
                             const std::uint32_t address, const char* what) {
  pc::MemoryFault fault;
  std::uint32_t value = 0U;
  if (!memory.cpu_read(state, pmm::CpuReadKind::Data, address, 4U, value,
                       fault)) {
    fail(std::string(what) + " at 0x" +
        [&] {
          std::ostringstream stream;
          stream << std::hex << address;
          return stream.str();
        }() + ": " + fault.message);
  }
  return value;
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

    // Structural puts()-family candidates, excluding whichever one of them is
    // already confirmed to be putchar. None is trusted as puts until live
    // execution actually reaches it (see run_attempt below); if the corpus
    // never calls any of them, has_puts stays false, exactly like has_putchar
    // when the +0x94 spacing doesn't structurally match.
    std::vector<std::uint32_t> puts_candidate_rels;
    for (const auto rel : scan_stdio_trampoline_candidates(flat)) {
      if (out.has_putchar && rel == out.semihost_putchar_relative_address) {
        continue;
      }
      puts_candidate_rels.push_back(rel);
    }
    std::vector<std::uint32_t> puts_candidate_abs;
    puts_candidate_abs.reserve(puts_candidate_rels.size());
    for (const auto rel : puts_candidate_rels) {
      puts_candidate_abs.push_back(kLoadAddress + rel);
    }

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
                             kReturnSentinel, puts_candidate_abs);

      std::map<std::uint32_t, std::string> known_static_strings;
      std::map<std::uint32_t, std::size_t> format_index_by_relative;
      std::map<std::uint32_t, std::string> known_puts_strings;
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
          result.other_failure = main.fault.message;
          result.transcript = transcript;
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
              std::uint32_t cursor = 4U;  // a1 begins at byte offset 4 (after a0).
              const auto sp = main.read_gpr(29U);
              auto slot_word = [&](const GenericTokenSlot& slot) -> std::uint32_t {
                if (slot.in_register) {
                  return main.read_gpr(static_cast<std::uint8_t>(slot.reg));
                }
                return read_data_word(*attempt_memory, main, slot.address,
                                      "generic-token stack argument word");
              };
              for (std::size_t index = 0U; index < rule.bytes.size(); ++index) {
                if (rule.bytes[index] != '%') {
                  staged.push_back(rule.bytes[index]);
                  continue;
                }
                const auto token = rule.bytes[index + 1U];
                if (token == 's') {
                  GenericTokenSlot slot;
                  if (!advance_scalar_slot(cursor, sp, slot)) {
                    fail("output format exceeds the generic-token argument lane");
                  }
                  staged += resolve_string(slot_word(slot));
                } else if (token == 'd' || token == 'i') {
                  GenericTokenSlot slot;
                  if (!advance_scalar_slot(cursor, sp, slot)) {
                    fail("output format exceeds the generic-token argument lane");
                  }
                  staged += render_signed_decimal32(slot_word(slot));
                } else {
                  GenericTokenSlot low;
                  GenericTokenSlot high;
                  if (!advance_double_slot(cursor, sp, low, high)) {
                    fail("output format exceeds the generic-token argument lane");
                  }
                  const auto value =
                      bit_cast_double(slot_word(low), slot_word(high));
                  staged += render_double_token(value, token == 'g');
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
        {
          const auto candidate_it = std::find(
              puts_candidate_abs.begin(), puts_candidate_abs.end(), main.pc);
          if (candidate_it != puts_candidate_abs.end()) {
            const auto candidate_rel =
                static_cast<std::uint32_t>(*candidate_it - kLoadAddress);
            if (result.puts_relative_address.has_value() &&
                *result.puts_relative_address != candidate_rel) {
              fail("corpus called more than one distinct stdio-trampoline "
                  "candidate; cannot uniquely resolve puts");
            }
            result.puts_relative_address = candidate_rel;
            const auto string_address = main.read_gpr(4U);
            std::string bytes;
            const auto cached = known_puts_strings.find(string_address);
            if (cached != known_puts_strings.end()) {
              bytes = cached->second;
            } else {
              bytes = read_c_string(*attempt_memory, main, string_address,
                                    "puts argument");
              known_puts_strings.emplace(string_address, bytes);
              const auto puts_relative = string_address >= kLoadAddress
                                             ? string_address - kLoadAddress
                                             : 0U;
              result.puts_strings.push_back(
                  MeasuredStaticString{puts_relative, bytes});
            }
            transcript += bytes;
            transcript.push_back('\n');
            const auto resume = main.read_gpr(31U);
            main.write_gpr(
                2U, static_cast<std::uint32_t>(bytes.size() + 1U));
            main.pc = resume;
            main.next_pc = resume + 4U;
            main.in_delay_slot = false;
            main.delay_slot_owner_pc = 0U;
            result.output_calls += 1U;
            continue;
          }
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

    // Every candidate that free-runs to the return sentinel is a viable
    // test_main by construction (see run_attempt above); which one actually
    // *is* test_main is decided among the survivors below. Every fixture
    // measured so far (lsu, cpu_alu, cpu_branch, cpu_branch2) had exactly one
    // survivor with the maximal output-call count, so the plain max-wins rule
    // sufficed. fpu.prx's bring-up exposed a case that rule gets wrong *for
    // the wrong reason*: main() itself was missing from the candidate set
    // (its 6-word prologue -- two extra callee-saved `sw $s1`/`sw $s0` words
    // before `or fp,ra,zero` -- was outside the old fixed-4-word scanner, see
    // test_main_prologue_matches above) and every printf it reaches used a
    // %f/%f mixed token grammar this tool could not classify yet, so main's
    // attempt always threw before completing. With the true test_main never
    // a *completing* candidate, several unrelated helper functions (called
    // by this harness with a0=a1=0, e.g. runOperands/runOperand entered with
    // a null name pointer) returned immediately with zero output calls and
    // tied for the empty "maximum". That is a stale-precondition failure, not
    // a genuine ambiguity, so a smarter tie-break alone would have been
    // fixing the symptom -- the real fix is the two measured facts above
    // (generalized prologue scan; real %f/%g/%i token classification, see
    // classify_format). This tie-break stays as documented defense-in-depth
    // for a future fixture where the maximal output-call count is genuinely
    // shared by more than one candidate (e.g. a thin wrapper that forwards
    // to the real test_main and reports the same call count).
    std::vector<std::pair<std::uint32_t, AttemptOutcome>> completed;
    for (const auto candidate : test_main_candidates) {
      AttemptOutcome attempt;
      try {
        attempt = run_attempt(kLoadAddress + candidate);
      } catch (const MeasurementFailure&) {
        continue;  // this candidate is not a viable test_main; try the next
      }
      if (!attempt.completed) continue;
      completed.emplace_back(candidate, std::move(attempt));
    }
    if (completed.empty()) {
      fail("no test_main candidate (of " +
          std::to_string(test_main_candidates.size()) +
          " prologue matches) completed a live run to the return sentinel");
    }
    std::size_t max_output_calls = 0U;
    for (const auto& entry : completed) {
      max_output_calls = std::max(max_output_calls, entry.second.output_calls);
    }
    std::vector<std::size_t> tied;
    for (std::size_t index = 0U; index < completed.size(); ++index) {
      if (completed[index].second.output_calls == max_output_calls) {
        tied.push_back(index);
      }
    }
    std::optional<std::string> expected_bytes;
    if (!expected_path.empty()) {
      const auto raw = read_file(expected_path);
      expected_bytes.emplace(raw.begin(), raw.end());
    }
    std::optional<std::size_t> winner;
    if (tied.size() == 1U) {
      winner = tied.front();
    } else if (expected_bytes) {
      // The .expected transcript is hardware-ground-truth oracle evidence,
      // not a heuristic: among candidates tied on output-call count, the
      // real test_main is whichever one's transcript the oracle actually
      // matches. lsu's already-registered fixture has a documented +1
      // trailing-LF divergence from its own .expected, so that exact shape
      // counts as a match here too (mirrors the divergence classification
      // below).
      std::vector<std::size_t> byte_exact;
      for (const auto index : tied) {
        const auto& transcript = completed[index].second.transcript;
        const auto& expected = *expected_bytes;
        const bool identical = transcript == expected;
        const bool trailing_lf_only =
            !identical && transcript.size() == expected.size() + 1U &&
            !transcript.empty() && transcript.back() == '\n' &&
            transcript.compare(0U, expected.size(), expected) == 0;
        if (identical || trailing_lf_only) byte_exact.push_back(index);
      }
      if (byte_exact.size() == 1U) {
        winner = byte_exact.front();
      } else if (byte_exact.size() > 1U) {
        // More than one candidate reproduces the oracle byte-for-byte --
        // e.g. a trivial wrapper that does nothing but tail-call the real
        // test_main and therefore drives an identical transcript. Break the
        // tie deterministically by fewest instructions executed: the
        // innermost function that actually does the work is a subset of
        // what any wrapper around it executes, so it always retires no more
        // instructions than its wrapper.
        std::size_t best_index = byte_exact.front();
        for (const auto index : byte_exact) {
          if (completed[index].second.instructions <
              completed[best_index].second.instructions) {
            best_index = index;
          }
        }
        winner = best_index;
      }
    }
    if (!winner) {
      fail("test_main candidate is ambiguous: multiple candidates complete "
          "with the same maximal output-call count" +
          std::string(expected_bytes
                          ? " and none of their transcripts match .expected"
                          : " (no .expected supplied to disambiguate by "
                            "transcript)"));
    }
    out.test_main_relative_address = completed[*winner].first;
    auto& attempt = completed[*winner].second;

    out.instructions_executed = attempt.instructions;
    out.output_calls = attempt.output_calls;
    out.formats = std::move(attempt.formats);
    out.static_strings = std::move(attempt.static_strings);
    out.has_puts = attempt.puts_relative_address.has_value();
    if (out.has_puts) {
      out.semihost_puts_relative_address = *attempt.puts_relative_address;
    }
    out.puts_strings = std::move(attempt.puts_strings);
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
    if (out.has_puts) {
      out.semihost_puts_fingerprint_words =
          read_fingerprint_from_flat(out.semihost_puts_relative_address);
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
  stream << "  \"has_puts\": " << (fixture.has_puts ? "true" : "false")
        << ",\n";
  stream << "  \"semihost_puts_relative_address\": ";
  json_hex32(stream, fixture.semihost_puts_relative_address);
  stream << ",\n";
  stream << "  \"semihost_puts_fingerprint\": ";
  json_fingerprint(stream, fixture.semihost_puts_fingerprint_words);
  stream << ",\n";
  stream << "  \"puts_strings\": [\n";
  for (std::size_t index = 0U; index < fixture.puts_strings.size(); ++index) {
    const auto& entry = fixture.puts_strings[index];
    stream << "    {\"relative_address\": ";
    json_hex32(stream, entry.relative_address);
    stream << ", \"bytes\": ";
    json_escape(stream, entry.bytes);
    stream << "}";
    stream << (index + 1U < fixture.puts_strings.size() ? ",\n" : "\n");
  }
  stream << "  ],\n";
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
