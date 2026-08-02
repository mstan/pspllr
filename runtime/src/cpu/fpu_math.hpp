#pragma once

#include <cstdint>

// Bit-faithful scalar COP1 arithmetic helpers. Every function here operates
// on the raw 32-bit FPR encoding, never on a host `float`: PSP hardware FPU
// results are represented as bit patterns pinned by the hardware-derived
// corpus (refs/pspautotests/tests/cpu/fpu/fpu.expected), not by whatever a
// host FPU happens to compute for a corresponding value. Populated so far:
// the sign-bit family (ABS.S/NEG.S) and the C.cond.S compare primitive.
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

}  // namespace psprecomp::cpu::fpu
