# CACHE1B BFC miss probe (`psprecomp-cache1b-bfc-miss-v3`)

**This package has never been run on PSP hardware.** It is a reviewed source
and build package only. Nothing in this directory may be staged onto a device
before a reviewer has checked the exact ELF and PRX SHA-256 values recorded in
`psprecomp_cache1b_bfc.manifest.json` and `static-inspection.json` against a
freshly rebuilt tree.

## Purpose

The canonical PSPRecomp boot replay is rejected at PC `0x88000960` executing
the SysMem word `0xbc9bffc0` (`cache 0x1b,-64($a0)`) with `$a0 = 0xbfc00a40`,
so the effective line is `0xbfc00a00`. The runtime cannot currently decide
whether that operation is a hit, a fill, an eviction or a writeback on real
hardware. This probe measures exactly that one word, once per row, under a
fully described context, and records the raw evidence.

## What the leaf does

One assembly function, `psprecomp_cache1b_bfc_leaf(row_uncached_pointer)`, in
`cache1b_bfc_sequences.S`. It uses no stack, makes no call, executes no LL/SC,
and performs no load or store through any BFC address. Every row field is
published through the K1 (uncached) alias of the row, so the sequence cannot
perturb the D-cache set under measurement. Every exit path — including every
precondition failure — goes through one restore block.

Owned Main RAM lines: `A = P + 0x0a00` and `B = P + 0x2a00`, where `P` is a
32 KiB-aligned address inside a 64 KiB buffer the module owns. Under the
accepted 64-byte / 128-set / two-way geometry both occupy set `0x28`, the same
set as `0xbfc00a00`, and they differ by exactly one way (`0x2000`).

1. Sample MFIC into `entry_latch`; execute `mtic $zero,$0`; sample MFIC into
   `disabled_latch`. Read CP0 TagLo/TagHi (saved), Config, Status and Cause.
   Require `entry_latch == 1`, `disabled_latch == 0`, `Config == 0x00000480`.
   Any failure sets a distinct `fatal_stage` and branches to restore, having
   performed no cache operation at all.
2. `cache 0x10,0($rA)` (Index Load Tag D) loads way 0 into TagLo and way 1 into
   TagHi in one operation. For each way, `state = (tag >> 19) & 3` and
   `line = ((tag & 0x7ffff) << 13) | 0x0a00`, i.e. the tag supplies address
   bits 31..13 including the segment bits and the probed index supplies bits
   12..0. A resident way (`state != 0`) must decode into owned Main RAM:
   `(line & 0x1fffffff)` in `[0x08000000, 0x0a000000)` and `(line >> 29)` in
   `{0, 4}`. Anything else is `FATAL_FOREIGN_RESIDENT` and the leaf stops
   before touching anything. A pre-existing resident owned line is allowed and
   is flagged informationally.
3. Store 16-word seed patterns to A and B through their K1 aliases, `sync`,
   then store 16-word dirty patterns to A and B through their K0 aliases,
   `sync`. That leaves both ways of set `0x28` holding owned, dirty lines whose
   backing memory still holds the seeds.
4. `cache 0x10,0($rA)` again. Both ways must be resident and the decoded line
   set must be exactly `{A, B}`, evaluated as
   `ok = (l0 == A && l1 == B) || (l0 == B && l1 == A)`; the order actually seen
   is recorded. Anything else is `FATAL_PRE_TARGET_TAGS` and the leaf jumps
   straight to the owned cleanup and then to restore.
5. Snapshot the A and B backing bytes through K1 (`before_a`, `before_b`).
6. `mtc0 $zero,TagLo`, `mtc0 $zero,TagHi`. Sample Status, Cause and MFIC.
   Materialize `lui $a0,0xbfc0 ; ori $a0,$a0,0x0a40`, execute exactly the word
   `0xbc9bffc0`, `sync`, then immediately overwrite `$a0` with zero. Sample
   Status, Cause and MFIC again, and read CP0 TagLo/TagHi with no cache
   operation in between.
7. `cache 0x10,0($rA)` **before** any cached peer read, and compare the raw
   tags to the pre-target ones. Snapshot A and B backing through K1 again
   (`after_a`, `after_b`). Only if the post-target tags still show exactly
   `{A, B}` does the leaf perform K0 cached reads of A and B; otherwise it
   records a skip flag and never refills or evicts an unrecognised set.
8. `cache 0x1b,0($rA)` and `cache 0x1b,0($rB)` — hit writeback-invalidate on
   the two owned lines only, no-ops if they are not resident — then `sync`, a
   final K1 snapshot, and a final tag read.
9. Restore: `mtc0` the saved TagLo/TagHi and read them back, `mtic` the entry
   latch and read it back, publish the stage flags, `jr`.

Every CP0, MTIC/MFIC and CACHE instruction is emitted as an explicit `.word`
with the mnemonic in a comment, so the encoding does not depend on the
assembler version, and the static inspector checks the exact linked words.

## What it measures

For the single line `0xbfc00a00`, with the interrupt latch suspended, CP0
TagLo/TagHi zeroed at the moment of the operation, and both ways of set `0x28`
holding known dirty owned Main RAM lines:

- whether the operation fills the set (post-target tags differ from
  pre-target),
- whether it evicts either owned way (post-target tags differ, or a way stops
  being resident),
- whether it causes a writeback of either owned peer (backing memory changes
  from seed to dirty across the operation),
- whether Status, Cause or the interrupt latch change across the operation.

## What it does NOT measure

- The other three lines the firmware helper addresses (`0xbfc00a40`,
  `0xbfc00a80`, `0xbfc00ac0`). Applying this result to them is a separate
  geometry inference, not a measurement.
- Enabled-latch runtime behaviour. The leaf suspends the latch for the whole
  sequence; any enabled-latch claim needs separate evidence.
- The tag format itself. The decode used here comes from reading uofw's
  `sceKernelL1DcacheProbe` and `sceKernelDcacheWritebackInvalidateRange`; it
  is not independently verified by this probe. That is why a pre-target tag
  mismatch is treated as a fail-safe stop rather than as a result: if the
  decode is wrong, the probe refuses to measure instead of reporting.
- The LL reservation. It cannot be read architecturally. This probe inherits
  the no-LL assumption and excludes LL/SC instructions entirely; it does not
  establish anything about reservation state.
- Anything about `0xbfc00a00` as a cached *hit*. No BFC resident is ever
  constructed.

## Safety properties

- No scalar BFC load or store anywhere in the leaf. The static inspector
  tracks which registers hold a BFC-derived value and rejects any load, store
  or cache operation through such a register other than the one measured word.
  Taint propagates through every ALU form the leaf whitelist allows — the
  immediate forms (`addiu`, `andi`, `ori`, `xori`, `slti`, `sltiu`) when the
  source is tainted, and the register forms when either source is tainted —
  so a copy such as `addiu $a1,$a0,0` or `or $a1,$a0,$zero` cannot launder the
  pointer into another register. `lw`, `mfc0` and `mfic` clear the
  destination's taint; `lui` clears it and re-establishes it from its own
  constant.
- Exactly one cache operation targets a BFC address: the measured word. There
  is no BFC cleanup operation, so an unexpectedly filled BFC line is never
  written back or invalidated by this probe.
- No global cache flush. Cleanup is hit-only and touches the two owned K0
  lines.
- Foreign residents are rejected *before* any setup store, so the probe never
  displaces a line it does not recognise.
- The set is re-read before any cached peer read, so validation never refills
  or evicts unknown state.
- Restoration of TagLo, TagHi and the interrupt latch is verified by read-back
  in the leaf and re-checked in C. If restoration fails, the C module
  finalizes the record in RAM, performs **no** host0 I/O, refuses unload from
  `module_stop`, and returns negative.
- Unload is refused **only** for an unsafe machine state: `restore_failed`
  (an unverified latch or CP0 tag restore) or `host_io_skipped` (which also
  covers the record-alignment refusal below). A host0 open, write or close
  failure with a verified-restored machine **permits** unload — stranding the
  module would force a device reset for no safety benefit. Such a failure
  stays visible in `output_open_result` inside the record and in the module's
  `lifetime_output_failed` / `lifetime_output_result` state, and the record
  itself remains in RAM for as long as the module is loaded.
  `record.unload_permitted` mirrors the same rule.
- The C module never touches a BFC address. It owns the buffer and only
  computes addresses.

## Record and coherency

The leaf publishes through the K1 alias of the record, so `module_start`
issues one targeted `sceKernelDcacheWritebackInvalidateRange` over the
record's own range (owned Main RAM, not a global flush, never a BFC address)
and then accesses the record exclusively through its own K1 alias. That call
refuses a range that is not a whole number of cache lines and reports the
refusal through a return value the SDK prototype discards, so `module_start`
checks the alignment itself first and refuses to run at all — no leaf call,
no host I/O, unload refused — rather than trust a record whose stale cached
copies might survive. The record size is forced to a multiple of 64 by a
`_Static_assert`; only the module load base can make that check fail. The owned
buffer is deliberately *not* pre-cleaned: whatever was resident in set `0x28`
on entry is part of the observation and is checked by step 2.

`cache1b_bfc_layout.h` is the single source of truth for the record layout.
`main.c` asserts every offset with `_Static_assert(offsetof(...) == ...)`, the
assembly uses only those macros, and the Python tooling parses the same header,
so the four readers cannot drift apart.

The structural checksum is computed last, over the exact bytes handed to
`sceIoWrite`, after the output-open result has been stored. The host lifecycle
test asserts this on the captured write buffer.

## Build, inspect, test

From WSL with the pinned SDK on PATH:

```sh
make clean all inspect test
```

`all` builds `psprecomp_cache1b_bfc.elf` / `.prx` and the manifest; `inspect`
writes `static-inspection.json` after checking the linked words; `test` runs
the Python suite (layout, inspector, real-word mutations, normalizer
hypotheses, structural failure envelopes, output-alias rejection) and compiles
and runs the host lifecycle test with `/usr/bin/cc`.

Normalizing a raw record from hardware, once one exists:

```sh
python3 normalize_cache1b_bfc_probe.py raw.bin \
    --manifest psprecomp_cache1b_bfc.manifest.json --output normalized.json
```

The normalizer claims `bfc_miss_no_fill_no_evict_no_writeback` only when every
row passes hypotheses (a) through (h), `completed_rows == row_count` and
`fatal_stage == 0`. Any deviation is reported as a named anomaly and the claim
is withheld. Structural damage produces a failure envelope that preserves the
raw bytes; the normalizer never repairs a record.

## Before staging

1. Rebuild from a clean tree and re-run `make clean all inspect test`.
2. Compare the ELF and PRX SHA-256 values in the manifest against the rebuilt
   artifacts and against whatever is about to be copied to the device.
3. Read the leaf disassembly (`psp-objdump -d`) and confirm the single
   `bc9bffc0` and the absence of any other BFC operand.
4. Only then decide whether to run it.
