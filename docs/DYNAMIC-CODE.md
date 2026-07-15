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
LoadCore table and write `JR RA; SYSCALL`. The table takes an explicit logical
seed plus the two live COP0 Count samples, reserves the first fitting range with
one to four poison-padding entries, rotates functions by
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
view across registration or unregister. Generation-tagged handles remove the
exact owned record and release its syscall range. This is currently the
no-client removal path: durable client attachment, weak-unlinked retry, upgrade
migration, and firmware's weak-first partial mutation on a failed strong-client
release remain open.

The complete locked 6.61 potential-provider graph has 14,817 unique direct,
3,835 unique syscall, 7,546 multi-provider direct, 366 multi-provider syscall,
and 26 weak-unresolved function imports. It is a corpus compatibility census,
not a boot closure.
Ambiguous providers are expected across mutually exclusive
model modules, so the complete runtime must preserve the selected boot set and
LoadCore bucket order rather than flatten the corpus by name. The current golden
mutation links ThreadMan's 16 `InterruptManagerForKernel` stubs to an
InterruptMan image at a distinct load base. Exact syscall assignments still
require plumbing the boot-derived seed and live Count samples through resident
registration; the allocation and mutation semantics themselves are pinned.
Variable imports remain inventory-only until their zero-terminated
R32/HI16/LO16 relocation programs, especially grouped HI16 carry behavior,
have a disassembly or corpus oracle.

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
