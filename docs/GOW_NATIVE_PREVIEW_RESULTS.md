# GPU-default native God of War preview

October 28, 2026, after native XMB candidate `09b3ded`.
Tracking: `beads-tud.30.13`, `beads-yge2.2`; PLAN remains authoritative.
[Structured receipt](reference-results/GOW-NATIVE-PREVIEW-20261028.json).

The exact-game native build previously defaulted to software rendering. The new
private preview selects GPU rendering in its compiled main and rejects a
software override. Its normal-window launcher requests the already exercised
Vulkan driver, uses normal audio and retains the original guest-time pacing.
VSync defaults on. The window-title source now contains the clean game name;
actual desktop caption/input/audio validation remains pending.

Two frontend objects replace the existing native main/host. The 132-input
closure retains the real CPU, corrected coroutine, memory, allocator, UID,
scheduler and byte-corrected renderer; 130 inputs match the GPU base and128
match the original whole-game build. Unknown-import failure behavior is retained.
No game logic, guest clocks, save contents or success flags are patched.

## Actual bounded execution

A fresh muted/headless process completes 4,502 callbacks through the real
title/New Game/difficulty/opening-to-Attica prefix, without scheduler error.
All 4,502 rows match the retained GPU prefix on frame, virtual milliseconds,
primitive and vertex counts. Its Attica tutorial PNG is byte-identical and was
inspected. A real wrong-software-override process rejects with exit2 before boot.
This validates the exercised prefix, not later gameplay or a full LLE contract.

The observed process uses18.78125 CPU seconds over25.29914 seconds of OS
process lifetime, averaging4.64% across16 logical CPUs. That is an average for
this unpaced opening prefix, not a peak, an original-cadence performance pass or
a matched comparison with the owner's earlier80% observation. These runs predate
the new shared host-reservation instruction. Their historical data is preserved;
future benchmarks use the shared capacity pool and required telemetry.

## Prepared owner experience

`native_preview.py prepare` stages a separate persistent profile without opening
an application or copying the disc image. Its standalone launcher checks frozen
build/executable/owned-input identities, opens a normal960x544 window with audio,
and records actual input, frame costs and whole-process average CPU in `runs/`.
It clears inherited diagnostic/mute/content-bypass environment choices.
Three host-policy tests cover no-launch preflight, changed input rejection and
window/audio/environment/recording defaults using a silent owned Python child;
they do not launch or qualify the game GUI. The actual standalone check passes.

The current private profile is
`G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022\native-preview-owner-20261028-02`.
Its `God of War.lnk`, `README.txt` and `OWNER-CHECKS.md` support early human QA.
SELECT/Back/V is Pause; START/Enter opens PowerUp. Native saves, if reached,
persist under this profile's `ms0`; no existing owner saves were imported.
No owner application was opened during preparation.

## Remaining reference and product scope

The preserved observed0x800 depth-layout prototype now executes the captured
whole job in0.25s. Against the current original C++ software counterpart its
VRAM still differs in410,772 bytes (old native531,225); RAM/GE state/carry retain
their native replay matches. This is an unresolved reference/translation/device
comparison, not a game performance gain or a promoted renderer correction.
The five pending GE prototype files and four unrelated parked files stay intact.
Do not make universal raw-state equality a prerequisite for this early preview.

Human observations, two fresh five-minute active routes, native save/reload
where reached, full graphics/memory/completion contracts, audio/A-V and measured
interactive cadence remain open. Neither this preview nor an old callback total
passes them. Preserve the software build and runnable bounded references.
GPL notices and source/build identities are retained privately; public release
materials and portable release qualification remain separate unfinished work.

Reproduce with `tools/gow_native/native_preview.py build --output <fresh-child>`,
then `prepare --build-receipt <receipt> --image <owned-image> --disc <owned-ISO>
--output <fresh-profile>`. The copied launcher supports `check --profile <path>`
without opening a window. `launch` is the separate owner-facing action.
