# Narrow C emitter spike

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
