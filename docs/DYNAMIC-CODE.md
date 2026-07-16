# Dynamic PRX and code contract

PSP modules are represented first as relocation-neutral templates, then as
runtime instances created by the real guest loader. Native artifacts are
guarded specializations of instances; they are never the authority for loader
state.

## Template and instance

A module template contains decoded instructions, CFG/entry evidence, symbolic
relocations, segment-relative block dependencies, import/export metadata, and a
template digest. A module instance supplies the segment-base vector, sizes,
relocation result, import-binding epoch, text-visibility epoch, and exact
post-relocation bytes.

`PT_PRX_RELOC2` and HI16/LO16 ordering/carry are first-class. Relocations use
address- and offset-segment indices, so one scalar load base cannot represent
identity.

The executable-specification loader accepts canonical ELF32 PRXs with no
section table and decodes loadcore-dialect `PT_PRX_RELOC2` streams from program
headers only after the caller explicitly selects that dialect. Bit widths,
table extents and indices, compact load-segment indices, offset arithmetic,
four-byte destination extents, addend modes, and relocation types are validated
before mutation. Section-backed `SHT_PSPREL` loading and import inventory remain
available for development PRXs. REL2 inputs currently require
contiguous `PT_LOAD` headers followed immediately by `PT_PRX_RELOC2`; other
program-header layouts are rejected because their segment-bit interpretation
is not yet pinned. For ordinary sectionless loadcore-dialect inputs, the first
`PT_LOAD` `p_paddr` locates the raw 52-byte `SceModuleInfo` within that
segment's file payload. The loader translates it to a runtime address and,
after relocation, inventories its bounded export and import record ranges.
This metadata discovery does not bind libraries or patch guest stubs. Early-boot
loadcore/sysmem images use a distinct reboot REL2 type dialect, selected
explicitly rather than guessed from overlapping tables. Its raw type mapping
`{0,3,6,7,1,2,4,5}` is applied before the ordinary relocation engine. Locked
independent oracles cover 2,952 SysMem and 1,341 LoadCore relocations, exact
post-relocation hashes at caller-selected bases, entries, segment layouts, and
module-info inventories. The loader rejects either image when the ordinary
dialect is selected.

The adjacent function-link specification consumes resident libraries in exact
LoadCore lookup order (newest hash-bucket head first, not chronological
registration order). It enforces exact names, packed minimum versions, NOLINK,
and kernel/user direct-versus-syscall rules. A direct match changes only the
stub's `J` word and preserves its existing delay slot, matching LoadCore's
actual write. A missing function NID or accepted weak-unresolved library becomes
`syscall 0x15; NOP`; fatal selection failures leave the image unchanged.
Syscall links consume a live allocation from a stateful 4096-slot guest
LoadCore table and write `JR RA; SYSCALL`. Boot-facing construction takes the
explicit reboot `a3` and reboot-entry Count producers, derives their wrapped
sum and the LoadCore seed, then a registry-owned Count source performs the two
later allocation reads. Restored/isolated tests may still pass an explicit
seed and two samples. The table reserves the first fitting range with one to
four poison-padding entries, rotates functions by
`Count % function_count`, stores function targets with bit 31 clear, and
restores that bit only for a matched link. Release coalesces adjacent ranges but
leaves stale slot contents until reuse, matching firmware. Generation/table
ownership and exact ordered target binding reject stale, cross-table, or
mismatched allocations before either stubs or table entries mutate. This
remains guest state; it does not allocate a host NID handler.

The adjacent resident registry owns stable copies of normalized export records
and its syscall reservations. Registration clears only `AUTO_EXPORT`, uses
LoadCore's signed-byte cyclic hash over 128 buckets, inserts at the bucket head,
and admits a newer same-name/same-privilege record only when every existing
same-name provider is `WEAK_EXPORT`; equal or older attempts are successful
no-ops. A strong provider or privilege mismatch rejects registration before
syscall allocation. Synchronous registry linking traverses the physical bucket
chain, including unrelated collisions, so callers cannot retain a stale pointer
view across registration or release. Generation-tagged handles identify exact
owned residents and durable function clients. A client retains its importer and
an immutable copy of its import metadata, while the guest import-table address
is its firmware identity. Linked duplicates are checked only in the resident
normal selection chooses; weak-unlinked duplicates are checked on the global
queue. Registration retries same-name queued clients (a user resident refuses
kernel clients), and weak-provider upgrades migrate every ordinary attached
client. Both internal paths bind directly to the new resident, bypassing the
normal version, NOLINK, and direct-versus-syscall privilege gates. Real 6.61
has no ordinary producer for the preserved exclusive-client bit.

Explicit client unlink writes `JR RA; NOP` and does not queue. Resident release
walks clients in chain order, converts each weak client to
`syscall 0x15; NOP`, and queues it before a remaining strong client reports
in-use. A successful weak-only release likewise queues clients and does not
fall back to an older compatible provider; only later registration retries
them. Upgrade follows firmware's observed failure order: old weak-provider
clients detach before syscall allocation and can remain orphaned if allocation
or later validation fails.

The registry can own a nonthrowing cache-update sink at the same abstraction as
LoadCore's four callback slots. Cache selection uses the raw variable-count
byte, not the len>=7 effective maximum. A normal direct raw-variable link first
emits the internal all-cache call and then outer data-all; a syscall link skips
the internal call. Registration retry and weak-provider migration use internal
all then outer all for a direct provider, but only outer all for a syscall
provider. Initial weak queueing emits range. Weak release patches functions,
emits range, attempts variable subtraction even for a syscall provider, and
then emits all when the raw count is nonzero. Extended-only variables can mutate
while retaining range callbacks. Variable soft failure does not suppress the
raw-count-driven callbacks. Duplicates, selection rejection,
allocation/preflight failure, and explicit unlink emit nothing. Range calls
retain the exact function-stub base and `function_count * 8`, including
zero-sized calls. These are semantic LoadCore calls, not direct runtime cache
operations: static boot implementations turn range slots into whole-cache
maintenance, while dynamic range maintenance invalidates instruction state
first and then writes back/invalidates data.

The runtime adapter is an executable integration boundary. Before execution it
validates every image extent and physical alias, copies relocated segments into
`MachineMemory`, publishes one shared backing, releases the segment vectors,
and seals against later host-side attachment. Linker function and variable
writes then enter the main CPU's kernel cached view. Dynamic `range` lowers to
I-invalidate followed by D-writeback-invalidate for that span, while
`data_range` affects only D-cache; the static boot slots lower range requests to
their whole-cache counterparts while ignoring both address and size. Therefore
zero-sized dynamic ranges have no runtime effect, but zero-sized static ranges
still perform their unconditional whole-cache operation. Impossible callback
faults latch the adapter out of a dispatchable state, and explicit unlink still
deliberately leaves dirty D-cache and stale I/physical views because firmware
emits no callback.

The complete locked 6.61 potential-provider graph has 14,817 unique direct,
3,835 unique syscall, 7,546 multi-provider direct, 366 multi-provider syscall,
and 26 weak-unresolved function imports. It is a corpus compatibility census,
not a boot closure.
Ambiguous providers are expected across mutually exclusive
model modules, so the complete runtime must preserve the selected boot set and
LoadCore bucket order rather than flatten the corpus by name. The current golden
mutation links ThreadMan's 16 `InterruptManagerForKernel` stubs to an
InterruptMan image at a distinct load base. Exact syscall assignments still
require boot orchestration. Locked reboot now pins
`boot_random = reboot_a3 + CP0_Count` (u32 wrap), stores it in both SysMem and
LoadCore handoff structures, and LoadCore derives
`0x2000 + (boot_random & 0x1ff)`. Those producer instructions and both later
Count-read sites are locked by optional 6.61 binary probes. The model consumes
the later reads after admission and on allocation failure without selecting a
clock. Cold-boot IPL `a3` and shared CP0 Count clock/reset semantics remain
missing. Variable R32/HI16/LO16 programs and grouped-HI carry behavior are
implemented against synthetic and locked firmware oracles.
The Count/Compare and cold-boot questions are explicit PSP-1000 probes
`HW-TIME-001` and `HW-BOOT-001` in `HARDWARE_ORACLE.md`. Until those run,
callers must continue supplying the
documented samples rather than deriving them from host time or retired work.

## Mutation epochs

Relocation, import/export or syscall-stub binding, and true self-modification
are separate mutation classes. Loader-written stubs do not blacklist a module.
Only pages that remain unstable after a linked epoch may stay interpreted.

Runtime capture reads the bytes visible to the dispatching CPU's I-fetch, not
the bytes that originally landed in physical RAM. Per-PC dispatch maintains
content-keyed candidates with exact per-block byte dependencies. DMA mutation
invalidates native dependency claims even before a later cache operation makes
new instructions visible.

## Artifact activation

Identity covers exact code bytes, relative entry, segment layout, CPU profile,
relocation manifest, binding epoch, emitter version, compiler and flags,
runtime ABI, and machine profile. Persist coverage and compile manifests;
regenerate native code from them. Before activation, compare exact live bytes
and every identity field. Promote a completed shard only at the next defined
dispatch boundary.

The compiler worker is a process boundary with bounded resources, read-only
guest-derived input, temporary output validation, atomic cache publication,
and W^X runtime mapping.
