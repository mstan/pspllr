# Native Registry allocation in existing categories

November 2, 2026; `beads-tud.30.17.24`. Native implementation, bounded original
counterpart and consumer checks pass for the cases below. Broader Registry/H6,
performance and release work remain open.

The previous provider could create an in-memory key but its existing-key-only
writer could not persist it. The candidate appends INT/STRING/BINARY records
within an existing directory's owned blocks. Values, dirty state, pending
creation and descriptor order remain in the existing serialized `g_overlay`.
There is no second Registry, UID allocator or settings sidecar. Creation checks
available space against the image and pending creations before publishing a key.
Set preserves its allocation/order; flush clears pending state only after the
requested writes complete. IREG is unchanged.
The value/Registry state sections are version 4/8; older disposable states reject.

## Original observations

The actual original Registry PRX, SHA256
`ac77f98393154b248e93f713b52d2bdfec4900f88856c72336bdf5a0257e74ff`,
completes a 31-call writer and a fresh 10-call reader under the existing bounded
reference. Lower ThreadMan/Sysclib/filesystem dependencies remain declared HLE
providers. This is original module execution, not full firmware or hardware proof.

The caller creates `__pspllr_i42`, `__pspllr_s42`, `__pspllr_b42` in `/CONFIG/PHOTO`
as INT4, STR8 and BIN3. Initial values are zero. Set preserves integer `0x13572468`,
eight exact STR bytes `65 6e 00 a5 a5 a5 a5 a5`, and BIN bytes `5a 00 e1`.
Duplicate creation returns `0x80082728` and preserves the old value; a two-byte
INT read returns `0x80082723` without modifying output; type `0x7fffffff` returns
`0x8008271c`. Both flush calls return zero. The fresh reader copies only terminal
files and observes all three exact type/size/value tuples.

The complete 131,072-byte DREG becomes
`1013b4fe2a468ef1309687ceaa227494ad8a97ecdfb47942b279b96f43368dab`;
IREG and other Flash1 files are unchanged. Allocation appends descriptors in
creation order and reserves payload rows from the directory's existing free
space. Acceptance concerns the combined Category+Registry flush sequence and
terminal files, not a separately captured disk image between the two calls.

Original writer/reader reference hashes are respectively
`96381b482b9bf216846bab157fff816b81d8a5f19d0216a4314dc4775bf1e72f`
and `2d762d4743ee0e989ffd86fe6a3cf46d21a3e7f5b980cade6952a14fd3f3b49f`.
Actual helper sizes 6,576/2,180 bytes fit their guarded 8,192-byte allocations.
Instruction, ABI/continuation and complete 328-byte caller windows are retained.

## Qualification

- The unchanged PR36 native build reaches all 31 calls but rejects comparison in
  eight fields/files: initial STR/BIN metadata/value, invalid-type return, both
  flush returns and terminal DREG. It is the rejection control.
- The extended existing C++17 image test matches the complete original allocation
  image, reparses it, preserves every existing key, and rejects duplicate/oversize
  image mutation. Existing 91-STR/29-BIN checks also pass.
- The actual native SDK writer and its own file-only fresh reader match all
  31/10 calls, full caller windows/ABI/arguments/returns and both terminal files.
  Native PE SHA256 is
  `d29ebceae728982a3a2f7e145e67cf81134aec422f557b227dab61c80e7fb64a`.
- Actual value-member serialization/read-invariant controls pass 83 checks,
  retaining 13 original category operations and full windows. Omitting created
  or order serialization, or the pending invariant, rejects. Byte transport,
  Section and lookup are explicit test doubles; this is not VSH state loading.
- The actual windowed native XMB passes settings edit/reopen/cancel and its
  same-build private-file-only fresh reload. Both measure/write/verify serializer
  checks pass; VSH save/load remains refused. Root reviewed actual Fast-menu PNGs.
  Runs are unattended, muted, PSP-1000, and use no owner profile or state seed.
  Windowed PE SHA256 is
  `5e67566687c17e275e0f212787f8e5fc38349efab29c512e5fc085827ed314f5`.
- The rebuilt, build-selected original-library Registry counterpart passes the
  same 31/10-call SDK writer/own-file fresh reader and both complete terminal
  images. Original import jump bindings and actual module-body execution are
  observed in the PSPLLR-owned domain; this is not a native-fallback label.
  Counterpart PE SHA256 is
  `e31124d684419ca8df2f1c086abeaed188588fb8adb54baededab1d948421485`.

The comparison reuses the existing ABI/window comparator with fixed 31/10-call
admission and CreateKey argument count. It requires both terminal files exactly
once and verifies original API/file-run pins and their binding. Missing/duplicate
files, bad reference/run pins and mixed original runs reject. Only typed opaque
category handles and caller addresses are normalized; payloads and guards are not.

Private source/build/profile/raw evidence is retained under
`G:/Temp/Codex/psprecomp/mmx-native-20261028/owned-mmx-movie-r3-20261030/source42-native-hle-implementation/allocation`.
The existing codec builder accepts `-AllocationAfter <original-terminal-DREG>`.
The finite reference and SDK caller adaptations retain the original guards,
real import calls and fresh file-only reader admission. Failed caller/preparation
attempts are preserved and excluded from passing evidence.

## Limits

No new categories, directory-block growth, deletion/reuse, broad permissions,
malformed-pointer behavior, concurrency, exact elapsed time or physical flash
durability is qualified. Partial host writes may leave a checksum-invalid image;
dirty retention is not a promise of universally recoverable or atomic disk writes.
Current-build state metadata checks use the declared component scope; old
disposable states may reject.
VSH save/load remains subject to the existing refusal policy. This work does not
close the whole Registry/H6 area, consumer inventory, performance or release.
