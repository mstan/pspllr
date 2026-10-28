# Exact-game GoW candidate

The [October 27 native GPU candidate](GOW_NATIVE_GPU_RESULTS.md) now runs the
same real game domain through title/difficulty, opening movie and Attica on
Vulkan, with reviewed combat captures. It preserves the portable software
route. General GE/LLE agreement, final gameplay and performance acceptance remain
open; the earlier software-only and owner-stop results below are historical.

The separately built pinned GoW runtime now reaches the real title, New Game
difficulty choice and Attica after the complete opening movie. A fresh
9,000-present software route shows movement, attacks, enemies falling, red orb
increases and the Power Up/pause menu returning to gameplay. This is bounded
first-arena evidence. A later fresh 18,000-present route reaches the ballista tutorial through
ordinary interaction after combat; an enemy-wave completion trigger is not proven. Checkpoints, native save/reload,
two fresh five-minute gameplay routes and original-cadence performance remain
open. No game product gate is closed.

The candidate is the exact-game GPL donor pinned in
[the donor catalog](DONOR_INVENTORY.md). It remains a separately selected
implementation with its own single authoritative memory/allocator/UID/thread
domain. The working MIT route and portable renderer remain available. No donor
code links into strict targets, and no firmware, game material, generated
translation or captured frame is committed.

Two original-firmware allocator runs now match this candidate's actual native
`rt_hle` dispatcher: 35 calls and seven payload observations per run. The
comparison covers measured partition-2 placement/alignment, lifetime, error
results, preserved ABI and continuation. Positive UIDs may differ; payloads
and caller-observable ownership do not. The harness keeps stale UID mappings
after free, so restoring the upstream slot-reuse bug produces an actual stale
block-head mismatch. A separate injected invalid-head result is also rejected.
The root reproduced both positive runs and both failures on the corrected
game-profile closure. Native CP0 state, other allocator families and scheduler
timing remain outside this fixture.

The build exposed a workflow error before this progress: the donor generator
selects game runtime bindings from the input basename. Generating from
`EBOOT.BIN` omitted the existing UCUS98653 coroutine binding, and the game
stopped at an internal continuation. The correction uses a hash-identical
`UCUS98653_EBOOT.BIN` copy and the unmodified pinned generator. Exactly two
generated compilation units differ; they are compiled privately and relinked
with the frozen inputs. A continuation-alias experiment was rejected and is
absent from the selected build. Checking semantic profile bindings before a
large build avoids repeating this failure.

The original 232-byte coroutine switch also runs independently through our
strict interpreter. Three synthetic legal transfers each execute 58 original
instructions and check saved frames, registers, swap slot and continuation.
The HLE comparison exposed a real `$t0` difference. The source-backed
one-line correction now matches normal and one-frame-deeper yield transfers
on the actual native Kernel thread and fibers. The root reproduced both
positive cases, the untouched baseline mismatch and injected register/frame
corruption rejections. Frame pointers normalize by role in legal owned stacks;
GPR/FPR values, frame payloads and transfer order remain exact. This qualifies
that bounded transfer contract, not recycle/error cases or general scheduling.

Performance is explicitly unqualified. The combat probe takes 202.57 host
seconds for 9,000 presents and reports virtual/host speed 0.89x. Neither number
establishes fresh-frame performance. It decodes 1,794 movie pictures and 1,292
audio units without a reported decode failure, but audio mixing reports 2,861
clipped samples; audible quality, caller lifecycle and A/V require validation.
At this earlier checkpoint no Windows GPU game run had been attempted. The
owner subsequently allowed C: caches; that old storage restriction is superseded.
The software fallback is preserved.

The owner suspended full game playtests after observing excessive CPU usage.
Source review found that the pinned Windows software renderer defaults to all
16 logical CPUs on this host. Its idle workers sleep; raster work uses the full
pool. Future background wrappers explicitly select two GE threads and record
that budget. This is a resource limit for that pool, not a measured process CPU
cap or a performance improvement claim. No further game was launched for this
change.

The 30,000-callback live exploratory route completed and exercised normal input,
combat, a launch tutorial and death/restart behavior. It does not establish a
later checkpoint, native save or either required gameplay route. The following
fresh route was stopped at the owner's request. Its original receipt remains
`running` because a truncated CSV prevented finalization; the preserved
`owner-stop.json` records the actual stop. Current runners now finalize requested
stops and mark truncated performance data explicitly unqualified. Bounded checks
use real short-lived host children and the interrupted CSV without launching
the game. See the [host-control receipt](reference-results/GOW-HOST-CONTROL-20261023.json).

The [receipt](reference-results/GOW-EXACT-CANDIDATE-20261022.json) records input,
source, build, comparison, route and image hashes with explicit limits.
[Reproduction commands](../tools/gow_native/README.md) retain the bounded
references and negative tests. GPL acceptance authorizes useful reuse; release
still requires the exact component notices, corresponding source and applicable
relink/replacement materials. This private candidate is not release clearance.
