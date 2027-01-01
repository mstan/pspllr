# PSPLLR

**A static recompiler for the Sony PSP.** PSPLLR translates a PSP game's
Allegrex (MIPS) code into C++ ahead of time and builds it into a native
desktop application, with the PSP's hardware and system services provided by a
host runtime adapted from [PPSSPP](https://github.com/hrydgard/ppsspp).

An [experimental Nintendo Switch build](tools/pspref/switch/README.md)
is available for native game projects. Demanding scenes can still slow down
and interrupt audio.

> [!WARNING]
> **PSPLLR is immature.** It currently runs **one game**, Mega Man Maverick
> Hunter X, plus the PSP system menu (XMB). It is not a drop-in emulator and
> will not play arbitrary ISOs. Bringing up another game takes considerable
> per-title work: code coverage, service and hardware gaps, title hooks and
> validation.

<p align="center">
  <img src="https://github.com/mstan/psp-xmb-recomp/raw/main/docs/images/xmb-game.png" width="720" alt="The original PSP XMB running natively">
</p>

## Games and system software

Each project lives in its own repository and pins a known PSPLLR revision.
Players should start there; this repository is the shared engine.

| Project | Repository | Status |
|---|---|---|
| *Mega Man Maverick Hunter X* (USA v1.01) | [MaverickHunterXRecomp](https://github.com/mstan/MaverickHunterXRecomp) | Playable preview with widescreen and higher internal resolutions. |
| PSP system menu (XMB, firmware 6.61) | [psp-xmb-recomp](https://github.com/mstan/psp-xmb-recomp) | Boots and navigates; most functions untested or unimplemented. |

<table>
  <tr>
    <td width="50%"><img src="https://github.com/mstan/psp-xmb-recomp/raw/main/docs/images/xmb-settings.png" width="100%" alt="XMB Settings column"></td>
    <td width="50%"><img src="https://github.com/mstan/psp-xmb-recomp/raw/main/docs/images/xmb-saved-data.png" width="100%" alt="XMB Saved Data Utility"></td>
  </tr>
</table>

## How it works

1. The build reads your own game ISO (or firmware dump), then decrypts and
   relocates its modules.
2. The recompiler translates the discovered game code into C++.
3. That code is compiled together with the host runtime into a native
   executable and launcher.
4. Code that wasn't discovered ahead of time still runs, on a built-in
   interpreter, and is counted so coverage can be improved.

No game code, firmware or generated output is stored in this repository or
shipped in releases. Players supply their own original images.

## Building

Game repositories build through this engine; see their READMEs for the exact
command. In short, with Python 3.11 or newer from python.org (`-Python <path>`
names one that is not on PATH), Git, and MSYS2 (make, diffutils, and MinGW x64
GCC, CMake, Ninja, ccache, SDL2, GLEW, libpng):

```powershell
./build.ps1 -Title path/to/game.toml -Image D:/Games/original.iso -Output ./build/app
```

Builds share what they have in common in one folder, `~/.cache/pspllr` unless
`-SharedCache` or `PSPLLR_SHARED_CACHE` names another: the pinned donor, FFmpeg,
and every compiled object (ccache). Two builds can run at the same time
when each has its own `-Cache` folder for its source tree and build tree; a new
checkout then compiles only what no other build compiled before. Keep the
`-Cache` folder between builds: only files whose content changes are written.

On Windows a whole path may have 259 characters, and the longest file names below
these folders need most of them. The shared folder may have up to 80 characters,
`-Cache` up to 100 and `-Output` up to 139. The build stops at once, and says
which folder is too long, when one is longer.

Developer documentation is in [docs/](docs/), starting with
[TOOLKIT.md](docs/TOOLKIT.md). The implementation queue is [PLAN.md](PLAN.md).

## Licensing

PSPLLR is licensed under the [GNU GPL version 3](LICENSE); see
[LICENSING.md](LICENSING.md). The host runtime is derived from PPSSPP, and
adopted components keep their own per-file licenses and notices. Releases include the
matching source. This project does not distribute game or firmware images and
is not affiliated with Sony.

---

<p align="center">
  <sub><b>R.A.I.D. — Retro AI Development</b> · a Discord for AI-assisted retro reverse-engineering, decomp &amp; recomp</sub>
</p>

<p align="center">
  <a href="https://discord.gg/Ad9BwSzctP"><img src="https://raw.githubusercontent.com/mstan/nesrecomp/master/.github/raid-discord.png" alt="Join the Retro AI Development (R.A.I.D.) Discord" width="200"></a>
</p>
