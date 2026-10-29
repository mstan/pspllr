# PSPLLR: native audio job cost and deferred replacement

`beads-tud.30.16.4`, campaign `beads-2wy8.1`, catalog16. Root passes153 source,
raw-output and preservation checks. This slice proposes a precise deferral;
fresh validation passes365 checks and73 pinned artifacts. Root independently
reproduces all365; `.30.16.4` is deferred/unresolved. No audio
optimization candidate, default change or success PR is produced. Native30
remains the explicit frozen production baseline. Catalog16 stays **Open**.

The retained native19 last-checkpoint profile selects audio work:313
`sceAudiocodecDecode` calls/40.4471ms inclusive,3,461 `__sceSasCore`/16.0145ms,
and115 native `sceAtracDecodeData`/5.1744ms. These profiled dispatch costs are
selectors, not production-exclusive CPU shares. Video-codec time is separate.
SAS can perform its actual mix on another host thread, outside that dispatch
interval, so dispatch time alone cannot select a synthesis optimization.

Private diagnostic builds33/34 resolve the missing job cost on the unchanged
muted, reserved MMX startup/movie/title route. All34 native30 frozen source
files remain identical. Four additional private sources add observation only;
reversing every exact edit reconstructs the entire pinned donor bodies. No
guest clock is sampled from the SAS worker. Both builds retain3,950 gap-free
rows without drops:3,636 SAS grains,313 codec calls and one configuration row.
The counters cover the **whole process through normal completion**, including
continuation after the last36-second checkpoint and complete37.021315-second
PCM. They must not be compared with a last-checkpoint dispatch count as though
both intervals ended together.

| Observed job scope | Private33 host ms | Private34 host ms |
|---|---:|---:|
| Actual SAS mix, all3,636 grains | 5.7390 | 5.6481 |
| Voice-mixing portion | 3.3472 | 3.0438 |
| Output/range/clear portion | 2.0855 | 2.2682 |
| Codec dispatch,313 calls | 24.9552 | 29.8741 |
| Actual codec decode portion | 24.6800 | 29.5660 |

The reached SAS configuration uses a separate worker,256-sample mixed-output
grains, two alternating output buffers, dry output and no wet reverb or mute.
3,035 grains have no playing voices; reached unpaused voice types are VAG.
Codec calls use AT3plus,744-byte frames and2,048 stereo samples. These are
observed branches, not a claim about every audio path or gameplay scene.

Private34 adds only the missing queue/completion scopes:3,636 enqueues cost
10.5085ms,11,288 drains33.6644ms, and3,636 finish callbacks35.0274ms, with2,979
condition-variable wait iterations. The finish scope includes drains; output
includes clearing. **Do not sum nested scopes.** All times are steady-clock
host wall observations with instrumentation and preemption, not exclusive CPU
or matched production performance.33/34 are diagnostic variants, not an A/B
optimization comparison; no speedup or regression is inferred.

The synthesis and codec bodies already process whole native jobs and are cheap
on this bounded route. A small host-handoff opportunity exists, but simply
forcing inline SAS work is not an established replacement contract. The actual
source enqueues mixing before `delaySasResult`, whose ME scheduling estimate
reads the live voice state. Mixing can update that state and writes output.
Changing when the work runs can move guest-memory publication and the state
seen by the timing estimate. This is a source-backed reason to preserve those
boundaries, **not a newly reproduced mismatch or a hardware timing claim**.
No package preserving those caller-visible effects has been implemented here.
Defer this optimization slice rather than making an unmeasured thread toggle,
altering gain, skipping state progression or coalescing observable grain
completion. Revisit with a coherent publication/timing boundary or a material
audio bottleneck; this does not prove that no audio optimization exists.

Both diagnostic runs exit0 with complete owned-entry/CPU reports. Complete PCM
and all six guest time/tick/PC/clock checkpoints match production30; five PNGs
match, while the14-second animation varies as in retained baselines. Full RAM
also varies and remains undiagnosed. Each process reports1,647,022 residual
dispatches at exit. These observations establish neither determinism, a new
CPU-coverage percentage nor independent LLE agreement.

Root independently recounts the original route05 WAV:10,674,304 sample values
over121.023855 seconds contain10,662 positive and11,305 negative full-scale
values, totaling21,967. Full-scale values alone do not establish an audio
defect, audible quality or A/V synchronization. The original file/hash is
preserved, with no gain or sample change and no audio-endpoint/device test.

Private32 failed compilation because a timer name shadowed the voice array;
it never ran.33 repairs only that observer identifier. An initial34 preparation
syntax error occurred before source application; its evidence is retained.
Successful33/34 sources, helpers, binaries, raw rows, PCM, reservations and exact
restoration records remain private. All production30 cache source bytes are
restored, with no private audio header. The shared **compiled** cache is still
diagnostic34; use the frozen native30 receipt. Prior original-library/window
builds, all nine parked WIP files, owner saves/sessions, GoW and genuine XMB are
preserved. Window13 remains unopened and Unverified.

The unavailable original SAS/ME closure remains separately deferred under
`.30.17.4`; unsupported-original rejection is unchanged. It did not prevent
these measurements. Final LLE/native comparison remains required/deferred.
No whole-game audio, interactive, progress-save, delivery or catalog gate closes.
The catalog remains1 bounded historical completion,19 partial,13 open and4
parked GoW rows. The [machine-readable receipt](reference-results/PSPLLR-AUDIO-JOB-COST-20261029.json)
retains source/binary/input/runner/reservation identities, raw measurements,
observer limits and the remaining publication/timing work. PLAN is the sole
queue. The same validator directs ONE catalog17 file/media I/O reached-job cost
item after this root reproduction and precise Beads deferral.
