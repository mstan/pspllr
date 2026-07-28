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
The reversible `prx-child-v1` edge binds the encoded canonical parent edge and
parent segment, parent entry and terminal PC/raw word, child PC, and every
merged edge kind.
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
carries one reversible `prx-alias-group-v1` identity, one owning host request,
and two `prx-alias-entry-v1` wrapper identities with exact word offsets. Thus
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
