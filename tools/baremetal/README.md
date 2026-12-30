# Bare-metal PRX corpus input

This directory provides the pre-kernel corpus input boundary. `PrxImage`
accepts ELF32 little-endian MIPS files with PSP `e_type` `0xffa0`, validates
their program headers and optional section table, builds zero-filled `PT_LOAD`
segments, and applies either section-backed `SHT_PSPREL` entries or
loadcore-dialect compressed `PT_PRX_RELOC2`. `SHT_PSPREL` segment indices retain
their ELF meaning: they index the original program-header table, and referenced
entries must be `PT_LOAD` even when non-load headers occur between loadable
segments. A relocation section's `sh_info` only decides whether its target is
allocated; records for unallocated targets are skipped, as firmware 6.61
`loadcore.prx` does at text offsets 0x4D00-0x4D04 (`prx_loader.cpp` cites the
binary and the two source references). It never bounds the destinations, because retail linkers emit `sh_info` values that
name a different allocated section. Destinations are bounded by their segment.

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

`relocated_prx_image_identity` is the shared streaming implementation of the
locked `relocated-image-v1` format. It orders offline segments by runtime
address and hashes each address, full memory-vector size, and all relocated
bytes, including zero-filled BSS. Segmentless, wrapping, overlapping,
duplicate-base, and attached-memory images reject without reading a memory
owner. Zero-length segments have an explicit canonical record.
Early-boot loadcore/sysmem images use a distinct reboot type dialect. Callers
must select it explicitly; its raw-to-canonical operation map is
`{0,3,6,7,1,2,4,5}`. Independent stream decoders pin 2,952 SysMem and 1,341
LoadCore relocations plus exact relocated hashes, layouts, entries, and module
metadata. `R_MIPS_REL32`, symbol-based ELF relocations, and segment-backed
uncompressed `PT_PRX_RELOC` remain outside this M0 input path.

Section-backed `.lib.stub` records and ordinary sectionless firmware module
tables are parsed after relocation into library, NID, and guest table-address
metadata. For sectionless loadcore-dialect inputs whose first `PT_LOAD`
distinguishes `p_paddr` from `p_vaddr`, the masked physical address locates the
raw 52-byte `SceModuleInfo` in that segment's file payload. Its translated
runtime export/import bounds must be monotonic, mapped, and exactly covered by
supported records. Export NIDs and targets are inventoried; import function
NIDs come from the NID table, while variable NIDs come from each validated
variable-stub pair. The optional locked 6.61 gate pins 741 export libraries
(14,694 functions, 862 variables) and 2,862 import libraries (26,538 functions,
526 variables) across the 286 ordinary images. Including the two reboot images
raises the inventory to 753 export libraries (15,072 functions, 866 variables)
and 2,868 import libraries (26,590 functions, 526 variables).

`prx_linker` provides the guest-only import mutation boundary. It takes
resident libraries in LoadCore lookup order (newest hash-bucket head first),
applies LoadCore-compatible name/version/NOLINK/privilege selection, and writes
direct `J`, syscall,
missing-NID, or accepted weak-unresolved stubs. Direct links preserve the
existing delay-slot word. Syscall links require indices allocated by guest
state; there is no host NID service resolver. Fatal selection failures do not
mutate the importer. Its variable path preflights zero-terminated 6.61
type-2/5/6 programs and then applies direct-provider add or release-time
subtract operations. It preserves grouped-HI first-word semantics, soft
count/NID/user-stream failures, syscall-link skipping, len>=7 effective counts,
and the raw byte used separately by cache callbacks. Registry migration,
release, and explicit unlink intentionally retain LoadCore's observed variable
delta asymmetries rather than normalizing them.

The guest syscall allocator has a provenance-preserving boot constructor:
callers supply reboot entry `a3` and that entry's COP0 Count sample, from which
the wrapped boot random and `0x2000..0x21ff` logical seed are derived. A live
Count-source overload samples padding before first-fit and rotation after it,
including zero-function and no-fit requests. The resident registry owns this
source for runtime orchestration but retains explicit seed/sample APIs for
isolated and restored-state tooling. No Count clock or cold-boot value is
invented in baremetal code.

`LoadedPrx` supports an optional authoritative guest-memory owner. Offline
loader/linker tests continue to use segment vectors. Runtime attachment records
stable segment extents, relinquishes those vectors, and makes every linker
read/write go through the attached owner without fallback; the implementation
lives in `runtime/src/loadcore` so baremetal tooling retains no runtime
dependency.

The locked firmware gate pins 144 kernel and 144 user modules and the complete
potential-provider graph: 14,817 unique direct, 3,835 unique syscall, 7,546
multi-provider direct, 366 multi-provider syscall, and 26 weak-unresolved
imports; no strong function remains unresolved. Its concrete mutation oracle
loads ThreadMan at `0x88000000` and
InterruptMan at `0x88200000`, then validates all 16 direct
`InterruptManagerForKernel` stubs including the first `J` opcode `0x0a080b01`.
The loader itself does not execute guest instructions.
`PrxImportBoundary` connects inventory to the cooperative scheduler's
pre-instruction stop contract, so an unresolved function stub fails closed
with its library, function index, and NID available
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

The adjacent DEV_ORACLE corpus runner adds a direct, hash-pinned `lsu.prx`
test-main lane over the authoritative runtime loader, memory, interpreter, and
scheduler. Exact post-relocation instruction fingerprints authorize only its
test-main plus narrow internal `printf`/`putchar` transcript boundaries; it
never services an import. The lane retires 2,557 guest instructions and reaches
its return sentinel deterministically. Its raw 1,836-byte transcript is the
paired 1,835-byte expected capture plus one final LF emitted by the PRX, so the
test preserves that mismatch and records harness-assisted completion rather
than an M0 expected-output pass.

`corpus_manifest.py` recursively selects only prebuilt files that have both
`name.prx` and `name.expected`. It does not inspect or invoke Makefiles. Output
is path-sorted JSON containing content hashes and byte sizes, with no absolute
host paths or timestamps. Symlinks and other non-regular candidates are
ignored for both halves of a pair.

`instruction_census.py` is the reproducible decoder burndown boundary. Unlike
the recursive inventory, it pins the exact 14 CPU/FPU/VFPU PRXs used by the
plan-of-record totals, excludes the separate `icache` compatibility input,
and classifies every little-endian word in each `.text` section against the
declarative Main-CPU profile. Its JSON reports readiness and per-mnemonic
counts; the M0 test locks the current totals so an ISA promotion cannot change
the chart silently.

`block_topology_census.py` is a separate syntactic admission census for the
first general Main C-emitter grammar. It scans the same exact 14 PRXs once,
never restarts at a rejected control's architectural delay word, and assigns
every `.text` word to an admitted candidate span, an unsupported singleton, or
a rejected control-plus-delay pair. Its admitted body is raw-zero NOP,
`ADDIU`, `ADDU`, `LUI`, `LW`, and `SW`; terminal control is `J`, `JAL`, `JR`,
`JALR`, `BEQ`, or `BNE`; and safe delays are raw-zero NOP, `ADDIU`, `ADDU`,
or `LUI`.
The locked result is 74,546 spans and 243,139 words, or 68.8982% of the raw
`.text` census. This is not executable coverage: stripped raw PRXs provide
neither authoritative relocated targets nor entry/reachability evidence.

`firmware_instruction_census.py` recursively inventories decrypted firmware
without assuming section tables. It accepts only ELF32 little-endian MIPS
ET_EXEC, ET_DYN, or PSP-PRX inputs and always uses the declarative Main-CPU
profile. It validates every `PT_LOAD`, then classifies word-aligned file bytes
from executable segments
against the declarative Main-CPU profile, and emits deterministic aggregate
JSON. Non-ELF files are ignored; symlinks and corpora with no usable executable
ELF input fail closed. The report carries `"profile": "main"` provenance.
`--per-file` adds normalized, collision-checked relative paths and aggregate
counts; neither mode emits instruction words, firmware
bytes, absolute paths, timestamps, or content hashes. A malformed ELF candidate
fails closed instead of silently shrinking the census.

The resulting rows are a candidate upper bound, not a disassembly or an
execution trace. Executable segments can contain word-aligned inline data,
literal pools, and padding,
including values that happen to match narrow families such as `cfc0`; use the
census to prioritize ISA work, and use control-flow evidence or a device trace
before claiming that firmware executes a candidate.

New hardware vectors needed by this tooling are accumulated under stable IDs
in `../../docs/HARDWARE_ORACLE.md`. The user's PSP-1000 reports 6.60 ME-1.6;
PSPLink 3.2.1 transport now works, while semantic probes await a reviewed
metadata round trip and 6.61 firmware-specific results retain a separate
exact-profile gate.

## External debug-symbol corpus

`elf_symbol_functions.py` exports explicitly sized function symbols as private,
offline compiler input. It requires developer-only `pyelftools==0.32` and accepts
one ELF at a time; it neither downloads inputs nor executes/registers code. The
output's `image_base`, `functions` and empty `jumptables` fields are compatible
with the pinned donor compiler's function-input shape. Additional provenance,
alias and rejection fields preserve the evidence behind each entry.

Both load bias and symbol-address interpretation are required. Do not infer
symbol interpretation from the PSP ELF type: a PRX may retain section-relative
symbol values. Confirm the chosen interpretation against module entry/exports,
relocations or a qualified loaded image. Only aligned, explicitly sized functions
inside allocated executable sections and exactly one consistent file-backed
executable load segment are exported. Zero-sized and conflicting entries reject;
interior symbols never shorten another symbol's declared extent. No guessed
function ends or jump tables are supplied. Keep input binaries and output maps
outside version control.

```powershell
python -B tools/baremetal/elf_symbol_functions.py <private-ELF> --base 0x08804000 --symbol-values section-relative --output <new-private-functions.json>
python -B tests/m0/elf_symbol_functions_test.py -v
```

The November 5 [debugging.games PSP](https://debugging.games/PlayStation%20Portable)
pilot inspected two small archives, not the whole collection. Independent LLVM
symbol counts and each module's `_start`/entry agreement check the importer.
The aggregate, content-pinned record is
[PSP-DEBUG-SYMBOL-PILOT-20261105.json](../../docs/reference-results/PSP-DEBUG-SYMBOL-PILOT-20261105.json).

| Input | Function symbols | Sized accepted entries | Entries without an incoming direct link in the inspected function bodies |
|---|---:|---:|---:|
| Puzzle Bobble Pocket ULKS46002 | 623 | 621 | 181 |
| Melodie, September 2, 2005 | 3,243 | 3,243 | 1,109 |

Puzzle Bobble's `.text` begins at relative `0x40`. Omitting the section origin
reduces direct-link/sized-symbol matches from 440 to 8 and conflates a raw value
used in two different sections. Explicit section-relative normalization fixes
that interpretation; two zero-sized symbols remain excluded. The 1,290 entries
without incoming direct links are useful independent seeds and discovery checks,
not proof that a complete finder would miss them or that execution reaches them.
Callbacks, address-taken functions and unused code need separate classification.

The pinned compiler decodes all 284,731 words in the accepted extents without an
invalid result and emits all 3,864 function bodies in memory. This proves bounded
input/translation compatibility only. It establishes neither semantic accuracy,
runtime coverage, correct jump-table recovery nor performance. Remaining direct
targets, import stubs and source identities stay in the retained private results.

Melodie also contains a `bvtl` in its VFPU library. The pinned donor decoder omits
`bvfl`/`bvtl` from its likely set, so it reports ordinary delay-slot behavior.
PPSSPP's independently inspected branch table and `Int_VBranch` explicitly annul
the untaken likely delay. **The current PSPLLR native generator rejects the
donor's unadapted `RT_VFPU_CC` condition and retains interpretation**, so this is
a confirmed donor metadata defect and a required control before future native
admission, not an established current player-runtime regression. No runtime
behavior or game package changed in this pilot.
The branch comparison is source corroboration from the donor's documented
PPSSPP ancestry, not independent hardware qualification.

Both inputs have DWARF, but debug relocations need separate qualification before
using its addresses or layouts as authority. The useful next correctness cases
are bounded SDK/library callers with known ABI, memory and error effects compared
against the maintained original/interpreted counterparts. Symbols do not prove
hardware timing, cache visibility, device semantics or firmware behavior, and
names alone cannot transfer addresses or semantics into another game/revision.

Nine authored importer tests pass. Existing source-policy checks retain six
stubs and two purity failures in unchanged baseline files; this pilot does not
claim a clean full-repository gate. Private archives, extracted inputs and the
small pyelftools installation remain under the workspace's ignored
`refs/debugging-games-psp`; maps, the exact rerunnable pilot and raw results remain
under the research worktree's ignored `artifacts/debug-symbol-pilot`. They are
retained fixtures/evidence, not release assets. No game, firmware, graphics,
audio or hardware session was launched.

### Qualified continuation

The owned compiler adapter now supplies the missing `bvfl`/`bvtl` likely flags
after verifying and importing the unchanged pinned donor files. This also fixes
decode references imported by its emitter. At that checkpoint the native branch
guard was unchanged. `tools/pspref/xmb_aot_branch_check.py` compiles original-flag
and corrected donor bodies against actual extracted adopted interpreter branch
and delay helpers. Across 24,576 executed register/memory cases, the original
flags produce exactly 6,144 wrong untaken-delay results and the correction
produces zero. All 128 native selections still reject the unadapted condition.
The cases include the Melodie branch encoding, all four branch forms, both
forward target shapes, register/store delay effects and varied register values.
Of the total, 6,144 cases cover reserved selectors 6/7 for emulator compatibility
only; they establish no hardware behavior. Reference PC, delay and one-cycle
fixture charging are checked, but the donor's emitted functions have no cycle
model. Native branch admission and its full cycle qualification remain open in
`beads-tud.32`. No player runtime was rebuilt or changed.

```powershell
python -B tools/pspref/xmb_aot_branch_check.py --source-root <retained-adopted-checkout> --compiler-donor <pinned-compiler-checkout> --compiler <g++> --output <fresh-private-output>
```

`relocation_code_pointers()` additionally scans section-backed PSP `R_MIPS_32`
records **without reading symbols**. It requires file-backed non-code source
bytes, original ELF program-header indices and aligned, file-backed executable
section targets. Duplicate/overlapping relocation writes are withheld instead
of applying a partial relocation model. `--relocation-pointers` adds these
observations to the symbol importer's output; the underlying collector also
accepts stripped PRXs. Results are block candidates, not inferred functions.

| Input | Exact sized entry targets | Additional entries beyond direct links and module entry | Interior block targets | Code targets outside accepted extents |
|---|---:|---:|---:|---:|
| Puzzle Bobble Pocket | 30 | 24 | 223 | 15 |
| Melodie | 684 | 620 | 895 | 13 |

Thus 644 additional function entries have independent pointer evidence in this
corpus. All 3,963 admitted pointer records agree with the existing pinned PRX
relocator. Removing each actual symbol table leaves the predictions unchanged;
symbols label them afterward. The 1,118 interior targets remain block evidence
without shortening host functions, and the 28 targets outside accepted extents
remain unverified. No candidate is automatically registered or executed. There
are still 644 sized entries outside the direct-link/module/pointer union; this
is a finite corpus result, not a whole-game or general-finder completion count.

All 3,864 donor bodies were also emitted with original and corrected flags.
Only the single expected Melodie body changes; all other body hashes match.
Fourteen importer/pointer tests and ten existing CPU/overlay controls pass;
one optional current-runtime policy fixture is unavailable and skipped.
The final aggregate and exact private evidence identities are in
[PSP-DEBUG-SYMBOL-QUALIFICATION-20261105.json](../../docs/reference-results/PSP-DEBUG-SYMBOL-QUALIFICATION-20261105.json).
The private corpus check remains under `artifacts/debug-symbol-pilot`, with its
final outputs in `artifacts/pointer-discovery-final`; executed branch evidence
is in `artifacts/vfpu-branch-check-final`. This qualifies useful offline discovery
and the metadata correction, not new native instruction admission, hardware
accuracy, gameplay behavior or a performance improvement.

### Completed November 5 follow-on research

The six-row [burndown](../../PLAN.md#debug-symbol-runtime-and-discovery-burndown)
and [aggregate evidence](../../docs/reference-results/PSP-DEBUG-SYMBOL-BURNDOWN-20261105.json)
record the later decisions separately from the pilot's historical results.
The toolkit's `discover` and checked `compile` commands now connect the bounded
importer to the actual pinned compiler. Exact input/profile bytes and compiler
sources are verified, inputs are frozen, and a neutral input filename prevents
the donor's implicit basename-selected title hooks. Both original samples
translate completely through this adapter. This is compiler compatibility;
the owned encrypted MHX input still requires its normal preparation/capture
route. Original guest code and maps are excluded from releases.

All 28 previously unexplained targets are exact import stubs. The 644 residual
entries have individual dispositions: 50 have HI16/LO16 relocation associations
whose encoded arithmetic matches, and 594 lack examined static references.
Only 12 of the 66 associated pairs are adjacent. Nonadjacent dataflow and actual
reachability remain unverified; no candidate acquires an invented function size.

`--dwarf` normalizes section-relative symbol values in an in-memory ELF copy
before applying debug relocations. All 255 concrete function ranges in the two
original samples match sized symbol extents, including their ends. Selected
SysClock, ThreadInfo and controller ABI sizes/offsets compile against the actual
adopted structures. Reserved controller bytes establish no optional stick
behavior. Unsupported member expressions remain unqualified.

Original memcpy/strlen and Melodie's `_strtol_r` execute through actual generated
native groups against an independent Unicorn 2.1.4 MIPS32 reference: all 370
cases match GPRs, HI/LO and full 32MiB RAM, including eight errno results.
Unicorn is an optional private research dependency, not a bundled runtime or a
VFPU/device/timing oracle. Native source-cycle totals are recorded separately.

Valid VFPU branch selectors 0–5 are now admitted by default. The actual cached
and uncached generator paths match adopted interpreter, block and cycle helpers
on 442,368 paired cases, with 128 reserved-selector guards and 1,922 barrier
checks. Selectors 6/7 retain fallback. The earlier donor rejection probe still
produces 6,144 legacy mismatches and zero corrected mismatches. This qualifies
source-profile scheduling, not physical PSP clocks. Reproduce with
`tools/pspref/xmb_aot_native_branch_check.py --help`; the earlier metadata check
remains independently runnable. Existing player binaries were not replaced.

All 39 listed archives were inspected. The 115 ELF files yield 109 unique
inputs: 107 sized-symbol/decoder probes and two stripped inputs with no symbol
boundary authority. All 16,595,851 probed instruction words decode, including
525 VFPU likely words. Five initially ambiguous PRXs use the actual independent
ELF loader's section-relative symbol rule. Two linker maps mix code/data/linker
rows: 26,975 map rows exactly match function extents in their companion ELFs, but
the maps cannot safely seed every row or another stripped module. Both PBP
containers hold encrypted PSP payloads; plaintext companions are probed on their
own identities. Legacy `.debug` sections are distinct from DWARF2+ `.debug_info`;
the whole corpus's debug types and gameplay are not thereby qualified.

Private fixtures and raw evidence remain under
`G:/Temp/Codex/psprecomp/debug-symbol-burndown-20261105`. The published aggregate
pins those records and the relevant producers. Toolkit 0.2.1 bundles pyelftools
with its license on both platforms; standalone packaging/readback results are
recorded separately. The six baseline stubs/two purity findings remain visible.
