# Native ATRAC active-stream state restoration

Source53 / `beads-tud.30.17.30`, based on PR40
`69c51beac6b8a87ae75b50f1790d2e3503579df6`. The controlled SDK regression and affected MMX current-build state checks pass.
Runtime cost is neutral/inconclusive at the measured scope; whole H5 and final
release remain open.

The retained Source51 caller reads its actual ATRAC3 RIFF through guest file
I/O, starts with 2,048 bytes in a guarded 4,096-byte buffer, and performs 128
reported-offset refills and decodes. The state cut pauses at the 101st SDK
Decode import, after 100 successful decodes, nonzero PCM history and the current
row's completed refill. The observation breakpoint is removed before the
existing `game.state.save` / `game.state.load` operations, both with `wait:true`.
No guest memory, registers, IDs or output samples are seeded.

The old native build restores the report, stream buffer, PC, ticks, guest time
and clock exactly, but its continuation changes 2,555 PCM bytes: 2,534 in row 100
and 21 in row 101. Rows 102 through 127 recover. All call metadata, raw time words, guards
and ABI masks remain exact. Immediate memory equality therefore did not establish
decoder restoration. The original-library control's complete 590,720-byte report
is byte-identical to its uninterrupted run, including raw guest times. That
frontend shares the adopted kernel and native `sceAudiocodec`; it is not an
independent codec or hardware oracle.

The correction retains compressed packets and actual Decode parameters/results
for each native **Atrac2** decoder epoch. Loading recreates the same decoder and
replays that history without writing guest PCM, rejecting inconsistent replay
metadata. All four native call sites participate: normal/skipped frames,
low-level decoding, and regular/assembled SAS packets. Null-output skips and
mono SAS arguments are preserved. Decoder recreation clears history; ordinary
cursor-only seeks retain it, matching the existing decoder lifetime. The original
`sceAudiocodec` state adapter and legacy `Atrac` class are unchanged.

The corrected SDK's entire 590,720-byte report now equals the uninterrupted native
reference, including all raw time words, 128 guarded PCM slots and all 649 zero
ABI masks. Its 524,012 produced PCM bytes have SHA256
`8b1c897542724aed6fffd7d5d5789dc14d75f0f661550a280989bf52c7511604`.
The final stream buffer is exact. The observed compressed state file grows from
102,532 to 105,435 bytes. This is one finite snapshot measurement: compressed
history storage and replay work grow until decoder recreation or destruction;
no bounded long-epoch cost is established. Old Atrac2 snapshots reject at section
version 5; no migration is required. SDK processes are deliberately stopped while
paused, so this does not claim normal process exit.

## Reproducing the finite caller

The MIT fixture source is in [atrac/refill](../tools/pspref/atrac/refill/input_guest.c),
using the same assembly ABI caller layout as the committed Controller lifecycle
fixture. With the existing PSPSDK environment:

```sh
cd tools/pspref/atrac/refill
make -f input_guest.mk input-atrac-refill.elf symbols.txt
```

Stage the private retained 287,052-byte `encoded-input.bin` at
`ms0:/encoded-input.bin`, SHA256
`63bca7285b811a46d022f087a77a36108ca7f97e954fb85b9f702f1188315251`.
It is stereo ATRAC3, 44.1kHz, block alignment 304. The private encoded input and firmware, and the generated ELF, are not included
with this fixture. The caller performs actual AV-module initialization; its
returns alone do not prove original-module execution. The original arm also
requires the admitted private library described in the
[service-selection results](PSPLLR_SERVICE_SELECTION_RESULTS.md).

Use a fresh private profile and the existing headless SDK/debugger route.
`contract_waiting` follows real module initialization and initial file I/O;
`contract_finished` exposes one final report, including genuine setup/API
failures. `contract_report` carries its size at byte 12 (590,720 bytes), with rows
at 384 and PCM at 50,048; `contract_stream` is a separately guarded 4,224-byte region.
Capture an uninterrupted run, then repeat with the cut described above. Require
actual original-module/import-entry witnesses in that arm, immediate restoration,
and final full-report/PCM/guard/ABI agreement against each arm's own uninterrupted
reference. A completed report or save/load response alone is insufficient.

## Consumer and cost result

The current MMX window build is 38,316,032 bytes, SHA256
`85506b7be58e0cfed481d8b6c3647027efc921b88e680d32f1293b37c40bd1d2`.
All 69 prior Source52 frozen inputs agree except the correctly derived diagnostic
Runtime identity literal; the three native ATRAC files are added. The accepted
AOT source `385277a1d623ed3f9258b391a1d019b8222aefae30fdc4a12bc25725bc42d7da`
is unchanged. The default correctness path has no new opt-in switch.

Six matched 80-guest-second runs used one host/configuration, affinity 3, normal
exit 0 and no CPU-rate cap or own compiler overlap. Each produces the same
14,117,632 PCM bytes (SHA256
`9fa3b00331959349dc52a7f1d7be2378062ba361c53121904f98e850757c67a8`)
and exact highway capture. CPU process seconds are:

| Pair | Baseline | Candidate | Candidate difference |
|---|---:|---:|---:|
| A1/B1 | 14.093750 | 15.546875 | +10.31% |
| A2/B2 | 14.500000 | 14.468750 | -0.22% |
| A3/B3 | 17.328125 | 15.875000 | -8.39% |

Baseline high/low variation is 22.95%. The initial increase does not reproduce;
these mixed measurements are neutral/inconclusive, with no speedup claim.
All manifests complete 4,797 checkpoints at 80,029,178 guest us. CPU policy and
rejection flags agree, but B2 retains 2,840,194 interpreted dispatches versus
2,840,197 in the other runs. B2 also has two additional sampled-RAM hash
differences (the same 0x089d0000-0x089d3fff span at checkpoints 2676 and 4724)
beyond differences already present between baselines. Their cause is unproven;
this is not a full-machine equality or termination-only claim. The six boot
recordings are retained unreplayed.

One existing gameplay case saves at about 72 guest seconds while holding Right,
advances to about 75, loads the current-build state and continues visibly along
the highway. The compressed state is 6,942,925 bytes. The actual load recording
has a 36,045,329-byte execution baseline at 72,104,595 us with Right held. A fresh
process verifies all 1,196 declared sampled checkpoints and captured input/events
through 92,057,862 us. Both processes exit normally with code 0; root inspected
the two gameplay captures. Replay uses recorded external filesystem/CMD14 entropy
responses, not independently repeated live host-filesystem behavior. These are
current-build save/load and sampled continuation checks, not stage completion,
progression-slot saving, full-machine equality or a performance measurement.

Exact source/binary/settings identities, raw SDK reports, six per-game samples,
state results and explicit limits are indexed in
[the result record](reference-results/PSPLLR-ATRAC-ACTIVE-STATE-20261102.json).

Legacy Atrac state behavior, long decoder epochs, independent codec accuracy,
SAS/ME counterpart processing, other hosts/consumers, full audio/A-V quality and
whole H5 remain unqualified. Accepted AOT/residual policy, JIT/IR disablement,
owner saves/profiles and current delivery packages are preserved.
