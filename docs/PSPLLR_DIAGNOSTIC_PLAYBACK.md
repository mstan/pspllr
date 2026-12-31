# Diagnostic recording and playback

In a player's build recording is off until "Diagnostic recording" is ticked on the Mods page. Early versions
had it on by default and saved that like a choice; the menu switches it off once in such a profile, says so,
and leaves a small file, `recording-default-off.txt`, so that it never does it again. Recordings stay.

Diagnostic-enabled MMX playtest builds record automatically unless their owned
session selects `diagnostic_mode: "off"`. Play normally, reproduce the problem,
and close the game window normally so the bounded writer can drain and mark the
current segment complete. Identify the build used. Interrupted and writer-error
captures remain useful evidence, but an incomplete segment cannot be replayed as
a complete baseline.

Check for `REC` in the game window title, reproduce the problem, then close the
window normally. Collect the **whole `diagnostics/` parent folder** beside the
diagnostic executable, or the session's explicit `diagnostic_record` root. A
state restore can create several `session-<timestamp>` segment folders; keep all
of them together so the pre-load and post-load history is retained. `ERROR`
means recording stopped; the game can continue, but that capture is incomplete.
Keep manifests, sidecars, baselines and `initial/` files together rather than
collecting only `events.pprec`.

A session contains `manifest.json`, the original `record-session.json`,
`events.pprec`, `checkpoints.jsonl` and the initial settings/Memory Stick/NAND
profile. Enhancement-enabled builds also freeze their effective mod selection in
`initial/mod-selection.json`. Replay uses this snapshot, preserving the player's
live settings. Consumed drawable sizes are recorded with their frame boundary
and guest time so adaptive resizing can be reproduced.
The manifest pins every input file, ISO identity, executable/runtime
source identity, native backends, PSP model and checkpoint policy. It never copies
an ISO file. Initial profiles and state baselines can contain private saves,
settings, firmware and guest memory: keep these diagnostic folders private
rather than adding them to a public source PR.

After a successful current-build state load, recording closes the old segment
and starts a fresh state-origin segment. Its `baseline.ppst` is an exact-build
snapshot of the restored machine; the manifest pins that file and explicitly
records the held controller latch which the adopted save-state format omits.
The new segment copies the current initial profile, restarts checkpoint sequence
numbers and retains absolute guest time and the restored RTC. A prefix with
uncheckpointed events is labelled incomplete instead of being silently verified.
A failed restore or a failed successor capture cannot rewrite an already-closed
segment's manifest.

Replay one complete segment at a time. A state-origin replay requires the exact
same executable/runtime and pinned snapshot; the native runtime restores the
baseline and held input before consuming the segment's events. Old save-state
compatibility and conversion are not supported or required. There is no timeline
scrubber or cross-segment seek in this feature.

Use the matching playtest executable and your matching external ISO:

```text
python tools/pspref/replay_diagnostic.py <session-folder> --exe <PSPLLR.exe> --image <MMX-USA-v1.01.iso> --output <new-private-directory>
```

The helper follows the existing SNES Mega Man X and shared PSX/Mega Man X4
reproduction flow. It validates the complete recording and identities, then copies
the executable, runtime assets, event/checkpoint stream and initial profile into
a new directory. It never overwrites the recording, personal saves, settings or
an existing output folder. Recorded scripted input, screenshots, audio dumps and
debugger/output paths are removed. PPREPLAY supplies replay input; output paths,
temporary directories and application-data paths point into the private copy.
Automation stays hidden and muted while audio emulation remains enabled.
Record normal gameplay, window resizing and the game's own pause menu. CPU
debugger stepping and `runUntil` are outside the playback contract: those
scheduler operations are not recorded and can change host-loop boundaries.
Such a recording can fail the strict drawable order/time check even when its
earlier sampled CPU/RAM checkpoints match. Keep that divergence as evidence;
do not relax the replay checks or treat it as verified normal play.
Admission uses the native recorder's limits: 256 KiB manifest, 64 KiB session/settings,
4,096 captured files, 64 MiB per file, 192 MiB total and 216,000 frames. Sizes
are checked before input hashing/copying; the owned-process timeout is bounded.

`replay-summary.json` and the printed JSON report one outcome:

| Outcome | Exit | Meaning |
| --- | --- | --- |
| `verified` | 0 | Native playback checked the complete event/checkpoint stream. |
| `diverged` | 3 | A recorded event/checkpoint disagreed; inspect the native reason. |
| `incomplete` | 4 | Playback did not finish or produced no completed native result. |
| `error` | 2 | Invalid/incompatible input, I/O or process/result identity failure. |

`native-result.json` retains the native disposition; `replay.log` retains process
output. Verification checks rotating 16 KiB RAM samples, not a complete machine
state. It establishes neither audio/video quality nor runtime speed, and a clean
process exit alone is insufficient. Final frame and guest-time counts must both
match. The helper stops after the complete native
recording and has a host timeout for an owned process that fails to finish.
PPREPLAY supplies recorded RTC and external filesystem responses as simulation
inputs; completion does not qualify live host filesystem processing.

For an intentional changed-build experiment, add `--candidate`. Only a complete
boot-origin recording is eligible. The executable/runtime source fingerprints
may differ; ISO, settings, native backend/model/CPU policy, event format, file
integrity and all checkpoint/event checks remain required. Both results label
candidate mode and identify the actual executable/runtime. Candidate `verified`
still means declared sampled-checkpoint agreement, not whole-machine equality.
State-origin segments always reject `--candidate`: disposable execution
snapshots remain specific to the exact build that produced them. Candidate mode
never converts or relaxes state compatibility.

Focused helper controls, without a PSP executable or firmware:

```text
python tools/pspref/replay_diagnostic_test.py
python tools/pspref/replay_diagnostic_state_test.py
```

Their runtime-result fixtures are explicit driver doubles. Actual recording,
two fresh matching-build replays, divergence and writer-failure behavior require
the separate built MMX qualification; helper tests do not claim those results.

Current qualification: current-gameplay save/load and committed rewind with
held input each produced a complete state-origin segment. Separate fresh
processes replayed all declared checkpoints for each segment successfully.
This is bounded one-segment restore/replay acceptance, not arbitrary seek or
cross-segment playback. Neither result establishes whole-machine equality,
audiovisual quality, performance, exact runtime timing or old-state compatibility.

The Source58 enhancement build additionally passes a fresh exact-build boot
replay of 5,876 checkpoints/events with six consumed resizes between native
and 32:9, including ordinary in-game pause/resume. Its separate debugger-managed
allocation trace fails the strict drawable-time check and remains unverified.
