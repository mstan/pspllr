# GoW natural progression and acknowledged GPU input

The native *Chains of Olympus* candidate now fires the ballista, burns the ship,
opens the floor and reaches combat in the room below. These transitions use
normal buttons and analog input, without warps, success flags or movie skipping.
Checkpoint, door interaction, native save/reload and two fresh five-minute
acceptance routes remain unqualified.

[PLAN.md](../PLAN.md) owns the next actions. Central `beads-yge2.2` tracks the
playable slice and `beads-tud.30.13` tracks the experimental renderer. The
[structured receipt](reference-results/GOW-NATURAL-PROGRESSION-20261027.json)
pins the actual builds, input, images, failure and comparison evidence.

## Demonstrated progression

A fresh 20,000-callback run of the final guarded native GPU build reuses the
earlier patrol and adds Cross to dismiss the ballista tutorial, followed by
stick-down input. All 14 captures were reviewed: title/difficulty, Attica combat
and orb gains, the tutorial, the firing action, burning ship, floor opening and
return to the playable platform. It ends at the requested frame limit without
a scheduler error. Its 363.834 guest seconds include movie, tutorial and idle;
that total is not a five-minute gameplay pass.

The existing acknowledged host-input channel now has an optional GPU build
selection. It replaces only the host-input object in the selected real GPU game:
131 of 132 direct inputs remain identical, including native CPU/game code,
coroutine, memory, allocator, UID, scheduler and both renderer objects. The
derived host C and channel header match the previously qualified channel bytes.
The admission checks reject packet entries, an unrelated image and a substituted
real-game main object. The software route stays available and remains the default.

A second fresh exploratory run reaches the same ship/floor transition, opens
and returns from the real Power Up pause menu, walks into the opening and loads
the room below. Further attacks/grabs defeat enemies and red orbs reach 260.
It completes its 60,000-callback budget without a scheduler error. The first
19,122 frame/guest-time/primitive/vertex rows equal the static route; the first
difference follows the intentional Start pause at callback 19,120.

Every live command waits for the existing guest-latch acknowledgement and
releases held input. The original runtime records the actual consumed input,
including its observed RTC and end marker, for replay. This is host-input
transport, not another CPU/kernel or a guest-state modification. Selected
progression images were reviewed; all 500 periodic images were not reviewed.

Both private Memory Stick directories remain empty. Door approach was attempted
but correct alignment/interaction was not established before the callback budget.
No native checkpoint or persistent save is claimed. The long run includes movie,
tutorial, pause and idle time; two distinct five-minute gameplay acceptance
routes still require explicit coverage rather than a callback-count inference.

## Startup defect found and fixed

The first combined live run omitted the explicit GPU driver argument. Before
any captured guest frame, a non-invasive Windows debugger observation showed
the main thread in `NvMemMapStoragex`/`nvwgf2umx` file/cache initialization. Its
command selected the unqualified OS-default backend. The owned runner stopped
and reaped it on request; that attempt remains stopped, not passed.

Both launchers now use the same backend-argument helper. GPU mode explicitly
selects `--gpu-driver vulkan`, matching the admitted build. The corrected run
produces frames and completes the progression route. A focused regression
requires the explicit Vulkan argument and rejects unadmitted GPU builds. This
does not qualify D3D12 or establish a general driver-cache defect.

The 28 host methods pass. The full route is muted, headless and uses disposable
profiles, with no desktop input, hardware or subagents. Its 428.484 host seconds
and 420.031 process CPU seconds include periodic PNG capture and exploration;
these are neither a matched optimization comparison nor fresh-frame, input,
audio or desktop performance acceptance. Renderer output/ownership/completion
and broader LLE contracts remain separate open gates.

## Reproduce the selected build and live route

Retain the pinned private source/toolchain/game inputs and use fresh outputs:

```powershell
$work = 'G:/Temp/Codex/psprecomp/gow-exact-candidate-20261022'
python -X utf8 -B tools/gow_native/build_controller.py --source "$work/upstream" --adaptation-receipt "$work/adaptation-01/receipt.json" --profile-build "$work/profile-correct-01/receipt.json" --coroutine-contract "$work/coroutine-native-root-review-02/receipt.json" --gpu-game-build "$work/gpu-game-build-byte-color-20261027-03/receipt.json" --output "$work/controller-gpu-build-fresh"
python -X utf8 -B tools/gow_native/live_controller.py run --build-receipt "$work/controller-gpu-build-fresh/receipt.json" --image "$work/profile-correct-01/gen/image.bin" --disc "$work/disc/UCUS98653.iso" --output "$work/route-gpu-live-fresh" --renderer gpu --max-frames 60000 --wall-ms 600000 --frames-every 120 --ge-threads 2
```

For the saved progression prefix, supply `--initial-route-config` with the
reviewed private JSON after binding its expected executable hash to the new
build. That manifest contains ordinary inputs, including the post-ship pause.
The default prefix without that argument only enters the opening gameplay.
Use the existing `state` commands in [the runner README](../tools/gow_native/README.md)
for normal input. The retained `input-recorded.txt` can also be replayed through
the runtime's original `--input` interface with the same initial Memory Stick
contents; preserve its actual timing and RTC instead of inventing new seeds.

Next derive a compact route from those observations, validate the door and reach
a checkpoint/save boundary. Advance reached contracts and original-cadence
qualification alongside that route; unrelated subsystem perfection is not its
prerequisite. Keep the raw attempts, inputs and current executable/producers
while they remain active evidence, and remove superseded disposable builds and
profiles after preserving the evidence needed for continued qualification.
