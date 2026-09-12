# CP0 Status IM2 transition capture, 2026-09-08

The dedicated transition PRX was independently rebuilt, loaded once through
PSPLink v3.2.1, and its returned UID `0x0405EF65` was stopped/unloaded. The
PSPLink version, module list, and memory report matched before and after.

Raw capture: `../psp-probe-host/cp0-status-im2-transition-20260908-02/capture-01/psprecomp_cp0_status_im2_transition_v1.bin`,
264 bytes, SHA-256
`faeadd3b9e69709a047d062f6d2fc51675a8338bf7613af5bd4cc80f61cb24ad`.

| Operation | Requested | Zero-NOP | Four-NOP |
| --- | --- | --- | --- |
| temporary clear | `0x00088400` | `0x00088400` | `0x00088400` |
| exact set (`clear | 0x200`) | `0x00088600` | `0x00088600` | `0x00088600` |

Entry Status was `0x00088600`; the saved Status read back exactly after its
restore and before the saved MFIC latch was restored. This qualifies only the
literal Main-kernel `old | 0x200` form with no live LL, a disabled latch, no
pending Cause.IP, and no exception level. It does not qualify delivery,
acknowledgement, general Status masks, timer behavior, user mode, or ME mode.
