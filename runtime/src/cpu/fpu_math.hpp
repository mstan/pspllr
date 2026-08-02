#pragma once

#include <cstdint>

// Bit-faithful scalar COP1 arithmetic helpers. Every function here operates
// on the raw 32-bit FPR encoding, never on a host `float`: PSP hardware FPU
// results are represented as bit patterns pinned by the hardware-derived
// corpus (refs/pspautotests/tests/cpu/fpu/fpu.expected), not by whatever a
// host FPU happens to compute for a corresponding value. This is the start
// of that layer; only the sign-bit family (ABS.S/NEG.S) is populated so far.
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

}  // namespace psprecomp::cpu::fpu
