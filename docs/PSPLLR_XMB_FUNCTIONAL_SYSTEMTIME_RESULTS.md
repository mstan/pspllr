# Maintained XMB reference: explicit functional SystemTime

October30,2026; existing `beads-tud.23.4`, Q1/F01 `.30.17.7`.
[PLAN](../PLAN.md#next-execution) alone orders work.
[Structured evidence](reference-results/PSPLLR-XMB-FUNCTIONAL-SYSTEMTIME-20261030.json).

An explicit functional clock now supplies the reached original-firmware read.
Two fresh selected reports match and advance104 original instructions to the
next CTC1/FCR31 rejection. The unchanged strict handoff still produces exactly
the old SystemTime rejection report. Independent review and root ALL pass; frozen-index and exact PR/SAME remote
gates remain pending. No usable kernel,
owned XMB frame, maintained bounded consumer, family, HLE/LLE agreement or
performance gate closes. Hardware startup epoch remains unresolved.

## Supported input contract

The separate `psp-1000-main-systemtime-functional-v1` selection requires a
declared32-bit counter,64-bit epoch cycle, nominal222 cycles per functional
microsecond, zero fractional phase at that epoch, and nonblank bounded seed
provenance. It constructs once before execution. Reads use the Main cooperative
scheduler retired timeline, including idle/event advancement. They do not use
active-only CP0 Count, host wall time, elapsed host runtime or an implicit seed.
The value is seed plus elapsed whole microseconds modulo2^32. Reads before the
declared epoch reject. Input rate is explicitly supported at222 only; no exact
PSP instruction-cycle timing is inferred from nominal CPU frequency.

The profile admits aligned32-bit offset-zero reads only after all five retained
startup writes, under the stated Main kernel/Config480/known matching Status.IE
latch and no LL, EXL/ERL, pending exception or delay slot. Unsupported contexts,
registers and widths reject before effects. Nonliteral alarm/control and
counter-reload writes remain unsupported. Startup-zero is explicitly record-only
and does not rebase declared time. This is the pinned Jpcsp source model used
as a declared functional interpretation, with no reference code copied; it
does not establish physical reset/prescaler/write semantics. The
[prior caller audit](PSPLLR_XMB_SYSTEMTIME_CONTRACT_RESULTS.md) retains source
identities and hardware limits. HW-SYSTEMTIME-EPOCH-001 stays open.

Functional checkpoint identity includes the seed, epoch, rate, provenance and
literal register state. Original strict selection/checkpoint/read rejection are
preserved. There is no live switching or silent fallback. This development
reference selection adds no HLE service, AOT coverage claim or product option.
Audit/seed alone establishes no consumer/family pass; future supported explicit
contracts retain normal reference/native and actual-consumer gates, without a
new universal hardware-probe prerequisite.

## Verification and actual firmware

The registered boot CLI suite passes with72 declared methods, including three
new methods; the existing unavailable legacy producer fixture remains unqualified.
The boot-peripheral suite covers seed/phase/wrap, initialization/epoch/caller/
register/width/input rejection and real scheduler idle/event advancement. Its
event-barrier negative control retains zero CPU/event effects; admitting the
event advances SystemTime1000microseconds while active Count advances only for
the subsequent three instructions. Two original policy-name rejections and
the missing-barrier test-fixture failure are retained and reproduced. The
fixture correction leaves production runtime SHA256bf2f82442abc39f1677758327e51a99a637ed77bfaa045b1782a77b275b325f9
unchanged. Named source provenance stays in these documents and evidence.

Five original16-instruction caller cases now execute through the actual
selected endpoint and scheduler, with explicit epoch/previous-low/high inputs.
They preserve return/carry/continuation and perform three reads/no stores.
The canonical manifest adds exactly one clock record; all existing records,
62owned image identities and30million budget are unchanged. The declared
exploratory seed is counter0 at scheduler cycle0,222cycles/microsecond, phase0;
it is not a measured cold-boot seed or a value copied from a live capture.

The fresh strict report is byte-identical c19fb858. Two functional reports match
82592ec80cb9767953b623a5e2a7502bbddb5a73e9512136522f3b99c4ed85b9 at
23,223,673instructions/23,931,531cycles,104 beyond the old read stop. Their
retained actual trace accepts LW8803d4f4 atcycle23,931,426, BC600000 value1a517,
exactly the declared elapsed-clock value. The next actual rejection is
CTC1/FCR31 at8802324c/44daf800: enabling a floating-point exception is
corpus-unrepresented. This is the next observed boundary, not an implemented
fix. Boot remains incomplete; no speed conclusion follows from prefix length.

All unattended runs are headless, muted and capacity-reserved. All9parked WIP,
4held helpers and35source-cache files remain exact. Saves/settings, GoW, donor
XMB, owner sessions and unopened window13 are preserved by taking no actions
on them. MMX/optimization/held52 and hardware probes remain held. No visible
launch, desktop control, merge or strategy push. Private build/source/failure/
report/caller evidence remains under `mmx-native-20261028/xmb-reference-systemtime-07`.
Do not implement the next FCR31 boundary before this item's final disposition.


## Independent review and root ALL

Independent review finds no source defect. Six independently calculated phase,
wrap and64-bit epoch/elapsed vectors,28 rejected caller/access/startup cases,
four invalid rate/provenance inputs, enabled-consistent-latch reads and strict/
functional checkpoint identity all pass. The entry also executes five original
callers, three real CLI methods and the real scheduler idle/event peripheral
suite. It verifies all62 images, the unchanged strict report and both functional
reports, four exact compiled-source snapshots, immutable P6 history and9/4/35
protected identities. Original two policy rejections and the missing-barrier
fixture failure reproduce; no reviewer test failure required correction.

Root executes the unchanged complete entry under a fresh capacity reservation.
The entire result, stages, clock behavior, caller behavior, original policy
receipt and original fixture failure outputs match byte-for-byte. No additional
canonical replay, source change, hardware probe or next-boundary work occurs.
Only this explicit functional reference-prefix contract passes; hardware epoch,
usable kernel/XMB, maintained consumer, family, HLE/LLE agreement and performance
remain unqualified. Frozen-index/SAME remote/final disposition still gate the
next item.
