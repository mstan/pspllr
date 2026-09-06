# PSP Main cache-line probe

> **Status: NOT READY / superseded. Do not execute this package on PSP hardware.**
>
> This bundle was built around standard MIPS CACHE selector names. That contract
> is invalid for Allegrex selector adjudication: reboot/uOFW and PSP developer
> records require a replacement probe for selector `0x01`, `0x03`, `0x14`, and
> optional hit-selector calibration. The replacement package is
> `tools/psp/allegrex_cache_probe`; machine-readable status is in `status.json`.
`HW-CACHE-001`'s one falsifiable question, quoted from
`docs/HARDWARE_ORACLE.md`:

> What are Main I/D geometry, alias indexing, natural victim order, dirty
> eviction, and exact CACHE selectors?

This bundle answers only the exact-CACHE-selector slice of that question,
using the `docs/HARDWARE_ORACLE.md` "Probe shape" prescription verbatim:
"Cache probes use congruent-address matrices, cached/uncached or device
observers, and one dirty/clean/tag state per operation and boundary." It does
not measure natural victim order (that needs an eviction-pressure workload,
not a single-line probe), does not measure I/D geometry (set count, line
size, or associativity -- discovering those is exactly what a `near`/`far`
boundary sweep across multiple candidate strides would need, and this bundle
deliberately does not presuppose a stride), and does not touch ME, DMA/KIRK,
or GE cache visibility (`HW-CACHE-002`). It cannot resolve the composite
`HW-CACHE-001` question by itself.

## Firmware CACHE sub-op census (measured, not assumed)

The locked 6.61 Flash0 corpus has exactly 16,639 decoded `CACHE` words. They
are executable only as a fail-closed ordering floor: each reaches one runtime
cache-operation barrier and then faults unimplemented without retirement. They
do not establish a selected CACHE operation, cache state, or any cross-agent
effect. Before designing the payload, this bundle re-scanned that exact corpus
and tabulated the CACHE instruction's 5-bit `rt`/op field (bits
[1:0] select the cache -- 0 = I, 1 = D, with 2 and 3 reserved/undocumented in
the standard MIPS32 architecture; bits [4:2] select the operation, 0-7):

```
total_cache_words: 16639          (matches the census exactly)
by (cache, op) pair, word counts:
  (0,0)=3316 (0,1)=487  (0,2)=577  (0,3)=352  (0,4)=1355 (0,5)=314  (0,6)=625  (0,7)=392
  (1,0)=520  (1,1)=375  (1,2)=291  (1,3)=311  (1,4)=403  (1,5)=322  (1,6)=449  (1,7)=434
  (2,0)=360  (2,1)=316  (2,2)=398  (2,3)=366  (2,4)=325  (2,5)=234  (2,6)=351  (2,7)=510
  (3,0)=391  (3,1)=318  (3,2)=319  (3,3)=550  (3,4)=298  (3,5)=380  (3,6)=457  (3,7)=543
```

All 32 of the 5-bit encodings appear, at roughly the same order of magnitude
(234 to 3316 words), **including the two reserved cache selectors (2 and 3)
that no MIPS32 CACHE encoding defines**. This is the same "noise floor"
signature `docs/HARDWARE_ORACLE.md` already documents for `CFC0`/`CTC0`
(lines 175-190): a genuinely reachable, purposefully-chosen instruction
stream does not usually spread near-uniformly across undefined and defined
encodings alike. This census does **not** establish that any particular
CACHE sub-op is confirmed-reached firmware behavior; it only measures what
raw byte patterns occur in the firmware image. The fail-closed ordering
binding does not make those patterns evidence of a selected operation or of
reached firmware behavior. The falsifiable question this probe answers is
scoped to the exact instruction words it executes, not to a claim about which
sub-ops "real" firmware uses.

## Payload design

### Cell matrix: 6 operations x 2 states x 3 boundaries = 36 cells

Only the well-established, universally-documented-safe MIPS32 CACHE
encodings are executed. The two reserved cache selectors (2, 3) and any
op/cache combination outside this list are never executed by this payload --
their real-hardware trap behavior is unknown, this probe carries no
exception handler, and `docs/HARDWARE_ORACLE.md`'s safety table requires
avoiding an undefined-behavior crash/reboot risk over completeness.

| # | Operation | cache,op | Standard MIPS32 name |
|---|---|---|---|
| 0 | `i_index_invalidate` | (0,0) | Index Invalidate (I) |
| 1 | `i_hit_invalidate` | (0,4) | Hit Invalidate (I) |
| 2 | `d_index_wb_inv` | (1,0) | Index Writeback Invalidate (D) |
| 3 | `d_hit_invalidate` | (1,4) | Hit Invalidate (D) |
| 4 | `d_hit_writeback` | (1,6) | Hit Writeback (D) |
| 5 | `d_hit_wb_inv` | (1,5) | Hit Writeback Invalidate (D) |

States: `clean` (the line is flushed to memory before the op under test) and
`dirty` (the line is left dirty). Boundaries: `self` (0 bytes -- the op
targets the exact observed word), `near` (+64 bytes -- a congruent-address
probing stride, not an assumed line size), `far` (+4096 bytes -- one page,
exceeding every plausible PSP-class on-chip cache size). This mirrors the
reviewed LL/SC probes' `near`(+4)/`far`(+4096) boundary convention.

Each trial:

1. writes a `backing_seed` word to the target and issues the fixed D-cache
   Hit Writeback op (cache=1,op=6, offset 0) to force a known clean baseline
   in main RAM;
2. writes a `written_value` word over it (the line is now dirty, memory
   still holds `backing_seed`);
3. if the case's state is `clean`, issues the same Hit Writeback op again to
   flush `written_value` to memory (the line is now clean and coherent);
   if `dirty`, skips this step;
4. issues the literal CACHE operation under test at `target + boundary`
   (a **different** address than the target when boundary is `near`/`far` --
   this is the congruent-address probe: does an op at one address affect a
   different address's cached state?);
5. reads the target once through its normal cached address and once through
   its `0xA0000000`-alias uncached KSEG1 view (`(target & 0x1FFFFFFF) |
   0xA0000000`, the same convention `runtime/src/machine/address_map.cpp`
   already uses for its own uncached alias), recording both raw words.

8 repeat trials run per cell (36 x 8 = 288 trials total), in a rotating
phase order identical in spirit to the reviewed LL/SC and IRQ probes' trial
interleaving, so no cell occupies one contiguous scheduling window.

**The `d_hit_writeback`/`clean`/`self` cell is a deliberate idempotence
control**: its "operation under test" is the exact same instruction word
(cache=1,op=6, offset 0) as the fixed clean-state flush that already ran
immediately before it. A real hardware run should show this cell agreeing
with its own `written_value` in both views every time; if it does not, that
is itself informative (the flush step is not doing what an ordinary Hit
Writeback is expected to do).

### Sequences are hand-written, not assembled from mnemonics

No PSPSDK toolchain is available on the machine that built this bundle (see
"What could not be verified" below), so whether `psp-gcc`'s bundled binutils
Allegrex backend recognizes the `cache` mnemonic at all is unverified. Every
CACHE instruction word in `cache_sequences.S` is therefore a literal `.word`
encoding, computed the same way the reviewed IRQ-control probe hand-encodes
`MFIC`/`MTIC` (`irq_sequences.S`): `word = (0x2F<<26) | (base<<21) |
(cache_op<<16) | (offset & 0xFFFF)`, base always `$a1` (register 5). This
removes assembler-mnemonic-support risk entirely.

### Safety and memory boundaries

* Target buffer: `cache_buffer`, 8192 bytes, 4096-byte aligned, module-owned
  BSS -- main RAM only, never flash/idstorage/NAND/keys/game content. The
  `far` (+4096) boundary lands at byte offset 4096 of an 8192-byte buffer,
  leaving a full page of margin on either side so no boundary case can read
  or write outside module-owned memory.
* Module type: `PSP_MODULE_KERNEL`, mirroring the reviewed IRQ-control
  probe's precedent for raw CP0-adjacent instructions. Whether CACHE
  specifically requires kernel privilege on this exact PSP-1000 core is
  itself unverified; if it does not, kernel mode is simply the more
  conservative choice.
* No exception handler is installed (matching every other probe's bare
  `module_start`/`module_stop` shape). If any CACHE word ever traps, this
  payload does not recover from it -- the runbook below requires stopping
  and preserving evidence, not attempting recovery, exactly like every other
  probe in this tree.
* The output file is written once, at the very end of `module_start`, after
  every trial has completed. If execution never reaches that point, no
  `host0:` file is written at all -- there is no partial/corrupted evidence
  to misinterpret.
* Only `host0:/psprecomp_cache_line_v1.bin` is ever opened; the inspector
  pins this as an exclusive `O_CREAT|O_EXCL` path and rejects any
  `ms0:`/`ef0:`/`flash0:`/`flash1:` byte sequence anywhere in the linked
  image.
* Excluded from execution entirely: reserved cache selectors 2 and 3, any
  op value outside the six listed above, `SYSCALL`/`BREAK`, `LL`/`SC`,
  `MFIC`/`MTIC`, and any COP0 instruction.

## Build and static inspection

No PSPSDK toolchain exists on the machine that authored this bundle, so it
was not built here (see below). Once a PSPSDK toolchain is available:

```sh
make clean all
python inspect_cache_probe.py \
  --elf psprecomp_cache_line.elf \
  --prx psprecomp_cache_line.prx \
  --manifest psprecomp_cache_line.manifest.json \
  --profile ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json \
  --output static-inspection.json \
  main.c cache_sequences.S exports.exp Makefile generate_build_id.py \
  inspect_cache_probe.py normalize_cache_probe.py aggregate_cache_runs.py \
  test_cache_probe.py README.md \
  ../llsc_local/inspect_llsc_probe.py \
  ../irq_control/inspect_irq_probe.py \
  ../metadata_handshake/inspect_metadata_handshake.py \
  ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json
```

The inspector pins the manifest, ELF/PRX module attributes (kernel,
`psprecomp_cache_line`) and imports (`IoFileMgrForKernel`,
`ModuleMgrForUser` -- identical NIDs to the reviewed IRQ-control probe),
every one of the 36 sequence symbols' exact instruction words, the exclusive
host0 output path, the `record`/`cache_buffer` object sizes and alignment,
and forbids every non-allow-listed CACHE encoding plus COP0/LL/SC/MFIC/
MTIC/SYSCALL/BREAK.

Run `python test_cache_probe.py` as the independent normalizer/aggregator
rejection check (see below for the results of running it on this host).

## Expected-output contract

`module_start` writes exactly one `host0:/psprecomp_cache_line_v1.bin`
record: an 8-byte magic (`PSPCACH1`), schema/payload version, three 64-byte
ASCII SHA-256 hex digests (source bundle, sequence words, trace profile), a
signed module UID, case/repeat counts, an always-zero undefined-field mask,
an always-zero (on success) `fatal_stage`, 288 fixed 40-byte trial records
(case/cache_sel/op_sel/state/boundary/repeat index, backing_seed,
written_value, cached_read_after, uncached_read_after), and an 8-byte
size+end-magic tail. Total size 11,756 bytes exactly.

`normalize_cache_probe.py` validates every structural and identity field and
the deterministic `backing_seed`/`written_value` arithmetic, but **never**
asserts a "correct" cached or uncached read value -- there is no
architecturally known-correct answer for any cell; that is exactly what
`HW-CACHE-001` asks. Anomalies (coordinate drift, seed-arithmetic mismatch)
are recorded per trial without rejecting the capture, matching the reviewed
LL/SC probe's fail-closed-on-shape / anomaly-on-content-drift split.
`aggregate_cache_runs.py` requires exactly three distinct normalized runs,
rejects identity/shape/raw-hash/UID drift, and reports per-cell agreement
across all 24 (3 runs x 8 repeats) observations without voting: a cell is
`stable_across_runs_without_voting` only if every one of those 24
observations agrees byte for byte.

## Preservation-first live runbook

Follow the exact preservation-first PSPLink procedure documented for every
other probe in `docs/HARDWARE_ORACLE.md` and mirrored in the reviewed
IRQ-control/LL/SC READMEs: read-only `ver`/`pwd`/`ls`/`modlist` preflight,
require `psprecomp_cache_line_v1.bin` to be absent, invoke the PRX exactly
once per attempt, copy and normalize the result outside the served
directory before cleanup, stop/unload only the returned UID, then confirm
module absence and a responsive `ver`. Never reset, reboot, relaunch
PSPLink, or attempt recovery on failure -- preserve logs and stop. Run three
independent, cleanly unloaded attempts before calling any cell
`aggregate_cache_runs.py`-eligible.

An accepted result is scoped only to: this exact PRX/sequence/profile
digest triple, `PSP_MODULE_KERNEL` privilege, the exact six listed CACHE
encodings, the exact three boundary offsets (0/64/4096 bytes), module-owned
main RAM, and the bounded trace-profile SHA-256
`f267dca871e45756a9579d7054b5df15f0215f3ba63ce2e5aee215bd5feeff1b` with its
`exact_motherboard=null` exclusion preserved. It grants no claim about I/D
cache geometry (set count, line size, associativity), natural victim/
eviction order under real pressure, reserved cache selectors 2/3, ME/DMA/
KIRK/GE visibility (`HW-CACHE-002`), scratchpad (`HW-MEM-001`), or any
sub-op outside the six executed here.

## Emulator lead: PPSSPP headless (a lead, never authority)

`docs/COSIM_ORACLE.md` is explicit: "PPSSPP is authoritative only for narrow
visible/API surfaces it models well," and independent-emulator agreement
"does not close a hardware question" (`docs/HARDWARE_ORACLE.md`). This
bundle's `run_ppsspp_lead.py` reuses the exact same
`normalize_cache_probe.normalize` parser a real hardware capture uses, so a
PPSSPP run and a hardware run are byte-for-byte comparable field by field,
but it always tags its output `schema:
"psprecomp.cache-line-ppsspp-lead.v1"` and `review_status:
"emulator_lead_not_hardware_evidence"` so the two can never be confused or
merged. Procedure:

1. Build PPSSPP (headless `PPSSPPHeadless` target, or a UI build with
   homebrew/debugger support) from the upstream project.
2. Launch `psprecomp_cache_line.prx` through it the same way any homebrew
   PRX is launched; PPSSPP's `host0:` emulation resolves to a real host
   directory the same way PSPLink's does. PPSSPP is not running PSPLink, so
   the clean-load/stop/unload runbook above does not apply to this lead --
   only the raw output record does.
3. Once `module_start` returns, locate `psprecomp_cache_line_v1.bin` under
   that resolved directory.
4. Run `python run_ppsspp_lead.py psprecomp_cache_line_v1.bin --output
   ppsspp-lead.json` and diff its `cases` against a hardware
   `normalize_cache_probe.py` output field by field.

PPSSPP's cache model is a software approximation over host RAM, not a
distinct congruent-address cache array with real undefined-bit behavior;
agreement or disagreement is a lead about implementation intent, never a
hardware result.

## What could not be verified on this host

No PSPSDK toolchain (`psp-gcc`, `psp-fixup-imports`, `psp-prxgen`,
`psp-build-exports`, `psp-config`) is present on the machine that authored
this bundle, so `make clean all` was not run, no `.elf`/`.prx`/`build_id.h`/
`.manifest.json`/`static-inspection.json` were produced (mirroring the
`llsc_local`/`llsc_cross_thread`/`metadata_handshake` precedent of shipping
source only when no build happened), and the exact per-instruction encoding
assumptions above (register allocation for the uncached-address computation,
the compiler's `li`-as-`addiu` codegen for the two checked open() arguments)
are grounded in standard MIPS/GCC codegen conventions and the reviewed
sibling probes' own verified encodings, not in a compiled-and-inspected
binary from this bundle. `python test_cache_probe.py` was run directly on
this host and its normalizer/aggregator rejection tests pass; that
independently exercises the host-side parsing logic without requiring the
PSPSDK toolchain. No hardware execution has occurred; every "captured" or
"observed" field in this document is a description of what the tooling
will record, not a measurement that has happened.
