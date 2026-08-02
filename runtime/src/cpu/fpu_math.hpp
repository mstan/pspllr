#pragma once

#include <cstdint>

// Bit-faithful scalar COP1 arithmetic helpers. Every function here operates
// on the raw 32-bit FPR encoding, never on a host `float`: PSP hardware FPU
// results are represented as bit patterns pinned by the hardware-derived
// corpus (refs/pspautotests/tests/cpu/fpu/fpu.expected), not by whatever a
// host FPU happens to compute for a corresponding value. Populated so far:
// the sign-bit family (ABS.S/NEG.S), the C.cond.S compare primitive, and the
// W.S/S.W conversion family (TRUNC.W.S/CEIL.W.S/FLOOR.W.S/CVT.W.S/CVT.S.W).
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

}  // namespace psprecomp::cpu::fpu
