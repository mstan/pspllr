# CACHE14 and CACHE18 v2 capture

> Historical research/contract record: frontier and next-step statements below describe the investigation at that time. [PLAN.md](../PLAN.md) is the sole current execution plan; [BOOT_RECOVERY.md](BOOT_RECOVERY.md) records the latest canonical checkpoint. Preserve the technical evidence without treating it as a live work queue.

The [independent root review](hardware-results/ALLEGREX-CACHE18-20260906.root-review.json)
accepts this exact payload for one bounded capture. Root reproduced the worker's
clean WSL build byte for byte and reran the positive and rejection tests.
One physical load attempt failed with `0x800200d9` before producing a record.
The PSP remains responsive. See the [load-failure evidence](hardware-results/ALLEGREX-CACHE18-20260906.load-failure.json).
No hardware CACHE observations or runtime cache semantics are admitted.

The smallest device action is to connect the PSP-1000 by USB and launch its
existing PSPLink 3.2.1 in a clean session. The recorded device firmware is
6.60 ME-1.6. The host operator handles the remaining commands.

## Exact package

Package: `F:/Projects/psprecomp/psp-probe-host/allegrex-cache-20260906-02`.
Its `served` directory contains only `psprecomp_allegrex_cache.prx`:

- PRX: 9,046 bytes, SHA-256 `bdd8a91616475416a9ea56b996f4d83276f4d6796e4e8bef99499cf82ac77c37`.
- Manifest: SHA-256 `aff775bcc4808e7f8c2bf8af47bb09cb78c71faba0dbd124514a61d4da6a9f19`.
- Source bundle: SHA-256 `1d8c560591ad47ec7db93559eeb7be2c7f902d5485760917b7176d169e11a7a5`.
- Expected result: `psprecomp_allegrex_cache_v2.bin`, exactly 100,592 bytes.

The parent directory retains the manifest, ELF, static inspection, root review,
build script and log. `source` retains the exact inputs and matching normalizer.
The historical v1 package remains separate and needs its archived v1 normalizer.

## Capture sequence

Use `usbhostfs_pc.exe` and `pspsh.exe` from
`F:/Projects/psprecomp/psp-probe-host/toolchains/psplinkusb-v3.2.1-windows/root/psplinkusb-windows`.

1. Once device readiness is confirmed, start `usbhostfs_pc.exe -n .` with
   the package's `served` directory as working directory, a hidden window,
   and stdout/stderr logs in the parent. Check the host root before reusing
   any existing transport process.
2. Preserve the output of `pspsh.exe -n -e ver`, `pwd`, `ls`, and `modlist`.
   Confirm the expected PSPLink version, clean module list, exact host0 PRX,
   and absence of a result file.
3. Load once: `pspsh.exe -n -e ./psprecomp_allegrex_cache.prx`.
   Preserve the returned module UID and load/start status. On fault, timeout,
   or nonreturn, preserve evidence and stop; do not reset or load another probe.
4. Preserve the raw result outside `served`, then stop/unload only the returned
   UID with `modstun UID`. Preserve that result and the subsequent `modlist`
   and `ver` outputs.
5. From the package's `source/tools/psp/allegrex_cache_probe`, run:

   ```text
   python normalize_allegrex_cache_probe.py PRESERVED_RAW --manifest STAGED_MANIFEST --output FRESH_NORMALIZED_JSON
   ```

Review record identity, completion, interrupt restoration, stale preconditions,
all 72 CACHE18 rows and the earlier CACHE14/way/hit rows before interpreting
behavior. Cold-intended rows do not prove private tag state. SDK cleanup
observations are separate from raw CACHE18 observations. The exact instruction
is `cache 0x18,63(t3)`; the test targets a line's last byte, while the isolated
KL4E diagnostic reached effective address `0xa8100044`. Record that alignment
scope explicitly when considering any runtime admission.

This package prepares hardware evidence. The XMB goal remains incomplete:
canonical boot stops at CACHE14 after 4,128 steps and has produced no image.

## Physical load result

The connected Sony PSP Type B responded through PSPLink 3.2.1. The exact v2
payload failed to load with `SCE_KERNEL_ERROR_MEMBLOCK_ALLOC_FAILED`
(`0x800200d9`). Its linked image extent is 379,120 bytes; read-only `meminfo`
reported kernel total free 333,824 bytes and largest free block 302,080 bytes.
User partition 2 had 25,149,440 bytes free. The before/after module lists are
byte-identical and post-failure `ver` responds normally. No result file exists.

The one-attempt capture is stopped. The next package must reduce kernel
allocation requirements while preserving the actual trials, receive a fresh
independent build/review, and use a separate package and capture directory.
