# PSPLLR developer toolkit 0.2.0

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
`python <script> [arguments]` runs a developer script with the bundled interpreter.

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
