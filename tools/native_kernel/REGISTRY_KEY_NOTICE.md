# Native Registry integer-key candidate provenance

This separately selected read-only candidate extends the Registry category
candidate described in [REGISTRY_CATEGORY_NOTICE.md](REGISTRY_CATEGORY_NOTICE.md)
and the original service boundary described in [REGISTRY_NOTICE.md](REGISTRY_NOTICE.md).

The on-disk key format adapts `RegistryHeaderKeyEntry` and `RegistryKeyEntry`
from Jpcsp's [`src/jpcsp/HLE/modules/sceReg.java`](https://github.com/jpcsp/jpcsp/blob/cd20cf312b358b4260f26f6754f9c62926c70ba6/src/jpcsp/HLE/modules/sceReg.java),
revision `cd20cf312b358b4260f26f6754f9c62926c70ba6`, licensed under GPL
version 3 or, at the recipient's option, any later version. The build retains
the complete GPL version 3 text and existing upstream notices.

PSPRecomp changes, October 23, 2026: retain bounded block maps from the owned
validated index, validate the per-directory data-block checksum and record
count before reading keys, and expose only read-only type-2 integer key
metadata/value calls through the same Kernel-owned Registry and UID state.
Values come from the selected owned Registry bytes; no setting defaults or key
values are embedded in this source. The original Registry PRX supplies the
compared API results and error/output behavior.

The candidate is selected only with `--registry-key-family`, which requires
the Registry, worker-caller and category selectors. Its measured scope is the
serialized compared integer-key sequence on the validated category and input
image. Other types, modes, handles, mutation, persistence, key enumeration,
concurrency and broader error behavior remain unqualified. The category-only
candidate remains available without this read implementation.

The selected code is GPL-3.0-or-later. It is not linked into strict targets.
This private comparison does not establish release-license clearance or
authorize distribution of owned firmware data.
