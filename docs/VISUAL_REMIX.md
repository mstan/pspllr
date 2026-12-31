# Visual Remix

Visual Remix is an optional presentation adapter for
[recomp-remix-api](https://github.com/RetroPortingToolKit/recomp-remix-api).
A remix changes the finished picture only. It is off by default twice over: the
adapter is not compiled unless a build asks for it, and a build that has it does
nothing until a player enables a remix package on the Mods page.

It belongs to the native player build. The LLE research build has no mod
runtime and is not affected.

## Building

```sh
python3 -B tools/pspref/native_build.py --title game.toml --image /path/to/original.iso \
  --output /path/to/package --visual-remix
```

On Windows, `build.ps1 -VisualRemix` passes the same flag. Through CMake the
option is `-DPSPLLR_ENABLE_VISUAL_REMIX=ON` on the engine root; it reaches the
runtime's own configure step under the same name.

The option needs the `external/recomp-remix-api` submodule. No other build
needs it, it is not one of the shared cores the runtime always exports, and a
release without the option may leave it uninitialized. If it is missing,
the build stops with the command to run:

```sh
git submodule update --init external/recomp-remix-api
```

A build without the option contains none of the adapter: the adapter sources
and the API are not exported into the prepared runtime, and the few hook lines
that `patches/0023-visual-remix.patch` adds to the runtime are compiled out.
With the option, one of three implementations is linked at build time:

| Setting | Linked | Effect |
| --- | --- | --- |
| (default) | `recomp-remix-api::stub` | No core. An enabled remix package prints one notice and the game runs normally. |
| `--remix-sample-core` (`PSPLLR_REMIX_USE_SAMPLE_CORE=ON`) | `recomp-remix-api::sample_core` | Small public CPU sample, for tests. |
| `--remix-core-dir <path>` (`RECOMP_REMIX_CORE_DIR=<path>`) | the core at that path | A separately distributed core. A wrong path stops the build. |

Configuring prints which one was chosen, for example
`pspllr: Visual Remix linked: recomp-remix-api::stub`, and `build.json` records
it as `visual_remix`. There is no runtime library loading, no search path, no
environment variable and no settings key.

The player executable is a GPL work (see [LICENSING.md](../LICENSING.md)). The
adapter files are GPL-3.0-only like the runtime files beside them, and
recomp-remix-api (the header, the stub and the sample core) is MIT. A core
linked through `--remix-core-dir` becomes part of that executable, so anyone
who distributes such a build must have the core under a GPL-compatible license
and must offer its source with the build. The corresponding-source output of
this repository contains the prepared runtime and the engine only, so a build
with `--remix-core-dir` refuses `--package` and `--source-archive`.

## Packages

A remix is a data-only plan package ([MOD-PLANS.md](MOD-PLANS.md)): the usual
`pspllr.mod-package.v1` JSON file in `mods/plans`, whose plan names the trusted
hook `pspllr.visual_remix`, plus a folder beside it with the same name as the
file, holding `remix.json` and its data files as described in
recomp-remix-api's `docs/REMIX_PACKAGE_FORMAT.md`:

```text
mods/plans/my-remix.json
mods/plans/my-remix/remix.json
```

```json
{
  "schema": "pspllr.mod-package.v1",
  "target": "<title target>",
  "original_sha256": "<sha256 of the original image>",
  "feature": {
    "id": "example.visual-remix",
    "title": "Visual Remix",
    "description": "Changes the finished picture only.",
    "enabled_by_default": false,
    "options": []
  },
  "plan": { "id": "example.visual-remix", "phase": "frame", "hooks": ["pspllr.visual_remix"] }
}
```

The usual package rules apply unchanged: the target and original image must
match, the feature is listed on the Mods page and is off by default, and two
packages that name the same hook conflict. On top of them:

- The launcher accepts the package only if its folder and `remix.json` are
  real files beside the JSON file, reached without a link. Otherwise the
  package is skipped and listed as a notice like any other invalid package.
- When the package is enabled, the launcher writes the folder's path into the
  selected plan as `package_root`. A package cannot set that field itself. The
  path is not part of the runtime-plan identity.
- A player executable built without the adapter does not know the hook and
  refuses to start with the package enabled (`PSPLLR mod admission: Unknown
  trusted mod hook`) instead of ignoring it. Turn the package off to play.
- The remix core checks the `game_id` inside `remix.json` against the title's
  target and fails closed on a malformed file, an unsupported version or a
  path that leaves the folder.

## What the adapter does

- With no remix package enabled: nothing is created, logged or allocated, and
  no observer is installed. The present-time hook is one null check
  (`PspllrRemix::Active()`).
- With a package enabled and its plan applied, the mod runtime calls the hook
  once per guest frame. The first call creates the remix from the package
  folder. A failure prints one line and the game runs normally.
- At present time (`FramebufferManagerCommon::PrepareCopyDisplayToOutput`,
  where the displayed framebuffer becomes the source of the post-shader chain
  and before that chain runs) the visible part of the finished
  framebuffer is read back at its render resolution, handed to the core as an
  opaque ARGB8888 picture (`RECOMP_REMIX_MODE_3D`, with the picture size and an
  empty draw list every frame), and the core's picture becomes the source
  instead. The core may return a larger picture; the existing layout fits it
  to the same output rectangle. Supersampling, internal resolution and the
  output layout keep working on top of it.
- This is the same on both hosts (Direct3D 11 on Windows, OpenGL on Linux):
  the hook uses only the runtime's own draw-context calls.
- The guest GPU, the framebuffers, guest memory and the renderer's draw paths
  are not changed. All of it runs on the host frame thread, which also runs
  the guest and the mod hooks.
- The remix is dropped when the renderer is torn down, before its buffers.

## Limits and safety

- Frame only. No `RrmxDrawCall3D` list, depth, matrix or HUD mask is
  submitted. The runtime has no read-only place that describes the displayed
  picture's draws correctly: draws go to several framebuffers that are later
  copied or blended into the displayed one, many are already in screen space,
  and the view and projection matrices change within a frame. Submitting draw
  metadata would need a per-frame observer at draw submission that records,
  for each draw, its target framebuffer, vertex and texture identity, screen
  bounds, depth range and the matrices in effect, plus which targets end up in
  the displayed picture.
- Pictures the game shows straight from guest memory without a GPU
  framebuffer (some full-screen video) are presented unchanged.
- The read-back is one synchronous copy per presented frame and one texture
  upload, only while a remix package is enabled.
- Frame interpolation (docs/FRAME-MOTION.md) is off while a remix is active.
  Pictures made between the title's own do not pass through the adapter.
- Presentation only. Nothing here writes guest memory, advances a device or is
  saved in a state. Screenshots and diagnostics taken from the guest
  framebuffer show the unmodified picture.
- Like every plan, an enabled remix package is part of the runtime-plan
  identity, so a save state made with it enabled loads only with it enabled.
  The adapter itself adds nothing to a state.
- Networking: a remix is never shown while the guest uses networking. From
  the moment the game initializes any PSP network library (sceNet, ad hoc,
  ad hoc matching, infrastructure) until it shuts them all down, no remix is
  created and the present-time hook keeps the stock picture, with one line
  `[pspllr_remix] Visual Remix is off while the game uses networking. Running
  normally.` A game that initializes networking at boot and keeps it never
  shows a remix.
- If the core loses its GPU device, the adapter logs
  `[pspllr_remix] Visual Remix disabled after GPU device loss. Running normally.`
  once, drops the remix and keeps presenting the normal picture.
- The player shows no build version text of its own.
  `PspllrRemix::FormatBuildVersion` gives a title that shows one the core's
  tag (`1.2.3+remix-core-1.0.2`) when a core is linked, and the caller's own
  text otherwise.

## Tests

`tests/visual_remix` is a small C++ project of its own, because the native
player build has no compiler of its own. Configuring the engine root with
`-DPSPLLR_ENABLE_VISUAL_REMIX=ON` registers the CTest entry
`pspllr-visual-remix`, which configures, builds and runs it. It can also be
used directly:

```sh
cmake -S tests/visual_remix -B <build dir>
cmake --build <build dir>
ctest --test-dir <build dir> --output-on-failure
```

- `visual_remix_capture_test`: a recording core. Nothing while inactive, the
  frame-only submission per picture and per size, read-only input, both output
  routes, a hook that stops running, the networking rule, device loss, failed
  packages and shutdown order (`-DPSPLLR_REMIX_TEST_SANITIZE=ON` makes the last
  one fail on a wrong order).
- `visual_remix_stub_test`: the default link. Notice path and untouched
  version text.
- `visual_remix_sample_test`: the public sample core, its sample pack and the
  malformed, missing and mismatched packs.
- `visual_remix_plans_test`: the route through the launcher's real package
  discovery and selection with a package on disk (disabled, enabled, disabled
  again, another game, a missing or linked data folder, other hooks beside it),
  handed to the adapter with the sample core; plus the build export with the
  option on and off.
- `visual_remix_core_test`: the adapter test against `RECOMP_REMIX_CORE_DIR`
  when one is given.

These tests build the adapter itself. The runtime side (`PspllrRemixHost.cpp`,
the hook lines in the patched runtime and `PspllrModPlan.cpp`) needs the
prepared runtime and an original image to build, so it is covered by a player
build, not by these tests.
