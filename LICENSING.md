# Licensing

Copyright (c) 2026 Matthew Stanley for original project code.

PSPLLR is licensed under the **GNU General Public License version 3**. The
full text is in [LICENSE](LICENSE).

Player builds check out a pinned revision of [PPSSPP](https://github.com/hrydgard/ppsspp)
(GPL-2.0-or-later), apply the patches and overlays in `tools/pspref/runtime/`,
and link the result as the host runtime. The linked application is therefore a
GPL work. Original files carry their own SPDX identifiers: most are
`GPL-3.0-only`, some are `GPL-3.0-or-later`, and files marked `MIT` remain
available under MIT.

## Third-party components

- PPSSPP keeps its GPL-2.0-or-later notices. Its source is fetched at the pinned
  revision during the build and is not stored in this repository.
- The shared cores under `external/` are separate repositories with their own
  licenses (MIT).
- [docs/licenses/](docs/licenses/README.md) keeps the notices for adapted
  components, including psp-web-recomp (MIT), PSPRecomp (MIT), FFmpeg
  (LGPL-2.1-or-later) and the GPL texts.
- The on-screen keyboard, save-data and message dialogs ship two SIL OFL 1.1 fonts and a GPL-2.0-or-later kana-kanji
  dictionary, fetched at build time; versions, sources, digests and licence texts are in
  [docs/licenses/](docs/licenses/README.md). Its artwork is drawn by the engine's own code.

## Distribution

Distribute the linked application under the GPL with its corresponding source,
build instructions and the notices above. Copying a license file alone does not
satisfy the source-distribution requirements.

Game titles built on PSPLLR choose the license of their own files. Code that
compiles into the runtime, such as title hooks, must be GPL-compatible.

No game data, firmware, keys or generated game code are included.

Earlier commits and release archives keep the licenses supplied with them.
