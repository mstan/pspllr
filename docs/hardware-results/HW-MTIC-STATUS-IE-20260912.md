# Allegrex MTIC / MFIC and CP0 Status.IE are one bit

Capture date 2026-09-12. Probe `psprecomp-mtic-status-ie-v1`
(`tools/psp/mtic_status_ie_probe`), PSP-1000 / 6.60 ME 1.6, PSPLink v3.2.1
idle prompt. Evidence ID **HW-MTIC-STATUS-IE-20260912**, qualifying register
entry **HW-MTIC-STATUS-IE-001** under `beads-tud.23.2`.

This record answers open question Q2 of
[BOOT-GAP-ENUMERATION-20260912](../reference-results/BOOT-GAP-ENUMERATION-20260912.md)
(section 7): *is Allegrex `MTIC` literally CP0 `Status` bit 0?* It measures
the Main core in kernel mode at a PSPLink idle prompt, with `Config 0x480`,
`Status 0x00088601`, `Cause 0x90000020` and the interrupt latch enabled at
every row entry. It qualifies nothing about interrupt *delivery*, the
dispatcher, `EBase` entry, `eret`, user mode, the Media Engine or reset state.
**It passes no Step 7 gate by itself.**

## Why this capture exists

| Prior record | What it showed | What it could not show |
|---|---|---|
| `HW-IRQ-002` (2026-07-29) | `MFIC` reads 0 at 0..20 NOPs after `MTIC 0` and 1 after the restore, 384/384 | never read `Status` |
| `HW-CP0-STATUS-IM2-20260908` | `Status 0x00088600` under the suspended latch, `0x00088601` after the `mtic` restore | no `Status` read before the suspend, no immediate read after it |
| `HW-KIRK-ASYNC-IRQ-20260912` v3, the `cache1b` / `cache4` / `systimer` leaves | `Status 0x00088600` with `MFIC 0` in every suspended-latch sample | only ever sampled under a suspended latch |

Two consistent values, never an ordered before/after capture and never the
reverse direction (does an `mtc0 Status` write reach `MFIC`?). Jpcsp models
the two as one bit (`Instructions.java:752-790`); uofw shows the firmware
managing both (`interruptman/end.S:6-9, :21-27, :38-41, :69`) without saying
whether they are the same; PSPRecomp modelled them as separate state and
required **both** in its delivery predicate.

## Design

One register-only leaf, no MMIO, no stack, no call, no `lui` of any address,
no `CACHE`, no LL/SC. Six straight-line paths = three operation classes x two
sample orders, two repetitions, twelve rows. Every operation is followed by an
**immediate** sample whose first read is the very next instruction word, then
eight NOPs, then a **settled** sample. A sample is two `Status` reads and two
`MFIC` reads in the row's order (`status_first`: Status, MFIC, MFIC, Status;
`mfic_first`: MFIC, Status, Status, MFIC) plus `Cause` and `Count`.

| class | op1 | op2 | op3 | op4 |
|---:|---|---|---|---|
| 0 `mtic_suspend_restore` | `mtic $zero,$0` | `mtic entry_latch,$0` | - | - |
| 1 `mtc0_clear_ie` | `mtc0 (entry_status & ~1),Status` | `mtc0 entry_status,Status` | - | - |
| 2 `mtic_zero_mtc0_set_ie` | `mtic $zero,$0` | `mtc0 (latch0_status \| 1),Status` | `mtc0 latch0_status,Status` | `mtic entry_latch,$0` |

`latch0_status` is `Status` read under the suspended latch. Every `Status`
value written is a value read in the same row or that value with bit 0 alone
changed; the static inspector proves this from the linked words (mtc0 source
provenance: 4 read-back, 2 IE-set, 2 IE-clear), proves the word after every
`mtic`/`mtc0` is an `mfc0 Status` or `mfic`, and proves the eight-NOP settle
run before every settled sample. Class 2 refuses to raise `Status.IE` by
`mtc0` while any `Cause.IP` bit is pending (`fatal_stage` 3); that gate was
never hit.

## Result

Claimed `mtic_status_ie_observation_valid`: 12/12 rows, `fatal_stage 0`, zero
anomalies, zero identity errors, zero repetition disagreements, every gating
hypothesis true. The three reported-only hypotheses are also true: no
intra-sample drift, every immediate read equals its settled read, `Cause.IP`
unchanged from entry in every sample.

### Per class, both repetitions and both sample orders identical

| class | entry | after op1 | after op2 | after op3 | after op4 |
|---|---|---|---|---|---|
| 0 `mtic_suspend_restore` | Status `0x00088601`, MFIC 1 | `mtic 0` -> Status **`0x00088600`**, MFIC 0 | `mtic 1` -> Status **`0x00088601`**, MFIC 1 | - | - |
| 1 `mtc0_clear_ie` | Status `0x00088601`, MFIC 1 | `mtc0 0x00088600` -> Status `0x00088600`, MFIC **0** | `mtc0 0x00088601` -> Status `0x00088601`, MFIC **1** | - | - |
| 2 `mtic_zero_mtc0_set_ie` | Status `0x00088601`, MFIC 1 | `mtic 0` -> Status `0x00088600`, MFIC 0 (`latch0_status = 0x00088600`) | `mtc0 0x00088601` -> Status `0x00088601`, MFIC **1** | `mtc0 0x00088600` -> Status `0x00088600`, MFIC **0** | `mtic 1` -> Status `0x00088601`, MFIC 1 |

Every value above is the same in the immediate sample (first read is the
instruction after the operation) and in the settled sample (eight NOPs
later), in both reads of each sample, in both sample orders, and in both
repetitions. `Cause` read `0x90000020` and `Config` `0x00000480` throughout.
`restored_latch == entry_latch == 1` and `restored_status == entry_status ==
0x00088601` in all twelve rows.

### Verdicts (`findings` in the normalized record)

| finding | verdict |
|---|---|
| `coupling_model` | **`status_ie_is_the_interrupt_latch`** |
| Q2a `mtic` writes `Status.IE` | `mtic_writes_status_ie` |
| Q2b `mtc0` clearing `Status.IE` reaches `MFIC` (latch never written by `mtic`) | `mtc0_status_ie_drives_mfic` |
| Q2c `mtc0` setting `Status.IE` under a suspended latch raises `MFIC`, clearing it drops `MFIC` | `mtc0_status_ie_drives_mfic_under_suspended_latch` |
| ordering (Status-first vs MFIC-first first read) | order-independent for all 16 operation sites |
| timing (immediate vs eight NOPs later) | equal for all 32 immediate/settled pairs; no intra-sample drift |

## Measured semantics

For Main-core kernel execution on this device:

1. `mtic rt,$0` writes CP0 `Status` bit 0 with `rt & 1` (inputs 0 and 1
   measured). The write is visible to the very next instruction, whether that
   instruction is `mfc0 Status` or `mfic`.
2. `mfic rt,$0` reads CP0 `Status` bit 0. After an `mtc0 Status` that changes
   bit 0, `mfic` reflects the new value at the very next instruction.
3. There is no separate interrupt-admission latch observable from the CPU:
   every `Status.IE` / `MFIC` pair in 108 samples agreed.

Consequently PSPRecomp's separate `interrupt_control_enabled` state must be
a view of `Status` bit 0, and the delivery predicate reduces from
`latch && Status.IE && ...` to `Status.IE && !EXL && !ERL && (Cause.IP &
Status.IM)`. The runtime admission of this model is separate work under
`beads-tud.23.2` (opt-in profile, profile-off control byte-identical).

## Evidence scope

### Directly supported

* The twelve rows above, on PSP-1000 / 6.60 ME 1.6 at a PSPLink idle prompt,
  Main core, kernel mode, `Config 0x480`, `EXL = ERL = 0`, `Cause.IP = 0`.
* `mtic` inputs 0 and 1; `mtc0 Status` values `0x00088600` and `0x00088601`
  only (bit 0 the sole difference from the entry value).
* Zero-distance visibility in both directions and both read orders.

### Not measured

| Item | Why |
|---|---|
| Interrupt delivery, dispatcher, `EBase` entry, handler, `eret` | the latch was enabled at entry with nothing pending and nothing was delivered; `Cause.IP` stayed 0 |
| Behaviour with `Cause.IP` pending when `Status.IE` is set by `mtc0` | the class-2 gate would have refused; it never fired |
| `mtic` inputs other than 0/1, `mtc0 Status` writes changing bits other than bit 0 | not issued |
| User mode, Media Engine, EXL/ERL set, reset value | not entered; every row required kernel mode with EXL = ERL = 0 |
| PSP-1000 6.60 vs guest 6.61 / 01g boundary | device is 6.60 ME 1.6; the guest profile is 01g / 6.61 |

## Lifecycle and postflight

| Step | Result |
|---|---|
| Preflight | `ver` = `PSPLink v3.2.1`; 49 modules (firmware + PSPLINK + USBHostFS); served dir held only the PRX (9,290 B, SHA-256 `8a121b12...3db9`, matching the manifest) |
| Load | `Load/Start host0:/psprecomp_mtic_status_ie.prx UID: 0x0405EF77 Name: pspmticstatusie` (`module_start` returned 0; record `module_uid` agrees) |
| Record | `host0:/psprecomp_mtic_status_ie_v1.bin`, 5,184 B, `output_open_result 0x04058A01`, `unload_permitted 1`, `restore_failed 0`, `host_io_skipped 0` |
| Stop / unload | `Module Stop/Unload 0x00000000/0x0405EF77 Status 0x00000000` |
| Postflight | `modlist` and `meminfo` byte-identical to preflight (`49ecfac0...`, `f31f5478...`, the same baselines as the KIRK and CACHE1B runs); `ver` identical (`ed8fd70b...`) |
| stderr | every `mtic-*.stderr.log` is empty; `usbhostfs-mtic.stderr.log` carries only the transport's `Connected to device` lines |

Evidence root `../psp-probe-host/step7-20260912-01`: `mtic-status-ie-raw.bin`,
`mtic-status-ie-normalized.json`, `mtic-status-ie-source/` (frozen tree),
`mtic-status-ie-served-preserved/`, `freeze-mtic-status-ie.ps1`, the
`mtic-*.log` pairs and `usbhostfs-mtic.*.log`.

## Identities

| Artifact | SHA-256 |
|---|---|
| Raw record (5,184 B) | `219f696a7be4fecfaeec832cc3881f57d5d17911472e2a745e1ef9b1728156dc` |
| Normalized record | `cbf7d47be8dafefc791b8b2a6c9879e639848361583d84498efcea66cba26828` |
| PRX (9,290 B) | `8a121b12ab160c97b042dd7d8a44783e7692ee0d989cfbf151c57e1116763db9` |
| ELF | `e5be0b41a9d594eb545e24a3960932c28a4563acd635968070c20cddcf3dae33` |
| Source bundle | `255c5f0c562d26576ad6ea9fc7c74382d07d47a964f8bd2be710b521a3dba8cd` |
| Sequence words | `2aae909d8ccd132292f917146252055905bb30d80070ee9c32910021fdd413bd` |
| Leaf words (1,272 words, link address `0x00000524`) | `85b47455cc259007b42cc0a70221f20fe3437da82dbed0fde05b3365f9080fe2` |
| Static inspection | `c6aa5c45417caf85434b34df23fe21911572eacdd79083c6aed4bc46e01b142a` |
| Device profile | `docs/hardware-results/PSP-1000-660ME-20260728.profile.json` = `f267dca871e45756a9579d7054b5df15f0215f3ba63ce2e5aee215bd5feeff1b` |

Module base `0x88230900` (= `leaf_start 0x88230E24` − `0x00000524`), leaf
`0x88230E24`–`0x88232204`, record address `0x882325C0`. Repository commit
with the identical sources: `67270a3`. Normalized record copied to
[HW-MTIC-STATUS-IE-20260912.json](HW-MTIC-STATUS-IE-20260912.json); root
review in
[HW-MTIC-STATUS-IE-20260912.root-review.json](HW-MTIC-STATUS-IE-20260912.root-review.json).
