// SPDX-License-Identifier: GPL-3.0-only
// The NaN results of the Allegrex FPU and VFPU, for the generated code and the interpreter.
// A host's own choice cannot be used: x86 makes a negative NaN from scratch, and a compiler that
// swaps the operands of a sum or product also swaps which of two NaN operands comes through.
// Recorded on a PSP by hrydgard/pspautotests: cpu/fpu/fpu_nan and cpu/fpu/roundmode for the FPU,
// cpu/vfpu/nan_gen and cpu/vfpu/specials for the VFPU. Only results that are NaN take a slow path.
#pragma once
#include <cmath>
#include <cstring>
#include "Common/CommonTypes.h"

#if defined(__GNUC__) || defined(__clang__)
#define PSPLLR_RARE __attribute__((cold, noinline))
#elif defined(_MSC_VER)
#define PSPLLR_RARE __declspec(noinline)
#else
#define PSPLLR_RARE
#endif

namespace PspllrFloat {

inline u32 Bits(float value) { u32 bits; std::memcpy(&bits, &value, 4); return bits; }
inline bool IsNan(u32 bits) { return (bits & 0x7fffffffu) > 0x7f800000u; }

// FPU: the first NaN operand, made quiet; without one, the positive default NaN.
// For two NaN operands the recordings have one order only: HW-FPU-004.
PSPLLR_RARE inline float Nan(float first, float second) {
    const u32 a = Bits(first), b = Bits(second);
    const u32 bits = IsNan(a) ? a | 0x00400000u : IsNan(b) ? b | 0x00400000u : 0x7fc00000u;
    float result;
    std::memcpy(&result, &bits, 4);
    return result;
}
inline float Add(float a, float b) { const float r = a + b; return r == r ? r : Nan(a, b); }
inline float Sub(float a, float b) { const float r = a - b; return r == r ? r : Nan(a, b); }
inline float Mul(float a, float b) { const float r = a * b; return r == r ? r : Nan(a, b); }
inline float Div(float a, float b) { const float r = a / b; return r == r ? r : Nan(a, b); }
inline float Sqrt(float a) { const float r = std::sqrt(a); return r == r ? r : Nan(a, a); }

// VFPU: every NaN result is 7f800001. A product or quotient gives it the sign of its operands'
// signs together, a sum is always positive. It is stored as bits, since a host may quieten it.
PSPLLR_RARE inline void VectorNan(float *lane, u32 sign) {
    const u32 bits = (sign & 0x80000000u) | 0x7f800001u;
    std::memcpy(lane, &bits, 4);
}
inline void VectorSum(float *lane, float sum) { if (sum == sum) *lane = sum; else VectorNan(lane, 0); }
inline void VectorProduct(float *lane, float result, float a, float b) {
    if (result == result) *lane = result; else VectorNan(lane, Bits(a) ^ Bits(b));
}

}  // namespace PspllrFloat
