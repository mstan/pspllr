# Allegrex Main CACHE selector probe

Status: v3 source-ready pending isolated WSL build/inspection; not executed on PSP hardware. The existing checked-in 7078-byte PRX/manifest/static-inspection artifacts are preserved historical v1 review artifacts, and the rejected v2 hardware-load package remains preserved outside this source tree. Build any v3 package in a copied source tree or clean worktree so historical artifacts are not overwritten. Do not execute a v3 PRX on PSP hardware until root accepts the exact PRX, manifest, static-inspection JSON, and runbook staging. This replacement supersedes `tools/psp/cache_line/`, whose selector contract was based on standard MIPS names and is marked not-ready in that package's `status.json`.

## Evidence boundary

This package is scoped to the Main CPU, kernel mode, owned aligned RAM, and the
PSP-1000 with the pinned `PSP-1000-660ME-20260728.profile.json` trace profile (firmware 6.60 ME-1.6). It does not claim reset cache state, natural
victim order, full geometry, ME behavior, DMA/KIRK/GE visibility, or emulator
truth.

The reboot path in local uOFW source uses selector `0x14` for D-cache
whole-cache writeback/invalidate in `../refs/uofw/src/reboot/hw.c` `sub_01E4`,
and the same selector appears in `../refs/uofw/src/kd/loadcore/cache.S`
`sceKernelDcacheWBinvAll`. The reboot I-cache path in `sub_0928` saves the
interrupt-control latch, disables it with `mtic(0)`, writes zero to TagLo and
TagHi, then loops selector `0x01` and selector `0x03` at 64-byte steps before
restoring the latch. The replacement probe copies that shape directly for the
I-side test and uses the firmware-exported LoadCore cache helpers only to create
safe baselines.

The external PSP developer record at
<https://forums.ps2dev.org/viewtopic.php?t=7426> and the PSPdev Media Engine
source at <https://raw.githubusercontent.com/pspdev/MediaEngine/main/me_stub.S>
are evidence that Allegrex selector names differ from the standard MIPS table.
Those records do not by themselves generalize ME results to Main, so this probe
uses them only to reject the old selector contract and to motivate calibration
of hit selectors `0x19`, `0x1a`, and `0x1b`.

## Genuine unknowns this probe records, but does not settle by assumption

- Whether Main selector `0x01` stores I-cache tag state, invalidates by index,
  or has another Allegrex-specific effect in the tested sequence.
- Whether Main selector `0x03` invalidates an instruction line, a tag-selected
  way, or a broader index-selected state after TagLo/TagHi are zeroed.
- Whether TagLo/TagHi readback is meaningful as a stable seed. The payload saves
  and restores the exact values it reads because excluding side effects is not
  yet justified.
- Which candidate span is sufficient for the tested hardware. The parser records
  span results and never derives cache geometry from Config alone.
- Whether hit selectors `0x19`, `0x1a`, and `0x1b` match the PSP developer ME
  observations on the Main CPU. These cells are calibration only.
- Whether reached selector `0x18` operates on the encoded effective address,
  its containing line, or an implementation-specific alias view. The v3 rows
  record both KSEG0 and KSEG1 operands with the same physical target but do not
  assign semantics.

## Payload contract

`psprecomp_allegrex_cache.prx` is a bare `PSP_MODULE_KERNEL` payload. The v3
source writes one file, `host0:/psprecomp_allegrex_cache_v3.bin`, only after all
trials complete. It never opens `ms0:`, `ef0:`, `flash0:`, or `flash1:` and
never writes flash, idstorage, NAND, game content, or MMIO.

The v3 payload moves the 256 KiB data buffer to an explicit owned user-partition allocation with 4096-byte alignment. The record and executable buffers remain static in the kernel module, and the critical assembly leaves all SysMem calls outside the measured windows. The v3 record still has fixed size 100,592 bytes:

- header: magic `PSPACHE1`, schema/payload version, source/sequence/profile
  SHA-256 digests, module UID, dimensions, completion counters, and fatal stage;
- 24 I-cache trials: 4 candidate spans x 3 owned executable-buffer offsets x 2
  repeats;
- 24 D-cache whole-loop trials: 4 candidate spans x 3 owned data-buffer offsets
  x 2 repeats;
- 240 D-cache way-observation trials: pair2 rows for A/B plus off-index X over
  two repeats, and triple3 calibration rows for A/B/C plus off-index X over one
  repeat;
- 18 hit-calibration trials: 3 selectors x 3 owned data-buffer offsets x 2
  repeats;
- 72 CACHE18 line-observation trials: 3 prior-state setups x 2 observation
  modes x 2 operand aliases x 3 owned data-buffer offsets x 2 repeats.
  These rows serialize in physical C array order; execution ordinals separately
  record the rotated runtime order;
- tail: record size and end magic `0x31484341`.

All raw cache instructions are literal `.word` encodings in `cache_sequences.S`.
The exact allowed cache words are:

- `0xBD610000`: `cache 0x01,0($t3)` inside the reboot I-cache loop;
- `0xBD630000`: `cache 0x03,0($t3)` inside the reboot I-cache loop;
- `0xBCF40000`: `cache 0x14,0($a3)` twice per 64-byte step inside the reached
  reboot D-cache loop at `0x88600b30`;
- `0xBCB40000`: `cache 0x14,0($a1)` for bounded single/double way
  observations at recorded A-line candidate addresses;
- `0xBD78003F`: reached KL4E-family `cache 0x18,63($t3)` shape, with the
  record storing the exact operand base and the derived effective address;
- `0xBC990000`, `0xBC9A0000`, `0xBC9B0000`: hit-calibration selectors
  `0x19`, `0x1a`, and `0x1b` at `0($a0)`.

The I-cache trial writes one return-value function into an owned executable
buffer, uses `sceKernelDcacheWBinvAll` and `sceKernelIcacheClearAll` to make
that version visible, calls it once to warm the line, rewrites the function to a
new return value, and uses `sceKernelDcacheWBinvAll` for the D-side baseline
only. Inside the disabled critical window it calls the function before the raw
cache loop, records `pre_cache_return`, runs the reboot-shaped `0x01`/`0x03`
loop, then calls the function again. Only trials where `pre_cache_return` equals
the initial value qualify the post-loop return as evidence for the `0x01`/`0x03`
effect; if it already equals the modified value, the stale-I precondition was
lost before the measured cache operation.

The D-cache whole-loop trial first uses `sceKernelDcacheWBinvAll` to remove any
stale dirty line, then writes a backing seed through the uncached alias and
issues `sync`. Trial metadata is flushed before the raw leaf. Inside the
disabled critical window the leaf dirties the cached alias, records the
uncached backing before the raw loop, runs the reached reboot-shaped `0x14`
loop, then records uncached and cached observations. The uncached-after value is
the backing-visibility observation for the full loop only.

The D-cache way-observation rows use precomputed cached and uncached aliases for
A, B, optional C, and off-index X. C code flushes/invalidate caches, writes all
backing seeds through uncached aliases, fills record metadata, and flushes that
metadata before entering the raw leaf. The leaf disables interrupts, dirties A
and B for pair rows, dirties A/B/C for triple rows, always dirties X, records
all pre-cache observations through uncached aliases, executes one or two
`cache 0x14` operations at the recorded A-line index address, records backing
visibility after each operation through uncached aliases, then writes one
selected refill value through the selected uncached alias and reads only the
matching cached alias. Pair rows qualify only when A, B, and X still show their
backing seeds before the cache operation; triple rows additionally require C to
show its backing seed. X is an off-index control and selected refills are
independent rows, so a cached refill of A does not evict B/C before their
qualifying observations.


The CACHE18 line-observation rows are additive v3 trials for the reached raw
word `0xBD78003F`. Each row seeds a complete 64-byte target line plus previous
and next-line sentinels through the uncached alias, then executes the literal
`cache 0x18,63($t3)`. Offset 44 in the row is the base operand loaded into
`$t3`; the encoded immediate is recorded separately as `63`, and the effective
address is recorded as `base + 63`. Rows cover both cached-K0 and uncached-K1
operand bases for the same physical target. Prior-state setups are clean
resident, dirty resident, and cold-intended. Observation modes are direct cached
readback after CACHE18 and refill-probe readback after an uncached backing
mutation. The normalizer records full 16-word target-line arrays, previous / next sentinel values, and a separate post-trial `sceKernelDcacheWBinvAll` cleanup readback only as observations.

The D-cache way rows use offsets `{0, 64, 4096}` and span candidates
`{4096, 8192, 16384, 32768}`. The owned data-buffer group bases are
`{0x00000, 0x04000, 0x0a000, 0x16000}` for those spans. For each row,
`A = group_base + offset`, `B = A + span`, `C = B + span`, and
`X = A + 64`; both cached and uncached full pointers are stored in the record.
The largest row uses `group_base 0x16000`, `offset 0x1000`, and
`C = 0x27000`, inside the 256 KiB owned data buffer.

Every raw loop disables interrupts with the already bounded `MFIC/MTIC rd=0`
sequence and restores the exact entry latch before returning to C code. The
I-cache loop also saves TagLo/TagHi before writing zero and restores both before
returning. These fields are recorded in each trial for review.

## Build and static inspection

The source package is prepared for a PSPSDK build. On the build host:

```sh
# Run this in a copied probe source tree, not over the preserved v1 artifact set.
make clean all
make inspect
python test_allegrex_cache_probe.py
```

`make inspect` runs `inspect_allegrex_cache_probe.py` against the linked ELF,
PRX, manifest, and source list. It checks module identity, imports, owned static object sizes/alignment, reduced static image footprint, exact sequence words, forbidden instruction classes,
exclusive `host0:` output, and forbidden storage strings. It does not execute
the PRX.

## Normalization and acceptance

Normalize a raw result with:

```sh
python normalize_allegrex_cache_probe.py \
  psprecomp_allegrex_cache_v3.bin \
  --manifest psprecomp_allegrex_cache.manifest.json \
  --output normalized-allegrex-cache.json
```

The normalizer fails closed on record shape, identity, coordinate drift,
completion counters, tail mismatch, digest mismatch, seed arithmetic mismatch,
and cached/uncached alias or candidate-stride mismatch. It reports interrupt-latch restore mismatches, failed stale-I
preconditions, and failed D-cache dirty-line stale preconditions as anomalies. It records cache-observed values without voting and
without assigning geometry or semantic names beyond the exact selectors
executed.

## Preservation-first PSPLink runbook

Root review must approve the exact PRX, manifest, static-inspection JSON, and
source bundle before hardware execution. The run itself should follow the same
preservation-first PSPLink discipline as the reviewed IRQ/LLSC probes:

1. Start from a clean PSPLink session and record read-only `ver`, `pwd`, `ls`,
   and module-list preflight output.
2. Confirm `host0:/psprecomp_allegrex_cache_v3.bin` is absent.
3. Load the PRX exactly once. Do not reset, reboot, relaunch PSPLink, or run a
   recovery payload if the module faults or fails to return; preserve evidence
   and stop.
4. Copy the raw output outside the served directory before cleanup.
5. Stop/unload only the returned module UID, then confirm module absence and a
   responsive `ver`.
6. Normalize the raw file. A capture is eligible for interpretation only after
   the normalizer succeeds and root accepts the static inspection.
