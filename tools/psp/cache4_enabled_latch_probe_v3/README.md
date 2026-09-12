# Allegrex CACHE4 enabled-latch index probe (v3)

Status: source candidate; do not execute on PSP hardware until root accepts the exact ELF/PRX/manifest/static-inspection tuple. Build in an isolated copy and do not overwrite the rejected V1 capture artifacts.

## Evidence boundary

This probe targets PSP-1000 Main CPU kernel mode under the pinned 6.60 ME-1.6 / PSPLink 3.2.1 profile. It measures only selector `0x04` in the LoadCore `sceKernelIcacheClearAll` loop reached by the current 6.61 boot run at `PC=0x8801e4ac`, module offset `0x74ac`, raw word `0xbc640000`.

Local uOFW `src/kd/loadcore/cache.S` names the reached routine as `sceKernelIcacheClearAll`: it reads Config, computes the I-cache half-span, and issues two consecutive `cache 0x04,0($v1)` operations for each bare 64-byte index. That source proves the loop shape and selector, not the hardware effect. Existing selector `1`/`3` I-cache index-zero captures establish the zero TagLo/TagHi precondition style used by preceding boot code; this probe keeps that precondition and isolates selector `4`.

## Matrix

Each row uses generated functions A and B at the same I-cache index, separated by `0x2000`, plus off-index control C. The first 64-byte line of each function contains sixteen `addiu v0,v0,N` instructions. The following line is a separate `jr ra; nop` return sentinel so stale, updated, or partial fetch visibility remains bounded.

The row matrix is:

- selector form: one literal `cache 0x04,0(operand)` or two consecutive literal `cache 0x04,0(operand)`;
- operand: bare low index or bare low index plus `0x2000`;
- fill order: A then B, or B then A;
- touch after K1 mutation: none or A;
- target offsets: two ascending cache-line-aligned values selected at runtime after checking the loaded code-buffer and critical-leaf addresses;
- repeat: two passes.

That is 64 rows. The design distinguishes no observable effect, one-way selection, and both-way invalidation for the exact bare-index class used by LoadCore. It does not test K0/K1 address operands, ME behavior, user mode, nonzero TagLo/TagHi, or broader I-cache operations.

## Safety design

The owned executable storage is 32 KiB and aligned to an 8 KiB window at runtime. A/B use the same low index and opposite `0x2000` bit. C is A+128 and must remain stale after selector 4; a C change invalidates the row as a control failure rather than becoming evidence.

Setup and observation use this ordering:

1. emit old generated code through K1 aliases;
2. use SDK D-cache writeback/invalidate and I-cache clear to establish executable visibility;
3. fill A/B/C by executing stale old code;
4. mutate A/B/C first lines through K1 aliases;
5. verify A/B/C still execute old code before the selector operation;
6. optionally touch A to update recency without accepting new code;
7. write zero to TagLo and TagHi, execute selector 4 once or twice, then observe C, A, and B;
8. record serialized Status/Cause/MFIC snapshots immediately before and after the selector window, restore TagLo/TagHi and the unchanged interrupt latch before returning to C;
9. use SDK cleanup only after all row observations have been recorded.

The assembly leaf records and preserves an enabled interrupt latch. It serializes each Status, Cause, and MFIC sample with twenty literal NOPs and rejects a capture when either before/after triplet differs. It contains no SDK calls, file I/O, allocation, LL/SC, syscall, or break. Static inspection pins the exact selector-4 leaf in ELF and PRX, checks the sensitive instruction surface, module identity, imports, output filename, object extents, PT_LOAD footprint under 128 KiB, and manifest identities.

The module chooses two cache-line-aligned target offsets after its actual critical-leaf and code-buffer addresses are known. It records the strategy and selected offsets in the capture header; each selected selector operand and return line must avoid every critical-leaf line. The host output path is exclusive `host0:/psprecomp_cache4_enabled_latch_v3.bin`. The probe writes no flash or memory-stick paths.

## Build and validation

From an isolated source copy with PSPDEV on PATH:

```sh
make clean all
make inspect
python test_cache4_index.py
```

The normalizer validates row coordinates, pointer aliases, target/control indexes, guard flags, stale preconditions, interrupt restore, and result bounds. It summarizes observations without assigning selector-4 runtime semantics.
