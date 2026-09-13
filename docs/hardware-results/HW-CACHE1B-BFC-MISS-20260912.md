# CACHE1B at `0xBFC00A00`: physical miss, no fill, no eviction, no writeback

Capture date 2026-09-12. Probe `psprecomp-cache1b-bfc-miss-v3`, PSP-1000 /
6.60 ME 1.6, PSPLink v3.2.1. Evidence ID **HW-CACHE1B-BFC-MISS-20260912**,
qualifying register entry **HW-CACHE1B-BFC-001** under `beads-tud.23.1`.

This record qualifies exactly one line, `0xBFC00A00`, for exactly one
operation, the reached word `0xbc9bffc0`, with the PSP interrupt-control latch
suspended. It qualifies nothing else. **It does not by itself pass any Step 7
gate**; Step 7 remains 1/4 until a canonical replay advance and its runtime
tests are separately accepted.

## Purpose

The canonical boot replay stops at the reached dependency below. Nothing in the
prior CACHE1B evidence covers a BFC operand, so the runtime cannot decide
whether the instruction hits, fills, evicts or writes back.

| Reached dependency | Value |
|---|---|
| PC | `0x88000960` |
| Raw word | `0xbc9bffc0` (`CACHE 0x1b,-64($a0)`) |
| `$a0` | `0xbfc00a40`, effective line `0xbfc00a00` |
| Retired instructions / cycles | `20,647,417` / `21,206,019` |
| Owning issue | `beads-tud.23.1` under Step 7 `beads-tud.23` |
| Register entry | `HW-CACHE1B-BFC-001` |

## Probe design

One register-only assembly leaf, `psprecomp_cache1b_bfc_leaf(row_k1_pointer)`,
in `cache1b_bfc_sequences.S`. No stack, no call, no LL/SC, and no scalar load
or store through any BFC address anywhere. Every row field is published through
the K1 alias of the row so publication cannot perturb the measured set. Every
exit path, including every precondition failure, goes through one restore
block. Two rows, executed back to back.

Owned Main RAM peers are `A = P + 0x0a00` and `B = P + 0x2a00` for a 32 KiB
aligned `P` inside a 64 KiB module-owned buffer. Under the pinned 64-byte /
128-set / two-way geometry, `A`, `B` and `0xbfc00a00` all select set `0x28`,
and `A`/`B` differ by exactly one way (`0x2000`).

| Stage | Action | Failure handling |
|---|---|---|
| 1 | `MFIC` -> `entry_latch`; `mtic $zero,$0`; `MFIC` -> `disabled_latch`; save CP0 TagLo/TagHi; read Config, Status, Cause. Require latch `1` -> `0` and Config `0x480` | distinct `fatal_stage`, branch to restore, **no** cache operation performed |
| 2 | `cache 0x10,0($rA)` (Index Load Tag D) loads way 0 into TagLo, way 1 into TagHi | a resident way decoding outside owned Main RAM is `FATAL_FOREIGN_RESIDENT`; the leaf stops before touching anything |
| 3 | K1 seed stores to `A`,`B`; `sync`; K0 dirty stores to `A`,`B`; `sync` | — |
| 4 | `cache 0x10` again; decoded line set must be exactly `{A,B}` in either way order; the order seen is recorded | `FATAL_PRE_TARGET_TAGS` jumps to owned cleanup then restore |
| 5 | K1 snapshot of `A`,`B` backing (`before_*`) | — |
| 6 | `mtc0 $zero,TagLo`; `mtc0 $zero,TagHi`; sample Status/Cause/`MFIC`; materialize `lui $a0,0xbfc0 ; ori $a0,$a0,0x0a40`; execute exactly `0xbc9bffc0`; `sync`; clear `$a0`; sample Status/Cause/`MFIC`; read CP0 TagLo/TagHi with no cache operation in between | — |
| 7 | `cache 0x10` **before** any cached peer read; K1 snapshot (`after_*`); K0 cached peer reads only if post-target tags still show exactly `{A,B}` | otherwise a skip flag is recorded and no refill/eviction of unrecognised state occurs |
| 8 | `cache 0x1b,0($rA)` and `cache 0x1b,0($rB)` — hit writeback-invalidate on the two **owned** lines only — `sync`, final K1 snapshot, final tag read | — |
| 9 | Restore saved TagLo/TagHi and the entry latch, read both back, publish `stage_flags`, `jr` | unverified restore means the record is finalized in RAM, no host0 I/O is performed, and `module_stop` refuses unload |

Exactly one cache operation targets a BFC address: the measured word. There is
**no** BFC cleanup operation, so an unexpectedly filled BFC line would never be
written back or invalidated by this probe. There is no global cache flush. Every
CP0 / MTIC / MFIC / CACHE instruction is emitted as an explicit `.word`, and the
static inspector checks the exact linked words and the register taint of every
BFC-derived value.

### Why the earlier draft was rejected

The draft in `tools/psp/cache1b_bfc_probe/` at the handoff, and the complete
candidate preserved at `build-step7-review/rejected-cache1b-bfc-root-01`, were
rejected for hardware use. Defects, from
[FABLE-STEP7-20260912.md](../handoffs/FABLE-STEP7-20260912.md) "First task":

| Rejected defect | Replacement contract |
|---|---|
| Arbitrary scalar BFC reads/writes | No scalar BFC load or store anywhere; the inspector tracks BFC taint through every whitelisted ALU form, so a copy cannot launder the pointer |
| A BFC cleanup CACHE that could write back an unknown line | Zero BFC cleanup operations; `bfc_cleanup_operations: 0` is asserted by static inspection |
| Tag reconstruction missing the index bits | `line = ((tag & 0x7ffff) << 13) \| set_index_bits`, with the index supplied by the probed set |
| A branch that accepted a tag mismatch | A pre-target tag mismatch is `FATAL_PRE_TARGET_TAGS`: a fail-safe stop, never a result |
| Missing Config and restore verification | Config `0x480` required at entry; TagLo/TagHi and latch restoration read back in the leaf and re-checked in C, with unload refused on failure |
| Tests that did not exercise the linked instructions | The inspector and test suite operate on the linked words and real-word mutations, not on generated metadata |
| Source package internally inconsistent (assembly, parser, inspector and tests on the rejected layout; stale binaries) | `cache1b_bfc_layout.h` is the single source of truth; `main.c` `_Static_assert`s every offset, and the assembly and Python tooling parse the same header |

The frozen source is byte-identical to repository commit `24dcf82` for
`main.c`, `cache1b_bfc_sequences.S`, `cache1b_bfc_layout.h`, `Makefile` and
`README.md`, verified by hash comparison against the commit.

## Raw per-row observations

Both rows completed. `completed_rows == row_count == 2`, `fatal_row = 0`,
`fatal_stage = 0`, `stage_flags = 0x0007FFFF` (all 19 stages), zero anomalies,
zero identity errors, and all eight normalizer hypotheses (a)-(h) true per row
and overall.

### Context, latch and CP0

| Scalar | Row 0 | Row 1 |
|---|---|---|
| `entry_latch` | `0x00000001` | `0x00000001` |
| `disabled_latch` | `0x00000000` | `0x00000000` |
| `restored_latch` | `0x00000001` | `0x00000001` |
| `saved_taglo` / `saved_taghi` | `0x00000000` / `0x00000000` | `0x00000000` / `0x00000000` |
| `restored_taglo` / `restored_taghi` | `0x00000000` / `0x00000000` | `0x00000000` / `0x00000000` |
| `config` | `0x00000480` | `0x00000480` |
| `status_entry` | `0x00088600` | `0x00088600` |
| `cause_entry` | `0x90000020` | `0x90000020` |
| `pre_target_status` / `post_target_status` | `0x00088600` / `0x00088600` | `0x00088600` / `0x00088600` |
| `pre_target_cause` / `post_target_cause` | `0x90000020` / `0x90000020` | `0x90000020` / `0x90000020` |
| `pre_target_latch` / `post_target_latch` | `0x00000000` / `0x00000000` | `0x00000000` / `0x00000000` |
| `post_target_cp0_taglo` / `post_target_cp0_taghi` | `0x00000000` / `0x00000000` | `0x00000000` / `0x00000000` |
| `a0_after_target` | `0x00000000` | `0x00000000` |
| `pre_order` | `0x00000001` (A then B) | `0x00000001` (A then B) |
| `post_same_as_pre` | `0x00000001` | `0x00000001` |
| `observation_flags` | `0x00000003` (both initial ways resident) | `0x00000000` |
| `stage_flags` / `fatal_stage` | `0x0007FFFF` / `0x00000000` | `0x0007FFFF` / `0x00000000` |
| `host_leaf_called` / `host_restore_ok` | `0x00000001` / `0x00000001` | `0x00000001` / `0x00000001` |

`status_entry` is sampled **after** `mtic $zero,$0`, so `0x00088600` is the
suspended-latch Status, not the entry Status.

### Addresses

| Item | Value |
|---|---|
| Module base / leaf | `0x88230900`; leaf `0x88230F9C`..`0x8823188C` (572 words) |
| Owned buffer | `0x88231C40`..`0x88241C40`, size `0x00010000`; aligned `P = 0x88238000` |
| Peer A | `0x88238A00` cached / `0xA8238A00` uncached |
| Peer B | `0x8823AA00` cached / `0xA823AA00` uncached |
| Record | `0x88241C40`, 2432 bytes, 2 rows of 1008 bytes |
| Target | line `0xBFC00A00`, `$a0 = 0xBFC00A40`, set index bits `0x0A00` (set `0x28`), line size `0x40`, way delta `0x2000` |

### Tags

| Row | Sample | Way | Raw tag | State | Decoded line | Reading |
|---|---|---|---|---|---|---|
| 0 | initial | 0 | `0x001C404D` | 3 | `0x8809AA00` | pre-existing **kernel resident, dirty** |
| 0 | initial | 1 | `0x000C40F1` | 1 | `0x881E2A00` | pre-existing **kernel resident, clean** |
| 0 | pre-target | 0 | `0x001C411C` | 3 | `0x88238A00` | owned A, dirty |
| 0 | pre-target | 1 | `0x001C411D` | 3 | `0x8823AA00` | owned B, dirty |
| 0 | post-target | 0 | `0x001C411C` | 3 | `0x88238A00` | **byte-identical to pre-target** |
| 0 | post-target | 1 | `0x001C411D` | 3 | `0x8823AA00` | **byte-identical to pre-target** |
| 0 | final (after owned cleanup) | 0 | `0x0004411C` | 0 | `0x88238A00` | invalidated by the owned `cache 0x1b` |
| 0 | final | 1 | `0x0004411D` | 0 | `0x8823AA00` | invalidated by the owned `cache 0x1b` |
| 1 | initial | 0 | `0x0004411C` | 0 | `0x88238A00` | **set invalid** — residue of row 0 cleanup |
| 1 | initial | 1 | `0x0004411D` | 0 | `0x8823AA00` | **set invalid** — residue of row 0 cleanup |
| 1 | pre-target | 0 | `0x001C411C` | 3 | `0x88238A00` | owned A, dirty |
| 1 | pre-target | 1 | `0x001C411D` | 3 | `0x8823AA00` | owned B, dirty |
| 1 | post-target | 0 | `0x001C411C` | 3 | `0x88238A00` | **byte-identical to pre-target** |
| 1 | post-target | 1 | `0x001C411D` | 3 | `0x8823AA00` | **byte-identical to pre-target** |
| 1 | final | 0 | `0x0004411C` | 0 | `0x88238A00` | invalidated by the owned `cache 0x1b` |
| 1 | final | 1 | `0x0004411D` | 0 | `0x8823AA00` | invalidated by the owned `cache 0x1b` |

### 16-word pattern arrays

Each array is 16 consecutive words `base + word_index`, `word_index = 0..0xF`,
recorded in full and verified monotonic (`patterns_canonical: true` per row).
Only the bases differ; row 1 sets bits 8..15 to `0x01`.

| Array | Alias | When | Row 0 A / B base | Row 1 A / B base | Outcome |
|---|---|---|---|---|---|
| `seed_a` / `seed_b` | K1 write | setup | `0x64150000` / `0x64151000` | `0x64150100` / `0x64151100` | backing seeded |
| `dirty_a` / `dirty_b` | K0 write | setup | `0x64152000` / `0x64153000` | `0x64152100` / `0x64153100` | both ways left cached and dirty |
| `before_a` / `before_b` | K1 read | immediately before target | `0x64150000` / `0x64151000` | `0x64150100` / `0x64151100` | backing still **seed**: the dirty lines had not been written back |
| `after_a` / `after_b` | K1 read | immediately after target | `0x64150000` / `0x64151000` | `0x64150100` / `0x64151100` | backing **unchanged**: the target caused **no writeback** of either peer |
| `cached_final_a` / `cached_final_b` | K0 read | after the post-target tag read | `0x64152000` / `0x64153000` | `0x64152100` / `0x64153100` | both peers still hold their **dirty** values: **no eviction** |
| `cleanup_a` / `cleanup_b` | K1 read | after owned `cache 0x1b` on A and B | `0x64152000` / `0x64153000` | `0x64152100` / `0x64153100` | the owned hit writeback-invalidate wrote the dirty data back, confirming the peers really were dirty-resident across the target |

256 read-back observation words and 128 recorded written-pattern words in total.

## Tag format established by this capture

The decode was taken from uofw `sceKernelL1DcacheProbe` /
`sceKernelDcacheWritebackInvalidateRange` and treated as an assumption, with a
mismatch defined as a fail-safe stop rather than a result. Row 0's pre-existing
residents confirm it against state the probe did not create:

- **Tag bits 0..18 are address bits 31..13, including the segment bits.**
  `line = ((tag & 0x7ffff) << 13) | set_index_bits`. Example: tag `0x4411C`
  yields `0x88238000`, plus index `0x0A00` yields `0x88238A00`.
- **State is bits 19..20.** `3` = valid-dirty, `1` = valid-clean, `0` = invalid.
- Row 0's **initial** read found two residents the probe did not place:
  `0x8809AA00` **dirty** (state 3) and `0x881E2A00` **clean** (state 1). Both
  decode into kernel Main RAM under this rule and both were accepted by the
  foreign-resident guard; a wrong decode would have produced addresses outside
  the owned range and tripped `FATAL_FOREIGN_RESIDENT` instead of proceeding.
- Row 1's **initial** read found the set **invalid** in both ways, exactly the
  state row 0's owned `cache 0x1b` cleanup left behind. The two rows therefore
  cross-check each other: the format that decodes row 0's foreign residents is
  the same one that predicts row 1's entry state.

The state encoding is corroborated within the same capture: lines this probe
wrote through K0 read back state `3`, and lines it hit-writeback-invalidated
read back state `0`.

## Physical result

The normalizer's classification, claimed exactly as recorded:

> `bfc_miss_no_fill_no_evict_no_writeback`

For `0xBFC00A00`, with the latch suspended, CP0 TagLo/TagHi explicitly zero at
the moment of the operation, Config `0x480`, and both ways of set `0x28`
holding known dirty owned Main RAM lines, executing `0xbc9bffc0` with
`$a0 = 0xbfc00a40`:

| Question | Observation | Answer |
|---|---|---|
| Does it fill the set? | post-target tags byte-identical to pre-target in both ways, both rows | **No fill** |
| Does it evict an owned way? | both ways still resident, still exactly `{A,B}`, `cached_final_*` still dirty | **No eviction** |
| Does it write back a peer? | `after_*` backing identical to `before_*` (still seed) | **No writeback** |
| Does it change Status, Cause or the latch? | `0x00088600` / `0x90000020` / `0` before and after | **No change** |
| Does it leave anything in CP0 TagLo/TagHi? | both read `0x00000000`, with no cache operation between the target and the read | **Still zero** |

The claim is withheld by construction unless every row passes hypotheses (a)
through (h), `completed_rows == row_count`, and `fatal_stage == 0`. All three
held.

## Evidence scope

### Directly supported by physical evidence

- The single line `0xBFC00A00`, the exact reached word `0xbc9bffc0` with
  `$a0 = 0xbfc00a40`, on PSP-1000 / 6.60 ME 1.6, Main kernel K0 context,
  interrupt latch suspended, Config `0x480`, TagLo/TagHi explicitly zero:
  no fill, no eviction of either owned way, no writeback of either owned peer,
  no Status / Cause / latch change, and TagLo/TagHi still zero afterwards.
- The D-cache tag format above, including the segment bits inside the tag and
  the three observed states, checked against residents the probe did not create.
- Owned `cache 0x1b` on a dirty K0 Main RAM line writes the line back and
  invalidates it (the cleanup stage), consistent with
  [HW-CACHE-01B-20260907](../CACHE1B_RESULTS.md).

### Supported by source and geometry, not isolated by these rows

- The other three lines the firmware helper addresses — `0xBFC00A40`,
  `0xBFC00A80`, `0xBFC00AC0`. Applying this result to them is a
  **containing-line geometry inference** from the pinned 64-byte / 128-set /
  two-way model, not a measurement. Each selects a different set, and no set
  other than `0x28` was observed.
- Enabled-latch runtime behaviour. The leaf suspends the latch for the whole
  sequence, so only the suspended-latch case was measured. Generalizing to the
  reached enabled-latch context rests on the same argument accepted in
  [HW-CACHE1B-ENABLED-LATCH-20260908](HW-CACHE1B-ENABLED-LATCH-20260908.md),
  where the enabled-latch capture found entry, per-cache and exit samples
  agreeing at `Status=0x00088601` / latch `1` with no cache-semantic difference
  from the disabled-latch rows. That is a generalization, not a direct BFC
  enabled-latch measurement.
- Selector `0x1B` as the D-cache hit writeback-invalidate operation generally.

### Still unmeasured

- **Any BFC cache hit.** No BFC resident is ever constructed by this probe, and
  the runtime cannot construct one through its admitted scalar or `CACHE 0x18`
  paths. Behaviour of `0x1B` against a *resident* BFC line remains entirely
  unmeasured.
- Whether the four-line helper loop behaves identically once the runtime admits
  the first line.
- The LL reservation. It cannot be read architecturally. This probe excludes
  LL/SC instructions entirely and inherits the no-LL assumption; it establishes
  nothing about reservation state.
- **memlmd scratch byte knownness is untouched.** The probe performs no scalar
  BFC read or write, so no `A00..B63` scratch byte was made known and the
  unmapped `400..9ff` gap is unaffected. This record supplies no permission to
  read backing bytes that should stay unknown.
- Whether raw MTIC and `Status.IE` are coupled. `status_entry` is a
  post-`mtic 0` sample of `0x00088600`, while the canonical model reaches
  `0x8600` with the latch enabled; these rows are consistent with coupling but
  do not isolate it. That remains `beads-tud.23.2`.
- Replacement age, invalid-line byte retention, cache locks, other
  privilege / core / alias / geometry forms, DMA, and any bare / K1 / user / ME
  variant.
- **Firmware version boundary.** Probe hardware is PSP-1000 / 6.60 ME 1.6;
  the guest firmware under replay is 6.61. That difference is a documented
  compatibility boundary, not something this capture resolves.

## Lifecycle and postflight

| Step | Log | Result |
|---|---|---|
| Preflight version | `cache1b-preflight-ver.stdout.log` | `PSPLink v3.2.1` |
| Preflight module list | `cache1b-preflight-modlist.stdout.log` | 49 modules |
| Preflight memory | `cache1b-preflight-meminfo.stdout.log` | kernel free `333568` / largest `302080`; user `25149440` |
| Preflight host0 listing | `cache1b-preflight-ls.stdout.log` | only the reviewed PRX, 6890 bytes |
| Load | `cache1b-load.stdout.log` | `UID: 0x0405EF1D Name: pspc1bbfcmiss` |
| Post-run host0 listing | `cache1b-post-ls.stdout.log` | `psprecomp_cache1b_bfc_miss_v3.bin`, 2432 bytes written |
| Postflight version | `cache1b-postflight-ver.stdout.log` | `PSPLink v3.2.1` |
| Postflight module list | `cache1b-postflight-modlist.stdout.log` | 50 modules; the only difference from preflight is `UID: 0x0405EF1D Attr: 0006 - Name: pspc1bbfcmiss` |
| Postflight memory | `cache1b-postflight-meminfo.stdout.log` | kernel free `260608` / largest `229120` while loaded |
| Stop / unload | `cache1b-stop-unload.stdout.log` | `Module Stop/Unload 0x00000000/0x0405EF1D Status 0x00000000` |
| Post-unload memory | `cache1b-unloaded-meminfo.stdout.log` | kernel free back to `333568` / `302080`; **diffs to zero lines** against preflight |
| Post-unload module list | `cache1b-unloaded-modlist.stdout.log` | 49 modules; **diffs to zero lines** against preflight |

Every `.stderr.log` in the capture is empty. The kernel partition free/largest
pair dropped from `333568`/`302080` to `260608`/`229120` while the module was
loaded and returned to exactly `333568`/`302080` after unload; the user
partition stayed at `25149440` throughout. `restore_failed = 0`,
`host_io_skipped = 0`, `unload_permitted = 1`, `output_open_attempted = 1`,
`output_open_result = 0x04058A67`.

## Identities

| Artifact | SHA-256 |
|---|---|
| Raw record, 2432 bytes | `579f6b3928fd0301c3ed380252db1db29275b02947ee1a32800fcc5d8c7631d9` |
| Normalized record | `cc0cd89718938669a08e62daf007f5e99a1b52275e92ce7c342d2db0427379f5` |
| Loaded PRX, 6890 bytes | `2e64b56ff04d933977e9f2f5c0c63565cde33d0ca135ef0254ad9cab96d1c060` |
| Linked ELF, 9404 bytes | `fb00ab6b5d0798bd3e1fc7d99d17713cab498ec1ef8ada607938813fa0000cc0` |
| Source bundle | `52f3254704592baeb843030622ec34f3d483e31d5593374ddf7debeff8a9c62d` |
| Leaf words (572 words) | `2bde5abdc0e3353d36c5caf7eb8acbddc409c7a52f019ecdbe3ec795592583de` |
| Device profile | `docs/hardware-results/PSP-1000-660ME-20260728.profile.json` |

Probe id `psprecomp-cache1b-bfc-miss-v3`, payload version 3, structural
checksum `0x0F14BBF6`. Repository commit `24dcf82` contains the identical
source. Evidence root
`F:\Projects\psprecomp\psp-probe-host\step7-20260912-01`; frozen source at
`cache1b-bfc-source/tools/psp/cache1b_bfc_probe`.

[Lossless normalized record](HW-CACHE1B-BFC-MISS-20260912.json) and
[independent raw review](HW-CACHE1B-BFC-MISS-20260912.root-review.json).

## Reproduction

Rebuild, inspect and test from WSL with the pinned SDK:

```powershell
& 'C:\Windows\System32\wsl.exe' --cd 'F:\Projects\psprecomp\psprecomp\tools\psp\cache1b_bfc_probe' --exec /usr/bin/env PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev PATH=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/bin:/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/psp/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin /usr/bin/make clean all inspect test
```

`all` builds the ELF/PRX and manifest, `inspect` writes `static-inspection.json`
after checking the linked words and BFC taint, and `test` runs the Python suite
and compiles and runs the host lifecycle test. Compare the rebuilt ELF and PRX
SHA-256 against the manifest values above before any staging.

Re-normalize the captured raw record; the output is byte-identical to the
committed JSON:

```sh
python3 normalize_cache1b_bfc_probe.py \
    /mnt/f/Projects/psprecomp/psp-probe-host/step7-20260912-01/cache1b-bfc-raw.bin \
    --manifest psprecomp_cache1b_bfc.manifest.json \
    --output cache1b-bfc-normalized.json
```

Transport used `run-pspsh.ps1` under the evidence root with per-step labels; it
refuses to overwrite an existing log pair.

## Gate status

This record **does not by itself pass any Step 7 gate**. Acceptance for
`beads-tud.23.1` additionally requires bounded runtime admission with meaningful
tests, an unchanged rejection outside the admitted profile, and a repeated
canonical replay showing the next honest failure. None of that is claimed here.
Step 7 remains **1/4**.
