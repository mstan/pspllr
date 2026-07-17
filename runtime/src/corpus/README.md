# Harness-assisted corpus execution

This directory is a `DEV_ORACLE`, never a shipping runtime dependency. It
executes hash-pinned test bodies through the authoritative `PrxImage`,
`MemoryAdapter`, `MachineMemory`, `CpuState`, interpreter, and scheduler. It
does not patch import stubs or model PSP kernel services.

The first lane pins `pspautotests/cpu/lsu/lsu.prx` by SHA-256, checks
instruction-visible fingerprints after relocation, and enters its stripped
test-main at relative address `0x1a3c`. Two statically linked formatter entries
are typed semihost transcript boundaries: the exact `printf` entry accepts
only literals and at most four `%08X` words using this artifact's PSP EABI, and
the exact `putchar` entry accepts only LF. Any other format, character, import,
fault, instruction-budget exit, or changed artifact fails closed.

The return sentinel is aligned and outside every installed segment, import,
and semihost boundary. Imports win boundary classification. Semihost entry and
return states require coherent PC/next-PC/delay state and an aligned,
instruction-visible guest return address. Transcript bytes are staged per call
and published only after the complete format or character call validates. The
locked lane retires exactly 2,557 guest instructions: that exact budget and any
larger budget recognize completion, while 2,556 stops at the budget frontier.

The resolved test-main control-flow closure reaches an aligned return sentinel
without an ISA rejection. This is CPU/memory execution evidence, not full PRX
execution: startup, threads, imports, kernel behavior, and the rest of `.text`
do not run. In particular, gated MFIC/MTIC words elsewhere in this PRX are not
reachable from the lane and receive no coverage from it.

The pinned PRX emits 1,836 transcript bytes. Its paired 1,835-byte
`lsu.expected` is an exact prefix, followed by one additional LF from the
twelfth separator call; the capture contains eleven separators. The test
preserves and asserts this raw mismatch. It does not trim output or call the
result an M0 corpus pass. M0 remains open until authoritative full corpus
execution—including firmware and kernel paths—matches the hardware-derived
oracles.
