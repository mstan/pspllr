# Native Registry category candidate provenance

This separately selected GPL-3.0-or-later candidate adds category operations
to the Nakagawa-derived boundary described in [REGISTRY_NOTICE.md](REGISTRY_NOTICE.md).

`registry_image.hpp` adapts the read-only binary directory format described by
`RegistryHeader` and `RegistryDirectoryHeader` in Jpcsp's
[`src/jpcsp/HLE/modules/sceReg.java`](https://github.com/jpcsp/jpcsp/blob/cd20cf312b358b4260f26f6754f9c62926c70ba6/src/jpcsp/HLE/modules/sceReg.java),
revision `cd20cf312b358b4260f26f6754f9c62926c70ba6`. That file is part of
Jpcsp, licensed under GPL version 3 or, at the recipient's option, any later
version. The full GPL version 3 text accompanies this build. No firmware or
owned Registry contents are copied into public source.

PSPRecomp changes, October 23, 2026: bounded table, parent and block parsing;
non-destructive index checksum validation with the existing portable PSPRecomp
SHA-1 utility; bounded exact category paths; Kernel-owned opaque category UID
and reference-count state; original-PRX-observed aliases, returns and output
effects. Jpcsp's HLE OpenCategory implementation does not supply those API
results; the original Registry PRX is the compared implementation. No HLE
setting defaults or private firmware pointer values are supplied.

The supported sequence retains at most one retired category identity. Handles
from older generations, other paths, modes, parent-close interleavings, keys,
mutation, persistence, accounting, callbacks and timing remain unqualified.

This candidate is selected only by `--registry-category-family`, which requires
the Registry worker-caller family. Strict targets do not link it. The existing
portable SHA-1 source retains its original project terms; using this GPL
component does not relicense other source files. Distribution of a combined
native binary requires its applicable notices, corresponding source and build
materials. These private comparison builds are not release-license clearance.
