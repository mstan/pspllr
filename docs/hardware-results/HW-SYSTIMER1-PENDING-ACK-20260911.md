# SYSTIMER1 pending, Cause.IP2 and timer-data acknowledgement

The corrected v2 probe captured an owned SYSTIMER1 event on the PSP-1000
running 6.60 ME and PSPLink 3.2.1. Root checked the 808 raw bytes independently
of the normalizer, including checksum, source identities, ownership, raw latch
snapshots, callback counts, and cleanup results.

| Observation | INTC pending `BC300004` | Cause | IRQ latch |
|---|---|---|---|
| Before start | `00000000` | `90000020` | 1 |
| Pending, before handler | `00010000` | `90000420` | 0 |
| After one base-time read at `BC500014` | `00010000` | `90000420` | 0 |
| After one timer-data read at `BC500010` | `00000000` | `90000020` | 0 |
| After restoring interrupts | `00000000` | `90000020` | 1 |

INTC enable word `E7F905DF` remained unchanged through these observations and
enabled bit 16. All three recorded callback counts before restoration were
zero. The base-time read returned `0100FFA5`; timer data returned `01C0FFFF`.
The latter read was followed by both bank-0 bit 16 and Cause.IP2 clearing.
This is direct evidence for the measured SYSTIMER1 sequence, not a general
rule for other timer instances or register widths.

One later firmware callback occurred, with count 65,846 and the correct timer
ID/common pointer. It does not prove which recurrence mechanism produced that
later event. The bounded poll consumed 301,425 Count ticks after StartCount
returned; this does not establish an exact timer frequency or arm deadline.
No Count, Compare, Status, timer-register or INTC-register writes were issued
directly by the probe. Firmware APIs owned allocation, arming and cleanup.

The interrupt APIs also changed observed Status from `00088601` to `00088600`
and back. That API-level observation does not isolate whether raw MTIC and
Status.IE are coupled; the imported implementation and older raw probes are
being audited separately. It must not silently change the CPU model.

| Artifact | SHA-256 |
|---|---|
| Raw, 808 bytes | `625d878053d24552032ce3425664b8aa0a54852d754ea39b1a43984742d177a4` |
| Loaded PRX | `daeddef759b8eb830c80bc5afbb0cbca71465f43848e694b4fcf90ce96f6be0b` |
| Linked ELF | `cff2d7b49e23b90845ad14a65c939e2ed48222722714f1da311413c44f1962d1` |
| Source bundle | `85adfb885d3cf07372a2ed2a55de7a3a0d25411ba1c3866d6d51ed6487fc8f72` |

[Lossless normalized record](HW-SYSTIMER1-PENDING-ACK-20260911.json) and
[independent raw review](HW-SYSTIMER1-PENDING-ACK-20260911.root-review.json).
Frozen source, artifacts and logs are under
`F:\Projects\psprecomp\psp-probe-host\step7-20260911-01`, using the
`pendingack-corrected-*` names. UID `04083F07` stopped/unloaded successfully.
The version, 49-module list and free-memory reports match before and after.
Cleanup clear-handler, stop and free all returned zero. The raw format does
not store write/close return values; the untouched record and separate
transport/unload logs supply distinct evidence.

The first v2 capture is rejected, raw SHA-256
`3c810210fd417049f579ad571375cea4a8deb2d47dc8c5d871a9b232e3ee7797`.
The writer hashed before filling its output-open fields. Root preserved the
failed raw and frozen source under the original `pendingack-*` names, then
added an assertion over the actual bytes passed to mocked `sceIoWrite`.
That assertion failed before the fix and passed afterward. No recorded bytes
or checksum were repaired. Both attempts restored the PSP baseline exactly.

Root reproduced the PSP build, linked instruction inspection, 10 parser tests
and 17 lifecycle tests. GPT-5.5 high implemented the probe; Luna xhigh hardened
the parser. Root required and verified corrections to lifecycle restoration,
raw qualification, source identity and emitted-record integrity. This capture
does not pass a canonical emulator interrupt gate: Step 7 remains 1/4.
