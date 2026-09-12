# CP0 Status IM2 capture, 2026-09-08

`tools/psp/cp0_status_im2_probe` was independently rebuilt from the frozen
source archive and loaded once through PSPLink v3.2.1. The returned UID
`0x04083F4F` was stopped/unloaded successfully; the captured PSPLink version,
module list, and memory report matched their pre-load values.

The lossless raw record is external to the repository at
`../psp-probe-host/cp0-status-im2-20260908-01/capture-01/psprecomp_cp0_status_im2_v1.bin`.
It is 236 bytes with SHA-256
`531aaeeaed45e944f806cd2ac93a463ae4e9e9ca2e37a71db7e0974c777ed985`.

| Field | Captured value |
| --- | --- |
| Entry MFIC latch | `1` |
| Entry Status | `0x00088600` |
| Requested Status | `0x00088600` (`entry | 0x200`) |
| Zero-NOP Status readback | `0x00088600` |
| Four-NOP Status readback | `0x00088600` |
| Status after exact restore, before latch restore | `0x00088600` |
| Final Status after latch restore | `0x00088601` |

The live entry already had IM2 set, so this confirms only that the exact
instruction is accepted as a no-op in this captured state. It does **not**
measure the canonical firmware transition `0x00008400 -> 0x00008600`, and it
must not broaden the runtime Status admission yet. Restoring the saved MFIC
latch last changes Status IE in this PSPLink context; that postcondition is
retained as raw evidence rather than treated as a failed record repair.

The next smallest hardware action is a separately reviewed probe that creates
one temporary `IM2-clear` state, observes it, applies the exact set form, and
restores the original Status before restoring the latch. That would measure a
transition but remains a new device action, not an inference from this record.
