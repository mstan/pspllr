# CACHE1B BFC miss/no-peer-alias probe

**PAUSED, INCOMPLETE, REJECTED FOR HARDWARE USE.** This checkpoint preserves
unfinished work at the owner's stop request. `main.c` is partly rewritten;
assembly, parser, inspector and tests still describe the rejected earlier
candidate and disagree with the C layout. The assembly still contains forbidden
BFC scalar accesses and BFC cleanup. Do not build or load this directory or its
stale generated artifacts. No version of this probe has been run on hardware.
Resume only with owner authorization and independent review under PLAN.md /
`beads-tud.23.1`. The material below is historical candidate description, not an
accepted contract.

Status: source/build package for review only. Do not run on PSP hardware until root accepts the exact ELF, PRX, manifest, static-inspection JSON, and runbook staging.

This probe targets the reached SysMem instruction shape `0xbc9bffc0`, `cache 0x1b,-64(a0)`, with `a0 = 0xbfc00a40` and effective line `0xbfc00a00`. It measures only that single containing-line miss/no-fill case for a BFC tag while the two D-cache ways for the target set are occupied by owned MainRAM lines. It does not create a cached BFC hit with scalar BFC loads or stores.

The current firmware helper range covers four containing lines: `0xbfc00a00`, `0xbfc00a40`, `0xbfc00a80`, and `0xbfc00ac0`. Applying this probe result across those four operations is a separate source/geometry inference; this package does not measure all four BFC line indexes.

Each row uses a 32 KiB-aligned owned MainRAM window. A is `P + 0x0a00` and B is `P + 0x2a00`, so both occupy the same D-cache set as `0xbfc00a00` under the accepted 64-byte/128-set/two-way geometry. The leaf first reads the target set with `cache 0x10`, reconstructs the line from tag bits plus the probed index bits, and rejects any valid non-MainRAM tag before setup. Valid MainRAM occupants are allowed because setup displaces them with ordinary cache replacement/writeback, while a foreign BFC or unknown device tag would make the experiment unsafe.

The leaf disables and restores the interrupt-control latch with `MTIC`, but it does not write Status. That means the direct BFC record is a suspended-latch measurement; any enabled-latch runtime inference must be made explicitly from the accepted CACHE1B enabled-latch evidence plus this physical-tag miss record. The row records raw Status/Cause/MFIC samples around the measured CACHE word and restores the saved TagLo/TagHi and latch before returning.

No global cache flush is used. Cleanup is bounded to the owned A/B lines and the target BFC line with targeted `CACHE 0x1B,0(t4)` operations after observations. If hardware unexpectedly filled the BFC line, that targeted cleanup invalidates only the measured line; if the target remains a miss, it is a no-op for BFC.

From an isolated source copy with PSPDEV on PATH:

```sh
make clean all
make inspect
python3 test_cache1b_bfc_probe.py
```
