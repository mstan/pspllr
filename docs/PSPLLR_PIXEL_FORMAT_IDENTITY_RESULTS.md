# Pixel-cache source-format identity

Source 52 / `beads-tud.30.16.11`, over PR 39
`1cf66809299ebdd1d6466963a68a888cd385533c`.

`MakePixelTexture` could return a texture converted under a different PSP source
format. Its hit key included the raw content hash, dimensions and destination
texture format, but omitted the source format. Equal 16-bit bytes in 5551 and 4444
have equal hashes and both convert to RGBA8888, while producing different colors.
For example, `0x801f` produces RGBA bytes `ff0000ff` in 5551 and `ff110088` in 4444.
This failure requires no hash collision.

The common cache entry now stores the source GE format. Hits require that format,
and both creation and retired overwrite initialize/refresh it. New owned game
and XMB builds apply the correction by default. XMB freezes the shared helper and
calls only the identity correction; it does not acquire the game upload policy.
Existing frozen generators retain their old reproducible closures.

Three-frame retirement, content hashing, row-pitch handling, converters, direct
upload, resource destruction and universal fallback are unchanged. The rejected
resource-reuse 44 package stays unadopted. This change does not eliminate general
hash collisions or add early overwrite, content snapshots, a setting or a live
backend switch.

## Compiled failure and correction

Eight compiled test methods pass. The existing five transfer/caller controls
remain, and the added cases execute the emitted game and identity-only XMB
`MakePixelTexture` bodies. They extract actual old/new entry declarations and
the adopted scalar 5551/4444 conversion bodies, including their bit-expansion
helpers. Hashing, other converters and the recording Draw API remain explicit
doubles; these controls do not qualify the GPU driver or independent PSP hardware.

Identical 16-byte images switch 5551 to 4444 and back, with same-format hits and
retained-live-entry checks. Frame 4 exercises the existing retired overwrite and
subsequent repeat/inverse calls. The actual old body and an omitted-format
mutation fail the color check. A stale-format-after-overwrite mutation fails
reuse. The existing wrong-row-pitch rejection also passes. Root reproduced
these controls under the existing MSVC 14.41/SDK 22621 environment.

## Built MMX result

Regenerating the current baseline reproduces all 68 frozen Source 41 inputs and
the builder exactly. The candidate adds the common header and changes the cache
body. Its only other change is the correctly derived 64-character diagnostic
Runtime identity literal; the rest of that implementation is byte-identical.
The accepted 68,550-site AOT source remains SHA256
`385277a1d623ed3f9258b391a1d019b8222aefae30fdc4a12bc25725bc42d7da`.
The fixed build succeeds with 69 frozen inputs; its PE is 38,310,400 bytes, SHA256
`f1f524fb48047997c2099492ba79f58592a58c0094a7c5d5d83daa73422ba7f1`.

The existing 80-guest-second scripted MMX route ran A/B/B/A on one host with equal
fresh settings, input, affinity 3, muted audio and no CPU-rate cap. No task-owned
compiler overlapped these timing samples.

| Run | Package | Process CPU seconds | Host seconds including startup |
|---|---|---:|---:|
| A1 | qualified baseline | 15.250000 | 85.781 |
| B1 | source-format identity | 15.250000 | 82.063 |
| B2 | source-format identity | 14.437500 | 82.250 |
| A2 | qualified baseline | 14.609375 | 82.500 |

CPU pair changes are 0% and -1.17647%, within the 4.385% baseline high/low spread.
Treat this as neutral/inconclusive, with no speedup or universal FPS claim.
All four processes exit normally. The full 14,117,632 PCM bytes, 79-second PNG and
CPU-policy reports match byte-for-byte; root viewed actual active highway X.
PCM SHA256 is
`9fa3b00331959349dc52a7f1d7be2378062ba361c53121904f98e850757c67a8`.

Each diagnostic recording completes 4,797 sampled checkpoints through 80,029,178
guest microseconds. They are retained but unreplayed, and are not full-machine
equivalence. No actual MMX 5551/4444 switch, stage clear, broader mechanics,
audio-quality/A-V, new AOT coverage or full-game acceptance is claimed.

## XMB and publication

XMB generation preserves all 45 prior frozen native inputs and adds only the
identity-corrected common cache source/header. The new 47-input build succeeds;
its 51,390,464-byte PE has SHA256
`6a63e40590f34fc8eff7358c16af1864b458462a64c7c539d8c8ac73a4442034`.
The existing owned XMB route passes Saved Data Utility, return to Game,
Video/Memory Stick and return to Game. All five actual captures receive root
visual review; four real input down/up pulses and current-build serializer
measure/write/verify pass. VSH load remains refused. The route deliberately
loses its owned core to test retained debugger context; it is not a normal-exit
or performance claim. Both consumer cases are hidden/muted and use private
profiles. Final review/publication remains separate.
Current packages, owner settings/saves, sessions, held work and the accepted
MMX CPU residual remain unchanged.

This is a bounded native-job correctness fix. Catalog12/H3, the other HLE areas,
consumer acceptance and final release remain open. Future game delivery must
also apply the current widescreen-default rule, prefer adaptive Fit to screen
where supported and preserve explicit saved aspect/mod choices.

[Structured evidence](reference-results/PSPLLR-PIXEL-FORMAT-IDENTITY-20261102.json).
