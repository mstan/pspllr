# FPU and VFPU contract

Main Allegrex owns COP1 and VFPU; ME owns COP1 but no VFPU. Scalar guest math is
bit-faithful and never compiled with fast-math assumptions.

FCSR rounding, flags, NaN, signed zero, denormal/flush behavior, and runtime
rounding-mode changes are explicit state. Host floating-point defaults do not
define guest results.

The current COP1 floor also executes `MOV.S` as a raw 32-bit FPR copy on both
Main and ME. It checks Status.CU1 before effects and never sends the payload
through a host floating-point value. A narrow hardware-pinned Main-core
control floor reads FCR0, FCR25-28, and
FCR31, ignores writes to read-only FCR0, and executes `BC1F/T/FL/TL` from
FCR31.FCC0. FCR31 writes and arithmetic remain fail-closed until the
write-before-floating-point-exception path is present.

The decoder recognizes the exact scalar COP1 forms observed in the locked
corpus: `ADD.S`/`SUB.S`/`MUL.S`/`DIV.S`, the observed unary and conversion
forms, and all sixteen FCC0 `C.cond.S` comparisons. These rows are shared by
Main and ME and are `recognized_unimplemented`; their exact identity does not
authorize host floating-point execution or imply FCSR behavior.

VFPU registers, control registers, and `vpfxs`, `vpfxt`, and `vpfxd` prefix
state are architected at every instruction boundary. An interrupt may occur
between a prefix producer and consumer. Folding a prefix is legal only within a
single proven block with no intervening branch, exception, debug, or cosim
boundary. Uneaten prefixes remain in CPU state at block exit.

The current interpreter floor implements the first raw transport boundary:
128 uninterpreted scalar words, main-only `MFV`/`MTV`, `LVS`/`SVS`, and aligned
`LVQ`/`SVQ`. Quad row and column names are overlapping views over that storage.
Quad memory access preflights all 16 bytes before architectural commit, and
Status.CU2 rejection precedes address and alignment effects. VFPU controls and
prefix consumption remain fail-closed rather than being approximated. Reset VPR
storage carries explicit validity: guest loads and MTV initialize it, while
MFV/SVS/SVQ reads of an uninitialized scalar fail closed instead of turning
C++ zero-initialization into an undocumented PSP reset value. `VWB.Q` is
decoded separately from SVQ but remains recognized-unimplemented until its
write-buffer/cache behavior is proven. `LVL.Q`/`LVR.Q`/`SVL.Q`/`SVR.Q` are also
decoded separately and now execute for word-aligned effective addresses:
row/column lane mapping is transcribed from local hardware-produced
pspautotests evidence, and the partial transfer runs through a preflighted
atomic masked-quad memory capability so a rejected or faulting transaction
cannot partially commit register or memory effects. Loads write their selected
VPRs only after the masked memory transaction succeeds; stores read and
validate only the selected VPR aliases, and an undefined selected store
operand fails closed as `UnpredictableInstruction` before any memory access.
Byte-misaligned effective addresses and rejected or faulting masked
transactions remain fail-closed as `UnimplementedInstruction` rather than
inventing an AdEL/AdES path — precise PSP exception and partial-commit
behavior on a later-word fault is still unproven.

The declarative decoder nevertheless recognizes the exact operator, matrix,
conversion, immediate, and control-move families present in the locked
pspautotests corpus. Those rows are Main-only
`recognized_unimplemented`; recognition records identity and provenance but
does not authorize execution or imply numerical behavior.

Per-thread lazy VFPU ownership and context save/restore are guest kernel
behavior. Initial matrix contents are not assumed defined. Transcendental
helpers and undefined masks are versioned from hardware-derived vectors;
emulator tables are evidence rather than final authority. Scalar-correct C is
the baseline, and host SIMD lowering requires later cosim admission.

`HARDWARE_ORACLE.md` owns `HW-FPU-001`, `HW-VFPU-001`, `HW-VFPU-002`, and
`HW-VFPU-003` for FCR31,
arithmetic edge cases, VFPU control/prefix behavior, `VWB.Q`, and late-fault
partial quad commit. Until
the user's PSP-1000 is prepared, only the listed uncovered or disputed
semantics stay gated while raw transport, state plumbing, decoder coverage,
and probe construction continue.
