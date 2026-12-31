// SPDX-License-Identifier: GPL-3.0-only
// PspllrFloat.h against the PSP's recorded results (hrydgard/pspautotests cpu/fpu/fpu_nan,
// cpu/fpu/roundmode, cpu/vfpu/nan_gen). Both operand orders run, so a compiler that swaps
// operands is caught. Prints every row that differs.
#include <cstdio>
#include "Core/MIPS/PspllrFloat.h"

static int failures;
static float F(u32 bits) { float f; std::memcpy(&f, &bits, 4); return f; }
static void Check(const char *name, u32 a, u32 b, float value, u32 expected) {
    const u32 got = PspllrFloat::Bits(value);
    if (got != expected) { ++failures; std::printf("%s %08x %08x: %08x, recorded %08x\n", name, a, b, got, expected); }
}

struct Row { u32 a, b, add, sub, mul, div; };
static const Row rows[] = {
    // fpu_nan: made from scratch.
    {0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x7fc00000},
    {0x80000000, 0x00000000, 0x00000000, 0x80000000, 0x80000000, 0x7fc00000},
    {0x7f800000, 0x7f800000, 0x7f800000, 0x7fc00000, 0x7f800000, 0x7fc00000},
    {0xff800000, 0x7f800000, 0x7fc00000, 0xff800000, 0xff800000, 0x7fc00000},
    {0x7f800000, 0x00000000, 0x7f800000, 0x7f800000, 0x7fc00000, 0x7f800000},
    {0x00000000, 0xff800000, 0xff800000, 0x7f800000, 0x7fc00000, 0x80000000},
    // roundmode: passed on from an operand.
    {0x7fc00000, 0x3f800000, 0x7fc00000, 0x7fc00000, 0x7fc00000, 0x7fc00000},
    {0xffc00000, 0x3f800000, 0xffc00000, 0xffc00000, 0xffc00000, 0xffc00000},
    {0x7f800001, 0x3f800000, 0x7fc00001, 0x7fc00001, 0x7fc00001, 0x7fc00001},
    {0x3f800000, 0x7fc00000, 0x7fc00000, 0x7fc00000, 0x7fc00000, 0x7fc00000},
    {0x3f800000, 0xffc00000, 0xffc00000, 0xffc00000, 0xffc00000, 0xffc00000},
    {0x7fc00000, 0xffc00000, 0x7fc00000, 0x7fc00000, 0x7fc00000, 0x7fc00000},
    {0x3f800000, 0x40400000, 0x40800000, 0xc0000000, 0x40400000, 0x3eaaaaab},
    // Not recorded, the rule's own answer (HW-FPU-004): the first of two NaN operands.
    {0xffc00000, 0x7fc00000, 0xffc00000, 0xffc00000, 0xffc00000, 0xffc00000},
    {0xffffffff, 0x7fffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff},
};
static const u32 roots[][2] = {
    {0x3f800000, 0x3f800000}, {0xbf800000, 0x7fc00000}, {0xff800000, 0x7fc00000}, {0x7f800000, 0x7f800000},
    {0x7fc00000, 0x7fc00000}, {0xffc00000, 0xffc00000}, {0x7f800001, 0x7fc00001},
};
// nan_gen: s, t, vadd, vsub, vmul, vdiv.
static const Row vectors[] = {
    {0x7f800000, 0xff800000, 0x7f800001, 0x7f800000, 0xff800000, 0xff800001},
    {0x80000000, 0x7f800000, 0x7f800000, 0xff800000, 0xff800001, 0x80000000},
    {0x7f800001, 0x3f800000, 0x7f800001, 0x7f800001, 0x7f800001, 0x7f800001},
    {0xff812345, 0x3f800000, 0x7f800001, 0x7f800001, 0xff800001, 0xff800001},
    {0x3f800000, 0xffe12345, 0x7f800001, 0x7f800001, 0xff800001, 0xff800001},
    {0xffe12345, 0x7fc00000, 0x7f800001, 0x7f800001, 0xff800001, 0xff800001},
    {0xff812345, 0x7f800000, 0x7f800001, 0x7f800001, 0xff800001, 0xff800001},
    {0xffe12345, 0xff800000, 0x7f800001, 0x7f800001, 0x7f800001, 0x7f800001},
    {0x7fc54321, 0x80000000, 0x7f800001, 0x7f800001, 0xff800001, 0xff800001},
};

int main() {
    using namespace PspllrFloat;
    for (const Row &r : rows) {
        const volatile float a = F(r.a), b = F(r.b);
        Check("add", r.a, r.b, Add(a, b), r.add); Check("sub", r.a, r.b, Sub(a, b), r.sub);
        Check("mul", r.a, r.b, Mul(a, b), r.mul); Check("div", r.a, r.b, Div(a, b), r.div);
    }
    for (const auto &r : roots) { const volatile float a = F(r[0]); Check("sqrt", r[0], 0, Sqrt(a), r[1]); }
    for (const Row &r : vectors) {
        const volatile float a = F(r.a), b = F(r.b);
        u32 lane;
        auto vector = [&](const char *name, u32 expected) {
            if (lane != expected) { ++failures; std::printf("%s %08x %08x: %08x, recorded %08x\n", name, r.a, r.b, lane, expected); }
        };
        float d;
        VectorSum(&d, a + b); std::memcpy(&lane, &d, 4); vector("vadd", r.add);
        VectorSum(&d, a - b); std::memcpy(&lane, &d, 4); vector("vsub", r.sub);
        VectorProduct(&d, a * b, a, b); std::memcpy(&lane, &d, 4); vector("vmul", r.mul);
        VectorProduct(&d, a / b, a, b); std::memcpy(&lane, &d, 4); vector("vdiv", r.div);
    }
    if (!failures) std::puts("ok");
    return failures != 0;
}
