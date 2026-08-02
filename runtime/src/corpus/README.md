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

A fourth projection pins the five relocated words at
`0x08804398..0x088043ac`: the `test_jal` epilogue, terminal `JR`, and its
stack-adjusting delay slot. The final word is also the later normal
`test_jalr` entry, so future preparation must distinguish its two control
frontiers without registering overlapping spans.

Two more atomic projections pin the caller JAL/NOP at
`0x0880465c..0x08804664` and the normal `test_jalr` entry at
`0x088043a8..0x088043d8`. Preparation verifies their relocated JAL and
high/low address materialization before exposing either vector. Manifest
ownership merges the shared `0x088043a8` region; normal and delay state remain
separate entry frontiers rather than overlapping code spans.

The seventh atomic projection pins the eight relocated words at
`0x088043e4..0x08804404`, from the JALR target through the second formatter
call's delay slot. The output function itself remains outside compiled
ownership. Together the seven entries occupy four sorted nonoverlapping spans;
the skipped words at `0x088043d8..0x088043e4` are not claimed.

Two further projections pin `0x08804404..0x08804420` through a non-`ra` JALR
delay and `0x08804428..0x08804448` through the third output-call delay.
Preparation verifies both relocation halves and both NOP words. The
unexecuted `0x08804420..0x08804428` link path is not exposed as compiled
ownership.

Two final projections for this slice pin
`0x08804448..0x08804464` through the ordered non-`ra` JALR delay and
`0x0880446c..0x0880448c` through the fourth output-call delay. Preparation
verifies the relocated target/format halves and the `li v0,1` delay word.
The unexecuted `0x08804464..0x0880446c` link path remains outside compiled
ownership.

Two more projections pin `0x0880448c..0x088044a8` through the aliasing
`jalr t0,t0` delay and `0x088044b4..0x088044d4` through the fifth
output-call delay. Preparation verifies the relocated alias target and fifth
format. The skipped `0x088044a8..0x088044b4` result-one link path is not
exposed as compiled ownership.

Four more projections pin the epilogue at `0x088044d4..0x088044e8`, its
caller at `0x08804664..0x0880466c`, the BLTZAL entry at
`0x088044e4..0x08804510`, and its taken target through the sixth output-call
delay at `0x0880451c..0x0880453c`. Address `0x088044e4` is intentionally
projected both as the epilogue JR delay and as a normal-entry instruction.
The untaken `0x08804510..0x0880451c` fallthrough remains outside compiled
ownership.

Two additional projections pin the post-sixth-output continuation at
`0x0880453c..0x08804554` through the taken BLTZALL delay and its taken target
at `0x08804560..0x08804580` through the seventh output-call delay. The
untaken fallthrough path at `0x08804554..0x08804560` remains outside compiled
ownership. At cycle 139, the seventh sealed service requires `v0=0x08820000`,
format `0x0881bbb4`, `a1=2`, and return address `0x08804580`; it emits exactly
`bltzall: ra order: 00000002\n`, writes `v0=28`, and resumes without
retirement.

Four further projections pin the post-seventh-output epilogue at
`0x08804580..0x08804594`, its caller at `0x0880466c..0x08804674`, the
normal BGEZAL entry at `0x08804590..0x088045bc`, and its taken target through
the eighth output-call delay at `0x088045c8..0x088045e8`. Address
`0x08804590` is intentionally projected both as the epilogue JR delay and as
a normal-entry instruction. The untaken `0x088045bc..0x088045c8` path
remains outside compiled ownership. At cycle 165, the eighth sealed service
requires `v0=0xffffffff`, format `0x0881bbd0`, `a1=2`, and return address
`0x088045e8`; it emits exactly `bgezal: ra order: 00000002\n`, writes
`v0=27`, and resumes without retirement.

The prepared value privately retains a sealed eight-output authority owning
the actual loaded image/import topology, machine-memory installation,
descriptor, provenance, live output fingerprint, eight format addresses,
exact 24/25/23/29/28/27/28/27-byte extents, and eight resume PCs. Its move-stable
instruction boundary must be observed at each coherent call frontier before
that one-shot service is allowed. Observation is a cycle-keyed exact-state
receipt recorded only by the scheduler or compiled dispatcher; a direct
`stop_before` predicate call cannot mint it, snapshot failure rejects without
termination, and any failed service consumes it. Successful service commits
only the pinned transcript formatted from the registered format and live
arguments plus `v0` and PC/delay return state, retires no guest instruction,
and rejects stale identity, mutated code or format data, altered call state,
and duplicate service. Callers cannot supply an alternate format or
transcript policy.

Four final projections pin the taken BGEZALL route at
`0x088045e8..0x08804600`, its target/output call at
`0x0880460c..0x0880462c`, the nested epilogue at
`0x0880462c..0x08804640`, and the main epilogue at
`0x08804674..0x08804690`. The untaken
`0x08804600..0x0880460c` fallthrough remains outside compiled ownership, and
`0x0880463c` is intentionally both the nested `JR` delay and the initial main
entry. At cycle 179, the ninth sealed service requires `v0=0x08820000`,
format `0x0881bbe8`, `a1=2`, and return address `0x0880462c`; it emits
exactly `bgezall: ra order: 00000002\n`, writes `v0=28`, and resumes without
retirement. Twelve later retirements reach the return sentinel at cycle 191.

The prepared value therefore retains a sealed nine-output authority with nine
format addresses, exact 24/25/23/29/28/27/28/27/28-byte extents, and nine
resume PCs. The older eight-output description above records the preceding
incremental checkpoint; the nine-output authority is the current contract.
Rejected validation preserves CPU and transcript state; instruction/data reads
may still update architecturally modeled cache metadata.

The first lane pins `pspautotests/cpu/lsu/lsu.prx` and enters its stripped
test-main at relative address `0x1a3c`. Its exact 48 format-string addresses
and NUL-inclusive bytes admit one or four uppercase `%08X` register arguments;
the exact internal `putchar` entry admits only LF. The second lane pins
`cpu_alu/cpu_alu.prx`, enters relative address `0x20e8`, and admits twelve
exact format addresses with typed `%08x`, `%08X`, `%llu`, `%016llx`, and
`%-8s` grammars. PSP EABI 64-bit arguments are reconstructed from aligned
`a2`/`a3` low/high halves; the string grammar accepts only 31 exact,
NUL-inclusive guest strings, and its exact internal `putchar` entry admits
only LF. The third lane pins `cpu_alu/cpu_branch.prx`, enters relative address
`0x063c`, and admits only its nine exact single-argument lowercase `%08x`
strings at the one internal formatter boundary. It has no synthetic putchar
target. The fourth lane pins `cpu_alu/cpu_branch2.prx`, enters relative
address `0x8cd0`, and admits eight exact format addresses built from an
ordered `%s`/`%d` token grammar (`GenericTokens`): each slot is independently
either a registered, unpadded static string or a signed 32-bit decimal, up to
four slots per format, read from the same pinned `a1..a3`/`t0` four-word PSP
EABI lane already used by the hex grammar. Thirty-six distinct guest strings
(nineteen branch/jump mnemonics, eight `PRINT_BRANCH` flag phrases, and nine
`BRRO`/`BRO` macro-argument names) are the only accepted `%s` arguments. Its
exact internal `putchar` entry admits only LF. These are separate typed
policies, not a configurable or general-purpose `printf` host service.

The fifth lane pins `pspautotests/cpu/fpu/fpu.prx`, enters relative address
`0xf10`, and admits fifteen exact `GenericTokens` format addresses whose
tokens mix `%s`/`%d`/`%i`/`%f`/`%g` in one string (up to four slots per
format; `%f`/`%g` are a float promoted to double by the C vararg rule, `%i`
renders identically to `%d`). The token lane packs scalars into one GPR each
and doubles into an 8-byte-aligned register pair, both counted from a
running byte cursor that starts at 4 (immediately after the format pointer
in `a0`): cursor values below 32 read GPRs `a1..a3`/`t0..t3` (`4 + cursor/4`);
cursor values at or above 32 read guest memory at `sp + (cursor - 32)`
instead, `sp` being the live value of the caller's own stack pointer at the
semihost boundary. This is measured, not inferred, from the one format that
needs it: `"mul.s %f * %f, %s = %f\n"` (two floats, a title string, and a
result float -- seven 32-bit words after the format pointer) stores its
fourth argument, the promoted `result` double, to the caller's own stack at
`sp+0`/`sp+4` with two `sw` instructions two instructions before the `jal` to
the output boundary; it never touches `$t4`/`$t5`. Every other multi-argument
format in this lane fits entirely within the eight-word register range.
Twenty-nine distinct guest strings (comparison-predicate names, operation
names, and rounding-mode labels) are the only accepted `%s` arguments. This
is the first lane with a live `puts()` boundary: four exact, NUL-inclusive
guest strings (`"SKIPPED"`, a lone LF, and two multi-line section headers)
are the only accepted literals, reached whenever the compiler lowers a
no-conversion `printf("literal\n")` to `puts("literal")`; puts() also
supplies the transcript's trailing LF itself. Its exact internal `putchar`
entry admits only LF, reached by the corpus's own single bare
`printf("\n")` (which folds to a direct `putchar('\n')` rather than an empty
`puts("")`). These are separate typed policies, not a configurable or
general-purpose `printf` host service.

The return sentinel is aligned and outside every installed segment, import,
and semihost boundary. Imports win boundary classification. Semihost entry and
return states require coherent PC/next-PC/delay state and an aligned,
instruction-visible guest return address. Each boundary rechecks its live
instruction fingerprint; changed code after preflight loses authorization.
Transcript bytes and `v0`/PC/delay effects are staged and committed only after
the complete policy validates. Host exceptions and rejected scheduler barriers
have typed, pre-effect exits. The LSU lane retires exactly 2,557 instructions.
The `cpu_alu` lane retires exactly 106,273 instructions, makes 2,763 output
calls, and matches its 33,489-byte, 83-line expected artifact byte for byte.
The branch lane retires exactly 191 instructions/cycles, makes nine output
calls, and matches its 239-byte expected artifact byte for byte. The
`cpu_branch2` lane retires exactly 25,069 instructions/cycles, makes 1,460
output calls (1,204 formatted plus 256 LF `putchar` calls), and matches its
16,459-byte expected artifact byte for byte. The `fpu` lane retires exactly
921,845 instructions/cycles, makes 3,675 output calls (3,312 formatted, 362
`puts()` calls, and 1 LF `putchar` call), and matches its 62,630-byte
expected artifact byte for byte. Their N-1 budgets stop before completion and
N/N+1 results are identical.

All five resolved test-main closures reach an aligned return sentinel without an
import or ISA rejection. This is CPU/memory execution evidence, not full PRX
execution: startup, threads, imports, kernel behavior, and the rest of `.text`
do not run. In particular, MFIC/MTIC words elsewhere in LSU are outside these
resolved closures and receive no coverage from these lanes. The compiled `cpu_alu`
artifact also contains an eighth multiply-table iteration past a seven-row
source table; the fixture preserves those sealed PRX bytes and their observed
output rather than repairing the source. Its packed `DIV(1,-1)` print masks
`HI`, and its `INT_MIN/-1` case is commented out, so this lane does not widen
the separate `HW-CPU-001` DIV hardware claim.

The pinned PRX emits 1,836 transcript bytes. Its paired 1,835-byte
`lsu.expected` is an exact prefix, followed by one additional LF from the
twelfth separator call; the capture contains eleven separators. The test
preserves and asserts this raw mismatch. It does not trim output or call the
result an M0 corpus pass. M0 remains open until authoritative full corpus
execution—including firmware and kernel paths—matches the hardware-derived
oracles.
