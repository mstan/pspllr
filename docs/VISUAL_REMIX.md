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
that `patches/0025-visual-remix.patch` adds to the runtime are compiled out.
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
- Every picture the window shows goes through the remix, the title's own and
  those that frame interpolation puts in between. The part of the finished
  framebuffer that is on the screen is read back at its render resolution and
  handed to the core as an opaque ARGB8888 picture (`RECOMP_REMIX_MODE_3D`)
  with its depth, its 2D mask, its size and an empty draw list. The core's
  picture becomes the source of the post-shader chain instead. It may be
  larger; the existing layout fits it to the same output rectangle.
  Supersampling, internal resolution and the output layout keep working on top
  of it.
- This is the same on every renderer (Direct3D 11, Vulkan, OpenGL): the
  adapter uses only the runtime's own draw-context calls.
- Before each picture is remixed or shown remixed, the adapter asks the mod
  runtime whether the plan is applied at that moment. Once it is not (a state
  load, a reboot) the remix is dropped, also for pictures that were made
  before and still wait for their time.
- The guest GPU, the framebuffers, guest memory and the renderer's draw paths
  are not changed. All that touches the renderer runs on the host frame thread,
  which also runs the guest and the mod hooks. The work on the pixels is shared
  out over the runtime's worker threads.
- The remix is dropped when the renderer is torn down, before its buffers.

### Internal resolution and time

The picture, its depth and its 2D mask have the resolution the player chose:
480x272 at 1x, 960x544 at 2x, 1920x1088 at 4x. Nothing is made smaller for the
remix. A larger picture takes longer to read back and to remix.

A title that shows 60 pictures a second goes on after every one, so what the
remix takes comes out of the time it has. Each picture that takes over
60 percent of the time from one to the next counts up, each other one counts
down. At 30 the remix goes on beside the title: the picture is read back, a thread of its own
remixes it while the title runs, and it is shown where the next one would have
been. That keeps the title's speed and costs one picture (1/60 second) of
delay. Every picture still comes in order with its own depth and 2D. It ends
when the size changes, when the remix is dropped, or when a count of 600 is
reached the same way with pictures that took less than half of that time. There are no pictures in between meanwhile,
as there is no time for them.

`hd_scale` in a package enlarges the picture further. At a high internal
resolution the picture is already as large as the window, so 1 is the better
choice there.

### Depth

`depth_01` comes from the depth buffer the renderer drew the picture with, in
the picture's own size. The console stores depth unevenly and in either
direction, so each value is turned back into a distance from the camera with
the projection and the viewport the title drew with: 0 at the near plane, 1 at
the far plane and where nothing was drawn, even steps in between.

- A projection without a far plane, or with one the console's 16 bits do not
  reach, gets one at 256 times the near plane. There the depth buffer no longer
  tells two things apart that are as far from each other as the near plane is
  from the camera.
- The depth is the one of the same picture. The scene and its depth are copied
  on the graphics card at the moment the title's 2D begins, so neither a second
  display buffer, the clear for the next picture nor 2D that writes depth
  changes it. A picture that ends with its 3D is read directly.
- When a title draws its scene into another image and draws that back over the
  whole display image, the depth comes along from there, if both have the same
  size.
- A picture without 3D (a menu, a movie, a logo) has a flat depth of 0, so
  nothing is made up for it. So has one whose depth cannot be had: multisampled
  images, 3D that writes no depth, a scene copied by a block transfer or drawn
  back at another size, and a renderer that gives no depth back.

### 2D

`hud_mask_argb` marks what the title drew as 2D over its scene. The draw engine
tells the two apart the way frame interpolation does (docs/FRAME-MOTION.md,
"Worked out from finished pictures"), whether that is on or not: a perspective
projection is 3D, and the first other 2D after it is where the scene is kept.
Every pixel that differs between that copy and the finished picture was drawn
over and is marked. A flat fade over everything is allowed for and is not 2D.

- Nothing is marked when a picture ends with 3D, or has no 3D.
- When a title goes back to 3D after some of its 2D, the scene is kept again,
  and 2D from before that is part of it.
- A 2D pixel that has exactly the color of the scene below it is not marked.
- An overlay over the whole picture that is no flat fade marks all of it. The
  core then leaves such a picture as it is.

### Pictures in between

Frame interpolation stays on with a remix. A picture in between is remixed
when it is made and is held remixed, so showing it at its time costs nothing
more. What the remix takes is part of what making one takes: the rule that
decides how many fit in before the title has to go on sees it. The title's own
picture is remixed first, before those in between are planned, and is ready
when it is due. When the remix leaves no time, there are fewer pictures in
between, or none; the title's speed comes first.

- One that is drawn again has its own depth and its own 2D, from the same
  drawing.
- One that is worked out from finished pictures has no depth of its own. It
  gets that of the nearer in time of the title's two pictures around it, so its
  depth can be off by up to half of one picture's movement. Its 2D is that of
  the newer one, as in the picture itself.

## Limits and safety

- No `RrmxDrawCall3D` list and no matrix is submitted. The view and
  projection change within a picture, and draws go to several framebuffers that
  are later copied or blended into the displayed one, many already in screen
  space.
- One projection stands for the whole picture when depth is turned into
  distance: the one that most of the vertices that write depth were drawn with.
  Parts drawn with other near and far planes get a wrong distance.
- Pictures the game shows straight from guest memory without a GPU
  framebuffer (some full-screen video) are presented unchanged.
- The read-backs are synchronous: the picture, and with 3D its depth and the
  scene before its 2D. Then one texture upload. All of it only while a remix
  package is enabled.
- A host that cannot remix one picture in the time from one to the next even
  beside the title is slowed down by it. A lower internal resolution or fewer
  effects help.
- A picture that the title shows for more than one refresh without
  interpolation is remixed again each time it is presented.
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

- `visual_remix_capture_test`: a recording core. Nothing while inactive, what
  is submitted per picture and per size, distances from depth buffers of either
  direction and with or without a far plane, the 2D mask with and without a
  fade, flat pictures, the same with the rows shared out over threads, a picture
  read back while another thread works on the one before, which depth and 2D a picture in between gets, a plan that
  goes away between two of them, read-only input, both output routes, the
  networking rule, device loss, failed packages and shutdown order
  (`-DPSPLLR_REMIX_TEST_SANITIZE=ON` makes the last one fail on a wrong order).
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
