# Maintained XMB reference: software Cause read-modify-write

October30,2026; Q1/F01 `beads-tud.30.17.7`.
[PLAN](../PLAN.md#next-execution) is the sole queue.
[Structured evidence](reference-results/PSPLLR-XMB-REFERENCE-CAUSE-20261030.json).

The reference now retires the reached software-interrupt request and reaches
the unsupported SystemTime read at0xbc600000. This is a bounded reference
prefix repair. Independent validation and root ALL reproduction pass. The
frozen-index and same-reviewer exact PR/remote gates remain pending. No usable kernel, owned XMB frame,
consumer family, HLE/LLE agreement or performance gate closes.

## Original caller and maintained model

Owned ThreadMan decrypts/decompresses to the exact115,864-byte original ELF,
SHA2560efde0b4fb4ba52e3efc997c5d4d60922e324abe412148620e7b06917d447ddd.
Its unique words40026800/34420200/40826800 atVA10d0/10d4/10d8 match the actual
trace at8802f8d0/d4/d8: read Cause, OR0x200, write Cause. The reached caller has
Cause80000000, requested80000200, Status8600 and a valid suspended latch, with
no LL, delay, exception or Status hazard. Original firmware bytes are unchanged.

uOFW interruptman/start.S:154-162 acknowledges the selected software IP through
an analogous Cause read-modify-write. The pinned Jpcsp implementation stores
the full word; it is not independent proof of a PSP write mask. The
[MIPS architecture training](https://training.mips.com/basic_mips/PDF/Exceptions.pdf)
provides context for two software interrupt sources, not Allegrex hardware
qualification. This model is explicitly source-backed; HW-IRQ-001 stays open.

The explicit v2 reference selection admits software-IP0/IP1 RMW only. Requested
bits outside0x300 must equal the current effective Cause. Only raw Cause bits
0x300 are updated: synthesized timer IP7, raw device pending bits, exception
metadata and all timer state remain authoritative and untouched. Admission
requires Main kernel, valid Config480, suspended matching Status.IE latch,
known effective Cause and no exception, EXL/ERL, delay, LL or Status hazard.
Unsupported state or broader writes reject before taking effects. The v1
selection still rejects; its admission diagnostic becomes explicit. General
Cause masks, active-latch writes and retirement/resampling timing remain open.
This adds no HLE service, native CPU coverage claim or player option.

## Verification and actual continuation

All five focused registered suites pass: CLI, ISA fixture, ISA-generator
negative controls, CPU executor and compiled runtime. New coverage includes
18 CPU rejection contexts, original RMW/readback, timer/device isolation and
four CLI methods covering selection, prerequisites and unsupported writes.
The existing unavailable legacy producer fixture is not promoted to a pass;
complete raw-producer regeneration remains unqualified.

Test corrections retained their original failures: a copied decoded object
triggered Werror; a new user-mode fixture used the unsupported supervisor
encoding; the ISA RD table omitted already-executable Count/Compare and the
new Cause row; the executable inventory still expected169 instead of170.
Original HEAD's fixture linked against the retained original library reproduces
the two pre-existing Count/Compare expectation failures. All four fixture
failures are retained/reproduced. Test-only corrections leave runtime SHA256
90e8e2b9d1f54f94c539e9148d6e33402fa443862400189ee67bb56748a69cad unchanged.
Passing unaffected suites and successful configure/objects are reused.

The canonical handoff changes exactly one profile record. All62 owned image
paths/sizes/hashes, module placement and other records remain unchanged; the
budget stays30million. A fresh v1 run preserves every CPU/memory/report field
except `detail` and the fault message. Two fresh v2 reports are byte-identical,
SHA256c19fb858ead1b74ac56d3b935f906a35437d84e6a0ebad964454b2b2f6295818.
They report23,223,569 instructions/23,931,427cycles,347 beyond the old boundary.
The actual first rejection is LW8803d4f4/8d4a0000 atBC600000, with message
"SystemTime reads are not yet qualified". Existing error handling then records
exception PC88021440, Cause21c and Status8602. This unsupported-provider stop
is not a qualified claim about hardware SystemTime errors or interrupt timing.
No speed result follows from the additional prefix.

Unattended work is headless, muted and reserved. Local capacity declines launch
zero jobs; SERVER/Deck lacked existing compiler tools, so no package is installed.
One-worker local compilation proceeds after capacity becomes available. All9
parked WIP,4held helpers and35source-cache files remain exact. Donor XMB/GoW,
saves/settings, owner sessions and unopened window13 are preserved. MMX and
optimization remain held. No visible launch, desktop/device control, hardware
probe, merge or strategy push occurs. Private evidence remains under
`mmx-native-20261028/xmb-reference-cause-05`; preserve it for review/reference.
Do not implement SystemTime before this item's same-reviewer final disposition.


The final staging check identified CRLF on145 added lines in two edited files.
Only those line-ending carriage returns were removed; existing unrelated lines
were retained. All nine exact compiled source inputs are snapshotted privately.
The reproducible byte-level equivalence check verifies that every reviewed
source differs only by those declared line endings; all other bytes match.
Compiled/runtime/test receipts keep their original raw source identities. The
reviewed source hashes and equivalence proof are separate, and the unchanged
binary/replays are reused. Final staged diffcheck passes; no policy is bypassed.


## Independent review and root reproduction

Nineteen deliberate cases execute the production CPU library with only
instruction storage doubled. They cover the original three-word RMW, all four
software-bit values, register0/register31, raw versus synthesized timer state,
unknown effective Cause, broader writes, v1/unknown-profile/supervisor rejection
and inherited v1/v2 interrupt context. Complete CPU-state comparisons check
rejection atomicity and preservation of unrelated state; no data access occurs.
Four real CLI methods and the final CPU/ISA suites also pass.

Root executes the unchanged entire review entry under a fresh reservation.
Complete deterministic result, stages, behavior, line-ending proof and retained
failure outputs match byte-for-byte. All four root fixture failures, the two
pre-existing baseline ISA failures and the reviewer's original SSH identity
failure are reproduced. The corrected read-only remote check uses the existing
Windows SSH identity and strict known-host verification, with no configuration
change. All59 artifact pins, nine reviewed source files,62 owned inputs, actual
report parity and9/4/35 protected identities pass. No production finding,
canonical rerun, hardware probe or new qualification claim results.
