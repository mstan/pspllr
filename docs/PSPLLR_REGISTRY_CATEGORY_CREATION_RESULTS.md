# Native Registry category creation and DIR-key rejection

The native default now supports the observed mode-1 category creation contract
instead of rejecting it with `0x80082718`. It also rejects public
`CreateKey(DIR)` with `0x8008271c`, matching original firmware, instead of
returning success for a volatile key. This is one bounded H6 correction under
`beads-tud.30.17.31`; the broad HLE burndown remains open.

The implementation uses the existing Registry image, serialized overlay,
filesystem and handle domain. It allocates one available directory block under
an existing parent, preserves existing entries, and keeps the observed write
order: parent/directory metadata on OpenCategory, child data on FlushCategory,
then the index child count on FlushRegistry. Typed INT/STRING/BINARY allocation
and existing DIR lookup remain supported. Pending directory state uses the
same serializer (`sceReg`9 / overlay value5); older states need no migration.

| Actual case | Result |
|---|---|
| Original DIR-key writer / fresh reader | Create rejects `8008271c`; Info reports missing `8008271d`, type/size0/0; files unchanged. Old native falsely succeeded. |
| Original mode-1 category writer / fresh reader | Eight calls succeed, INT Info2/4 persists. Old native fails OpenCategory and aborts before key creation. |
| Corrected native category writer / fresh reader | All8/5 calls, ABI masks, guards, full328-byte before/after caller windows and semantic arguments match the actual original, mapping only the opaque category handle. |
| Corrected native DIR-key writer / fresh reader | All8/5 calls and full guarded windows match original rejection/missing-key behavior; files unchanged. |
| Original reader of native-produced files | Five actual original-library entry arrivals. Entire28576-byte report, including raw clocks, equals the reader of original-produced files. Inputs are the unmodified actual native terminal files. |
| Pending-state continuation | Save after call4 before either flush; execute one real guest instruction; load restores exact PC/time/ticks/report/2048-byte caller frame/files. Full final report and all file phases equal uninterrupted native execution. |
| Unchanged existing-key allocation regression | Existing31-call writer and10-call fresh reader both MATCH, including complete terminal images. |
| Native XMB edit / fresh reload / serializer | Normal-to-Fast, reopen and cancel pass; a fresh process seeded only with146012 bytes of persistent files displays Fast. All11 captures independently inspected by root; current-build serializer measure/write/verify passes in both runs. VSH state loading remains refused. |

All ten complete DREG file phases are byte-identical to the actual original
writer. IREG differs only in three explicitly identified opaque runtime words
(new directory slot36+0/+54 and existing parent72+0), plus its recomputed SHA1
digest. Existing opaque words are preserved; new ones are zero. No firmware
process addresses are fabricated. Both indexes have valid whole-image checksums.
The actual original cross-reader above qualifies this scoped portable layout;
whole-file equality is not claimed.

The native headless build passes with47 frozen source files. Compared with the
qualified Source52 XMB baseline, only `sceReg.cpp` and
`NativeRegistryIntegerImage.h` change. SDK fixtures are retained in
`tools/pspref/registry/category_creation` and `dir_key_rejection`; with an existing
PSPSDK, build each using `make -f input_guest.mk MODE=writer` and
`make -f input_guest.mk MODE=reader`. Owned firmware and Registry images remain
private. Exact build/input/report identities and retained evidence locations are
in [the structured results](reference-results/PSPLLR-REGISTRY-CATEGORY-CREATION-20261102.json).

Original Registry processing still uses adopted native memory/kernel, UID,
scheduler, filesystem, ThreadMan and Sysclib providers. Original/native caller
UIDs and raw guest times differ and remain recorded; this is not whole-machine
LLE or timing equality. Automated cases are hidden/muted, isolated and reserved;
paused SDK fixtures are deliberately terminated after capture, rather than
claiming a normal game exit.

General block/file growth, deletion/reuse, broad errors/durability, actual XMB
new-category reach, whole H6 and final release remain open. This change makes no
speedup, new MMX coverage or package-refresh claim. Existing packages, owner
saves/settings/sessions, held work and the accepted MMX CPU residual are preserved.
The [Registry provenance notice](../tools/pspref/registry/NOTICE.md) remains
applicable.
