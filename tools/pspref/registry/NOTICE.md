# Adopted Registry write adapter provenance

The existing-key typed image adapter in `registry_integer_image.h` extends
PSPRecomp's separately compared read-only
[`registry_image.hpp`](../../native_kernel/registry_image.hpp). The on-disk
header, directory, key and folded-SHA-1 format derives from Jpcsp's
[`sceReg.java`](https://github.com/jpcsp/jpcsp/blob/cd20cf312b358b4260f26f6754f9c62926c70ba6/src/jpcsp/HLE/modules/sceReg.java),
revision `cd20cf312b358b4260f26f6754f9c62926c70ba6`, under GPL-3.0-or-later.
The earlier [key-format notice](../../native_kernel/REGISTRY_KEY_NOTICE.md)
and its linked category/Registry notices remain applicable.

PSPRecomp changes, October 24, 2026: portable C++17 byte views, the adopted
SHA-1 interface, enumeration of existing owned integer values, checked updates
of existing type-2 records and recomputation of their directory checksums.
`xmb_registry_store.py` adapts the actual adopted `sceReg.cpp` provider at
revision `31e94fcf68e55d4794e436236dfcde10c817c0fb`. That provider retains the
PPSSPP Project's copyright and GPL-2.0-or-later notice. The combined overlay
uses GPL version 3, retaining the upstream notices and license texts. Its
existing Registry overlay, handle allocator, serializer and filesystem remain
authoritative; this does not introduce another kernel.

The codec, provider generator and codec test use GPL-3.0-or-later. The authored
SDK caller, build scripts, observation runner and comparator carry their own
MIT notices. SDK headers and libraries retain the SDK's terms; their exact
inputs are recorded by the caller builder. The private build receipts retain
the upstream checkout, frozen changed sources, producers, dependencies and
executable identities. These changes are outside strict runtime targets.

PSPRecomp changes, November 1, 2026: checked reads and in-place updates of
existing STRING/BINARY payload allocations, preserving their type, capacity,
allocation addresses and unrelated/slack bytes. The adopted Registry's same
overlay and filesystem carry typed values and pending writes. Key/category
allocation, crash-atomic flash transactions and physical flash durability are
not implemented by this extension.

The reached original-firmware typed caller accepts exact declared STRING bytes,
including padding after an early NUL and unterminated full-capacity payloads.
The adapter does not append, trim or require a STRING terminator. BINARY values
likewise retain their exact byte count, including embedded NUL bytes.

PSPRecomp changes, November 2, 2026: typed key allocation in existing
category capacity and mode-1 category creation with an existing parent and one
free data block. The category hash/probing, directory metadata and allocation
layout follow the same licensed Jpcsp Registry format. Existing opaque runtime
words are preserved and new ones are zero; no firmware process pointers are
invented. Category and Registry flushes retain their reached publication order.
Pending descriptors remain in the existing serialized overlay. Public DIR-key
creation is rejected separately from internal directory descriptors. General
block/file growth, deletion/reuse and crash-atomic transactions remain outside
this extension. Firmware readback and runtime qualification are recorded with
the corresponding implementation results.

Binary distribution of the combined component must carry the applicable
notices, GPL text and complete corresponding source/build materials. Owned
firmware and Registry images are private inputs and are not distribution
artifacts. This milestone supplies source and private validation, rather than
a redistributable firmware bundle.
