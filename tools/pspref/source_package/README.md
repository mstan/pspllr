# Windows corresponding-source build script

Both XMB and game source kits use this single `Build.cmd` template. The launcher
staging command emits it as `Source/Build.cmd` through `source_build.py` and
checks an existing script before reusing the kit. Its admitted bytes and SHA-256
remain unchanged, including the MSVC toolset, Windows SDK and parallelism flags.

For a separately assembled Windows kit, run
`python tools/pspref/source_build.py --output <kit>/Source/Build.cmd`.
