# Bare-metal PRX corpus input

This directory provides the pre-kernel corpus input boundary. `PrxImage`
accepts ELF32 little-endian MIPS files with PSP `e_type` `0xffa0`, validates
their program and section tables, builds zero-filled `PT_LOAD` segments, and
applies `SHT_PSPREL` entries using the PSP segment-base vector encoded in
`r_info`. Those segment indices retain their ELF meaning: they index the
original program-header table, and referenced entries must be `PT_LOAD` even
when non-load headers occur between loadable segments.

Supported relocation behavior is `R_MIPS_NONE`, `R_MIPS_16`, `R_MIPS_32`,
`R_MIPS_26`, deferred `R_MIPS_HI16`/`R_MIPS_LO16` (including multiple pending
HI16 records), and the PSP loadcore no-op behavior for `R_MIPS_GPREL16`.
`R_MIPS_REL32`, symbol-based ELF relocations, `PT_PRX_RELOC`, and compressed
`PT_PRX_RELOC2` are rejected or left outside this M0 input path; the latter is
part of the real-loader lifecycle gate.

`.lib.stub` records are parsed after relocation into library, NID, and guest
table-address metadata. This layer has no service resolver and never modifies
an import call site. The loader itself does not execute guest instructions or
link the runtime. `PrxImportBoundary` connects that inventory to the
cooperative scheduler's pre-instruction stop contract, so an unresolved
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
