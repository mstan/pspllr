# Harness-assisted corpus execution

This directory is a `DEV_ORACLE`, never a shipping runtime dependency. It
executes hash-pinned test bodies through the authoritative `PrxImage`,
`MemoryAdapter`, `MachineMemory`, `CpuState`, interpreter, and scheduler. It
does not patch import stubs or model PSP kernel services. Callers select an
exact canonical ID from a compiled immutable fixture registry; they cannot
supply addresses, fingerprints, or formatter policy. File size is checked
against a 4 MiB ceiling and the registered size before allocation, then raw
SHA-256, full canonical post-relocation image SHA-256, and instruction-visible
fingerprints establish identity.

The same private preflight supplies a fixed preparation seam for the first
compiled `cpu_branch` block. Callers provide only the artifact path: they
cannot choose an ID, address, extent, words, or provenance. Preparation
returns the sealed memory and initial Main/ME states plus exactly eight
post-relocation words spanning `0x0880463c..0x0880465c`. The final pair is the
relocated `JAL 0x08804340` (`0x0e2010d0`) and its architectural NOP delay
slot. Both registered fixtures pin their complete canonical relocated-image
digest; the branch preparation additionally pins all eight block words. This
is DEV_ORACLE input to generated-code tests, not a shipping corpus dependency.

That same caller-parameter-free preparation also returns the exact second
compiled prefix at `0x08804340..0x0880436c`: 11 post-relocation words from the
`test_jal` entry through its non-NOP delay slot. Both word vectors are checked
against the unattached relocated image before either is exposed, then checked
again through live sealed memory. They share one artifact identity and
provenance; the second projection is not a complete callee or function.

A third atomic projection pins the eight relocated words at
`0x08804378..0x08804398`. It covers the `test_jal` continuation through the
delay slot of its first output call. Preparation validates all three vectors
before exposing any of them; failure leaves every public range and word vector
empty. The output target itself is a boundary and is not included in the
projection.

The prepared value privately retains a sealed first-output authority owning
the actual loaded image/import topology, machine-memory installation,
descriptor, provenance, live output fingerprint, first format address, exact
24-byte extent, and resume PC. Its move-stable instruction boundary must be
observed at the coherent first call frontier before one-shot service is
allowed. Successful service commits only the 24-byte transcript formatted from
the pinned format and live arguments plus `v0` and PC/delay return state,
retires no guest instruction, and rejects stale identity, mutated code or
format data, altered call state, and duplicate service. Callers cannot supply
an alternate format or transcript policy.
Rejected validation preserves CPU and transcript state; instruction/data reads
may still update architecturally modeled cache metadata.

The first lane pins `pspautotests/cpu/lsu/lsu.prx` and enters its stripped
test-main at relative address `0x1a3c`. Its exact 48 format-string addresses
and NUL-inclusive bytes admit one or four uppercase `%08X` register arguments;
the exact internal `putchar` entry admits only LF. The second lane pins
`cpu_alu/cpu_branch.prx`, enters relative address `0x063c`, and admits only its
nine exact single-argument lowercase `%08x` strings at the one internal
formatter boundary. It has no synthetic putchar target. These are separate
typed policies, not a configurable or general-purpose `printf` host service.

The return sentinel is aligned and outside every installed segment, import,
and semihost boundary. Imports win boundary classification. Semihost entry and
return states require coherent PC/next-PC/delay state and an aligned,
instruction-visible guest return address. Each boundary rechecks its live
instruction fingerprint; changed code after preflight loses authorization.
Transcript bytes and `v0`/PC/delay effects are staged and committed only after
the complete policy validates. Host exceptions and rejected scheduler barriers
have typed, pre-effect exits. The LSU lane retires exactly 2,557 instructions;
the branch lane retires exactly 191 instructions/cycles, makes nine output
calls, and matches its 239-byte expected artifact byte for byte. Their N-1
budgets stop before completion and N/N+1 results are identical.

Both resolved test-main closures reach an aligned return sentinel without an
import or ISA rejection. This is CPU/memory execution evidence, not full PRX
execution: startup, threads, imports, kernel behavior, and the rest of `.text`
do not run. In particular, gated MFIC/MTIC words elsewhere in LSU are not
reachable and receive no coverage from these lanes.

The pinned PRX emits 1,836 transcript bytes. Its paired 1,835-byte
`lsu.expected` is an exact prefix, followed by one additional LF from the
twelfth separator call; the capture contains eleven separators. The test
preserves and asserts this raw mismatch. It does not trim output or call the
result an M0 corpus pass. M0 remains open until authoritative full corpus
execution—including firmware and kernel paths—matches the hardware-derived
oracles.
