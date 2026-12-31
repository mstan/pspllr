# PSPLLR developer toolkit 0.2.1

The toolkit is separate from the PSP Menu and Maverick Hunter X player builds.
Open a terminal in the extracted toolkit and run `PSPLLR.exe --help` on Windows,
or `./PSPLLR --help` on Linux. Python is bundled; no system Python is selected.
`version` prints the committed release identity. The executable preserves the
caller's working directory and passes arguments directly without a shell.

The subcommands expose the existing producers. `game --help` describes external
owned-input inspection; `overlay --help` describes title AOT/service overlays;
`xmb --help` describes the qualified firmware overlay; `native --help` describes
the MSVC Windows builder; `ui --help` describes shared PSP menu preparation and
handoff. `--framework <checkout>` explicitly selects another source checkout.
`python <script> [arguments]` runs a developer script with the bundled interpreter,
ignoring host Python environment settings and user-site packages while preserving
the script's normal local imports.

`discover` exports bounded symbol extents and optional relocation/DWARF evidence
from a plaintext ELF32 MIPS input. Address mode and load bias are explicit:

```text
PSPLLR discover owned.elf --base 0x08804000 --symbol-values section-relative --relocation-pointers --dwarf --output private-discovery.json
PSPLLR compile --compiler-donor <pinned-checkout> --elf owned.elf --discovery private-discovery.json --output <fresh-private-directory>
```

Use the executable's qualified address model: PRX debug symbols can be section
relative even when the file is not ET_REL. ET_EXEC normally uses virtual values.
Encrypted EBOOT/PBP inputs require their own supported preparation; `discover`
does not decrypt or unwrap them. Missing or zero-sized symbols do not authorize
guessed extents. Relocation pointers inside a function remain block evidence.

`tools/pspref/discover_coverage.py` derives a title's `recompile-coverage.json`
from its original modules when no captured route exists yet. Roots are module
entries, exports and relocation-backed code pointers; register-indirect targets
without relocation evidence stay uncovered and remain counted interpreter work.
The guide carries addresses and extents only. It is a compilation guide, not
evidence that the code was reached or is correct.

A title manifest may omit `hook_producer`; its original code then compiles
without title hooks. Its repository may have no commit yet; the build record then
stores no title commit.

An optional `[launcher.system]` table declares the console `language` and
`confirm_button` a new player profile starts with. Existing profiles keep their
settings.

An optional `[launcher.defaults]` table sets how the engine's own switches on the
Mods page start in a new profile, in the form a profile saves them:

```toml
[launcher.defaults]
"psp.rendering.internal-resolution" = { enabled = true, options = { scale = 2 } }
"psp.rendering.supersampling" = { enabled = true, options = { scale = 2 } }
```

The names and values are those of `tools/pspref/mods/catalog.json`. A switch that
is not named keeps the engine's default. The launcher saves every switch, so an
existing profile keeps what it has. Diagnostic recording cannot be set here, and
a title's own switches have their defaults in its mod catalog.

`compile` verifies the exact ELF/profile and compiler source identity, freezes
the inputs and invokes the pinned compiler through the corrected decoder.
It requires file-backed PSP module information in addition to sized symbols;
a generic MIPS object without that contract is rejected before compilation.
The compiler checkout must be revision `ef886b037bf936921835f563e03008dea87dfa3e`
of the documented GPL donor; it is an external dependency. Generated guest code
and discovery files stay private. Translation does not establish execution,
playability, firmware/device semantics or physical timing. The normal title
overlay still uses its content-pinned reached-code captures. Bundled pyelftools
0.32 supplies the ELF/DWARF reader on both platforms; development comparisons
using Unicorn are separate optional research fixtures.

The toolkit includes authored framework source. It excludes game/firmware images,
keys, private discovery/profile inputs, generated guest AOT and player data.
The existing qualified source-bundle `Source/Build.cmd` (Windows) and
`Source/Build.sh` (Linux) remain the supported player-runtime rebuild entries.
Full clean-clone regeneration from only an arbitrary ISO is not established.

Building requires the declared external toolchain: Visual Studio2022/MSVC14.41
and SDK22621 for the qualified Windows runtime, or the exported Linux source
entry's CMake/Ninja/C++ compiler and SDL/graphics dependencies. The shared menu
uses its separately pinned recomp-ui source and SDL2 CMake SDK. Compilers, Git,
CMake and proprietary original content are not bundled. Some diagnostic/image
review scripts additionally require Pillow; it is not needed by these producer
help, input inspection or launcher commands.

For play, use the separately packaged PSP Menu or MaverickHunterXRecomp. PSP Menu
requires a matching externally supplied6.61 NAND dump; MHX requires the admitted
USA v1.01 UMD image. Preserve native Memory Stick saves and explicit settings.
