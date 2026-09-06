# First Allegrex CACHE capture

The [root review](hardware-results/ALLEGREX-CACHE-20260906.root-review.json)
accepts the exact rebuilt probe for one bounded capture. It has not run on
hardware. The source package's earlier “not device-approved” status is superseded
only for the hashes in this review. This supplies evidence for the real reboot
frontier at `0x88600b30`; it does not itself advance firmware or render XMB.

The smallest device action is to connect the PSP-1000 over USB and launch its
existing PSPLink 3.2.1 in a clean session. Its recorded firmware is 6.60 ME-1.6.
The host operator handles the remaining commands. No firmware installation is
needed.

## Staged artifacts

`F:/Projects/psprecomp/psp-probe-host/allegrex-cache-20260906-01/served`
contains only `psprecomp_allegrex_cache.prx`, SHA-256
`91fc2adab7e4154225f6e5fdacd8bcdf0ffd0c305c30b405c667954af28a4133`.
The manifest, ELF, inspection and root review are in its parent directory.
The expected output is `psprecomp_allegrex_cache_v1.bin`, exactly 47,872 bytes.

Use the existing host executables in
`F:/Projects/psprecomp/psp-probe-host/toolchains/psplinkusb-v3.2.1-windows/root/psplinkusb-windows`.
Start `usbhostfs_pc.exe -n .` with the served directory as its working directory,
a hidden window, and stdout/stderr logs in the parent. This limits host0 to the
one-file served directory. Do not reuse an existing transport process without
checking its host root.

## Capture

1. Preserve `pspsh.exe -n -e ver`, `pwd`, `ls` and `modlist` outputs in the
   parent directory. Confirm a responsive clean session, expected PSPLink
   version, correct host0 contents, no existing probe module and no result file.
2. Load once with `pspsh.exe -n -e ./psprecomp_allegrex_cache.prx`. Record the
   returned load/start UID and status. If it faults, times out, or fails to
   return, retain evidence and stop; do not reset or launch another payload.
3. Copy the raw result outside the served directory before cleanup. Stop/unload
   only the returned module UID using `modstun UID`; preserve its result, then
   confirm module absence with `modlist` and responsiveness with `ver`.
4. Use the archived v1 normalizer in
   `F:/Projects/psprecomp/psp-probe-host/allegrex-cache-20260906-01/tools-v1`
   to normalize the preserved raw file. The current source package is v2 and
   does not parse the historical v1 record:

   ```text
   python normalize_allegrex_cache_probe.py PRESERVED_RAW --manifest STAGED_MANIFEST --output FRESH_NORMALIZED_JSON
   ```

Interpret individual rows only after reviewing identity, completion, interrupt
latch restoration and stale-cache preconditions. Paired-way rows record backing
visibility after each operation and one independent cached refill. Whole-loop
and hit-calibration rows provide supporting observations; they cannot establish
per-way behavior by themselves. Record anomalies and unresolved geometry or
replacement assumptions without converting them into runtime semantics.
