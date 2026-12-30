# Runtime mod plans

PSPLLR uses the pinned recomp-mod-core transaction API for guarded guest-RAM
and loaded-image writes, trusted runtime hooks, and memory-backed filesystem
overlays. The original disc image is opened read-only and remains the input
for recompilation. Image and RAM writes share the PSP address space, so
aliasing claims conflict instead of escaping overlap checks.

A title may declare `[build] mod_plans = "mods/plans.json"` in game.toml.
The engine reads that `pspllr.plan-recipes.v1` document and derives each
`expected_from` guard from the player's linked module in the input-generation
cache. The title contains authored replacement values and addresses, never
original game bytes. Generated packages go in the output's `mods/plans`.
Users may also install packages in their profile's `mods/plans`; a matching
feature id replaces its bundled example. All plan features are listed in the
shared Mods page and are off by default. Their saved selections are preserved.

The generated `pspllr.mod-package.v1` package identifies the exact target and
original image SHA-256, one feature, and one plan. Plans have a unique id and
`boot` or `frame` phase. Conditions defer application until the required guest
state exists. A patch names `ram` or `image`, a PSP address and optional offset
or pointer dereference, equal-length expected and replacement hex bytes.
Hooks name statically registered engine/title callbacks. A build with the
optional Visual Remix adapter registers one more, `pspllr.visual_remix`, whose
package keeps its data in a folder beside the JSON file; see
[VISUAL_REMIX.md](VISUAL_REMIX.md). Overlays name a guest
path, its expected SHA-256 (or `absent`), and a package-relative payload with
its own SHA-256. Resources are validated and copied by the engine launcher.

Before mutation the engine validates identity, resources, expected bytes and
claims. recomp-mod-core applies the writes and hooks as one transaction per
plan. Failed guards change no bytes. Failed mutation restores bytes and hook
state; failure to restore stops guest execution. Overlay publication happens
only on commit. The process reports each plan's fingerprint and outcome.
Runtime-plan identity is part of the active configuration identity; host
filesystem paths are excluded. Original native saves are independent.

Patched instruction words execute through a cache of portable IR blocks,
returning to the generated dispatcher after each architectural instruction
(and any required delay slot). This preserves neighbouring compiled hooks.
Live words and rounding mode invalidate cached blocks. Unsupported/debugger
cases use the linked, counted interpreter. Startup and exit reports state the
available and used tiers, block count, patched interpreter count, hook calls,
and each plan's result. With no plan enabled the original AOT path remains.

Reports also contain the most recent completed frame and aggregate harness
wall-time partitions: control/wait, guest execution including synchronous
services, and render/present. Their sum equals frame wall time; worker CPU
time is not added to wall time. These are coarse partitions, not GPU timings
or per-provider measurements. No recording or framebuffer readback is enabled
by these counters. Strict LLE boot reports its interpreted instruction count
and explicitly reports that it has no displayed-frame harness.

Bad or incompatible installed packages are skipped individually and listed as
disabled notices on Mods. Their saved selections are ignored, so a broken or
removed package cannot prevent the menu opening. Static write, hook and overlay
conflicts appear before Play; turn one conflicting plan off. RAM and image
aliases claim the same physical bytes. Indirect targets are also checked when
guest memory becomes available, with the application-time guard retained for
targets whose pointers change later.

The report's `fallbackAttemptsByPage` lists interpreter dispatch attempts in
4 KiB guest-RAM pages, plus a count outside that range. It uses a bounded array
and the existing dispatch callback, with no per-instruction allocation or
recording. The counts identify changed executed routes; they are not a timing
measurement or an optimization claim.
