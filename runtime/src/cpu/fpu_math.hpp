#pragma once

#include <cstdint>

// Bit-faithful scalar COP1 arithmetic helpers. Every function here operates
// on the raw 32-bit FPR encoding, never on a host `float`: PSP hardware FPU
// results are represented as bit patterns pinned by the hardware-derived
// corpus (refs/pspautotests/tests/cpu/fpu/fpu.expected), not by whatever a
// host FPU happens to compute for a corresponding value. Populated so far:
// the sign-bit family (ABS.S/NEG.S), the C.cond.S compare primitive, the
// W.S/S.W conversion family (TRUNC.W.S/CEIL.W.S/FLOOR.W.S/CVT.W.S/CVT.S.W),
// and the binary/unary arithmetic family (ADD.S/SUB.S/MUL.S/DIV.S/SQRT.S).
namespace psprecomp::cpu::fpu {

// IEEE-754 single-precision NaN: exponent all-ones (bits 30..23) and a
// nonzero mantissa (bits 22..0). True for both quiet and signaling NaN
// payloads; the sign bit does not participate.
[[nodiscard]] constexpr bool is_nan_word(const std::uint32_t word) noexcept {
  constexpr std::uint32_t kExponentMask = 0x7f800000U;
  constexpr std::uint32_t kMantissaMask = 0x007fffffU;
  return (word & kExponentMask) == kExponentMask &&
         (word & kMantissaMask) != 0U;
}

// IEEE-754 single-precision infinity, either sign: exponent all-ones and a
// zero mantissa.
[[nodiscard]] constexpr bool is_inf_word(const std::uint32_t word) noexcept {
  constexpr std::uint32_t kMagnitudeMask = 0x7fffffffU;
  constexpr std::uint32_t kInfMagnitude = 0x7f800000U;
  return (word & kMagnitudeMask) == kInfMagnitude;
}

// IEEE-754 single-precision zero, either sign.
[[nodiscard]] constexpr bool is_zero_word(const std::uint32_t word) noexcept {
  constexpr std::uint32_t kMagnitudeMask = 0x7fffffffU;
  return (word & kMagnitudeMask) == 0U;
}

// ABS.S: PSP hardware evidence (fpu.expected: abs(-inf) == inf, and every
// other represented case) shows an unconditional clear of the sign bit, not
// a host-float `fabsf`. Corpus-unrepresented (NaN) operands are the caller's
// responsibility to gate before calling this.
[[nodiscard]] constexpr std::uint32_t abs_s(const std::uint32_t word) noexcept {
  constexpr std::uint32_t kSignBit = 0x80000000U;
  return word & ~kSignBit;
}

// NEG.S: PSP hardware evidence (fpu.expected: neg(0.0) == -0.000000, and
// neg(-inf) == inf) shows an unconditional flip of the sign bit, not a
// host-float negation. Corpus-unrepresented (NaN) operands are the caller's
// responsibility to gate before calling this.
[[nodiscard]] constexpr std::uint32_t neg_s(const std::uint32_t word) noexcept {
  constexpr std::uint32_t kSignBit = 0x80000000U;
  return word ^ kSignBit;
}

// Ordering outcome of a bit-faithful single-precision comparison. `unordered`
// covers any pairing where either operand is a NaN (quiet or signaling);
// PSP hardware evidence (refs/pspautotests/tests/cpu/fpu/fpu.expected,
// testCompare on (NAN,1.0), (1.0,NAN), and the full 16-predicate matrix) is
// corpus-represented for NaN operands in compares, unlike the unary sign
// family, so C.cond.S takes no NaN gate and always produces a defined FCC0.
enum class CompareResult : std::uint8_t { kLess, kEqual, kGreater, kUnordered };

// C.cond.S ordering primitive. Bit-exact sign/magnitude integer compare:
// never routes through a host float, so it cannot be perturbed by host FPU
// rounding/flush-to-zero configuration. Signed zeros compare equal (IEEE-754
// numeric equality of +0.0 and -0.0, independent of their differing bit
// patterns 0x00000000 / 0x80000000). For non-NaN, non-zero words, treating
// the non-negative range as an ascending unsigned key and the negative range
// as a descending unsigned key over the magnitude bits reproduces IEEE-754
// total magnitude order for finite values and infinities alike, because the
// IEEE-754 exponent-then-mantissa bit layout is monotonic in magnitude.
[[nodiscard]] constexpr CompareResult compare_s(const std::uint32_t left,
                                                const std::uint32_t right) noexcept {
  if (is_nan_word(left) || is_nan_word(right)) {
    return CompareResult::kUnordered;
  }
  constexpr std::uint32_t kSignBit = 0x80000000U;
  constexpr std::uint32_t kMagnitudeMask = 0x7fffffffU;
  const bool left_zero = (left & kMagnitudeMask) == 0U;
  const bool right_zero = (right & kMagnitudeMask) == 0U;
  if (left_zero && right_zero) {
    return CompareResult::kEqual;
  }
  const auto key = [](const std::uint32_t word) -> std::int64_t {
    return (word & kSignBit) == 0U
               ? static_cast<std::int64_t>(word)
               : -static_cast<std::int64_t>(word & kMagnitudeMask);
  };
  const std::int64_t left_key = key(left);
  const std::int64_t right_key = key(right);
  if (left_key < right_key) return CompareResult::kLess;
  if (left_key > right_key) return CompareResult::kGreater;
  return CompareResult::kEqual;
}

// FCR31 bits 1..0 rounding-mode encoding, transcribed from
// refs/pspautotests/tests/cpu/fpu/fpu.c's cvtws() helper: it writes `rm`
// straight into `ctc1 $31` bits 1..0 and calls it with RINT_0=0, CAST_1=1,
// CEIL_2=2, FLOOR_3=3, then fpu.expected proves 0=round-to-nearest-even
// (ties resolve to the even integer: 0.5->0, 1.5->2, 2.5->2, 3.5->4),
// 1=truncate toward zero (matching CAST_1's C-cast naming and the
// unconditional trunc.w.s row), 2=round toward +infinity (matching
// CEIL_2/ceil.w.s), 3=round toward -infinity (matching FLOOR_3/floor.w.s).
enum class RoundingMode : std::uint8_t {
  kRoundNearestEven = 0,
  kRoundToZero = 1,
  kRoundUp = 2,
  kRoundDown = 3,
};

[[nodiscard]] constexpr RoundingMode rounding_mode_from_fcr31(
    const std::uint32_t fcr31) noexcept {
  return static_cast<RoundingMode>(fcr31 & 0x3U);
}

// FCR31 bit 24 (FS, flush-to-zero): fpu.c's testFlushToZero sets it via
// `ctc1 (enable << 24), $31` and fpu.expected proves it flushes a subnormal
// RESULT to a signed zero (mul.s 1.1754944e-38 * 0.5 (FS=1) => 0, (FS=0) =>
// 5.87747e-39). Read by every arithmetic op's shared round_and_pack path.
[[nodiscard]] constexpr bool flush_to_zero_from_fcr31(
    const std::uint32_t fcr31) noexcept {
  return (fcr31 & (1U << 24U)) != 0U;
}

// FCR31 write mask, transcribed from refs/pspautotests/tests/cpu/fpu/fcr.c's
// updatefcr31() sequence and fcr.expected's read-back values. Each
// updatefcr31() call is a full-register CTC1 write (there is no software-side
// read-modify-write), so every field outside this mask reads back as zero
// regardless of what was written, and every field inside it reads back
// exactly as written: RM bits 1..0 ("Update rounding mode" writes 0x00000003,
// reads back 0x00000003), flags bits 6..2 ("Update flags" 0x0000007c ->
// 0x0000007c, clearing the previously-written RM bits, which proves the
// write is a full overwrite, not a merge), enables bits 11..7 ("Update
// enables" 0x00000f80 -> 0x00000f80), cause bits 16..12 ("Update cause"
// 0x0001f000 -> 0x0001f000), FCC0 bit 23 ("Update FCC" 0x00800000 ->
// 0x00800000), and FS bit 24 ("Update flushing (FS)" 0x01000000 ->
// 0x01000000). FO bit 22, FN bit 21, FCC1-7 bits 31..25, and reserved bits
// 20..18 always read back as zero no matter what is written ("Update
// flushing (FO)"/"(FN)", "Update FCC1-7", and "Update unknown" all reduce to
// fcr31 == 0x00000000). Cause bit 17 (E, unimplemented operation) is
// deliberately excluded from the mask rather than transcribed as writable:
// fcr.c's own call for it, updatefcr31(0x00020000), is commented out with
// "// Crashes.", so hardware behavior for that bit is corpus-dangerous and
// never actually measured; masking it to always-zero is the fail-closed
// choice, not a corpus-proven one.
constexpr std::uint32_t kFcr31ProvenWritableMask = 0x0181FFFFU;

// FCR31 bits 11..7 (the exception-enable field). No fcr.c row ever arms an
// enable bit and then triggers the corresponding floating-point exception --
// the enable-field corpus row (0x00000f80) only proves the bits read back,
// never that hardware traps on a subsequent arithmetic op -- so a CTC1 write
// that would leave any enable bit set is corpus-unrepresented
// write-before-FPE territory (HW-FPU-001) rather than a proven no-op. The
// interpreter fails closed on it instead of silently arming a trap this
// runtime can never fire.
constexpr std::uint32_t kFcr31EnableFieldMask = 0x00000F80U;

// CVT.W.S/TRUNC.W.S/CEIL.W.S/FLOOR.W.S: convert a raw single-precision word
// to a raw signed-32-bit integer word, entirely from the bit pattern (no
// host float/int cast, which cannot express PSP's per-op rounding rule and
// is undefined behavior for out-of-range/NaN casts). Every saturation and
// rounding class below is transcribed from
// refs/pspautotests/tests/cpu/fpu/fpu.expected's testConvert corpus (the
// `cvt.w.s`/`trunc.w.s`/`ceil.w.s`/`floor.w.s` rows over 28 values):
//   * NaN (quiet or signaling, either sign) -> 2147483647 (0x7fffffff),
//     matching positive infinity -- the corpus prints "nan" for both the
//     positive and negated NaN inputs and both read 2147483647 under every
//     rounding mode and every one of the four ops.
//   * +infinity -> 2147483647 (0x7fffffff); -infinity -> -2147483648
//     (0x80000000).
//   * Finite magnitudes whose unbiased exponent is >= 31 cannot fit the
//     int32 range under any sign; the corpus does not exercise this
//     boundary directly (its largest magnitude is 1000.0), but it is the
//     same overflow class as infinity, and saturates identically: this is
//     the one generalization in this function, not a corpus measurement.
//   * Otherwise the value is classified into a 24-bit mantissa (1.mantissa
//     for normals, 0.mantissa for subnormals) and an unbiased exponent, the
//     integer/fraction boundary is located by shifting, and the discarded
//     low bits are rounded per `rm`: RZ always truncates; RUP grows the
//     magnitude only for a positive sign (round toward +infinity only
//     increases positive values); RDOWN grows the magnitude only for a
//     negative sign (round toward -infinity only decreases negative
//     values, i.e. grows their magnitude); RN-even rounds toward the
//     nearest integer, ties (exactly half the discarded weight) resolving
//     to whichever candidate has an even low bit. 64-bit intermediates
//     avoid undefined-behavior shifts for the very small subnormal range
//     (unbiased exponent as low as -126, shift up to 149).
[[nodiscard]] constexpr std::uint32_t convert_s_to_w(
    const std::uint32_t word, const RoundingMode rm) noexcept {
  constexpr std::uint32_t kSignBit = 0x80000000U;
  constexpr std::uint32_t kExponentMask = 0x7f800000U;
  constexpr std::uint32_t kMantissaMask = 0x007fffffU;
  constexpr std::uint32_t kIntMax = 0x7fffffffU;  // 2147483647
  constexpr std::uint32_t kIntMin = 0x80000000U;  // -2147483648

  const bool sign = (word & kSignBit) != 0U;
  const std::uint32_t exponent_field = (word & kExponentMask) >> 23U;
  const std::uint32_t fraction = word & kMantissaMask;

  if (exponent_field == 0xffU) {
    if (fraction != 0U) return kIntMax;  // NaN, either sign or payload kind.
    return sign ? kIntMin : kIntMax;     // +/-infinity.
  }

  std::int32_t unbiased_exponent = 0;
  std::uint32_t mantissa = 0U;  // 24-bit value; the binary point sits after bit23.
  if (exponent_field == 0U) {
    if (fraction == 0U) return 0U;  // +/-0.0 -> 0 under every rounding mode.
    unbiased_exponent = -126;
    mantissa = fraction;  // subnormal: no implicit leading one.
  } else {
    unbiased_exponent = static_cast<std::int32_t>(exponent_field) - 127;
    mantissa = fraction | (1U << 23U);
  }

  if (unbiased_exponent >= 31) {
    return sign ? kIntMin : kIntMax;
  }

  std::uint64_t magnitude = 0U;
  std::uint64_t discarded = 0U;
  std::uint32_t shift = 0U;
  if (unbiased_exponent >= 23) {
    // Already an exact integer: left-shifting only appends zero bits.
    magnitude = static_cast<std::uint64_t>(mantissa)
                << static_cast<std::uint32_t>(unbiased_exponent - 23);
  } else {
    shift = static_cast<std::uint32_t>(23 - unbiased_exponent);  // 1..149
    magnitude = shift >= 64U ? 0ULL : (static_cast<std::uint64_t>(mantissa) >> shift);
    const std::uint64_t mask =
        shift >= 64U ? ~0ULL : ((1ULL << shift) - 1ULL);
    discarded = static_cast<std::uint64_t>(mantissa) & mask;
  }

  if (discarded != 0U) {
    bool round_up = false;
    switch (rm) {
      case RoundingMode::kRoundToZero:
        round_up = false;
        break;
      case RoundingMode::kRoundUp:
        round_up = !sign;  // toward +infinity: only positive magnitudes grow.
        break;
      case RoundingMode::kRoundDown:
        round_up = sign;  // toward -infinity: only negative magnitudes grow.
        break;
      case RoundingMode::kRoundNearestEven:
      default: {
        const std::uint64_t half =
            (shift == 0U || shift >= 64U) ? ~0ULL : (1ULL << (shift - 1U));
        if (discarded > half) {
          round_up = true;
        } else if (discarded < half) {
          round_up = false;
        } else {
          round_up = (magnitude & 1ULL) != 0U;  // exact tie: round to even.
        }
        break;
      }
    }
    if (round_up) ++magnitude;
  }

  const auto unsigned_result = static_cast<std::uint32_t>(magnitude);
  return sign ? (~unsigned_result + 1U) : unsigned_result;
}

// CVT.S.W: convert a raw signed-32-bit integer word to a raw single-precision
// word. Not directly exercised by pspautotests' fpu.c (it only drives
// cvt.w.s/trunc.w.s/ceil.w.s/floor.w.s through testConvert); this is spec
// transcription from the MIPS IV Instruction Set Architecture manual's
// CVT.fmt description ("converted value is rounded according to the
// rounding mode in FCR31"), not a corpus measurement. Every int32 magnitude
// fits a single-precision exponent, so there is no saturation case (unlike
// convert_s_to_w). Values with magnitude <= 2^24 are exact; larger
// magnitudes round the discarded low bits per `rm` using the same
// truncate/round-toward-infinity/round-nearest-even rules as
// convert_s_to_w, including the mantissa-overflow renormalization when
// rounding carries into a new power of two (e.g. INT_MAX rounds up to
// exactly 2147483648.0, encoded 0x4f000000).
[[nodiscard]] constexpr std::uint32_t convert_w_to_s(
    const std::uint32_t value, const RoundingMode rm) noexcept {
  if (value == 0U) return 0U;  // exact +0.0.
  constexpr std::uint32_t kSignBit = 0x80000000U;
  const bool sign = (value & kSignBit) != 0U;
  // INT_MIN's magnitude (2^31) does not fit a signed int32 but does fit the
  // unsigned word, which is exactly what is needed below.
  const std::uint32_t magnitude = sign ? (~value + 1U) : value;

  std::uint32_t highest_bit = 31U;
  while (((magnitude >> highest_bit) & 1U) == 0U) --highest_bit;

  std::uint32_t exponent_field = highest_bit + 127U;
  std::uint32_t mantissa = 0U;
  if (highest_bit <= 23U) {
    // Exact: normalize so the implicit leading one sits at bit 23.
    mantissa = magnitude << (23U - highest_bit);
  } else {
    const std::uint32_t shift = highest_bit - 23U;
    mantissa = magnitude >> shift;
    const std::uint32_t discarded = magnitude & ((1U << shift) - 1U);
    if (discarded != 0U) {
      bool round_up = false;
      switch (rm) {
        case RoundingMode::kRoundToZero:
          round_up = false;
          break;
        case RoundingMode::kRoundUp:
          round_up = !sign;
          break;
        case RoundingMode::kRoundDown:
          round_up = sign;
          break;
        case RoundingMode::kRoundNearestEven:
        default: {
          const std::uint32_t half = 1U << (shift - 1U);
          if (discarded > half) {
            round_up = true;
          } else if (discarded < half) {
            round_up = false;
          } else {
            round_up = (mantissa & 1U) != 0U;
          }
          break;
        }
      }
      if (round_up) {
        ++mantissa;
        if (mantissa == (1U << 24U)) {  // rounding carried into a new power of two.
          mantissa >>= 1U;
          ++exponent_field;
        }
      }
    }
  }

  const std::uint32_t fraction = mantissa & 0x007fffffU;  // clear the implicit bit.
  return (sign ? kSignBit : 0U) | (exponent_field << 23U) | fraction;
}

// ---------------------------------------------------------------------------
// ADD.S/SUB.S/MUL.S/DIV.S/SQRT.S: the fourth (final) promoted scalar-COP1
// slice. Every op below is an integer bit-manipulation IEEE-754 single
// implementation -- no host float anywhere, for the same reason the
// conversions above avoid host casts: a host FPU's rounding/subnormal/
// exception configuration is not the corpus's PSP hardware and cannot be
// trusted to reproduce it bit-for-bit.
//
// Gate predicates below are transcribed from
// refs/pspautotests/tests/cpu/fpu/fpu.c's isOperandOkay/areOperandsOkay,
// which fpu.expected proves are exactly the cases skipped on real hardware
// (any NaN operand for all five ops; both-infinite for add/sub regardless of
// sign combination; 0*inf or inf*0 for mul; divisor-zero or inf/inf for div;
// sign-bit-set or zero magnitude for sqrt). Callers (the interpreter) must
// gate before calling the arithmetic helpers below; the helpers themselves
// assume a corpus-representable operand set except where noted (e.g. mul_s
// and div_s still special-case one-sided infinities, which DO execute).

[[nodiscard]] constexpr bool gate_add(const std::uint32_t left,
                                      const std::uint32_t right) noexcept {
  return is_nan_word(left) || is_nan_word(right) ||
         (is_inf_word(left) && is_inf_word(right));
}

// SUB.S shares add's exact gate: fpu.c's areOperandsOkay tests
// isinf(a1)&&isinf(a2) identically for "add" and "sub", independent of sign,
// so inf-inf (would-be-NaN) AND inf-(-inf) (would-be-inf) are both skipped.
[[nodiscard]] constexpr bool gate_sub(const std::uint32_t left,
                                      const std::uint32_t right) noexcept {
  return gate_add(left, right);
}

[[nodiscard]] constexpr bool gate_mul(const std::uint32_t left,
                                      const std::uint32_t right) noexcept {
  if (is_nan_word(left) || is_nan_word(right)) return true;
  const bool left_zero_right_inf = is_zero_word(left) && is_inf_word(right);
  const bool right_zero_left_inf = is_zero_word(right) && is_inf_word(left);
  return left_zero_right_inf || right_zero_left_inf;
}

[[nodiscard]] constexpr bool gate_div(const std::uint32_t dividend,
                                      const std::uint32_t divisor) noexcept {
  if (is_nan_word(dividend) || is_nan_word(divisor)) return true;
  if (is_zero_word(divisor)) return true;
  return is_inf_word(dividend) && is_inf_word(divisor);
}

// SQRT.S: fpu.c's isOperandOkay skips both a negative operand (a1 <= 0 where
// a1 < 0) and +0.0 (a1 <= 0 where a1 == 0); the sign-bit test below covers
// every negative value AND -0.0 (IEEE numeric -0.0 <= 0 is true), the zero
// test separately covers +0.0.
[[nodiscard]] constexpr bool gate_sqrt(const std::uint32_t operand) noexcept {
  constexpr std::uint32_t kSignBit = 0x80000000U;
  return is_nan_word(operand) || (operand & kSignBit) != 0U ||
         is_zero_word(operand);
}

// Result of a rounded arithmetic op: `overflow` is set when the true result's
// exponent cannot be represented (exponent field would reach 0xff). The
// locked corpus's largest operand magnitude is 2e7 and never drives any of
// the five ops to this class (fcr.c only ever records FLAG state, never an
// overflowing result value), so this is a runtime-detected fail-closed class
// per HW-FPU-003, not a corpus-measured result -- callers must fault rather
// than trust `word` when `overflow` is true.
struct ArithResult {
  bool overflow;
  std::uint32_t word;
};

namespace detail {

// Unbiased-exponent/24-bit-mantissa decomposition shared by every op below.
// Subnormal inputs are handled by IEEE-spec transcription: they are
// renormalized here (shifting the fraction left until the implicit bit
// reaches its normal position, decrementing the unbiased exponent to match),
// unifying the subnormal and normal input cases for every arithmetic op that
// follows. NaN/infinity are excluded by the gate predicates above; callers
// must not pass those words here.
struct Unpacked {
  bool sign;
  bool is_zero;
  std::int32_t exponent;  // valid only when !is_zero.
  std::uint32_t mantissa;  // 24-bit, bit23 implicit one set; valid only when !is_zero.
};

[[nodiscard]] constexpr Unpacked unpack(const std::uint32_t word) noexcept {
  constexpr std::uint32_t kSignBit = 0x80000000U;
  constexpr std::uint32_t kExponentMask = 0x7f800000U;
  constexpr std::uint32_t kMantissaMask = 0x007fffffU;
  const bool sign = (word & kSignBit) != 0U;
  const std::uint32_t exponent_field = (word & kExponentMask) >> 23U;
  const std::uint32_t fraction = word & kMantissaMask;
  if (exponent_field == 0U) {
    if (fraction == 0U) return {sign, true, 0, 0U};
    std::int32_t exponent = -126;
    std::uint32_t mantissa = fraction;
    while ((mantissa & (1U << 23U)) == 0U) {
      mantissa <<= 1U;
      --exponent;
    }
    return {sign, false, exponent, mantissa};
  }
  return {sign, false, static_cast<std::int32_t>(exponent_field) - 127,
          fraction | (1U << 23U)};
}

// Shifts `value` right by `shift` bits, folding every bit shifted out into
// bit0 (sticky) rather than discarding it -- the standard technique that
// lets a fixed low-bit window (here: bit2=guard, bit1=round, bit0=sticky)
// carry enough information to round correctly regardless of how far the
// value had to travel to align.
[[nodiscard]] constexpr std::uint64_t shift_right_sticky(
    std::uint64_t value, const std::uint32_t shift) noexcept {
  if (shift == 0U) return value;
  if (shift >= 64U) return value != 0U ? 1ULL : 0ULL;
  const std::uint64_t lost_mask = (1ULL << shift) - 1ULL;
  const std::uint64_t lost = value & lost_mask;
  value >>= shift;
  if (lost != 0U) value |= 1ULL;
  return value;
}

// The shared result path for every arithmetic op: normalizes a
// pre-normalized-at-bit26 significand (`sig`, with bits [2:0] holding
// guard/round/sticky per shift_right_sticky's convention) at unbiased
// exponent `exponent`, rounds per `rm`, denormalizes into subnormal range on
// underflow (gradual underflow, corpus-proven for MUL: 1.1754944e-38 * 0.5 =
// 5.87747e-39 with FS=0), and flushes a subnormal RESULT to a signed zero
// when `flush_subnormal_to_zero` is set (FCR31.FS, corpus-proven same row
// under FS=1 -> 0). Applying flush-to-zero and the RM-aware rounding from a
// single shared routine to every op (not just MUL, the only one the corpus
// exercises this path for) is the one generalization in this file, matching
// the plan's single-mechanism rule for RM (see the interpreter case
// comment). `sig` may be exactly zero, meaning an exact zero result; the
// caller is responsible for computing the correctly-signed zero result
// (add/sub's cancellation and IEEE round-mode-dependent sign rule; mul/div's
// XOR-of-operand-signs rule) and must not route it through this function.
[[nodiscard]] constexpr ArithResult round_and_pack(
    const bool sign, std::int32_t exponent, std::uint64_t sig,
    const RoundingMode rm, const bool flush_subnormal_to_zero) noexcept {
  constexpr std::uint64_t kImplicitBit = 1ULL << 26U;
  // Left-normalize: sig is guaranteed nonzero and < 2^27 by every caller
  // below, so this terminates within ~26 iterations.
  while ((sig & kImplicitBit) == 0U) {
    sig <<= 1U;
    --exponent;
  }
  // Gradual underflow: denormalize into the subnormal range (unbiased
  // exponent pinned at -126), folding every bit shifted out as sticky.
  if (exponent < -126) {
    const std::int64_t shift_amount = -126 - static_cast<std::int64_t>(exponent);
    const auto shift = shift_amount >= 64 ? 64U : static_cast<std::uint32_t>(shift_amount);
    sig = shift_right_sticky(sig, shift);
    exponent = -126;
  }

  const std::uint64_t discard = sig & 0x7ULL;
  sig >>= 3U;
  bool round_up = false;
  switch (rm) {
    case RoundingMode::kRoundToZero:
      round_up = false;
      break;
    case RoundingMode::kRoundUp:
      round_up = !sign && discard != 0U;  // toward +infinity: only positive magnitudes grow.
      break;
    case RoundingMode::kRoundDown:
      round_up = sign && discard != 0U;  // toward -infinity: only negative magnitudes grow.
      break;
    case RoundingMode::kRoundNearestEven:
    default:
      if (discard > 4U) {
        round_up = true;
      } else if (discard < 4U) {
        round_up = false;
      } else {
        round_up = (sig & 1ULL) != 0U;  // exact tie: round to even.
      }
      break;
  }
  if (round_up) ++sig;

  // A mantissa overflowing 24 bits (carried into bit24) shifts back down and
  // bumps the exponent. This applies at exponent -126 too: a NORMAL result at
  // -126 (exponent field 1) with an all-ones mantissa can round up across the
  // power-of-two boundary to 2^-125 (e.g. MUL.S 0x00fffffe * 0x3f800001), and
  // skipping the renormalization there mis-encoded that result as a signed
  // zero. The denormalized (subnormal) path cannot reach bit24 -- after
  // shift_right_sticky and the >>3 the significand is at most 2^23, so a
  // round-up tops out at exactly bit23, the smallest normal, which the
  // exponent_field computation below already encodes correctly.
  if ((sig & (1ULL << 24U)) != 0U) {
    sig >>= 1U;
    ++exponent;
  }

  const std::int32_t exponent_field = exponent + 127;
  if (exponent_field >= 0xff) {
    return {true, 0U};
  }

  const auto fraction = static_cast<std::uint32_t>(sig & 0x007fffffULL);
  const bool has_implicit_bit = (sig & (1ULL << 23U)) != 0U;
  const std::uint32_t exponent_bits =
      has_implicit_bit ? (static_cast<std::uint32_t>(exponent_field) << 23U) : 0U;
  std::uint32_t word = (sign ? 0x80000000U : 0U) | exponent_bits | fraction;
  if (flush_subnormal_to_zero && !has_implicit_bit && fraction != 0U) {
    word = sign ? 0x80000000U : 0U;
  }
  return {false, word};
}

}  // namespace detail

// ADD.S: bit-exact IEEE-754 single add. Callers must gate with gate_add
// first; (inf, finite) and (finite, inf) execute here and are
// corpus-covered (fpu.expected: e.g. 1.0 + inf => inf).
[[nodiscard]] constexpr ArithResult add_s(const std::uint32_t left,
                                          const std::uint32_t right,
                                          const RoundingMode rm,
                                          const bool flush_subnormal_to_zero) noexcept {
  if (is_inf_word(left)) return {false, left};
  if (is_inf_word(right)) return {false, right};
  const auto a = detail::unpack(left);
  const auto b = detail::unpack(right);
  if (a.is_zero && b.is_zero) {
    bool result_sign = false;
    if (a.sign == b.sign) {
      result_sign = a.sign;
    } else {
      // x + -x: IEEE-754 signed-zero rule -- +0 under RN/RZ/RUP, -0 under
      // RDOWN (fpu.expected: 1.0 + -1.0 => 0.000000 under the default RM).
      result_sign = rm == RoundingMode::kRoundDown;
    }
    return {false, result_sign ? 0x80000000U : 0U};
  }
  if (a.is_zero) return {false, right};
  if (b.is_zero) return {false, left};

  auto hi = a;
  auto lo = b;
  if (hi.exponent < lo.exponent) {
    const auto tmp = hi;
    hi = lo;
    lo = tmp;
  }
  const auto shift = static_cast<std::uint32_t>(hi.exponent - lo.exponent);
  std::uint64_t hi_sig = static_cast<std::uint64_t>(hi.mantissa) << 3U;
  std::uint64_t lo_sig = detail::shift_right_sticky(
      static_cast<std::uint64_t>(lo.mantissa) << 3U, shift);

  if (hi.sign == lo.sign) {
    std::uint64_t sum = hi_sig + lo_sig;
    auto exponent = hi.exponent;
    if (sum >= (1ULL << 27U)) {
      const std::uint64_t lost = sum & 1ULL;
      sum >>= 1U;
      if (lost != 0U) sum |= 1ULL;
      ++exponent;
    }
    return detail::round_and_pack(hi.sign, exponent, sum, rm,
                                  flush_subnormal_to_zero);
  }
  std::uint64_t diff = 0U;
  bool result_sign = false;
  if (hi_sig >= lo_sig) {
    diff = hi_sig - lo_sig;
    result_sign = hi.sign;
  } else {
    diff = lo_sig - hi_sig;
    result_sign = lo.sign;
  }
  if (diff == 0U) {
    // Exact cancellation: same signed-zero rule as the (0,0) case above.
    const bool zero_sign = rm == RoundingMode::kRoundDown;
    return {false, zero_sign ? 0x80000000U : 0U};
  }
  return detail::round_and_pack(result_sign, hi.exponent, diff, rm,
                                flush_subnormal_to_zero);
}

// SUB.S: sub_s(a, b) == add_s(a, neg(b)) -- the exact corpus semantics, since
// NEG.S is a pure sign flip (fpu_math.hpp's neg_s) and fpu.c computes sub
// over the identical cross-product used for add (runOperands("sub",
// op_sub), the same areOperandsOkay gate). Callers must gate with gate_sub
// (identical to gate_add) first.
[[nodiscard]] constexpr ArithResult sub_s(const std::uint32_t left,
                                          const std::uint32_t right,
                                          const RoundingMode rm,
                                          const bool flush_subnormal_to_zero) noexcept {
  return add_s(left, neg_s(right), rm, flush_subnormal_to_zero);
}

// MUL.S: bit-exact IEEE-754 single multiply. Callers must gate with gate_mul
// first; one-sided infinity (inf * finite-nonzero) executes here and is
// corpus-covered (fpu.expected: 1.0 * inf => inf).
[[nodiscard]] constexpr ArithResult mul_s(const std::uint32_t left,
                                          const std::uint32_t right,
                                          const RoundingMode rm,
                                          const bool flush_subnormal_to_zero) noexcept {
  constexpr std::uint32_t kSignBit = 0x80000000U;
  const bool result_sign = ((left ^ right) & kSignBit) != 0U;
  if (is_inf_word(left) || is_inf_word(right)) {
    return {false, result_sign ? 0xff800000U : 0x7f800000U};
  }
  const auto a = detail::unpack(left);
  const auto b = detail::unpack(right);
  if (a.is_zero || b.is_zero) {
    return {false, result_sign ? 0x80000000U : 0U};
  }
  // Both mantissas are 24-bit ([2^23, 2^24)), so the product occupies
  // exactly 46 or 47 bits (topmost bit index 46 or 47), never more.
  const std::uint64_t product =
      static_cast<std::uint64_t>(a.mantissa) * static_cast<std::uint64_t>(b.mantissa);
  const bool wide = (product & (1ULL << 47U)) != 0U;
  const std::uint32_t top_bit = wide ? 47U : 46U;
  const auto shift = top_bit - 26U;
  const std::uint64_t sig = detail::shift_right_sticky(product, shift);
  const std::int32_t exponent = a.exponent + b.exponent + (wide ? 1 : 0);
  return detail::round_and_pack(result_sign, exponent, sig, rm,
                                flush_subnormal_to_zero);
}

// DIV.S: bit-exact IEEE-754 single divide (long division of the 24-bit
// mantissas, widened by 27 bits so the integer quotient carries enough
// precision for correct GRS rounding; the division remainder becomes the
// sticky bit). Callers must gate with gate_div first; x/inf executes here
// and is corpus-covered (fpu.expected: 1.0 / inf => 0.000000).
[[nodiscard]] constexpr ArithResult div_s(const std::uint32_t dividend,
                                          const std::uint32_t divisor,
                                          const RoundingMode rm,
                                          const bool flush_subnormal_to_zero) noexcept {
  constexpr std::uint32_t kSignBit = 0x80000000U;
  const bool result_sign = ((dividend ^ divisor) & kSignBit) != 0U;
  if (is_inf_word(divisor)) {
    // Dividend cannot also be infinite here (gate_div excludes inf/inf).
    return {false, result_sign ? 0x80000000U : 0U};
  }
  if (is_inf_word(dividend)) {
    return {false, result_sign ? 0xff800000U : 0x7f800000U};
  }
  const auto a = detail::unpack(dividend);
  const auto b = detail::unpack(divisor);
  if (a.is_zero) {
    // Divisor cannot also be zero here (gate_div excludes divisor == 0).
    return {false, result_sign ? 0x80000000U : 0U};
  }
  constexpr std::uint32_t kWidenBits = 27U;
  const std::uint64_t numerator = static_cast<std::uint64_t>(a.mantissa) << kWidenBits;
  const std::uint64_t denominator = static_cast<std::uint64_t>(b.mantissa);
  std::uint64_t quotient = numerator / denominator;
  const bool division_sticky = (numerator % denominator) != 0U;
  // numerator/denominator in [2^26, 2^28): quotient's top bit is 26 or 27.
  const bool wide = (quotient & (1ULL << 27U)) != 0U;
  const auto shift = wide ? 1U : 0U;
  std::uint64_t sig = detail::shift_right_sticky(quotient, shift);
  if (division_sticky) sig |= 1ULL;
  const std::int32_t exponent =
      static_cast<std::int32_t>(shift) + a.exponent - b.exponent - static_cast<std::int32_t>(kWidenBits) + 26;
  return detail::round_and_pack(result_sign, exponent, sig, rm,
                                flush_subnormal_to_zero);
}

// SQRT.S: integer digit-by-digit (binary restoring) square root on the
// mantissa. Only ever called for strictly-positive finite operands (see
// gate_sqrt) or +infinity (corpus-covered: sqrt(inf) => inf; fpu.c's
// isOperandOkay does not skip +infinity, only a1 <= 0).
[[nodiscard]] constexpr ArithResult sqrt_s(const std::uint32_t operand,
                                           const RoundingMode rm,
                                           const bool flush_subnormal_to_zero) noexcept {
  if (is_inf_word(operand)) return {false, operand};
  const auto a = detail::unpack(operand);
  // a.is_zero is excluded by gate_sqrt; a.sign is always false (gate_sqrt
  // rejects the sign bit set).

  // value = mantissa * 2^(exponent - 23). Rewrite so the power of two is
  // even, doubling the mantissa (into [2^24, 2^25)) when the exponent-23
  // offset is odd, so sqrt(mantissa_component * 2^even) = sqrt(mantissa_
  // component) * 2^(even/2) is exact bookkeeping.
  const std::int32_t raw_exponent = a.exponent - 23;
  const bool odd = (raw_exponent & 1) != 0;
  const std::uint64_t radicand = odd ? (static_cast<std::uint64_t>(a.mantissa) << 1U)
                                     : static_cast<std::uint64_t>(a.mantissa);
  const std::int32_t even_exponent = odd ? raw_exponent - 1 : raw_exponent;

  // Widen by 2*kExtraBits (an even count, so it never disturbs even_exponent
  // parity) before taking the integer square root, so the root carries
  // kExtraBits of fractional precision beyond radicand's own ~12-13 bit
  // square root. radicand < 2^25, so radicand << (2*19) < 2^63, safely within
  // uint64_t.
  constexpr std::uint32_t kExtraBits = 19U;
  const std::uint64_t widened = radicand << (2U * kExtraBits);
  // Binary (base-4-digit) restoring square root: classic bit-by-bit integer
  // sqrt, starting at the highest power of four not exceeding the input.
  std::uint64_t bit = 1ULL << 62U;
  while (bit > widened) bit >>= 2U;
  std::uint64_t root = 0U;
  std::uint64_t remainder = widened;
  while (bit != 0U) {
    const std::uint64_t trial = root + bit;
    if (remainder >= trial) {
      remainder -= trial;
      root = (root >> 1U) + bit;
    } else {
      root >>= 1U;
    }
    bit >>= 2U;
  }
  // root == floor(sqrt(widened)); root's bit-length is either 31 or 32
  // (since widened in [2^61, 2^63)), so shift down to the canonical 27-bit
  // (bit26-normalized) window used by round_and_pack, folding the shifted
  // bits and the isqrt remainder together as sticky.
  const bool wide = (root & (1ULL << 31U)) != 0U;
  const std::uint32_t top_bit = wide ? 31U : 30U;
  const auto shift = top_bit - 26U;
  std::uint64_t sig = detail::shift_right_sticky(root, shift);
  if (remainder != 0U) sig |= 1ULL;
  const std::int32_t exponent =
      static_cast<std::int32_t>(shift) + (even_exponent / 2) - static_cast<std::int32_t>(kExtraBits) + 26;
  return detail::round_and_pack(a.sign, exponent, sig, rm,
                                flush_subnormal_to_zero);
}

}  // namespace psprecomp::cpu::fpu
