# Maintained XMB reference: SystemTime caller and unresolved epoch

October30,2026; existing `beads-tud.23.4` reused under Q1/F01 `.30.17.7`.
[PLAN](../PLAN.md#next-execution) alone orders work.
[Structured evidence](reference-results/PSPLLR-XMB-SYSTEMTIME-CONTRACT-20261030.json).

The reached read remains explicitly unsupported. Existing evidence establishes
live progression and an approximately microsecond counter; it does not establish
startup counter/prescaler/write effects or a canonical handoff epoch.
HW-SYSTEMTIME-EPOCH-001 remains unresolved. No production code, seed, profile,
firmware input or read policy changes. No new canonical replay or hardware probe.
Independent caller/evidence validation and root ALL pass; frozen-index/SAME
remote PR gates remain pending.
No usable kernel, owned XMB frame, family, HLE/LLE agreement or performance pass.

## What the actual caller observes

The two retained Cause-profile reports remain byte-identical c19fb858, stopping
at LW8803d4f4/8d4a0000, addressBC600000,23,223,569instructions/23,931,427cycles.
Five original instruction records through the rejected load are retained in the actual trace. The
owned115,864-byte ThreadMan ELF remains exact0efde0b4; its next instructions
combine the counter sample with an existing high word and low-word wrap check.
The low return equals the sample. The high return adds one when that sample
is less than the previous low word. A change of epoch changes observable time.
Substituting zero is not an equivalent implementation of this boundary.

Five deliberate caller cases execute the16 original instructions through the
existing production CPU library. The counter sample and previous low/high words
are declared fixture INPUTS, not device results. Two relocation words come from
the actual retained trace; every other word is the original ELF word. Cases
cover zero, a different epoch, before-wrap, carry-at-wrap and nonzero-after-wrap.
They return through the original JR delay slot with the expected low/high,
16fetches,three reads and no stores. Only instruction/data storage is doubled;
no clock, scheduler, firmware getter or HLE success is substituted in production.
The unexecuted suffix is caller-fixture evidence, not new canonical continuation.

The current SystemTime endpoint separately retains all five admitted startup
writes and rejects its read with the unchanged explicit error, untouched output
and byte-identical checkpoint. Runtime90e8e2b9 remains unchanged. No new runtime
build or broad regression run is needed for this source/evidence audit.

## Evidence and alternatives

The September8 capture establishes a live non-decreasing offset-zero read in
its measured PSP-1000 environment. The September11 lossless normalized record
reconstructs its exact1700bytes/SHA3fd3889a and all12 direct/API intervals. At
reported222/111MHz, observed direct differences are0..2ticks from firmware
microseconds. Its broader acceptance tolerance and explicit no-reset/no-exact-
rate/no-alarm/no-interrupt limitations remain unchanged. A live capture value
cannot become a canonical boot seed.

Original6.61 ThreadMan also contains an offset-zero save/restore pattern;
this supports investigating counter reload, but does not measure its hardware
effect. Jpcsp ignores the startup zero write and obtains the read from emulator
system time. That is an external source-backed model, not independent proof of
PSP startup semantics. The corresponding uOFW time getter bodies remain TODO.
Current native services use externally advanced process-relative time; they
do not provide a seeded low-level device counterpart. CP0 Count's implemented
clock is explicitly Main-active-only and cannot silently stand in for a
free-running SystemTime clock, especially across idle/event advancement.

Keep the maintained read fail-closed while its epoch contract is unresolved.
An exploratory seeded functional continuation would need a distinct explicit
profile, input epoch/rate/provenance and coherent guest-time domain, with all
startup assumptions exposed. This audit or a seed alone establishes no startup
hardware, alarm/deadline, maintained-consumer or family qualification. A future
supported explicit contract may be evaluated through the normal reference/native
and actual-consumer gates. The unresolved hardware epoch is not a new universal
hardware-probe prerequisite. This audit selects no profile or hidden fallback;
complete the same-reviewer disposition before any next implementation.

All9parked WIP,4held helpers and35applied source-cache files are reverified
exact. Saves/settings, GoW, donor XMB, owner sessions and unopened window13 are
preserved by taking no actions on them. MMX/optimization/held52 and hardware
probes remain held. Evidence is retained privately under
`mmx-native-20261028/xmb-reference-systemtime-06`; no private firmware is committed.


## Independent review and root ALL

Independent review reconstructs all16 original words and the two actual-trace
relocations, then executes all five caller cases on the production CPU library.
It independently decodes the retained1700-byte raw capture from the frozen C
struct, verifies its FNV checksum, all12 complete rows and normalized values,
and preserves the original tolerance/no-epoch/no-output-persistence limitations.
All11 source inputs/snapshots, immutable Cause five-document/14-blob history,
current policy gates and9/4/35 protected identities pass.

Root reproduces the unchanged complete entry under a fresh reservation. Entire
deterministic result/stages/behavior and the retained reviewer Markdown-wrap
assertion failure match byte-for-byte. Whitespace-normalized scope checking
corrects that review-harness error; no source/evidence defect was found. The
resolved scope comment keeps future supported explicit contracts eligible for
normal qualification. The runtime gap remains recorded in both Beads issues;
only a documentation/evidence PR may proceed. No new canonical replay, runtime
change, hardware probe or device/epoch/consumer/family qualification results.
