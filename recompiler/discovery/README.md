# PRX discovery

`catalog_prx_entries` records only authoritative module-entry and export
function evidence from executable, file-backed `PT_LOAD` segments. Every
loaded segment, including a zero-length one, must retain one globally unique
original program-header index.

`plan_rooted_main_block` consumes that exact catalog and an offline,
byte-owned `LoadedPrx`. It re-catalogs the image to reject fabricated or stale
root/segment metadata, then reads no more than 128 little-endian words and
stops at the first supported terminal plus its safe delay slot. Grammar
validation is shared with `emit_main_block_c`. The catalog is not a code-byte
attestation by itself. Planning binds `CBlockIdentity` to reversible printable
v1 encodings of the exact module-name bytes, full `PT_LOAD` evidence, root PC,
core/profile, and every sorted merged origin. It also binds the canonical
whole relocated-image digest. Blank derived fields are filled and mismatching
nonempty fields reject atomically. The symbol stem remains build/link policy;
the last executable writer and instruction-visibility epoch remain external
attestations because an offline catalog cannot derive them.

The module/root encoder uses fixed byte lengths and lowercase byte hex, fixed
numeric widths, and explicit optional-value tags. Empty module names, absent
libraries, and present-empty libraries therefore remain distinct wherever the
catalog retained that distinction. The catalog already represents both
absent module info and a present empty module name as the same empty
`module_name`; canonicalization does not invent a distinction that evidence
lost.
The shared emitter validation also returns exact terminal evidence for
`J`/`JAL`/`JR`/`JALR`/`BEQ`/`BNE`/`BEQL`/`BNEL`. Planning classifies one
outgoing frontier:
static targets and link continuations become deterministic, PC-sorted
candidates only when backed by a complete executable file word; BSS,
non-executable, outside-image, and register-indirect targets remain explicit
unresolved edges. Likely taken and annul-fallthrough origins remain distinct
from ordinary branch origins; equal PCs merge their edge kinds. Parent digest,
writer, visibility epoch, and edge text are retained as provenance, not
promoted into a child symbol or identity.
Planning does not read attached live memory, consume the frontier, recurse,
emit source, or register compiled code. In particular, a corpus harness's
`test_main` offset is not authority unless it is independently present as a
module entry or exported function.

`plan_one_rooted_child_block` is the only frontier-consumption seam in this
tranche. It re-runs and structurally compares the complete parent plan, admits
exactly one structural member of that parent's static queue, requires a new
valid caller-selected symbol, and derives every other child identity field.
The bounded `prx-child-v2` edge binds a domain-separated SHA-256 reference to
the canonical parent edge, plus the encoded parent segment, parent entry and
terminal PC/raw word, child PC, and every merged edge kind. Hashing the parent
reference prevents exponential identity growth along deep paths while replay
still compares the complete supplied parent before deriving the reference.
Self-loops resolve to the existing parent; entries into or completed spans
overlapping the parent stop for future block splitting. If either of two
sibling natural spans contains the other sibling's entry, both one-child
requests fail atomically with `RequiresAliasGroup`; neither can mint an
independent overlapping owner. A successful child returns its own unconsumed
one-hop frontier. Unresolved edges, ranges, recursion, emission, and
registration remain outside this API.

`plan_two_rooted_alias_group` and
`plan_two_rooted_child_alias_group` are the next deliberately bounded
consumers. The first revalidates a root parent directly; the second revalidates
the complete root-to-child chain. Both require the parent's entire static
frontier to contain exactly two sorted candidates. Each candidate is planned
to its natural terminal without using its sibling as a hard cap. The lower
entry owns the full host request; the higher entry must be a strict exact
suffix with the same terminal, delay, and outgoing frontier. The result
carries one bounded `prx-alias-group-v2` identity, one owning host request,
and two `prx-alias-entry-v2` wrapper identities with exact word offsets. Thus
the interior entry is retained as a grouped alias and never promoted to a walk
root or used to split the host. The APIs still emit no shared body or wrapper
C, register nothing, and leave the group's frontier unconsumed.

The shared safe-delay grammar also admits canonical `LUI`. This closes the
next real `cpu_branch.prx` terminal pair: the blocks rooted at `0x08804114`
and `0x08804118` both reach `BEQ 0x08804120` with `LUI 0x08804124` as its
always-executed delay, exposing `0x08804128` and `0x08804130` as the next
static frontier. `plan_two_rooted_nested_alias_group` revalidates the complete
root-to-child-to-group chain and consumes those overlapping siblings as one
second exact suffix-sharing group. The corresponding one-child seam rejects
both independent ownership attempts with `RequiresAliasGroup`; the new
group's outgoing frontier remains unconsumed.

`RootedDiscoveryGraphPlan` replaces further depth-specific chaining with one
replayable graph authority. Node zero is the exact root snapshot; each
one-based node names an earlier parent and stores either a child plan or an
alias-group plan. Every append re-catalogs the offline image, replans the
root, replays all prior nodes in topological order, and rebuilds the global
ownership spans, symbol set, and consumed/pending frontier state. Any stale
ancestor, reused edge, duplicate symbol, overlapping owner, or undeclared
interior entry rejects atomically without returning a partial graph.

The real graph now consumes the next `0x08804128`/`0x08804130` pair as the
exact suffix-sharing host `[0x08804128,0x08804140)`. It includes
`SLL a3,v0,10` at `0x0880412c`, reaches `BEQL 0x08804138` with the `LUI`
delay at `0x0880413c`, and exposes `0x08804140` and `0x0880416c`. The
`0x08804140` call host is independently owned as
`[0x08804140,0x08804154)`. The sibling at `0x0880416c` jumps to
`0x08804144`, an undeclared interior of that host, so graph-wide planning
rejects an ordinary child append in either order. An atomic
existing-host-alias append can then plan the `0x0880416c` child and consume
its exact `0x08804144` edge as a `prx-existing-alias-v2` wrapper at word
offset one in the already owned call host. It neither changes nor re-owns the
host bytes. Every replay re-derives that wrapper from the source edge and
owner artifact; stale offsets, reused source edges, wrong owners, and symbol
collisions fail before returning a graph.

Graph replay now has two additional atomic ownership transactions. Exact-entry
convergence consumes a pending edge whose PC is already a declared entry in
an owner span; it adds neither bytes nor a second symbol and retains the exact
source candidate plus owner ID for replay. Backward owner expansion handles
the inverse geometry: an earlier pending entry may replace an owner's natural
host only when the old owner is a word-for-word suffix ending at the same
terminal and outgoing frontier. The owner node ID remains stable, the old
symbol becomes a suffix entry, and a new symbol names the expanded host.
Pending entries captured inside the new prefix must be declared as exact
interior aliases in that same transaction. Both transactions revalidate
candidate consumption, artifact identity, offsets, words, terminal evidence,
frontier geometry, and symbol uniqueness on every later append.

The hash-pinned `cpu_branch.prx` walk now retains 146 graph nodes. Four owners
are expanded backward without renumbering descendants, including the
`0x0880bcfc` host whose new prefix also declares `0x0880bd00`. Self-interior
loops and cross-owner entries are represented by explicit wrappers, including
the later `0x0880be84` worker-store and `0x0880bcc0` output-loop entries,
while 29 source edges converge on already declared entries without creating
owners. Every retained owning, alias, and expansion edge is asserted bounded;
the former recursively hex-embedded ancestry grew exponentially on this real
walk. The frontier reaches the nested formatting, mask emission, report
helper, worker, initialization, and output-loop paths through `0x0880bda4`.

`plan_rooted_discovery_successor_bindings` performs one more complete replay
and accounts for every consumed static queue edge exactly once. Ordinary and
grouped child admissions, existing-host aliases, exact-entry convergences,
backward-expansion entries, and expansion-interior aliases all map to the
final shared target owner and exact word offset. Expanded owners use their new
shared-host identity for both incoming and outgoing runtime provenance; the
old natural symbol remains a suffix wrapper. Pending and unresolved edges are
absent. Mutated graph evidence rejects before returning bindings.

`plan_rooted_discovery_compiled_program` converts that replay into 147 stable
owner artifacts. Natural, grouped, existing-alias, and backward-expansion
entries become canonically sorted wrappers with globally sequential nonzero
implementation IDs. Every consumed successor is expanded across all wrappers
of its source body and resolves to the exact target wrapper ID.
`emit_rooted_compiled_program_c` then emits one shared body per artifact,
every exact wrapper descriptor, the data-only C manifest, and an integer-only
invocation switch. The complete real graph emits byte-identically on repeat;
mutated owners, artifact IDs, wrapper IDs/offsets/symbols, or successor
records reject without returning partial source. A smaller generated C11
fixture compiles under the normal warning gate and executes host, suffix, and
terminal wrappers against the interpreter, including manifest import into the
selection registry and exact suffix dispatch. Recursive worklist completion,
unknown indirect-target discovery, and runnable reachable-image execution
remain later seams. Dynamic JR/JALR exits are now expanded only across
already compiled ordinary entries in the same immutable image generation;
the runtime's exact resulting frontier selects the register-chosen target,
while an unknown target remains a no-mutation fallback miss. The same
translation unit publishes a versioned canonical
successor manifest; strict runtime import constructs the registry-sealed
successor object used by that suffix dispatch.

`advance_rooted_discovery_worklist` is the first recursive driver seam. It
replays the whole graph, selects the lowest source-node/PC pending static edge,
and performs exactly one deterministic atomic action: declared-entry
convergence, ordinary child append, complete two-entry suffix group,
evidence-complete alias transaction, backward owner expansion, or borrowed
delay word. Unsupported grammar and ownership choices are never guessed; they
return `RequiresPolicy` with the exact source and candidate PC. The former
source-118 boundary at `0x08807f54` now appends its natural owner while
capturing every pending interior entry in the same transaction.

`run_rooted_discovery_worklist` repeats that exact seam under a nonzero action
budget. It retains every accepted source/PC action in order and returns the
valid graph reached on budget exhaustion, completion, or a policy stop.
Resuming a four-action run for four more actions produces the same 155-node
graph and byte-identical compiled C as one eight-action run from the
147-node checkpoint. Invalid requests and stale replay evidence return no
partial graph.

Traversal is now incremental instead of quadratic. The one-action ladder
(`advance_rooted_discovery_worklist`'s candidate scan plus its exact-entry,
deferred-alias, ordinary-child, borrowed-delay, owner-expansion,
existing/incoming/bidirectional-alias, and suffix-group attempts) is factored
into `apply_*` functions that mutate a live `GraphReplayState` directly, and a
`step_rooted_discovery_worklist` function that runs that exact ladder against
the live state, trying each transaction on a scratch copy of the state and
committing only the winning copy. `advance_rooted_discovery_worklist` keeps
its exact prior semantics — one replay plus one step — so every existing
caller and test observes no change. `run_rooted_discovery_worklist` now
replays the supplied graph exactly once at entry, preserving the authoritative
root/tamper check, and then iterates `step_rooted_discovery_worklist` directly
against that one live state instead of replaying the whole graph before every
action. Because both paths call the identical `apply_*`/planning helpers that
`replay_discovery_graph` itself uses, the incremental result is proven
equal to the pre-existing one-action-at-a-time driver by construction, and a
committed test threads `advance_rooted_discovery_worklist` by hand for the
same 96-action budget and confirms byte-identical compiled output, an exact
diagnostic-for-diagnostic action trace, repeat determinism, and
split-then-resume equivalence.

A temporary deep-traversal probe from the 146-node `graph_deep_converged`
checkpoint measured the effect directly: 2,109 incremental actions (146 to
1,634 nodes) completed in 16.3 seconds, where the prior full-replay-per-action
driver needed roughly 2,800 seconds just to reach 2,000 nodes on the same
fixture. The former probe stopped at action 2,109 with `RequiresPolicy` at source
node 1591, candidate `0x088079e8`: `"rooted worklist requires explicit
ownership or grammar policy: candidate contains a sibling entry and requires
grouped aliases; group attempt: new frontier enters an undeclared interior
owned by a non-ancestor graph node"`. This is an ownership-topology gap — the
two-candidate suffix-group transaction has no existing/incoming-alias variant
comparable to the ordinary-child transaction's, so a shared group host cannot
yet consume a pending edge inside an unrelated already-owned span. The exact
required policy is not unambiguous from the diagnostic alone (it would need a
new hybrid alias-group-with-existing-owner-aliases transaction whose binding
shape is not specified anywhere in the evidence). It is now implemented as a
hybrid transaction whose bindings are derived from the loaded PRX and live
graph, replayed exactly, and rejected without output if missing or mutated.
The committed regression crosses that source-1591 candidate and covers the
one-action reference, repeat, and split-resume equivalence. Long-run static
closure remains open beyond the executed boundary.

Continuing from that `deep_group_incremental` checkpoint now crosses the
remaining unaligned-access boundaries and then closes. Exact `LWL`, `LWR`,
`SWL`, and `SWR` lowering admits the whole unaligned word-copy idiom in the
frozen image:

- `0x08807e6c`: `0x88820003` (`lwl v0,3(a0)`)
- `0x08807e70`: `0x98820000` (`lwr v0,0(a0)`)
- `0x08807e78`: `0xa8620003` (`swl v0,3(v1)`)
- `0x08807e7c`: the matching `swr`

so the terminal-bounded candidate window at `0x08807e5c` (source node 1,596)
is accepted rather than refused. The bounded six-action crossing accepts all
six actions, reaches 1,639 nodes, and stays trace-identical under repeat and a
2+4 split/resume with byte-identical emitted C.

Continued without an artificial stop, the run reaches **executed static
completion**. Completion here is the planner's own condition — every candidate
in every node's frontier queue consumed — so no reachable candidate remains
unretired in this rooted graph. It is measured along two different paths:

- continued from `deep_group_incremental`: `Complete` after 840 actions,
  2,187 nodes, inside a 4,000-action budget;
- one pass from the committed 146-node `graph_deep_converged` checkpoint:
  `Complete` after 2,949 actions, the same 2,187 nodes, inside a 6,000-action
  budget.

The committed regression asserts those are the same closure rather than two
similar-looking ones: 2,949 is exactly 2,108 prefix actions plus the one
incremental action plus the 840 continued actions, the single run's action
trace equals that concatenated staged trace element for element, and both
graphs emit byte-identical C. So the worklist is path-independent across an
arbitrary split of the same traversal, not merely repeat-deterministic. The
complete graph still plans and emits a compiled program.

`catalog_prx_entries` yields exactly one root for this image, the module entry
`0x088040ac`, and the regression pins that count. So the closure covers every
root the catalog yields for `cpu_branch.prx`, not merely the one that happened
to be chosen. It is still not whole-firmware discovery closure and not a
milestone gate.

## Where discovery stops on real firmware

`cpu_branch.prx` is a small pspautotests fixture. Real firmware is a different
scale and a different frontier, so it is measured rather than inferred. Loaded
through the same loadcore REL2 dialect and `0x88000000` kernel base the loader
oracle uses, `threadman.prx` catalogs **169 roots** against the fixture's one.
From its first root the worklist advances 4 actions to 4 nodes and then stops
with `RequiresPolicy`:

> `block instruction failed the executable canonical decode gate at`
> `0x880011ec word 0x40456800`

That obstruction is **not** an instruction-lowering gap of the kind LWL, LWR,
SWL, and SWR closed. `0x40456800` is COP0 with `rs == 2`: a `CFC0` control
transfer, `rt = 5`, `rd = 13`. The ISA table admits the exact Main all-index
`CFC0`/`CTC0` encodings as recognized-but-not-executable on purpose, because
their valid indices, read-only and reset-defined fields, and Main-versus-ME
semantics are unresolved hardware behavior. That question is already queued as
`HW-COP0CTL-001` in `docs/HARDWARE_ORACLE.md`. Implementing it would mean
inventing behavior, so the frontier is pinned as a gated regression instead.
The regression sweeps every root, not just the first, because one root is not
evidence about a module. Across all 169 `threadman.prx` roots:

- **49 reach full static completion** on real firmware;
- 44 do not plan a root block at all, all at the same `CFC0 $13` decode gate;
- 68 advance and then stop, every one of them at that same `CFC0 rt, $13`,
  across 15 distinct destination registers;
- 8 stop for a different reason: **7 at `SYNC`** (`0x0000000f`) and 1 at
  `MFC0` from COP0 register 22 (`0x4007b000`).

49 + 68 + 44 + 8 = 169, and the regression asserts that total. It is asserted
because an earlier version of this sweep counted only decode-gate stops and
silently discarded the rest, which hid the `SYNC` population entirely. Every
root now lands in exactly one bucket.

The two residual causes are different in kind. `SYNC` is executable in the
ISA and in the interpreter; the compiled begin/retire ABI rejects it on
purpose until it has a dedicated barrier operation, because a zero-stype
`SYNC` revokes compiled dispatch authority before linear retirement and the
generic linear path has nowhere to put that. That is a compiled-ABI design
question, not a hardware one, and it is the largest remaining actionable
group. The blocking fact is measured, not assumed:
`MachineMemory::dispatch_barrier` calls `revoke_dispatch()` unconditionally
for every reason including `Synchronization`, so a compiled `SYNC` destroys
the dispatch authority its own block is still executing under. It therefore
cannot be a plain linear operation the way `INS` or the loads are. The
nearest existing precedent is the exception terminals `SYSCALL` and `BREAK`,
which end a block as its final instruction; whether `SYNC` should become a
terminal of that shape, with the block split at the `SYNC` and a fallthrough
successor, has not been validated here and is left as a design decision
rather than guessed at.

`MFC0` from register 22 is not in the ISA table at all and belongs to the
`HW-CP0-002` identity/Config question.

## Corpus-wide root-plan census

`threadman.prx` is one module. To prioritise the next tranche rather than
guess from it, every Flash0 module is root-planned once. The measurement is
the `psprecomp-root-plan-census` tool (`tools/census`, `DEV_ORACLE`): it
catalogues each `.prx` under the locked 6.61 F0 dump with the loadcore
dialect at the `0x88000000` kernel base, calls `plan_rooted_main_block` for
every catalog entry, and groups the rejections by the **ISA row** that
blocked them. It is deliberately not a registered test: the sweep takes
about 520 s, far beyond what the suite should carry.

    psprecomp-root-plan-census <flash0-directory-or-single-prx>

It also accepts a single module, because its first result must be validated
against a case whose accounting is already pinned before its corpus numbers
are believed: on `threadman.prx` it must report 169 roots with 44 blocked,
all `cfc0`, matching `kUnplannedRoots` in the entry-catalog regression.

One rejection implicates no instruction at all and is bucketed separately.
When the prefix planner exhausts its window without finding a terminal it
rejects with the root's own pc and a **literal zero word**
(`c_emitter.cpp`, the fallback in `plan_main_block_prefix`). Decoding that zero
yields `SLL $0,$0,0`, the canonical all-zero encoding, so an earlier version of
this census filed those roots under `sll` and made a window-length problem look
like an instruction problem. They are now reported as `<window-exhausted>`,
recognised by the zero word together with a diagnostic pc equal to the root pc.
The two failures demand opposite responses — one wants a bigger window or block
bound, the other wants a row admitted — so they must not share a bucket.

Attribution is by decoded ISA row, not by major opcode. Grouping by opcode
conflates disjoint populations: opcode `0x11` is the COP1 major opcode, and
the ISA table splits it into executable transport rows and rows that are
decoder-recognition only. The tool also asserts that every root lands in
exactly one bucket, because the first version of this census summed to 444
of 446 and silently dropped two roots.

Measured 2026-08-01, after the COP1 memory and transport tranches, the SYNC
barrier terminal, the ROTR/WSBW/COP0-read tranche, and trapping ADD/SUB: 286
modules loaded and catalogued (2 failed to load), yielding **12,951 catalog
roots, of which 12,783 root blocks plan successfully — 98.7 %**. The 168 that do
not, by blocking row:

A blocked root is not a decode hole, and the two should not be read together.
Of the 168 below, exactly **one** is a genuine decode hole — the `<undecoded>`
`MFC0` from CP0 register 22 — meaning a word with no row in the ISA table at all.
165 are execution-*readiness* gaps, rows the decoder recognises perfectly well
but that are not execution-ready, and 2 are the planning-window shape artifact
that implicates no row. Root-level decode holelessness is therefore
12,950 of 12,951. The `readiness` column below is what separates these cases;
the root count alone does not.

| blocking row | roots | readiness | status |
|---|---|---|---|
| `cfc0` | 46 | recognized-unimplemented | hardware-queued, `HW-COP0CTL-001` |
| `clts` | 27 | recognized-unimplemented | decoder-only; no measured semantics |
| `cvtsw` | 21 | recognized-unimplemented | decoder-only; no measured semantics |
| `muls` | 20 | recognized-unimplemented | decoder-only; no measured semantics |
| `cles` | 12 | recognized-unimplemented | decoder-only; no measured semantics |
| `cache` | 7 | metadata-only | hardware-queued, `HW-CACHE-001` |
| `break` (`0x000001cd`) | 6 | executable | admitted only as a final exception terminal |
| `ceqs` | 6 | recognized-unimplemented | decoder-only; no measured semantics |
| `adds` | 4 | recognized-unimplemented | decoder-only; no measured semantics |
| `divs` | 4 | recognized-unimplemented | decoder-only; no measured semantics |
| `subs` | 4 | recognized-unimplemented | decoder-only; no measured semantics |
| `ctc1_fcr31` | 2 | recognized-unimplemented | needs write-before-FPE exception code 15 |
| `negs` | 2 | recognized-unimplemented | decoder-only; no measured semantics |
| `<window-exhausted>` | 2 | no row implicated | the 128-word planning window ended before any terminal |
| `<undecoded>` (`0x4003b000`) | 1 | not in ISA table | `MFC0` rd=22, `HW-CP0-002` |
| `ctc0` | 1 | recognized-unimplemented | hardware-queued, `HW-COP0CTL-001` |
| `mfc0_count` | 1 | recognized-unimplemented | hardware-queued |
| `mtc0_status` | 1 | recognized-unimplemented | gated COP0 write, `HW-CP0-001` |
| `sync` | 1 | executable | in a branch delay slot; fail-closed by design |

That tranche cleared four rows outright — `wsbw` 3, `mfc0_status` 3, `mfc0_epc` 1,
and `rotr` 1, eight roots — while revealing three blockers that had been hidden
behind them: one more `cache`, one `ctc0`, and one `mtc0_status`. Net movement is
therefore 5, and the two new rows are both COP0 *writes*, which stay fail-closed
by design. This is the first-blocker caveat below behaving exactly as described,
in the small.

`SYNC` fell from 16 roots to 1. The survivor is a `SYNC` in a branch delay slot,
which the grammar refuses deliberately: a barrier that revokes dispatch
authority while a control transfer is still pending is a different contract from
the barrier terminal, and it has not been specified.

Admitting `SYNC` also exposed that this census measures a path the emission tests
do not. The block grammar accepted `SYNC` immediately, and the emitter tests
proved it, yet every `SYNC` root stayed blocked: the rooted planner reaches the
grammar through `plan_main_block_prefix`, which asks for terminal transfer
evidence, whereas `emit_main_block_c` passes none and never exercises that
switch. `SYNC` fell through it to the `default:` rejection. The count moved only
after the barrier terminal gained evidence and a `BarrierFallthrough` discovery
edge. Both are now pinned by unit tests, but the corpus measurement is what
found the gap, which is the argument for re-measuring after every admission
rather than trusting a green emission test.

The previous measurement of this table, taken before either COP1 tranche,
reported 446 blocked roots led by `swc1` 140, `mtc1` 132, and `lwc1` 59. That
comparison is what establishes the census's central caveat: **a root is
attributed to its first blocking row only, so a bucket's size is an upper bound
on what admitting that row can unblock, never a prediction.** Admitting the
COP1 memory pair (199) and the transport rows (153) — 352 first-blocker roots —
moved only **256** roots into the planned set. The other 96 advanced past their
COP1 blocker and stopped at a *later* recognition-only single-precision row,
which is precisely the 96 by which the `clts`, `cvtsw`, `muls`, `cles`, `ceqs`,
`adds`, `divs`, `subs`, and `negs` buckets grew. Both measurements accounted for
every root with zero unattributed, which is what makes the shift readable rather
than a discrepancy.

Both tables supersede an earlier opcode-grouped one that reported `COP1` (op
`0x11`) as a single bucket of 159 roots described as "executable in the ISA".
That bucket in fact decomposed as `mtc1` 132, `movs` 13, `mfc1` 6,
`cfc1_fcr31` 2, `ctc1_fcr31` 2, `muls` 2, and `subs` 2 — so **six of the 159
were recognition-only and cannot be admitted at all**. Admitting them would
attach semantics that have not been measured. The earlier table also recorded
`MFC0` as a single hardware-queued bucket of 6; only 2 of those are actually
queued, while `mfc0_status` (3) and `mfc0_epc` (1) are executable and
admissible.

The floating-point-over-COP0 headline held, and both COP1 tranches plus `SYNC`
are now admitted. What remains inverts the priority again: the largest blocked
group is the recognition-only single-precision arithmetic and comparison family
at 100 roots, and it is **not admissible on emitter evidence at all** — it has no
measured semantics, so it needs a specification or a hardware oracle rather than
a grammar change. `CFC0` 46 is likewise hardware-queued. The executable
remainder is down to **9 roots**, and none of them is a plain admission.
Trapping `ADD`/`SUB` cleared its 2 roots by declining on overflow and letting the
interpreter perform the exception entry through the captured-fetch replay path,
so no further arithmetic row is outstanding:

- `break` 6 — `BREAK` sits in a **branch delay slot**, where the grammar refuses
  any non-linear control instruction. The runtime already implements the hard
  part correctly: the exception path sets `EPC` to the delay slot's owning
  branch and sets `Cause.BD`. So this is a block-shape decision, not missing
  machinery.
- `<window-exhausted>` 2 — no row implicated. One is a real, complete function in
  `lowio.prx` at `0x8800ab0c` whose `jr ra` terminal sits **9 words past** the
  128-word planning window; note that raising the window alone is insufficient,
  because `process_main_block_c` independently bounds a block at 128
  instructions, so the block bound is the actual lever. The other, in
  `skype_skyhost.prx` at `0x881cde70`, is roughly 17,000 consecutive zero words —
  a placeholder body rather than truncated code, which no window size fixes.
- `sync` 1 — in a branch delay slot, refused deliberately.

Contrary to the earlier note, this needed **no ABI extension**. Every
executable COP1 row is register transport, control, or a branch, and all of
its operands are architectural registers the runtime already owns. Under the
established exact-helper contract the runtime derives every operand from the
validated live word and generated code supplies only fetch identity, so no
FPR value ever crosses the compiled boundary. The rows that *would* have
needed value transport are precisely the recognition-only arithmetic rows,
which are not admissible.

`WSBW` and `ROTR` are pure computational rows of exactly the shape `INS` took
and would be small admissions, but together they unblock four roots against
the family's 352, so they are recorded rather than taken first.

That is the load-bearing claim the regression pins: control index 13 read
through `CFC0` is the only instruction blocking firmware discovery, so it
fails loudly if any other instruction ever becomes the obstruction. It also
means resolving one control index, rather than the whole 32-entry bank, is
what would advance this frontier.

The regression is compiled only when the optional decrypted dump is present,
reads it only, and copies nothing derived from it into the source or build
tree.

`SWL`/`SWR` were not reachable by reusing the existing store path.
`psprecomp_compiled_store` admits only naturally aligned 1-, 2-, and 4-byte
stores and otherwise raises the architectural misaligned-store address error,
which `SWL`/`SWR` must not take. They stage instead under a second internal
exact-partial store contract admitting the 3-byte width with no natural
alignment. The cached-store-lease path needed no change: it reports
`Unsupported` for a 3-byte or unaligned request, and the staged transfer falls
through to the authoritative byte-granular generic store.

## Corpus-wide closure census

`root_plan_census` and the corpus table above answer a narrower question than
the M0 authoritative-CFG clause needs: they measure only whether a root's
*first block* plans. The clause (`PLAN.md`, decoder-gate level 2) requires
that every instruction reachable from an authoritative root decode
holelessly, which means walking the whole discovery graph to a fixed point,
not stopping after one block. `psprecomp-closure-census` (`tools/census`,
`DEV_ORACLE`, `closure_census.cpp`) measures that: for every catalog entry in
every module it calls `plan_rooted_main_block` ->
`plan_rooted_discovery_graph` -> one `run_rooted_discovery_worklist` call with
a caller-owned action budget (default 4000, `--budget=N` override), and
buckets the terminal status.

    psprecomp-closure-census [--budget=N] <flash0-directory-or-single-prx>

It calls `run_rooted_discovery_worklist` exactly once per root with the whole
budget rather than looping single actions: the driver already replays the
supplied graph once at entry and then mutates a live `GraphReplayState` in
place per action (measured ~170x faster than the earlier full-replay-per-
action shape), so one call *is* the efficient path.

Every root lands in exactly one of five buckets, asserted: `unplanned` (the
root's own first block does not plan -- what `root_plan_census` measures in
isolation), `invalid_graph` (the graph plan or worklist run rejects the
supplied graph; not expected for a freshly minted root and tracked separately
so a regression here is visible rather than silently folded into another
bucket), `complete` (`RootedWorklistRunStatus::Complete` inside budget),
`budget_exhausted` (still discovering more graph when the budget runs out),
and `requires_policy` (an unsupported grammar/ownership shape). `requires_policy`
stops are further bucketed by the first blocking ISA row: every rejecting
transaction inside the worklist driver appends its offending evidence in the
fixed shape `"<message> at 0x<pc> word 0x<word>"`
(`rooted_block_planner.cpp`), so the tool extracts the word structurally from
that anchor and decodes it, rather than matching one hardcoded message
substring the way the CFC0-index-13-only regression check in
`prx_entry_catalog_test.cpp` does. That makes it strictly more general: run
against `threadman.prx` it reproduces that regression's sanity vector
(`kCompletedRoots=56`, `kUnplannedRoots=44`) and, because it is not narrowed
to one bit pattern, also correctly attributes the single `MFC0`-register-22
decode hole (`HW-CP0-002`) to its own `<undecoded>` row instead of falling
into an unattributed residual, for `complete=56 requires_policy=69
unplanned=44` (69 = 68 `CFC0` control-index-13 stops + 1 `<undecoded>`).

Measured 2026-08-02: `cpu_branch.prx`'s single Main-profile catalog root
reaches `Complete` at 2,187 nodes with a 4,000-action budget (3,128 actions
consumed) in ~39 s wall-clock on this machine -- the node count matches
`kDeepCompletionNodes` in `prx_entry_catalog_test.cpp`'s
`real_cpu_branch_module_entry_is_planned` exactly, cross-validating this tool
against that hand-built checkpoint. `threadman.prx` (169 roots) completes in
~5.6 s at the same budget. Both are pinned single-module ctest cases in
`tools/census/CMakeLists.txt`, gated on the referenced fixture/dump existing,
mirroring `root_plan_census`'s own pinned-case wiring.

A representative pilot of 7 modules (all at `--budget=4000`) was run to
budget a full 288-module sweep, which is scheduled separately and not run
here:

| module | size | roots | complete | requires_policy | unplanned | nodes | actions | wall-clock |
|---|---|---|---|---|---|---|---|---|
| `kd/clockgen.prx` | 2.8 KB | 14 | 14 | 0 | 0 | 159 | 213 | 0.14 s |
| `kd/led.prx` | 4.3 KB | 5 | 5 | 0 | 0 | 175 | 218 | 0.17 s |
| `kd/isofs.prx` | 30 KB | 2 | 2 | 0 | 0 | 20 | 26 | 0.04 s |
| `kd/threadman.prx` | 116 KB | 169 | 56 | 69 | 44 | 1,474 | 1,923 | 5.7 s |
| `kd/libhttp.prx` | 111 KB | 84 | 78 | 6 | 0 | 17,690 | 26,127 | 176.6 s |
| `kd/pspnet_inet.prx` | 223 KB | 61 | 61 | 0 | 0 | 7,635 | 10,947 | 19.1 s |
| `vsh/module/common_util.prx` | 18 KB | 51 | 49 | 2 | 0 | 778 | 1,079 | 1.1 s |

Every row accounted for exactly (no `invalid_graph`). Cost tracks closure size
(nodes/actions), not file size: `libhttp.prx` and `threadman.prx` are
similar-sized files (111 KB vs 116 KB) but `libhttp.prx`'s closures are ~14x
bigger by node count and ~92x the wall-clock, because more of its roots reach
deep alias-group/expansion territory before completing rather than stopping
quickly at a first-block rejection the way most of `threadman.prx`'s do.
Totals: 386 roots, 27,632 nodes, 40,533 actions, 202.8 s wall-clock across the
7 modules; throughput is roughly 200 actions/s on this machine. The prior
corpus-wide root-plan census measured 12,951 total catalog roots over 286
loaded modules (see the table above), so scaling this pilot's action density
(40,533 actions / 386 roots ≈ 105 actions/root) across that root count gives
roughly 1.36M actions corpus-wide, or **~1.9 hours** at the pilot's observed
throughput. A naive per-module average (202.8 s / 7 modules x 288) gives
**~2.3 hours**, close to the same order of magnitude. Both estimates are
dominated by however many more `libhttp`-shaped modules (deep closures with
many alias-group/expansion transactions) the corpus contains, which this
7-module sample cannot bound tightly -- the honest range to budget the full
sweep against is **roughly 1.5-3 hours**, not a single point estimate.
