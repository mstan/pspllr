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
DEV_ORACLE corpus test also runs immutable LSU, `cpu_alu`, and `cpu_branch`
test-main fixtures, preserving LSU's raw oracle mismatch while requiring
byte-exact ALU and branch output plus adversarial identity, grammar, static
string, boundary, budget, provenance, and fault rejection. The ALU fixture
retires 106,273 instructions and matches 33,489 bytes across 2,763 typed output
calls. A separate DEV_ORACLE target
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

The output observation is now dispatcher/scheduler-minted and bound to the
exact CPU state and scheduler cycle. Direct boundary invocation, stale state/cycle, failed-service
reuse, and duplicate-service probes reject. Implementation 304 then compiles
the five-word `test_jal` return epilogue through its `JR` delay slot. Strong
cycle-31/32 checkpoints, sequential direct invocation, stale provenance, and
live mutations of both loads, `JR`, and the delay word cover the first
register-indirect generated return. A cycle-31 split-budget probe separately
pins the current one-instruction interpreter floor for the unregistered delay
frontier.

Implementations 305 and 306 extend that differential through the caller JAL
and `test_jalr` JALR delay, reaching cycle 46. Tests pin merged nonoverlapping
span ownership, normal-versus-delay selection at shared PC `0x088043a8`,
target-before-link ordering including an `rs==rd` emitter alias, exact
cycle frontiers, third-frame cache/backing isolation, direct invocation,
stale provenance, and live caller-delay/LW/relocation/JALR/delay replays.

Implementation 307 extends the differential through the second output call at
cycle 54. Tests pin all eight relocated words and their mutation replay
frontiers, the cached `2`/backing-zero third-frame state, the cycle-53 JAL
delay, one-instruction split handoff with the sealed boundary installed,
exact-budget receipt denial, zero-retire observation, and the exact 25-byte
second service. Reciprocal wrong-service, state-drift, live-fingerprint,
duplicate, and stale-provenance probes prove receipts cannot be reused.
Coverage is 54 of 191 instructions.

Implementations 308 and 309 extend the differential through the non-`ra` JALR
and third output at cycle 69. Tests cover all 15 new words, both canonical
NOPs, the explicitly unowned link path, both split delay frontiers, normal
target selection, cached-link/backing isolation, exact-budget receipt denial,
ordered third service, direct invocation, stale provenance, fabricated delay
state, and reciprocal wrong-service receipt consumption. Coverage is
69 of 191 instructions.

Implementations 310 and 311 extend the differential through the ordered
non-`ra` JALR and fourth output at cycle 84. Tests cover all 15 new words,
the explicitly unowned second link path, link-before-delay overwrite
semantics, both split delay frontiers, cached `23` then `1` with backing
zero, exact-budget receipt denial, ordered fourth service, direct invocation,
stale provenance, fabricated delay state, and wrong-service receipt
consumption. Coverage is 84 of 191 instructions.

Implementations 312 and 313 extend the differential through `jalr t0,t0`
and the fifth output at cycle 99. Tests pin old-target/new-link alias ordering
in both emitted source and CPU state, all three unowned link-path words, all
15 owned-word mismatch replays, both split delay floors, cached `29` then
`2` with backing zero, the ADDU output delay, exact-budget receipt denial,
ordered fifth service, direct invocation, stale provenance, fabricated delay
state, and wrong-service receipt consumption. Coverage is 99 of 191
instructions.

Implementations 314 through 317 extend the differential through a returned
caller, a dual-context `0x088044e4` entry, taken `BLTZAL`, and the sixth
output at cycle 125. Tests distinguish the ID314 delay frontier from ID316's
later normal entry, stage the shared-word ID316 mutation only after ID314 and
ID315, and probe both taken and untaken BLTZAL destinations with unconditional
linking. All 26 dynamic words, the three-word untaken hole, split delay
floors, dirty-frame/backing isolation, exact-budget receipt denial, ordered
sixth service, provenance, fabricated entry state, and direct invocation are
checked. Coverage is 125 of 191 instructions.

Implementations 318 and 319 extend the differential through taken `BLTZALL`
and the seventh output at cycle 139. Runtime tests prove exact-opcode atomic
fetch/decode, unconditional linking, taken delay execution, untaken annul
without a delay fetch, budget and event precedence, and mutated-delay
asymmetry. Corpus tests cover all 14 dynamic guards, the three-word untaken
hole, split delay floors, exact-budget receipt denial, ordered seventh
service, cache/backing isolation, provenance, fabricated state, and direct
IDs 301 through 319. Coverage is 139 of 191 instructions.

Implementations 320 through 323 extend the differential through a returned
caller, dual-context `0x08804590`, taken non-likely `BGEZAL`, and the eighth
output at cycle 165. Tests pin source-before-link signed selection, delay
execution on both outcomes, the three-word untaken hole, all 26 dynamic
guards including a staged second-context mutation, split interpreter floors,
the fifth dirty frame/backing isolation, exact-budget receipt denial, ordered
eighth service, provenance, fabricated state, and direct IDs 301 through 323.
Coverage is 165 of 191 instructions.

Implementations 324 through 327 complete the differential route through taken
`BGEZALL`, the ninth output at cycle 179, both return epilogues, and the
cycle-191 sentinel. Runtime and emitter tests cover exact-opcode atomic
fetch/decode, source-before-link aliasing, unconditional link, taken delay,
untaken annul without delay fetch, and mutated-delay asymmetry. Corpus tests
cover every one of the final 26 live words, the three-word untaken hole,
shared `0x0880463c` contexts, exact-budget receipt denial, ordered ninth
service, final stack/register restoration, provenance, fabricated state, and
direct IDs 301 through 327. Coverage is 191 of 191 instructions with all nine
output calls closed.

The block-topology census independently locks the next breadth grammar against
all 352,896 words in the 14-PRX corpus. It admits 74,546 deterministic
candidate spans totaling 243,139 words while proving that rejected and
out-of-scope delayed controls consume 29,655 delay words. The report is a
syntactic upper bound only; it explicitly does not turn raw stripped `.text`
membership into compiled entries, relocated targets, reachability, or
executable coverage.

The bounded general Main emitter has a compiled-C differential independent of
the fixture-specific `cpu_branch` route. Its eight-word mixed block combines
`LUI`/`ADDIU`, exact guarded `SW`/`LW`, `ADDU`, taken `BEQ`, and an
`ADDIU` delay. The generated C is compiled as C11 and matches the interpreter
over complete CPU state and scalar memory. A seven-retire budget stops after
the branch with exact delay ownership; one interpreter step resumes the
guarded delay and reaches the same final state. Its generated manifest also
binds one integer implementation ID to the exact descriptor; the production
registry and outer Main dispatcher select that ordinary entry and reach the
same eight-instruction result.
Direct generated-C differentials also cover taken and annulled `BEQL` and
`BNEL`. The annulled route succeeds with no mapped delay word, while the taken
route pins exact delay-budget and mutated-delay exits after one retired branch.
An exact real-shape `BEQ 0x08804120` plus `LUI 0x08804124` differential covers
both branch outcomes, the decoded high-half GPR write, and live delay-word
mismatch after the branch has retired.

A separate short DEV_ORACLE bridge exercises the same general emitter against
the authoritative first `cpu_branch.prx` entry without replacing or running
the legacy 27-block route. Corpus preparation supplies the hash-checked PRX,
eight relocated words, immutable identity, initial CPU state, and canonical
memory/cache image. The bridge compiles the emitted source as C11 and compares
the exact seven-retire JAL-to-delay frontier and eight-retire target frontier
with the interpreter through complete cosim checkpoints. Focused live-JAL and
visibility-epoch probes reject at the guarded word or block entry without
crossing their respective authority boundaries.

The PRX entry-catalog test establishes the discovery input boundary without
walking a CFG. Module-entry and export-function roots merge deterministically
by PC only after alignment, executable file-backed `PT_LOAD`, segment extent,
globally unique program-header identity, and export-cardinality validation.
Synthetic RX/RW/BSS, wrap, overlap, duplicate program-header identity,
relocation-base, duplicate-origin, sentinel, core/profile, deep-copy, and
attached-segment ownership cases prove malformed authority returns no partial
catalog. A real `cpu_branch.prx` spot check pins the relocated module entry to
executable program-header evidence.
The rooted planner then re-catalogs the same offline image and selects only
the shortest emitter-supported terminal-plus-delay prefix. Tests pin a
synthetic eight-word block and the real nine-word ELF module-entry block,
byte-identical direct/planned emission, fabricated and stale root metadata,
missing/unsafe terminals, file and 128-word bounds, invalid caller identity,
and zero reads from attached live memory. Canonical identity tests retain the
locked `cpu_branch.prx` relocated digest, prove segment-order invariance and
address/size/byte/BSS sensitivity, explicitly encode zero-length segments,
and reject segmentless, duplicate-base, overlapping, wrapping, or attached
images. Rooted planning derives a blank whole-image digest, accepts an exact
one, and rejects stale identity or mutation outside the selected block without
returning a request. Reversible root-identity tests pin arbitrary bytes,
optional absent/present-empty libraries, merged-origin ordering/deduplication,
and the exact synthetic v1 strings. Blank module/segment/edge fields derive;
exact fields pass; each stale field rejects without a partial request or
frontier. Terminal-frontier tests cover every admitted control,
signed/wrapping branches, `PC+4` jump-region selection, equal-PC merges,
link/no-link register calls, explicit delay-address targets, deterministic
provenance, and RX/file/BSS/RW/outside resolution. The real module entry pins
canonical module/PT_LOAD/root labels and the exact `BEQ` candidates at
`0x088040d0` and `0x088040f0`. This does not authorize the separate
corpus-harness `test_main`. That root-plan path does not consume a queue, walk
a CFG, register code, or read attached bytes.

The one-child tests then revalidate the complete parent and exact candidate
before consuming a single static edge. They cover bounded `prx-child-v2`
identity, byte-identical direct emission, parent/candidate mutation,
cross-provenance rejection, invalid/reused symbols, self-loop deduplication,
delay/body/backward overlap handling, parent-exclusive-end admission,
unsupported child atomicity, and an unconsumed child frontier. The natural
module-entry fallthrough at `0x088040d0` plans as its exact `JAL` child; the
taken `0x088040f0` route now plans the exact four-word `BEQL` child and returns
likely-specific candidates at `0x08804100` (annul fallthrough) and
`0x08804104` (taken). Neither child frontier is consumed.
Synthetic root-level siblings pin the public seam as well: both independent
one-child requests return `RequiresAliasGroup`, while the direct rooted-group
API revalidates the parent and produces one host plus exact entry offsets.
Stale root evidence fails without exposing a partial request or frontier.
The bounded alias-group test then revalidates that entire chain and consumes
exactly those two candidates as one host `[0x08804100,0x08804114)` with an
interior entry at `0x08804104`. It pins the five relocated host words, exact
suffix offset, shared `BEQL` terminal/frontier, reversible group and entry
identities, symbol-map order invariance, and atomic root/parent/candidate/
symbol rejection. This is planning evidence only; no grouped C or registry
claim is made.
The next exact frontier repeats the alias geometry at `0x08804114` and
`0x08804118`. Both grouped-parent one-child attempts reject; nested grouping
pins the five-word host through `BEQ 0x08804120` and `LUI 0x08804124`, suffix
offset one, and the unconsumed `0x08804128`/`0x08804130` frontier. Mutated
parent-group evidence fails atomically.

Graph-wide discovery tests then replay the root, child, and both earlier alias
groups before consuming `0x08804128`/`0x08804130` as a third suffix-sharing
cohort. They pin the six relocated words, the interior offset of two words,
the nonzero `SLL a3,v0,10` lowering and compiled/interpreter differential,
the `BEQL` plus `LUI` delay, and its
`0x08804140`/`0x0880416c` frontier. The `0x08804140` call host is admitted,
but adding the `0x0880416c` sibling is rejected because its `0x08804144`
target enters the call host's undeclared interior. Reversing the append order
is rejected when the call host would capture that already-pending entry.
The host-first atomic resolution path then retains the call host bytes,
appends the `0x0880416c` child, and consumes `0x08804144` as a word-offset-one
`prx-existing-alias-v2` wrapper. Mutated earlier nodes or wrapper evidence,
reused candidates, stale edge evidence, and cross-sibling symbol reuse all
fail without exposing a partial graph.

The same graph test now advances the hash-pinned `cpu_branch.prx` corpus to
146 nodes. It exercises four backward owner expansions with stable node IDs,
prefix-interior alias admission in the expansion transaction, self and
cross-owner wrappers (including `0x0880be84` and `0x0880bcc0`), and 29
exact-entry convergence records. A graph-wide edge-size assertion rejects
the former exponential ancestry encoding. Mutated expansion offsets and
convergence owners fail graph replay atomically. The
newly admitted real blocks drive generated-C/interpreter differentials for
`SLTI`, `SLTIU`, `ANDI`, `SLLV`, `OR`, `EXT`, `SEB`, `NOR`, `SRL`, `LH`,
`SB`, `BLTZ`, `BGEZ`, and `BGTZ`, plus likely and non-likely exact memory
delays. Discovery reaches the output-loop dispatch at `0x0880bda4`; shared
body/wrapper emission, registry construction, indirect resolution, and
end-to-end rendering remain outside this test. A successor-plan pass now
partitions every consumed versus pending queue edge, pins representative
self/cross-owner/converged/expanded targets and word offsets, and rejects a
mutated convergence owner. Runtime registry tests reject missing, ambiguous,
cross-core, and cross-generation implementation bindings; dispatcher tests
prove exact two-block compiled redispatch across distinct edge provenance and
unchanged interpreter fallback when the binding is absent.

Platform conformance suites join this directory as their implementations land;
their milestone authority remains the exit gates in `PLAN.md`.
Reviewed, lawful PSP captures from `../docs/HARDWARE_ORACLE.md` become
normalized deterministic vectors here; raw console output and secret-bearing
material never do.
