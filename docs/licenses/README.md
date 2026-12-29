# Native-route dependency notices

These notices preserve upstream terms for the native-route work. They do not
relicense the rest of the repository or qualify a release package.

- [psp-web-recomp MIT](psp-web-recomp-MIT.txt), copyright 2026 Samir Nuri:
  pinned donor `37826ab881d9a593efb842fe47adfae2e9118b5d`. The private candidate
  runner reproduces source fragments to apply guarded changes. Donor-derived
  implementations and distributions must retain this notice.
- [PSPRecomp MIT](PSPRecomp-MIT.txt), copyright 2026 PSPRecomp contributors:
  framework base `f6e7d415c7f447b934cc3865a31eb725f353d659`, patched private
  checkout `6304660d9986719ed97b3b631d8e159e0716f6f2`.
- [FFmpeg LGPL 2.1](FFmpeg-LGPL-2.1.txt): the qualified H.264 dependency is
  FFmpeg 9.0.2 under LGPL 2.1 or later. The official release source, signature,
  exact configuration and local artifacts are retained privately. This notice
  alone does not satisfy source delivery, replacement or static-relinking
  requirements for a future release; see [the qualification](../NATIVE_VIDEO.md).
- [GNU GPL 3](GPL-3.0.txt): the developer-only original-firmware reference
  driver is GPL-3.0-or-later. Its isolated overlay targets the separately
  built reference at source revision `cd20cf312b358b4260f26f6754f9c62926c70ba6`;
  upstream source notices remain in the private derived files. This reference
  is not linked into either runtime. See the [paired fixture](../../tools/pspref/sysmem/README.md).
- [Texture-color adaptation](GPU-TEXTURE-COLOR-NOTICE.md): original portable
  sampler equations are GPL-2.0-or-later; the separate native HLSL adaptation
  and GPU caller are GPL-3.0-only. Original notices and [GPL 2](GPL-2.0.txt)
  remain available. This qualifies a bounded byte operation, not a renderer.
- On-screen keyboard assets, unmodified unless noted. The save-data and message dialogs use the
  same fonts. `tools/pspref/osk_assets.py` fetches them
  by digest at build time; licence texts are in `tools/pspref/runtime/assets/osk/`. Every
  player package carries both (`native/assets/osk`, `notices/`, `licenses/`):
  - BIZ UDPGothic Bold 1.051, copyright 2022 The BIZ UDGothic Project Authors, SIL Open
    Font License 1.1 (`LICENSE-BIZUDPGothic.txt`),
    <https://github.com/googlefonts/morisawa-biz-ud-gothic> revision
    `18934af56b9c003ca58c54bffbf226848cb11032`; `BIZUDPGothic-Bold.ttf` SHA-256
    `30eba52fc837e8b62c97d4b82e6706583149fb7294e3712dd71a655eaea80a90`.
  - NanumGothic Bold 3.020, copyright 2010 NHN Corporation, SIL Open Font License 1.1
    with reserved font names (`LICENSE-NanumGothic.txt`),
    <https://github.com/googlefonts/nanumgothic> revision
    `1893597aed63d9fecf2e84a70804f60ae490162d`; `NanumGothic-Bold.ttf` SHA-256
    `f96298f9fb18e364d2370f4c3ce948ac67a2b61af992d7234bc15c42b033c674`.
  - Kana-kanji dictionary `skk-ja.dic`, converted by `tools/pspref/osk_assets.py` from
    SKK-JISYO.L and SKK-JISYO.jinmei, <https://github.com/skk-dev/dict> revision
    `0a164e6b990c5eb5b59eb7d8789f08865dc2f644`, GPL-2.0-or-later (`LICENSE-skk-ja.txt`,
    authors and changes in `NOTICE-skk-ja.txt`); SHA-256
    `d870bee4833e7ab263cd2b9448e62fb797fac09bc796230354ebb1941a7ebf56`.
  - stb_truetype 1.26, from the runtime's Dear ImGui copy, MIT or public domain
    (`LICENSE-stb_truetype.txt`).

The donor's separate ATRAC dependency has its own LGPL notice and retained
source; it is hashed in the donor receipt. No private game-generated source,
firmware, codecs or executable is redistributed by these notice files.
