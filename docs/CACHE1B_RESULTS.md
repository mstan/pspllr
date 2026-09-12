# CACHE 0x1B physical results, 2026-09-07

Status: focused capture `HW-CACHE-01B-20260907` independently accepted by root under `beads-tud.16`. Runtime integration has passed root review and validation, advancing canonical boot to InterruptMan control14; no XMB frame exists.

## Accepted focused capture

All 18 physical rows support containing-line data writeback/invalidate: a dirty hit writes all 64 bytes to backing and invalidates the matching line; a clean hit invalidates; a miss does not fill. After K1 poison of A, the next cached A read returns all 16 poison words. Same-index B and off-index C retain all 16 dirty cached words while their backing remains seeded. Each of three target states was tested at offsets `0`, `0x2c`, and `0x3c`, twice. Root independently checked all 3,744 observed words against literal raw fields and patterns, then ran the reviewed normalizer with zero anomalies.

The accepted source/build is `../psp-probe-host/cache1b-hit-writeback-invalidate-20260907-01/root-reviewed-source/`; `source/` is the matching worker build. The earlier `root-final-source/`, `root-preliminary-source/`, and `rejected-before-final-bc-controls-source/` are preserved rejected or preliminary candidates and were never loaded. Root caught an inherited CACHE1A parser footer and a backing-only control gap before hardware execution. The corrected fixtures derive the footer/layout contract from the C writer; final cached B/C reads distinguish silent dirty-line invalidation/drop. The actual 298-word linked leaf distinguishes nine hypotheses across 162 bounded executions. This experiment audit checks plumbing, not hardware behavior.

The accepted capture source is committed as `f98b0b9`. A subsequent host-test-only change replaces an empty exception handler with an assertion of the expected rejection message to satisfy the repository's stub policy. It does not change probe C/assembly, but it changes the source-bundle digest on future builds. Reproduce the recorded artifact identities from `f98b0b9` or the preserved accepted source directory, not from that later helper revision.

| Artifact | SHA-256 |
|---|---|
| ELF, 8,428 bytes | `c48bc3cf8849f4b436ab16d6ca4e5de27200757e11f04544f534e029074df7bf` |
| PRX, 5,034 bytes | `b250bbd1e715501a8e2ad3b59c3240633f77721c5d7cf4eef526d3beb77ea5d2` |
| Manifest | `036c31fc1ebdb8d5fb35c09e5b41db7645433f64580289fbc2f616d9a86b40c8` |
| Static inspection | `ad1252e10ceeca1c7c4d0e9ae767ad2f5b2ba9a37badd49fc4016a8e4b8adfcf` |
| Raw capture, 24,904 bytes | `b59cfa9e2000f7cebf02eb033dd33d5342eac973498b882a16b568ce49f0fbe2` |
| Normalized capture | `d4de2719b21940fae1024a7019d4879e1bbebf0db7482ccd04b9d9214cfcd756` |
| Source bundle | `4d4367e62125bfda8829432df50fe00c0f71953a5e87abed5095b729fd86b55a` |
| Sequence digest | `1d9a2b36c5a589a4235ecd6b8a122c2ef670623684d7e95753f6c749eef2c23a` |
| Full critical leaf | `a9ef0a2d6cdc6c31700e8aed6337eb385cb3224ce031c772be75a02d3982c5ae` |

Lossless owned-buffer raw export: [HW-CACHE-01B-20260907.raw.json](hardware-results/HW-CACHE-01B-20260907.raw.json). Artifact inventory and review: [HW-CACHE-01B-20260907.root-review.json](hardware-results/HW-CACHE-01B-20260907.root-review.json). External capture directory: `../psp-probe-host/cache1b-hit-writeback-invalidate-20260907-01/capture-01/`.

The served PRX was `psprecomp_cache1b_reviewed_20260907.prx`, loaded as module `psprecomp_c1b`, UID `0x04064a51`, base `0x88230900`. The linked leaf `0x4d8..0x980` matches the captured live range `0x88230dd8..0x88231280`. Exact UID stop/unload succeeded. Before/after version, 49-module list, and free-memory logs match byte for byte. Kernel free memory returned to 333,824 total / 302,080 largest block; user free memory returned to 25,149,440. The probe wrote exclusively to a new host file; no PSP media was changed.

## Reproduce probe validation

From the accepted external source directory with the pinned PSPDEV toolchain on PATH:

```sh
make -B all PROFILE=../../../psprecomp/docs/hardware-results/PSP-1000-660ME-20260728.profile.json
make inspect test PROFILE=../../../psprecomp/docs/hardware-results/PSP-1000-660ME-20260728.profile.json
python3 normalize_cache1b_probe.py ../capture-01/psprecomp_cache1b_probe_v1.bin --manifest psprecomp_cache1b.manifest.json --output ../capture-01/normalized-reproduced.json
```

Root's independent build matched the worker's ELF, PRX, manifest, and static-inspection bytes. The build explicitly forced `all`; subsecond WSL clock-skew warnings did not skip compilation. Paired ELF/PRX mutations reach the full-leaf check; separate tests exercise mismatched payload bridges, stale PRX digests, and manifest/source identity rejection.

## Runtime admission scope and remaining assumptions

The intended opt-in profile is `psp-1000-hw-cache1b-20260907`: Main kernel, K0 cached Main RAM, no live LL, explicitly disabled IRQ latch, zero TagLo/TagHi, exact Config `0x480`, and pinned 64-byte/128-set/2-way D-cache geometry. The runtime must qualify the complete containing physical line for cache-operation access before any writeback or invalidation. Dirty/clean hits affect the matching physical tag only; misses must not fill or alter peers. Broader offsets are a documented line-granularity inference from measured offsets `0/0x2c/0x3c`.

The hardware runs 6.60 ME-1.6; the guest firmware image is 6.61. Using this measured Allegrex operation for that image is a processor-behavior compatibility assumption. Config and geometry come from the pinned profile; this leaf does not resample Config. Replacement age, invalid-line bytes/tag storage, lock behavior, alternate geometry, ME/user/K1/LL/nonzero-Tag forms, and DMA interactions remain unmeasured. The exact operand encoding is physically measured; placement in the firmware's not-taken branch delay slot is a separate interpreter integration check. No generic MIPS selector alias or host kernel service is substituted.

The following sections preserve why the focused probe was required; statements about missing evidence there refer to the older v3 capture, not the newly accepted experiment above.

## Enabled-latch extension, 2026-09-08

The focused enabled-latch V4 capture extends only the interrupt-latch part of
the runtime admission: `CACHE 0x1B` is admitted when the latch is **explicitly
valid**, whether it is disabled or enabled. The capture held the latch enabled
through all six dirty-hit, clean-hit and miss rows at the reached `+0x2c` line
offset. Every serialized Status/Cause/latch observation was identical:
`Status=0x00088601`, `Cause=0x90000020`, latch `1`; the normalizer reported
zero anomalies. Dirty hits wrote back and invalidated; clean hits and misses
were classified as invalidate-or-no-fill.

The accepted raw record is
`../psp-probe-host/cache1b-enabled-latch-20260908-03/capture-01/psprecomp_cache1b_enabled_latch_v4.bin`
(SHA-256 `a8db86d28d2fe118db2019f863a3acbbc2df99009c0307a913a89e1f60379963`).
It was captured on the PSP-1000 6.60 ME environment via PSPLink 3.2.1; the
exact probe UID unloaded, and version/module/memory baselines matched before
and after. The V2/V3 candidate captures are rejected because their MFIC result
was read through an unsafe destination/register observation sequence; they make
no cache semantic claim. The V4 method, checksums and limits are recorded in
[HW-CACHE1B-ENABLED-LATCH-20260908.md](hardware-results/HW-CACHE1B-ENABLED-LATCH-20260908.md).

## Preserved CACHE1B-off canonical boundary

The first unsupported instruction after the accepted CACHE8 tranche is in SysMem:

- report: `build-recovery/boot-cache8-root/last_run_report.json`
- report SHA-256: `53193199d95f53832fa1f341bf1c377bbdd56e155ed6dd1cb7fdc7c2169e0097`
- retired instructions: `13,747,188`
- active cycles: `14,049,894`
- PC: `0x88000960`
- delay owner: `0x8800095c`
- word: `0xbc9bffc0`
- decoded operation: `CACHE 0x1B,-64(a0)`
- `a0`: `0x8801e76c`
- effective address: `0x8801e72c`
- `a1`: `0x00000010`
- `a2`: `0x8801e76c`
- Main core, kernel mode, IRQ latch valid and disabled, no live LL reservation
- CP0 Config: `0x00000480`
- TagLo/TagHi: valid zero

The effective address is `0x2c` into the aligned 64-byte line `0x8801e700`. The current range length is 16 bytes, but the routine rounds the end address to the same low 6 bits as the start, so this invocation executes one line operation.

## Firmware mapping

The executing image is the relocated 6.61 SysMem PRX:

- file: `../dumps/firmware661/out/F0/kd/sysmem.prx`
- size: `87,956` bytes
- SHA-256: `8e91e1968d2608da5f752e47be72b92d54fac5274bb1dae2b54979340dde8af9`
- ELF PH0: file offset `0x000000c0`, vaddr `0x00000000`, filesz `0x00013b0c`, RX, align `0x40`
- loaded base: `0x88000000`
- PC `0x88000960` maps to file offset `0x00000a20`

Relevant file words around the routine:

```text
0x000009f0: 4018c000
0x000009f4: 33180001
0x000009f8: 1700002c
0x000009fc: 03e00821
0x00000a00: 00051402
0x00000a04: 1440000c
0x00000a08: 00853021
0x00000a0c: 10c40005
0x00000a10: 24c6003f
0x00000a14: 7c862804
0x00000a18: 24840040
0x00000a1c: 1486fffe
0x00000a20: bc9bffc0
0x00000a24: 03e00008
0x00000a28: 0000000f
```

Local uOFW source maps this routine to `sceKernelL1DcacheWritebackInvalidateRange`:

- source: `../refs/uofw/src/kd/sysmem/start.S`
- uOFW repository HEAD: `5e192e75a83d043d5a65db21128d62758e5741f5`
- file SHA-256: `8c2ef1e27d16989f9d7caf7b767c8049d4147dd77924b7b71bafccfdea394cdd`
- lines 681-700 name and implement the L1 D-cache writeback-invalidate range loop

The uOFW routine computes a 64-byte stepped range and executes `cache 0x1B, -64($a0)` in the branch delay slot. That is primary source evidence for the intended operation class, but it is not itself physical evidence for every cache-state transition.

JPCSP compatibility naming agrees with the operation class, below primary/physical evidence:

- `../refs/jpcsp/src/jpcsp/Allegrex/Allegrex.def` maps `0xBC1B0000` to `DCACHE_HIT_WRITEBACK_INVALIDATE`
- `../refs/jpcsp/src/jpcsp/Allegrex/Instructions.java` names the selector `DCACHE HIT WRITEBACK INVALIDATE`

## Existing physical evidence for selector 0x1B

The accepted v3 cache capture contains selector 0x1B hit-calibration rows:

- capture: `../psp-probe-host/allegrex-cache-20260906-03/capture-01`
- raw SHA-256: `154c2394ca8ac5b41eb613c0b969ff64b3c149389dfe91927e0abda8a233c851`
- normalized SHA-256: `6c4d808a46c3e0fa33e5163e987cb622718eb7106fcfc5b51b3930f56c4128c3`
- source probe: `tools/psp/allegrex_cache_probe`
- relevant source: `main.c` lines 655-690 and `cache_sequences.S` lines 373-407

The six selector 0x1B rows are below. The recorded `offset` values are probe buffer offsets selecting different aligned target words/lines; they are not within-line operand offsets for the reached `+0x2c` shape:

| Offset | Repeat | K1 backing before | Cached dirty write | K1 backing after | Cached read after |
|---|---:|---|---|---|---|
| `0x0000` | 0 | `0x55002000` | `0x66002000` | `0x66002000` | `0x66002000` |
| `0x0000` | 1 | `0x55002001` | `0x66002001` | `0x66002001` | `0x66002001` |
| `0x0040` | 0 | `0x55002010` | `0x66002010` | `0x66002010` | `0x66002010` |
| `0x0040` | 1 | `0x55002011` | `0x66002011` | `0x66002011` | `0x66002011` |
| `0x1000` | 0 | `0x55002020` | `0x66002020` | `0x66002020` | `0x66002020` |
| `0x1000` | 1 | `0x55002021` | `0x66002021` | `0x66002021` | `0x66002021` |

The source sequence for these rows writes one cached word dirty, reads the K1 backing before the operation, executes exactly the raw selector word `0xbc9b0000`, then reads K1 backing and cached K0 value after the operation. The physical conclusion from this capture is strict: selector 0x1B writes back the dirty target word for these hit rows under the captured zero-tag, IRQ-disabled setup.

The same capture does not distinguish invalidation from retaining a clean line. After the operation, K1 backing already contains the dirty value, so a cached read returns the same value whether the line was invalidated and refilled from backing or retained in cache. The same limitation applies to selector 0x1A in this older HIT_CASE shape; the later focused CACHE1A probe is the one that separated writeback-retain behavior with post-operation K1 mutation. It also does not test a miss/no-fill case, same-index/off-index controls for selector 0x1B, or a whole 64-byte target line.

## Related evidence, not direct selector 0x1B proof

The accepted CACHE1A capture is relevant because it uses a stronger containing-line D-cache hit/miss design:

- doc: `docs/CACHE1A_RESULTS.md`
- raw SHA-256: `432f3083ec08ba6aeb90d06f5a8aa677928e0ddc9fdb7556078596da72d030d5`
- normalized SHA-256: `d7a939f7ae5a93a078fafdbbb8514a1cf3d55627a532e719572d12b4bec298ee`

For selector 0x1A, it directly measured dirty hit, clean hit and miss at offsets `0x00`, `0x28` and `0x3c`, including retained-line behavior, dirty-clear behavior, and no-fill behavior. This supports the line-offset and no-fill expectations for D-cache hit selectors generally, and it brackets the reached `0x2c` offset. It does not prove selector 0x1B invalidation behavior by itself.

The accepted CACHE14/CACHE18 captures establish the active D-cache geometry and selected indexed-writeback/create-dirty behavior. They do not directly qualify hit writeback-invalidate selector 0x1B.

## Evidence scope against the reached instruction

Directly supported by physical evidence:

- selector 0x1B is executable on hardware under the same broad probe environment;
- a dirty target hit writes the dirty word to backing for tested K0 target operands;
- the boot run has the needed reached preconditions already represented in the report: Main/kernel, IRQ disabled, Config `0x480`, TagLo/TagHi zero, and no LL.

Supported by primary source and compatibility naming, but not fully isolated by selector 0x1B hardware rows:

- selector 0x1B is the D-cache hit writeback-invalidate operation;
- it should operate on the containing D-cache line selected by the effective address;
- it should not fill on a miss.

Still unmeasured for selector 0x1B:

- invalidation versus retained-clean state after writeback;
- dirty-clear as a separately observable postcondition;
- clean-hit behavior;
- miss/no-fill behavior;
- whole-line writeback/invalidate across all 16 words;
- same-index and off-index controls;
- exact reached within-line offset `0x2c` using the current `CACHE 0x1B,-64(a0)` operand shape;
- replacement-age effects, if any, after a hit;
- K1/bare/user/ME/LL/DMA/nonzero-tag forms.

## Pre-capture recommendation (historical)

Existing evidence is enough to explain the next boundary. I do not recommend runtime admission yet under the current hardware-evidence standard, because the missing invalidate/no-fill/full-line/reached-offset facts are directly measurable with a small follow-up. A narrowly labeled source-backed implementation experiment would need explicit report assumptions and should remain separate from a hardware-qualified profile. It is not enough to call selector 0x1B hardware-qualified at the same standard as CACHE8 or CACHE1A.

The active follow-up is a focused CACHE1B probe derived from the accepted CACHE1A design:

- target states: dirty hit, clean hit, miss;
- offsets: include exact reached `0x2c`; keep `0x00` and `0x3c` as guard/boundary rows;
- repeats: two;
- use the exact reached instruction encoding `0xbc9bffc0` with `a0 = effective_address + 64`;
- record full 64-byte target line snapshots, not just one word;
- keep same-index B and off-index C dirty controls;
- after the first 0x1B, read K1 backing before any cached target read to confirm dirty writeback;
- then poison target backing through K1 before the cached read: a returned poison line proves invalidation/refill, while a returned old dirty/seed line proves retention;
- for miss rows, K1-overwrite the target after 0x1B and fetch/read cached last to distinguish no-fill from eager fill;
- no SDK cache helper inside the measured leaf; all measured records through K1; IRQ disabled/restored; TagLo/TagHi saved, zeroed and restored.

If implementation proceeds before that probe, use a distinct opt-in profile and evidence string. Do not fold selector 0x1B into the existing CACHE1A profile. The code shape should mirror the existing selector 0x1A containing-line guards but execute a `DataWritebackInvalidate` effect on the aligned 64-byte K0 Main RAM line. The report must state that invalidate/no-fill/line extent are source-compatible assumptions until the focused selector 0x1B capture exists.
Root independently verified the referenced raw/normalized capture hashes, the primary source hash and routine, and both reached SysMem branch/CACHE instruction words. The new probe explicitly zeros TagLo/TagHi before its selector-14 setup operations as well as before selector 0x1B. Initial live tag state is saved and restored, not assumed.

## Runtime validation

Root independently replayed all 18 physical rows through the normal memory
backend: 36 CACHE1B operations and 3,744 observed words matched. Main kernel,
no LL, explicit disabled IRQ, exact Config `0x480`, valid zero Tags, pinned
geometry, and the complete K0 Main RAM line are checked before any effect.
Dirty hits write back then invalidate; clean hits invalidate; misses do not
fill or alter cache state. Successful operations revoke dispatch authorities;
rejections preserve state. Invalid-line bytes and replacement age are internal
representation choices, not measured hardware properties.

The native guest regression executes `0xbc9bffc0` at offset `0x2c` in a
not-taken branch delay slot and distinguishes dirty writeback from subsequent
invalidation/refill. Root's native, memory, and launcher CTests pass in 38.03
seconds. The full RuntimeOnly suite passes 85 active CTests in 550.86 seconds;
both final frontier registrations pass afterward in 57.40 seconds, covering
all 86 current active tests. The manual evidence matrix stays disabled.

Two public CACHE1B-on reports and execution identities are byte-identical.
The firmware now stops at `0x88023e0c`, `CTC0 v1,14`, after 13,759,502 retired
instructions / 14,063,684 active cycles. CACHE1B-off preserves the old report
SHA `53193199d95f53832fa1f341bf1c377bbdd56e155ed6dd1cb7fdc7c2169e0097`.
The [canonical command and full hashes](BOOT_RECOVERY.md) document this boundary;
[InterruptMan evidence](INTERRUPT_CONTROL_RESULTS.md) owns the next question.
