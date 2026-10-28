# GoW native GPU candidate

The October 27 candidate runs the real owned UCUS98653 game through title,
difficulty selection, the complete opening movie and Attica combat on Vulkan.
Reviewed captures show movement, attacks, enemies and orb gains. It is a
development candidate; general renderer correctness, full gameplay acceptance,
native saves, original-cadence performance and A/V remain open.
The matched game pictures are visibly usable but fail exact RGB equality;
no rendering tolerance has been introduced to accept those differences.

The existing native game CPU code, corrected coroutine, memory arena, allocator,
UID table and scheduler remain authoritative. The builder retains 130 whole-game
link inputs and recompiles only the two renderer objects with matching vertex
and shader headers. It excludes synthetic packet entry points and test lookup
code. The portable software renderer remains available. No strict runtime target
links donor code.

The packet fixture's small-corpus validator and diagnostic callbacks belong to
that fixture. The game derivation restores the pinned donor's ordinary
`gpu_setup` flow and removes observation callbacks. Device and missing-texture
failures become explicit runtime aborts. This restores general donor operation;
it does not extend the packet evidence to every game GE state. The packet
validator remains unchanged in its separate executable. The first failed link,
which exposed these test-only dependencies, is retained.

## Runnable reference scope

Four authored through-mode, uniform-color triangles cover both windings,
quarter-pixel coordinates and a skewed edge. The native GPU candidate matches
the pinned portable software reference's extracted edge-start/top-left coverage
functions for all four masks. A shifted sample-origin control distinguishes
the supported masks. Input vertices, framebuffer guards, actual dispatch/list
effects and uniform output values are checked separately from coverage.

The maintained Java software GE disagrees with those masks. Its four actual
pixel comparisons remain failed; the second reference does not turn them into
passes. Extracted coverage is not a full software-GE execution and does not
qualify interpolation, textures, depth, clipping, callback delivery or guest
time. No PSP hardware resolves that disagreement here. The build is explicitly
selected as an experimental reference-backed candidate, not promoted as a
fully interchangeable renderer.

The earlier sprite, clear, valid stride-16 transfer, textured-sprite and partial
CPU-write/render-to-texture cases still pass. The invalid stride-2 diagnostic
still differs and remains ineligible. Their runnable references and original
rejections are preserved in [the rectangle results](GE_THROUGH_RECT_RESULTS.md).

## Measured game interval

One fresh process per renderer uses the same executable, owned inputs, action
configuration, nominal guest time, two-worker software budget and muted headless
output. Every one of the common first 4,501 CSV rows matches on callback index,
guest time, primitive count and vertex count. Both end that interval at
105,418.779 guest milliseconds and show the title, difficulty and Attica tutorial.

| Common interval | Software | Vulkan |
|---|---:|---:|
| Host callback interval | 169.366 s | 12.519 s |
| GE wall time, including worker waits | 162.800 s | 5.357 s |
| Presentation wall time | 0 s | 1.057 s |

This demonstrates a large rendering-cost opportunity on the Ryzen 7 9800X3D /
RTX 3080 Ti host. It is an unpaced headless interval, not a fresh-frame FPS,
interactive latency or audio qualification. Per-game campaign data is retained;
there is no XMB or other-title performance claim.

The Vulkan process completes all 6,001 callbacks in 25.781 host seconds with
25.453 process CPU seconds (6.17% average over all 16 logical CPUs). The software
process hits its 180-second wall limit at 4,643 callbacks and remains failed.
Its whole-run CPU total covers different work, so no whole-process CPU savings
ratio is claimed. The common-prefix comparison reuses the retained CSV instead
of starting another long software replay. All three common pictures differ in
RGB bytes; visual inspection alone does not qualify renderer equivalence.

Next, use the donor's existing whole-frame comparison/capture path to isolate
the reached texture/color/coverage differences, then compare the exercised
operation with the maintained reference. Do not accumulate more tiny triangle
experiments or promote the candidate from a usable screenshot. Full-game
ownership/callback cases and the two gameplay routes remain separate work.

## Reproduction

The [structured receipt](reference-results/GOW-NATIVE-GPU-20261027.json) pins
the builds, source derivations, raw comparisons, images and costs. Use fresh
private output directories, owned inputs and the retained dependency closure:

```powershell
$py = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
$tri = 'G:\Temp\Codex\psprecomp\ge-triangles-20261023'
$gow = 'G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022'
& $py -X utf8 -B tools/gow_native/ge_triangles.py coverage-reference --output "$tri\fresh-coverage"
& $py -X utf8 -B tools/gow_native/ge_triangles.py reference --output "$tri\fresh-java"
& $py -X utf8 -B tools/gow_native/ge_triangles.py build --origin center8 --backend gpu --output "$tri\fresh-packet-build"
& $py -X utf8 -B tools/gow_native/build_gpu_game.py --packet-build "$tri\fresh-packet-build\receipt.json" --reference "$tri\fresh-java\receipt.json" --output "$gow\gpu-game-build-fresh"
```

Run `ge_triangles.py run`, `coverage-compare` and `regress` with the build and
reference receipts. The full Java triangle comparison must still fail; the
separate coverage comparison and eligible retained regression cases must pass.
The recorded action configuration pins its executable; a new build needs a
fresh configuration with the new verified binary hash. `run_route.py` keeps
software rendering as its default and requires the explicit whole-game candidate
receipt for `--renderer gpu`. Runs are headless and muted with private profiles
and an explicit two-worker software GE budget. There is no desktop control.

This is private GPL work. Retain the donor notices, the compatible software
reference attribution and licenses. Distribution still requires the applicable
corresponding source and dependency materials. No firmware, game bytes, pixels,
generated shader or executable is committed.
