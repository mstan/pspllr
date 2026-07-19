# Tests

CTest is the common entry point for unit, differential, conformance, and policy
tests. `test_source_policy.py` creates temporary Git repositories and attacks
root validation, topology, ignored/force-staged files, index-only blobs,
symlinks, binary disguises, and unfinished implementation patterns.
`test_cmake_configuration.py` proves clean target-role closure succeeds while
direct/transitive developer-oracle and unclassified imported-binary closure,
full-mode missing components, and in-source builds fail at configure time.

`m0/` exercises the locked profile projection, valid Allegrex address
segments and VRAM views, partial ISA generation/profile/readiness gates, the
PRX/corpus input boundary, and an AddressMap-differential emitted-lease gate
for cached KU0/K0 Main RAM. It executes synthetic framebuffer and four-store
bursts through narrowly generated C11 artifacts using the authoritative
compiled runtime. The framebuffer path verifies complete CPU-state and VRAM
parity plus exact ABGR8888 scanout output. Its test executable accepts an
optional PPM path, written from compiled VRAM only after all later rejection
probes succeed; argument-free CTest writes nothing. The store burst requires one
authorization, three retained-lease reuses, four authoritative commits, and
zero generic-store fallbacks while preserving exact interpreter D-cache and
backing-memory visibility. Compiled-runtime rejection probes also prove that
generated C supplies no privilege/core identity and that live core, effective
privilege, execution provenance, invocation generation, cache identity, and
scheduler boundaries remain authoritative. A sealed selection-only registry
then checks exact identity/frontier routing, explicit delay-entry aliases,
deterministic deep-copy ownership, and atomic rejection of malformed or
ambiguous registrations without storing a callable. The generated framebuffer
fixture also publishes a data-only manifest and an integer switch; a
single-Main outer dispatcher imports that manifest, pumps
scheduler boundaries, mixes compiled hits with exact one-instruction safe
misses, and matches the interpreter over full CPU state and complete VRAM.
Rejection probes cover miss faults, final-cycle events, malformed/fabricated
compiled results, failed authority release, legacy post-fetch no-replay,
captured fetch-fault, content-mismatch, equal-word unsupported-control, and
delay-control replay, halted-ME mutation, and core handoff. The captured path
proves one fetch, exact reason/outcome/full-state binding, stale/foreign and double-use
rejection, access/lease/barrier revocation, event ordering, replay fault and
host-exception accounting, exact instruction-bus/address, `SYSCALL`, and
delay-slot `JR` semantics, plus authoritative `MachineMemory` fetch-fault and a
non-vacuous uncached-VRAM store with complete CPU/RAM/VRAM parity. Separate
budgeted runs prove exact generated
taken/fallthrough delay aliases; the generated store burst also proves dirty
D-cache writeback, invalidation, reload, and backing-memory parity through the
outer dispatcher. A cycle-keyed cosim test submits the interpreter before the
compiled engine and compares complete current Main/ME CPU state plus canonical
physical RAM, VRAM, functional caches, and memory-control/profile state. It
exercises all four admission gates, first-failure latching, byte/address or
serialized-offset localization, and non-destructive quiescence rejection. The
DEV_ORACLE corpus test also runs
immutable LSU and `cpu_branch` test-main fixtures, preserving LSU's raw oracle
mismatch while requiring byte-exact branch output and adversarial identity,
boundary, budget, provenance, and fault rejection. A separate DEV_ORACLE target
derives the first eight-word `cpu_branch` block from that same registry, emits
and dispatches a real C object, and compares the seven-retire delay frontier and
eight-retire call target against the interpreter over complete CPU and canonical
memory/cache state. It also rejects stale provenance, distinguishes all stack
store sources, and replays a live relocated-JAL content mismatch exactly. They
remain
executable-specification vertical slices, not a claim that incremental cosim,
external checkpoint transport, general post-fetch replay, general dual-core
dispatch, the complete M0 corpus, a production compiled tier, or an M4a display
controller exists.

The shipping compiled-runtime/dispatcher probes now require the single live
fetch and exact comparison to precede decode, gate, likely-control, and timing
admission. They cross invalid expected words with mapped mismatch, missing, and
throwing fetches; replay equal unknown and taken likely words through a one-shot
capture; and preserve zero-fetch protocol/provenance/budget/event rejection.

That dispatcher test also replays an exactly attested pre-memory misaligned
`SW` in normal and delay-slot state. It compares complete interpreter CPU and
canonical `MachineMemory` state, cycle-one event observation, zero data-store
attempts, staged-write discard, captureless fallback, and mutated exit fields.
A wrong generated address or size is barred from replay, while an aligned
fail-once store proves generic data faults make one attempt and remain terminal.

The real-program target now registers two exact `cpu_branch` spans. Strong
cycle-keyed comparison covers cumulative budgets 14/15/17/18/19 through the
11-instruction `test_jal` entry prefix, including cached `LW`, three additional
dirty stores, the live second-JAL delay frontier, and the delay's `ra=2` result.
Direct invocation proves IDs 301 then 302 retire exactly 8 then 11
instructions. Live `LW`, JAL, and delay mutations prove content mismatch plus
single-fetch replay at each new semantic/control frontier; the delay immediate
mutation to `3` preserves the staged JAL state. Shipping dispatcher probes
also cover normal and delay-slot misaligned `LW`, exact AddressErrorLoad
attestation, wrong generated addresses, mutated exit records, and
capture-unavailable terminal behavior with zero data-load calls. A retained-
capture aligned BusError probe makes exactly one load, abandons the ticket, and
stays terminal without replay.

The third generated `cpu_branch` span adds implementation 303 and stops at the
first output boundary after 27 cumulative instructions. Strong checkpoints at
22/23/25/26/27 cover the dirty cached result store, relocated LUI/low ADDIU,
cached argument load, JAL delay frontier, and target. Live mutations of each
new relocation/control frontier replay exactly; the delay mutation changes
`sp` observably. Sequential direct invocation proves IDs 301, 302, and 303
retire 8, 11, and 8 instructions without crossing into output service.

The compiled dispatcher integration now stops at that same typed boundary and
the sealed corpus authority formats the canonical first 24-byte line once
before resuming at `0x08804398`. Tests preserve event/interrupt/topology/budget
precedence, reject service before actual observation, and compare full CPU and
canonical memory/cache state with the interpreter before service, after
service, and after the first resumed instruction. Identity, live-code, format,
call-frontier, retained-memory, move-lifetime, and duplicate-service rejection
probes remain transcript/CPU atomic; modeled cache metadata is compared where
the validation path performs memory reads.

Platform conformance suites join this directory as their implementations land;
their milestone authority remains the exit gates in `PLAN.md`.
Reviewed, lawful PSP captures from `../docs/HARDWARE_ORACLE.md` become
normalized deterministic vectors here; raw console output and secret-bearing
material never do.
