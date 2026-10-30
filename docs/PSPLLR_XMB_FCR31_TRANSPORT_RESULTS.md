# Maintained XMB reference: bounded FCR31 control transport

October30,2026; Q1/F01 `beads-tud.30.17.7`.
[PLAN](../PLAN.md#next-execution) alone orders work.
[Structured evidence](reference-results/PSPLLR-XMB-FCR31-TRANSPORT-20261030.json).

The maintained firmware now passes its FCR31 context restore under a separate
control-transport reference profile and advances6,757 instructions to a CACHE
boundary. Independent review and root ALL pass; frozen-index/PR/SAME remote/final
gates remain pending. No usable kernel, owned XMB frame, consumer,
family, HLE/LLE agreement or performance gate closes.

## Reached caller and supported contract

The retained original trace executes CTC1 zero,$31 at88023248, then CTC1 k0,$31
at8802324c/44daf800 with k0=00000e00, prior FCR31=0, Status20008603 and a pending
exception/EXL context. The hardware-derived fcr.c/fcr.expected corpus records
the same00000e00 process-entry value and a full00000f80 enable-field write/
readback. Those observations support control transport, not enabled exception
delivery. HW-FPU-001 stays open; no new hardware probe is required or performed.

The explicit `main-control-transport-v1` selection fixes the Interpreter object
before execution and requires bounded nonblank provenance. The report identifies
its contract. Cause-clear FCR31 writes use the existing corpus mask0181ffff as
a full overwrite. Any requested cause bit12..16 or unimplemented E bit17 rejects
before effects. This deliberately narrower contract does not guess immediate
FPE behavior. Default CorpusPartial behavior, its arithmetic support, process
seed and enabling-write rejection remain unchanged.

The selected profile rejects all28 currently executable scalar computation
rows before destination/FCC0/control effects, including all16 comparisons,
conversions, sign and arithmetic operations, even with clear enables. CU1
unusable exception priority remains intact. Raw FPR/control transport and integer
continuation remain supported. The outer compiled dispatcher refuses this
distinct profile before events/fetch/invocation; generated helpers remain bound
to the default profile and cannot silently bypass the new contract. This
reference-prefix selection adds no native HLE service, AOT coverage or product
default adoption claim and does not qualify floating-point arithmetic.

## Validation and actual firmware

CPU executor, compiled runtime, compiled dispatcher and boot CLI suites pass.
CLI has75declared methods, with the existing unavailable producer fixture still
unqualified. Added controls cover masked overwrite/readback, cause/E rejection,
all28 computation rows with both zero and00000e00 controls, CU1 exception order,
invalid selection/evidence and pre-effect compiled refusal with a queued event.

An8-byte fragment contains the exact two original CTC1 words from the trace;
one explicitly synthetic CFC1 readback is appended. Five declared restore
values pass through the production CPU/scheduler and three cause/E values
reject. The fragment performs no data loads/stores and preserves exception
context. The first private fixture compile omitted two abstract quad-memory
methods; its source/diagnostic is retained. The corrected double rejects both,
with no runtime change. Five original CLI assertions and one private import
harness error are also retained/reproduced; corrected tests preserve the runtime
SHA2565ee44f4109c2a3649d79bca39bb3479d65a81854020832ba3329eb7db73f3d5b.

All62owned images and the30million instruction budget are unchanged. Exactly
one profile record is added to the prior functional-SystemTime input. A fresh
default-COP1 report remains byte-identical82592ec8 at the original FCR31 stop.
Two selected reports match0fdb60fd4248fdee3038c2110aaeea1fcb70dda84a362b9dd47cf3ce7ee6e217
at23,230,430instructions/23,938,432cycles, an advance of6,757instructions.
The new actual stop is CACHE8800d7a0/wordbc780000 on08400000: create-dirty
currently admits only K0 Main RAM operands. This is the next observed boundary;
it is not addressed before this item's final disposition. Boot remains incomplete.

All unattended runs are muted, headless and capacity-reserved. All9parked WIP,
4held helpers and35source-cache identities remain exact. Saves/settings, GoW,
donor XMB, owner sessions and unopened window13 receive no actions. Hardware
SystemTime epoch/strict selection and broader alarms/control remain open.
MMX/optimization/held52 and hardware probes remain held. No visible launch,
desktop control, merge or strategy push. Private evidence remains under
`mmx-native-20261028/xmb-reference-fcr31-08` for review and reproducibility.


The initial staged whitespace check rejected CR endings on135 added lines in
two inherited mixed-line-ending source/test files. Only those135 CR bytes are
removed; every other byte and all existing line endings remain. Seven original
raw compiler-input snapshots are retained and the two final files normalize
exactly to their compiled inputs. This changes no expression or runtime byte;
the source-line-ending receipt records exact line numbers and both identities.


Independent review identified one historical test-source location reused by
the CLI assertion correction. The original caller-contract receipt is retained
byte-for-byte. Its old embedded test-source identity resolves to a separately
preserved immutable snapshot of the original failing fixture; the current final
tested CLI source is pinned separately. The historical-source-resolution receipt
records the exact field, original and current identities. No runtime/source
change or extra firmware run resolves this evidence-only finding.


## Independent validation and root ALL

Independent review finds no remaining defect. Its ISA-derived28-row exclusion
inventory, six individual cause/E bits, RT0/31 control operands, enabled SNaN
raw transport/FCC branches, delay-slot rejection/CU1 exception metadata and
legacy arithmetic controls pass. Five positive/three rejected original callers,
three real CLI methods and CPU/dispatcher suites pass. All original CLI/import/
abstract-memory failure identities and counts reproduce; elapsed-time and
output-specific compiler text remain raw evidence without a byte-equality claim.

The historical test-source finding is independently resolved with both fixture
identities and original receipt preserved. All seven raw source inputs bridge
to final sources through exactly135CR removals and no other byte changes.
Default/selected actual reports, all62 images, immutable P7 history and9/4/35
protected identities pass. Root executes the unchanged complete entry under a
fresh reservation. Entire deterministic result/stages/behavior/callers/source
bridge/historical resolution/failure-summary receipts match byte-for-byte.
No added firmware replay, source fix or hardware probe is needed. Only the
bounded transport contract passes; floating exceptions/arithmetic and all
kernel/XMB/consumer/family/HLE/performance qualifications remain open.
