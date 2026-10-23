# Native Registry candidate provenance

`registry.cpp` adapts the Registry Open/Close service boundary from
[Nakagawa Recomp](https://github.com/Jstar269/nakagawa-recomp), revision
`42eb5a7a133e42f6b4dd3b4f21224e4b0bd5b95e`, `src/rt/hle.c`, SHA-256
`27e30a7d6efadc5ca12e332c0fdbe1fcfe6303e5bb81d4692fb25c2c114fa8ae`.
The upstream file declares GPL-2.0-or-later and retains these notices:

- Copyright (C) 2025-2026 the psp-recomp authors.
- Derived from sal063/PSP-recompilation-project (GPL-2.0-or-later).
- Modified by Nakagawa Recomp contributors, 2026-08-11.
- Derived from PPSSPP (https://github.com/hrydgard/ppsspp), GPL-2.0-or-later.

This adaptation selects GPL-3.0-or-later. The complete
[GPL version 3 text](../../docs/licenses/GPL-3.0.txt) and unchanged
[upstream NOTICE](../../docs/licenses/NAKAGAWA-NOTICE-42eb5a7.md) are retained.
The upstream notice describes its broader repository; copying that notice does
not mean those other components are incorporated here.

PSPRecomp changes, October 23, 2026: replace the donor's separate global CPU,
memory and tagged handle slots with the selected Kernel's memory and state;
check the compared empty-root RegParam; retain owned Registry image bytes in
Kernel-owned host storage; use the original PRX's observed zero-handle aliases
and reference count; preserve output on the observed invalid mode; return the
observed invalid/double-close error. Category contents, mutations, persistence,
other names/modes and broader scheduling/accounting remain outside this family.

The build selects this candidate with `--registry-family`. Its source is not
linked into strict targets. Existing components retain their licenses; selecting
this GPL component does not relicense their source files. A distributed combined
native binary must meet the applicable GPL and other dependency obligations,
including corresponding source and build materials. No binary distribution or
complete release-license clearance is claimed by these private contract builds.
Firmware, disc images and owned Registry data are never public source artifacts.
