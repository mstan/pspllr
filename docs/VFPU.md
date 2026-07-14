# FPU and VFPU contract

Main Allegrex owns COP1 and VFPU; ME owns COP1 but no VFPU. Scalar guest math is
bit-faithful and never compiled with fast-math assumptions.

FCSR rounding, flags, NaN, signed zero, denormal/flush behavior, and runtime
rounding-mode changes are explicit state. Host floating-point defaults do not
define guest results.

VFPU registers, control registers, and `vpfxs`, `vpfxt`, and `vpfxd` prefix
state are architected at every instruction boundary. An interrupt may occur
between a prefix producer and consumer. Folding a prefix is legal only within a
single proven block with no intervening branch, exception, debug, or cosim
boundary. Uneaten prefixes remain in CPU state at block exit.

Per-thread lazy VFPU ownership and context save/restore are guest kernel
behavior. Initial matrix contents are not assumed defined. Transcendental
helpers and undefined masks are versioned from hardware-derived vectors;
emulator tables are evidence rather than final authority. Scalar-correct C is
the baseline, and host SIMD lowering requires later cosim admission.
