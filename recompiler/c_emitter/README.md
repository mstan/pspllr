# Narrow C emitter checkpoints

This component proves that the shared Main Allegrex decoder can produce
deterministic C for the six-instruction framebuffer loop. It admits only
`SW`, `ADDIU`, and `BNE` followed by the canonical zero-word delay-slot NOP.
Decode, executable-readiness, canonical-encoding, closed-target, and
control-in-delay-slot checks all reject before any C source is returned.

Generated C is written beneath the build directory and uses only the hardened
compiled-runtime C ABI over the authoritative `CpuState` and `MachineMemory`.
It contains artifact-owned descriptors for the main block plus taken and
fallthrough delay resumption. Empty provenance strings and epoch zero are
fixture-only artifact identity for this synthetic program, not a general
code-generation policy. The main function retires `BNE`, attempts the NOP at
the next guarded instruction boundary, and returns to dispatch after the delay
slot rather than following a backward edge inside the host function.

The focused differential test compares authoritative GPR, PC/delay, timing,
and complete VRAM state with the interpreter. Budget or event exits at the
internal `SW`/`ADDIU` PCs deliberately fall back to the interpreter. A budget
exit immediately before the NOP resumes through one of the exact static delay
descriptors; a normal entry at that NOP PC is rejected.

This spike does not provide general block discovery/registration, nonempty
artifact identity, precise guest exception entry, general delay slots, or the
final emitted memory fast path. Those boundaries remain required before this
can be claimed as general M1 coverage.

The first real-program extension emits one ordinary Main call block with exact
nonempty identity. It admits a canonically decoded linear body of `ADDIU`,
`SW`, and `ADDU`, followed by exactly one terminal direct `JAL` and its
zero-word NOP delay slot. The link write, delayed transfer, delay instruction,
and block exit all use the same compiled-runtime ABI above; generated C never
calls another generated host function directly. The first consumer is the
eight-word hash-pinned `cpu_branch.prx` test-main block, prepared and registered
by DEV_ORACLE test infrastructure. This remains a deliberately narrow
instruction/control topology, not a general basic-block emitter.

The second real-program consumer is the exact 11-word `test_jal` entry prefix
at `[0x08804340,0x0880436c)`. The narrow topology adds one canonical scalar
`LW` in the linear body and one linear `ADDIU` as the terminal JAL delay slot.
`LW` uses the combined runtime load-and-retire operation exactly once; the
delay slot is fetched and guarded normally, then overwrites `ra` before block
leave. Other loads, other delay instructions, early control, missing or extra
words, and noncanonical encodings reject atomically. This is not general call,
load, delay-slot, or whole-function lowering.

The third exact consumer, `[0x08804378,0x08804398)`, adds canonical `LUI` to
the linear body and uses the already supported scalar `ADDU` form as the JAL
delay instruction. LUI writes its decoded 16-bit immediate shifted into the
high half through the normal staged GPR ABI; it is not routed through the ADDU
fallback. This admits the relocation-pinned output-call setup only. Other
immediate operations and delay-slot forms remain rejected.
