# CACHE8 unaligned containing-line capture, 2026-09-07

Status: accepted physical capture after independent root review and rebuild. The accepted probe source is commit `f544344` (`Add reviewed owned-buffer CACHE8 containing-line PSP probe`). The separately qualified runtime integration is accepted under `beads-tud.20`; its evidence is recorded below. The older aligned CACHE8 evidence remains immutable and is not rewritten by this capture.

Probe `psprecomp-cache8-icache-unaligned-v1` ran on the connected PSP-1000 under the recorded PSPLink profile. It executes exactly `CACHE 0x08,0(a0)` with instruction word `0xbc880000`, using K0 containing-line operands at offsets `0x00`, `0x28`, and `0x3c`. Offset `0x28` is the actual InterruptMan operand class at PC `0x88024948`, EA `0x88023168`; offset `0x3c` is a last-word stress case only and is not claimed as an observed firmware operand.

The capture package is `../psp-probe-host/cache8-unaligned-20260907-01/capture-01`. The raw 24,088-byte record has SHA-256 `00634e246a5adef9c7ae8639001ee93f2d1ec970e284f3d383e184879af2ba56`; the normalized JSON has SHA-256 `bdd4bfc89406a3458787ae2361b7dbaf8b3213db096d929f23c31eff8ff0e22b` and reports zero anomalies. The [lossless hardware JSON](hardware-results/HW-CACHE8-UNALIGNED-20260907.json) preserves the raw bytes as hex chunks, all 48 decoded physical rows, the root-final source tuple, transport logs, and independent review notes.

## Probe source and artifact identity

The final source used for capture is preserved at `../psp-probe-host/cache8-unaligned-20260907-01/root-final-source`. Root corrected final-newline and source-binding issues, rebuilt the final tuple, committed its source as `f544344`, and loaded that PRX.

| Artifact | SHA-256 |
|---|---|
| Source bundle | `072cc1665b9364b515ae33d8947c021dd164833349dcc7d8f5f6a90ae4f0911d` |
| Sequence words | `0b980d16cc94e6f76e1bda5a2f225e6bc7a6a81f844ee46acfc6b1427cbe49bf` |
| Trace profile | `f267dca871e45756a9579d7054b5df15f0215f3ba63ce2e5aee215bd5feeff1b` |
| ELF, 9,112 bytes | `ede6a52040df142fd183d6d1b6f9a646ee2e57cabc535d347b7d6294fc75c556` |
| PRX, 5,594 bytes | `9a3d500ff2ec9e1dff94f5d31574fcf10dacc8beabdd85f068aee39eba4531d7` |
| Manifest | `b06b48274794ff484fc29dc5a11277dc57bcf6c29ac25ed3bf3b4ac280e4f093` |
| Static inspection | `840242fe4859e657ce8a60c9ef3c73afa61ac26194d69db9b15b72078276a0f7` |
| Build ID header | `c5598c6ec4f64b7f1b5fd84c03c371df07def43af282e2f9a8df43215aa7d0fe` |
| Raw capture, 24,088 bytes | `00634e246a5adef9c7ae8639001ee93f2d1ec970e284f3d383e184879af2ba56` |
| Normalized capture | `bdd4bfc89406a3458787ae2361b7dbaf8b3213db096d929f23c31eff8ff0e22b` |

Static inspection binds the linked critical leaf at offset `0x00000768`, size 1,036 bytes / 259 words, SHA-256 `845a12676f916f9970e14c96febe10c7fdf428f953339e93f5c75cb7633e3ec4`, with the exact `0xbc880000` CACHE8 word. The live relocated capture records the leaf at `0x88231068..0x88231474`, module UID `0x04064a65`, code window `0x88234000` / `0xa8234000`, and storage `0x88232900..0x8823a900`. Root independently built a second fresh `root-repeat-source` with `-B all inspect test`; ELF, PRX, manifest, static inspection, and `build_id.h` were byte-identical to `root-final-source`. The repeat build log SHA-256 is `92a2f6bac9c8778387fc1d5f55a6a16fb72b75e5cf37ef076e0694134608d943`.

## Probe shape

The matrix has 48 rows:

- operand offset: `0x00`, `0x28`, `0x3c`;
- target mode: resident hit on A or cold miss on M;
- fill order: A then B, or B then A;
- touch mode: none or touch A;
- repeat count: two.

A, B, and M share the I-cache index. C is an off-index I-cache control. M is never fetched before the measured operation. D is an off-index dirty D-cache control line. The measured leaf disables interrupts, saves TagLo/TagHi, establishes stale I-cache preconditions, zeros TagLo/TagHi, executes exactly one `CACHE 0x08,0(a0)`, observes A/B/C/M fetch results, and restores the saved interrupt/tag state. Code mutation is through K1 aliases; the probe does not use MMIO or Count writes.

Root verified 2,832 actual observation words plus 1,536 declared pattern words in the corrected `root-independent-review.json`. Root also independently decoded all 48 rows. A second independent review decoded the raw `struct` layout directly, without importing the normalizer, and matched the normalized scalar/control/outcome fields with zero disagreements.

## Observed effects

Every condition was stable across both repeats. The tuple below is `(C after, B after, A after, M after)` where old code returns 16, A-new code returns 32, and M post-operation code returns 48.

| Operand offset | Target | Rows | Outcome tuple | Meaning |
|---|---|---:|---|---|
| `0x00` | hit A | 8 | `(16, 16, 32, 48)` | A was invalidated and refetched as new code; B/C stayed stale; M fetched post-operation code. |
| `0x28` | hit A | 8 | `(16, 16, 32, 48)` | Same containing-line behavior at reached-shape offset. |
| `0x3c` | hit A | 8 | `(16, 16, 32, 48)` | Same containing-line behavior at last-word stress offset. |
| `0x00` | miss M | 8 | `(16, 16, 16, 48)` | No observed fill or peer invalidation on miss. |
| `0x28` | miss M | 8 | `(16, 16, 16, 48)` | Same miss/no-fill behavior at reached-shape offset. |
| `0x3c` | miss M | 8 | `(16, 16, 16, 48)` | Same miss/no-fill behavior at last-word stress offset. |

The bounded physical result is: for measured K0 containing-line operands under the captured Main-kernel, IRQ-disabled, zero-Tag state, `CACHE 0x08,0(a0)` invalidates a matching resident I-cache line by physical tag. It does not invalidate same-index B or off-index C, and the combined cold-miss rows show no eager fill. The dirty D-cache control retained cached dirty data while K1 backing remained seeded before and after the I-cache operation.

## Transport and cleanup

The loaded module log records `psprecomp_c8u`, UID `0x04064A65`, entry `0x882309FC`, text address `0x88230900`, and segment range `0x88230900..0x88240718`. `stop-unload.log` reports `Module Stop/Unload 0x00000000/0x04064A65 Status 0x00000000`.

Before/after PSPLink version, module list, and free-memory logs are byte-identical:

| Log pair | SHA-256 | Bytes |
|---|---|---:|
| version | `ed8fd70b2fe07b3b8c8bf695b742c8b6d853514419eb984c474b56e03af56484` | 16 |
| modules | `1a007f35a24fef573ab9804d1800606263cc223e681c49cd9920051b4f5cb0c3` | 2,607 |
| memory | `e679106f1f9c619dc35ff7380b388eb599a00428444113c02ceb390c4b0601ee` | 508 |

The temporary host capture checker copied a CACHE1B header leaf offset of 252. This CACHE8 unaligned record stores the leaf pointer at offset 256. Root preserved the raw capture, validated offset 256 and the loaded module independently without rerunning the PSP payload, and cleanup baseline logs remained exact.

## Limits

This capture extends CACHE8 operand coverage to measured offsets `0x00`, `0x28`, and `0x3c` for the exact `0xbc880000` shape. It does not alter the accepted aligned CACHE8 result or its artifact identities.

The scope is the authored kernel probe on PSP-1000 hardware running 6.60 ME-1.6 with the recorded PSPLink profile. Firmware 6.61 supplies the separately pinned boot instruction and operand evidence; it is not the probe image. It does not qualify user mode, Media Engine, K1 or bare operands, nonzero tags, live LL state, alternate cache geometry, replacement age, invalid-line byte/tag retention, lock state, DMA interaction, timing, or interrupt delivery. The capture alone makes no runtime or boot claim; the separate integration below supplies that validation.

## Accepted runtime integration

The separate opt-in `psp-1000-hw-cache8-unaligned-20260907` policy admits only
the measured offsets `0/0x28/0x3c`. The old aligned policy and its rejection
diagnostic remain unchanged. Full containing-line translation/protection
precedes effects; existing core, privilege, IRQ, LL, Config, tag and geometry
guards remain. No replacement-age, invalid-line tag/data, lock or timing
behavior is inferred from the result.

Root's independent runtime replay matches all 2,832 recorded observation
slots (including 24 initialized no-touch slots); 1,536 declared pattern words
were separately checked against the source pattern. The old policy matches
aligned rows and rejects the first offset-`0x28` row. Three focused CTests pass
in 44.54 seconds, including native offset/delay-slot execution, public identity,
unchanged rejection checkpoints and a final-RAM-line containing-address test.

Two fresh public canonical runs reach `MTC0 a3,Status` at `0x88023ef4`
requesting `0x400`, after 13,780,365 instructions / 14,084,733 cycles. Reports
and execution identities repeat byte for byte; selecting the aligned-only
profile reproduces the original `f308f382...` failure report exactly.

Astra independently reviewed GPT-5.5 high's additive canonical regression,
required direct unchanged Status/Cause/LL checks and mandatory raw-evidence
fields, then reproduced both registered new/old frontier CTests. Each derives
fresh firmware inputs and repeats its report and execution identity. The
normal build and six focused memory/runtime/launcher/dispatch/checkpoint tests
pass. The earlier full 88-active-test pass remains valid for this unchanged
runtime implementation; this pass adds and verifies the new frontier test.

[Integration identities and validation record](reference-results/CACHE8-INTEGRATION-20260907.json)
record exact source/artifact hashes and the validation boundary. Reproduce the
two frontier regressions after a RuntimeOnly build with:

```powershell
& 'C:/msys64/mingw64/bin/ctest.exe' --test-dir build-recovery --output-on-failure --no-tests=error -R '^psprecomp-boot-exceptionman-control-cache1a-nmi-cache8(-unaligned)?-cache1b-control14-intc(-status)?-frontier$'
```

The canonical public command is in [BOOT_RECOVERY.md](BOOT_RECOVERY.md).
`beads-tud.21` owns the next Status boundary. Closing this CACHE8 integration
does not pass the remaining Status/CPU gates or change step 6's 3/5 (60%) count.
