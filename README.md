# PSPLLR

PSPLLR owns native PSP execution, services and presentation. This private engine
checkpoint contains the reviewed source behind the working PSP XMB and Mega Man:
Maverick Hunter X stand-up. The thin game repository is
[mstan/MaverickHunterXRecomp](https://github.com/mstan/MaverickHunterXRecomp).
The earlier development history remains in this repository and in private
`mstan/psprecomp`; no old strategy branch or review PR was merged to create it.

## Private releases

The [0.2.1 developer toolkit](docs/RELEASE-TOOLKIT-0.2.1.md) adds checked ELF
discovery/compiler inputs, normalized DWARF evidence and qualified native VFPU
branch generation. Its Windows/Linux packages are delivered; the
[burndown](PLAN.md#debug-symbol-runtime-and-discovery-burndown) records all six
completed areas and the remaining correctness limits. Player binaries retain
their separately qualified release identities.

The release has two products: **PSPLLR**, the command-line developer toolkit,
and **PSP Menu**, the standalone PSP-themed recomp-ui launcher for the qualified
native XMB. Maverick Hunter X has its own private game repository.
Windows packages bundle Python and open directly; Linux player packages use
AppImage and keep writable player data outside the application image.

[Release layout and gates](docs/RELEASE-0.2.0.md) record platform assets, source
closure and validation scope. [Developer toolkit instructions](docs/TOOLKIT.md)
describe the existing build producers. The toolkit does not make arbitrary PSP
ISOs playable. Original firmware/game images are external inputs and are not
included. Preserve native saves/settings and explicit mod/input/audio choices.

## Native foundation and earlier stand-up

The owned window hosts XMB and Maverick Hunter X with normal input and audio.
Native AOT plus native HLE is the normal route, with substantial licensed
PPSSPP foundation adoption in one memory/kernel/UID/scheduler domain. MMX's
accepted measured route was 99.839769% AOT / 0.160231% explicit interpretation
(68,550 static sites); JIT/IR are disabled. This is a bounded route observation,
not a whole-game coverage percentage. Keep the portable paths and the required
maintained, build-selected original-library counterparts; no runtime switching.

The Source56 private pair incorporates qualified PR42 XMB / PR41 MMX fixes,
including source-format framebuffer cache identity, Registry lifetime/creation/
persistence and actual native ATRAC state continuation. Both corresponding-source
rebuilds, relocated launcher/profile preservation, all 40,673 archive members,
and the exact-build 5,396-checkpoint packaged MMX replay passed independent/root
review and remote publication checks. The owner described the running MHX as
"very very solid" on November 3. Earlier XMB/menu and MMX preview acceptance
also stands. That feedback does not claim stage completion, progression-slot
save/reload, universal performance, audio/A-V quality or full HLE/LLE closure.

[Checkpoint identities](docs/standup-source56.json) distinguish this repository's
inherited engine source from each qualified generated runtime and executable.
[PLAN.md](PLAN.md) remains the implementation queue;
[NORTH-STAR.md](NORTH-STAR.md) records the adopted-foundation direction.

## Quick player build

Use Python 3.11+, Git, authenticated GitHub CLI, and MSYS2 with MinGW x64 GCC,
CMake, Ninja, ccache and SDL2, plus MSYS bash/make and cmp. All submodule URLs
use HTTPS. From a recursive clone, one tracked command builds PSP Menu:

```powershell
git clone --recurse-submodules https://github.com/mstan/pspllr.git
cd pspllr
./build.ps1 -Nand D:/MyPSP/nand -Output ./build/app
```

For a title, run the same engine command with `-Title path/to/game.toml`
and `-Image D:/MyGames/original.iso`. PSP Menu takes a player-supplied 6.61
NAND directory with `flash0/vsh/module/vshmain.prx` and its firmware modules.
The default profile is quick MinGW (`-Og -g0`), without Release, LTO or PGO.
`PSPLLR_BUILD_CACHE` or `-Cache` selects one shared source, engine-build and
object cache for both PSP Menu and game consumers. On Windows with G: available
it defaults to `G:/Caches/pspllr`. `-Jobs` defaults to two. Unchanged engine and
dependency objects are reused when changing consumers.

The default `-Build native` links native AOT/HLE and a continuing interpreter
floor. A miss is counted and reported, then runs on that floor. The named
`-Build qa-stop-on-miss` selection is reserved for coverage QA. `-Build lle`
builds the retained strict LLE research runtime; its bounded firmware support
does not imply a whole-game LLE counterpart. CPU selection is compiled in,
and player settings cannot disable the native build's fallback.

Every native launch prints startup and exit JSON path reports independently
of optional recording. The launcher also saves those reports in its profile's
`Launches` folder. Native instruction, interpreter/fallback, code-miss and
unsupported-data counters identify what actually ran. Diagnostic recording
defaults off in player builds, remains visible in Mods where supported, and
honors a saved choice.

The build reads the original ISO or NAND, decrypts and relocates its modules,
resolves imports against the pinned runtime's ABI and original exports, and
generates guest C++ in the cache. Committed coverage guides hold addresses and
extents only. No release archive, captured RAM or precompiled game is an input.
Title instruction hooks are composed by the title's producer; its hook bodies
compile from the title repository. Generated code and original images stay
outside Git. This supports the declared consumers, not arbitrary PSP images.

Host source comes from a pinned PPSSPP commit and its recursive dependencies.
A canonical export receives the engine's committed patch series; the upstream
checkout stays clean. The shared engine owns the build, runtime adapters and
packaging. See [source provenance](tools/pspref/runtime/README.md).
Use `-SourceArchive path/to/source.zip` to produce a corresponding-source
archive for release staging. That archive is an output and is never consumed
by the build; it excludes the private image/NAND extraction cache.

Open `build/app/PSPMenu.exe` to select owned firmware. Title launchers ask for
their supported original disc image. The original inputs remain read-only.
Normal player launches are windowed with normal audio. Preserve the profile's
native saves and saved settings across updates.

## Historical source checkpoint

Use the matching complete corresponding-source bundle supplied with the private
checkpoint. It contains the pinned adopted runtime, frozen generated sources,
dependency sources, licenses/notices and the already-qualified `Source/Build.cmd`.
Generated guest AOT, game/firmware images, profiles, recordings and builds are
not committed to Git. The private XMB asset is `PSP.XMB.-.PSPLLR.zip`; MMX's
matching asset belongs to its thin game repository. Retrieve with authenticated
GitHub CLI, then extract into a fresh ignored local directory:

```powershell
gh release download standup-source56 --repo mstan/pspllr --pattern "PSP.XMB.-.PSPLLR.zip" --dir local-checkpoints/source56
Expand-Archive -LiteralPath 'local-checkpoints/source56/PSP.XMB.-.PSPLLR.zip' -DestinationPath 'local-checkpoints/source56/xmb'
& './local-checkpoints/source56/xmb/Source/Build.cmd'
```

The existing Windows build requires Visual Studio 2022 Community C++ tools,
MSVC 14.41.34120 and Windows SDK 10.0.22621.0. It uses bounded `/MP2` and `/m:1`.
Its output is `Source/runtime/Windows/x64/Release/PPSSPPHeadless.exe`, using the
owned GUI host despite the inherited target name. Rebuilt evidence PEs differ
from the tested delivery PEs; compilation is not bit-identical binary or fresh
runtime acceptance. Preserve exact build identities when validating a change.
The packaged `Play.cmd` uses external owned firmware/game inputs and keeps new
native saves/settings under `UserData`; preserve players' explicit choices.

The producers under `tools/pspref/` also retain the original generation/adoption
workflow. Full clean-clone regeneration from only an ISO is not yet established:
the accepted AOT/base route requires retained private discovery/profile inputs.
The source-bundle rebuild above is the supported reproducible checkpoint path.
Do not replace those inputs with empty seeds or fabricate reference coverage.

## PSP launcher and optional enhancements

The enhancement branch integrates the pinned shared recomp-ui PSP profile and
mod controls for resizable presentation, internal resolution and real
supersampling. MaverickHunterXRecomp owns adaptive Fit to screen, fixed
16:9/21:9/32:9 views, world coverage and HUD/pause anchoring. Fresh MHX profiles
enable widescreen with Fit to screen and quality1x. Explicit saved
Off/aspect/quality choices survive restarts.

[The enhancement burndown](docs/handoffs/PSPLLR-UI-MODS-WIDESCREEN-BURNDOWN-20261103.md)
records the exact current qualification and private-package handoff. Source56
above remains an immutable earlier checkpoint. Deeper encounter/boss behavior
and expanded combined-quality checks are deferred to the owner's human
validation and remain unverified. Normal gameplay, resizing and game pause are
within diagnostic playback's contract; CPU debugger stepping is not.

Human controller feel, spawn pacing, sustained audio/A-V and actual stage clear
followed by progression-slot save and fresh-process reload remain scoped checks.
System Data is not progression-save acceptance. Broader media tails, SAS/ME,
shared-codec independence, service/error/model contracts and the maintained
reference gaps remain open. Stand-up success does not erase those obligations.

## Research and provenance

The original strict firmware research runtime remains available through
`./build.ps1 -Build lle`; its component checks remain explicit developer tools.
Its accuracy frontier is separate from the usable native
product; full own firmware boot is not a universal prerequisite for useful
consumer work. See [BOOT_RECOVERY.md](docs/BOOT_RECOVERY.md) and the individual
qualification records for their demonstrated scope.

Keep all per-file licenses and adoption notices. The adopted product runtime
has GPL-covered source and separately licensed dependencies/assets; the matching
archive includes complete source and notices. This repository does not relicense
those components or distribute game/firmware input images. Existing portable
research components retain their own license boundaries.
