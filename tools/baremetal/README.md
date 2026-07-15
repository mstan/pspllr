# Bare-metal PRX corpus input

This directory provides the pre-kernel corpus input boundary. `PrxImage`
accepts ELF32 little-endian MIPS files with PSP `e_type` `0xffa0`, validates
their program headers and optional section table, builds zero-filled `PT_LOAD`
segments, and applies either section-backed `SHT_PSPREL` entries or
loadcore-dialect compressed `PT_PRX_RELOC2`. `SHT_PSPREL` segment indices retain
their ELF meaning: they index the original program-header table, and referenced
entries must be `PT_LOAD` even when non-load headers occur between loadable
segments.

Supported relocation behavior is `R_MIPS_NONE`, `R_MIPS_16`, `R_MIPS_32`,
`R_MIPS_26`, deferred `R_MIPS_HI16`/`R_MIPS_LO16` (including multiple pending
HI16 records), and the PSP loadcore no-op behavior for `R_MIPS_GPREL16`.
The compressed path supports the loadcore REL2 type table's 16-bit, 32-bit,
26-bit, HI16, LO16, forced-J26, and forced-JAL26 operations, including signed
short/long offset deltas, explicit or retained HI16 addends, and unaligned
four-byte destinations. The firmware `e_entry == 0xffffffff` no-entry sentinel
is preserved rather than relocated. The compressed path requires contiguous
`PT_LOAD` headers followed immediately by `PT_PRX_RELOC2`; other program-header
layouts fail closed.
REL2 inputs require an explicit dialect selection; the default used by
section-backed development inputs rejects them.
Early-boot loadcore/sysmem images use a distinct reboot type dialect. Callers
must select it explicitly, and it is rejected until an independent mapping
oracle exists. `R_MIPS_REL32`, symbol-based ELF relocations, and segment-backed
uncompressed `PT_PRX_RELOC` remain outside this M0 input path.

`.lib.stub` records are parsed after relocation into library, NID, and guest
table-address metadata. This layer has no service resolver and never modifies
an import call site. The loader itself does not execute guest instructions or
link the runtime. Sectionless firmware inputs do not carry `.lib.stub` section
metadata, so their import inventory remains empty until module-info discovery
from program headers is implemented. `PrxImportBoundary` connects section-backed
inventory to the cooperative scheduler's pre-instruction stop contract, so an
unresolved
function stub fails closed with its library, function index, and NID available
to the harness. The M0 CPU test places its relocated output in the shipping
AddressMap/cache-backed Main-RAM model and executes a 31-instruction
`icache.prx` entry slice through its branch-likely startup path. It stops at
the inventoried `sceKernelCreateThread` stub, asserts its NID and register
arguments, and does not execute the unbound `jr ra; nop` stub. It does not run
the corpus to its `.expected` result. A separate direct test-main slice stops
at the first `sceKernelIcacheInvalidateRange` import after 11 instructions and
asserts its exact destination and size. That slice is a frontier probe: it
bypasses unresolved thread creation and does not dispatch the cache service.
The pspautotests inventory marks `icache` as not working on real PSP hardware;
this input therefore exercises emulator/JIT compatibility and PRX execution,
not the hardware cache contract.

`corpus_manifest.py` recursively selects only prebuilt files that have both
`name.prx` and `name.expected`. It does not inspect or invoke Makefiles. Output
is path-sorted JSON containing content hashes and byte sizes, with no absolute
host paths or timestamps. Symlinks and other non-regular candidates are
ignored for both halves of a pair.
