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

The donor's separate ATRAC dependency has its own LGPL notice and retained
source; it is hashed in the donor receipt. No private game-generated source,
firmware, codecs or executable is redistributed by these notice files.
