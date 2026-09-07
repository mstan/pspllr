# Allegrex CACHE18 probe research

## Boundary evidence

Root's isolated 6.61 SysMem KL4E diagnostic reaches `PC=0x886023d8` after 2,354 retired instructions and stops on raw word `0xbd78003f`. The report is `build-recovery/kl4e-original-guest-root/run/last_run_report.json`. At the stop, `$t3=0xa8100005`, so the encoded `cache 0x18,63($t3)` operand effective address is `0xa8100044`, not the base register value.

The local reboot input for this evidence is `../dumps/firmware661/out/PSARDUMPER/reboot_01g.bin`, size 77,320, SHA-256 `89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4`. Local primary references matching the reached selector shape are:

- `../refs/uofw/src/reboot/main.c:838`: `pspCache(0x18, t3 + 63)` in the reboot KL4E path.
- `../refs/uofw/src/kd/sysmem/start.S:3470`: `cache 0x18, 63($t3)`.
- `../refs/uofw/src/kd/loadexec/kl4e.S:450`: related KL4E decoder path with selector `0x18`.
- `../refs/uofw/src/reboot/unk.c:5278..5287`: additional selector `0x18` loop shape over adjacent 64-byte regions.

## Probe design

`tools/psp/allegrex_cache_probe` now has a v3 source layout for additive CACHE18 trials. Existing checked-in v1 PRX/manifest/static-inspection artifacts are historical and were left in place. The v2 isolated package at `../psp-probe-host/allegrex-cache-20260906-02/source` was root-tested once and failed to load with `0x800200D9` because its static kernel image exceeded the largest free kernel partition block. The v3 source moves only the 256 KiB data buffer to owned user-partition memory while keeping the record and executable buffer static; build and inspection are performed in a fresh isolated `20260906-03` copy.

The v3 row executes the exact literal word `0xbd78003f` in `cache_sequences.S`, loading the base operand from row offset 44 and relying on the encoded immediate `63`. The row separately records `cache_operand_base`, `cache_encoded_immediate`, and `cache_effective_address`, so a double-offset bug where the base was prebiased by 63 is rejected by the normalizer.

The v3 record is 100,592 bytes and contains 72 CACHE18 rows:

- 3 prior-state setups: clean resident, dirty resident, cold-intended.
- 2 observation modes: direct cached read after CACHE18, and refill-probe cached read after an uncached backing mutation.
- 2 operand aliases: cached KSEG0 and uncached KSEG1 base operands for the same physical target.
- 3 owned data-buffer offsets and 2 repeats.

Each row seeds and records a full 64-byte target line, plus previous-line and next-line sentinels. The row also records a separate `sceKernelDcacheWBinvAll` cleanup readback after the raw-leaf observation. That cleanup readback is an SDK-dependent marker for later review of dirty-mark behavior; it is not treated as direct CACHE18 semantics.

The serialized CACHE18 array order is the physical C array order: repeat, natural offset index, operand alias, state, observation mode. The runtime execution order still rotates offsets, and the normalizer checks the `execution_ordinal` permutation separately. This avoids rejecting a valid hardware capture simply because execution order and serialized array order differ.

## Scope limits

The probe records observations only. It does not admit runtime CACHE18 semantics, reset cache state, geometry, allocation, invalidation, writeback, alias behavior, or dirty-bit behavior into the emulator.

The cold rows are an intended absence of a prior cached access after `sceKernelDcacheWBinvAll`; they do not prove a hardware tag-miss state because the payload does not read private cache tags. Alias rows cover KSEG0 and KSEG1 operands for the same physical target, but they do not prove the future canonical alias at the boot KL4E call site.

## Validation performed here

Python structural checks passed in the source workspace:

```powershell
python -m py_compile tools/psp/allegrex_cache_probe/generate_build_id.py tools/psp/allegrex_cache_probe/normalize_allegrex_cache_probe.py tools/psp/allegrex_cache_probe/inspect_allegrex_cache_probe.py tools/psp/allegrex_cache_probe/test_allegrex_cache_probe.py
python tools/psp/allegrex_cache_probe/test_allegrex_cache_probe.py
```

The tests verify the v3 size contract, full-line normalizer fixture, cached/uncached operand alias rows, physical C array serialization versus rotated runtime ordinals, the double-offset operand rejection, allowed literal `0xbd78003f`, and inspector rejection if the CACHE18 immediate changes.

The v3 PSPSDK build, static inspection, and probe tests are run in an isolated WSL source copy `../psp-probe-host/allegrex-cache-20260906-03/source` using `PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev`. The build is intentionally not run in the checked-in source package so the preserved v1 artifacts are not overwritten.

## Build and inspection instructions for a PSPSDK host

Use a copied source tree or clean worktree. From the copied `tools/psp/allegrex_cache_probe` directory:

```sh
make clean all
make inspect
python test_allegrex_cache_probe.py
```

Then normalize a hardware capture with:

```sh
python normalize_allegrex_cache_probe.py   psprecomp_allegrex_cache_v3.bin   --manifest psprecomp_allegrex_cache.manifest.json   --output normalized-allegrex-cache18-v3.json
```

## Review risks

- Root independently reviewed the v2 linked ELF/PRX before the failed load attempt. The v3 dynamic-data source requires a fresh isolated rebuild and independent root acceptance before any further hardware attempt.
- The post-cleanup readback depends on SDK `sceKernelDcacheWBinvAll`; it is intentionally recorded separately from the raw CACHE18 observations.
- The probe still cannot observe private cache tag state directly.
- Interpreting v3 rows for emulator admission requires independent root review of the built PRX, manifest, static-inspection JSON, and actual hardware capture.

## V3 acceptance

Root completed two clean WSL builds with identical artifacts, passed linked
inspection and host rejection tests, and independently exercised the actual
allocation helpers with mocked SDK failures and owned host memory. The
[accepted v3 runbook](ALLEGREX_CACHE18_V3_CAPTURE.md) and
[root review](hardware-results/ALLEGREX-CACHE18-V3.root-review.json) identify the
exact 9,930-byte PRX and 116,988-byte kernel image. This acceptance supersedes
the source README snapshot's pre-build status only for those exact artifacts.
No v3 hardware result is available yet.
