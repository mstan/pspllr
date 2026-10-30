# Maintained XMB reference: partial scratch-line cache miss

October29,2026; Q1/F01 `beads-tud.30.17.7`.
[PLAN](../PLAN.md#next-execution) remains the sole execution queue.
[Structured evidence](reference-results/PSPLLR-XMB-REFERENCE-CACHE-20261029.json).

The interpreter-first reference advances another1,865,250 original firmware
instructions after correcting the classification of the A00 scratch's partial
last cache line. This is a bounded reference repair, with no native performance
claim. There is still no qualified usable kernel, genuine XMB frame, completed
runtime family or native-HLE/LLE agreement. MMX and optimization remain held.
Initial independent review and root reproduction pass; the exact PR gate
remains pending.

## Contract and evidence

The retained source declares scratch bytes at `0xbfc00a00..0xbfc00b63`.
uOFW `memlmd_02.c:164,711` identifies that pointer and cleanup extent;
`sysmem/start.S:690-700` rounds range cache operations to containing lines.
The actual reached `CACHE1B` operand `0xbfc00b40` names the final line, whose
suffix extends through `0xbfc00b7f`. The previous implementation tried to
translate that whole line as mapped data and rejected the suffix.

The versioned `memlmd-01g-bfc-buffers-and-scratch-tail-checked-miss-v2` model
inherits the existing buffer/full-scratch classes and additionally admits a
checked tag miss for this partial last line. The operand must still name a
byte inside the declared scratch. Main kernel privilege, Config0x480, explicit
zero tags, pinned cache geometry, valid interrupt-control state and no live LL
reservation remain required. A matching resident tag still rejects.

This path translates only the valid line base and checks for an absent cache
tag. It never translates or accesses the suffix. The physical map, writable
extent, backing storage and byte-knownness rules are unchanged. Unsupported
suffix loads, stores and cache operands still reject; unknown scratch bytes
remain unknown. The earlier v1 model retains its original rejection and report.
The new model requires an explicit scratch declaration and records its identity
and additional evidence in the manifest/launcher report. This is a development
reference model selection, not a player-facing HLE/LLE control.

The [retained hardware rows](hardware-results/HW-CACHE1B-BFC-MISS-20260912.md)
measured only the A00 line. Extending its no-fill/no-eviction/no-writeback result
to the partial final line is a source/geometry inference, not a new hardware
measurement. BFC hits, arbitrary BootROM operands and guest6.61 correspondence
retain their existing limits. No new hardware probe ran. Closed investigations
`.25.10`, `.23.1` and `.25.7` supply earlier scope/evidence; their owners and
status remain unchanged.

## Actual checks and new stop

Fresh Release MinGW build succeeds with runtime SHA256
`1cf9617faabf77693e6a5998e98654473e99278604359c8ea280badd482d8898`.
All builds and execution are serial, capacity-reserved CPU-only work.

| Check | Actual result |
|---|---|
| Registered memory/KIRK suites | Both pass, including36 valid tail operand offsets, inherited classes, same-set dirty peers, knownness/data bounds, alias/hole/CPU guards and old-model rejection |
| CLI |62methods:61pass, one unchanged missing legacy raw-producer fixture skip |
| New runtime boundary cases | Seven programs exercise old/new selection, pure miss, unknown load, suffix load/store/cache-operand rejection and a guest-written last scratch word |
| Python launcher | Real argument admission/profile emission: one positive/three prerequisite rejections and preserved prior output; only producer input preparation explicitly stubbed. PS1 forwarding/guard checks are static |
| Independent production-library checks | Six groups cover endpoints/knownness, the last word/adjacent unknown bytes, suffix/hole/alias rejection, bounded DMA/atomic cross-end rejection, extra Config/tag/geometry guards and v1 rejection; root reproduces byte-identically |
| Original v1 profile | Actual canonical report byte-identical to PR11's report, SHA256 `b6eab2c32342b6901f460b7af6d2d3b2dd547792b1b579d554064db9e8893b01` |
| New v2 profile | Two fresh canonical reports byte-identical, SHA256 `f1826cc00ae2270eb6c663ab06dd6fc0ab6f53f14e0d9f7b8f6da623b9f1f904` |

The new route reaches22,540,435instructions/23,179,875cycles, compared with
20,675,185/21,239,341 previously. The next actual rejection is `CACHE8` at
PC `0x88000f60`, operand `0x88067ac0`, word `0xbc88ffc0`: instruction
hit-invalidate requires an explicitly disabled interrupt-control latch, while
the report has a valid enabled latch. `boot_complete` remains false.
This is the next observed boundary; no SystemTime or XMB boot is inferred.
The reviewer also reproduces the three new CLI methods and independently checks
the original A00 raw hardware record, source declarations, one-profile manifest
delta, retained reports and protected work. Root reproduces every added check;
behavior, full review receipt and logged stages match byte for byte. The initial
wrong-root source lookup is retained/reproduced without source changes. These
checks add no canonical replay or physical hardware probe. Do not advance to
CACHE8 until exact same-reviewer remote PR verification passes.

The owned62-image inventory remains exact. The candidate handoff changes one
profile value in the retained manifest; no image, other record or input path
changes. PR11's passing binary/raw reports, nine parked WIP, candidate52's four
tools/all35 donor cache sources, GoW/XMB builds, saves/settings and owner session
remain preserved. No frontend, audio device or visible application is opened.

## Reproduction

Use the restored retained handoff and exact owned inputs from
[the preceding input recovery](PSPLLR_XMB_REFERENCE_BOOT_RESULTS.md). Change
only its existing buffer-model record to:

```text
cache1b_memlmd_buffers_profile "memlmd-01g-bfc-buffers-and-scratch-tail-checked-miss-v2"
```

Keep its explicit base CACHE1B/BFC, A00 scratch, CPU/model, KIRK and interrupt
prerequisites. Run the built reference with `--handoff <handoff> --output-dir
<fresh-private-output> --budget 30000000`. Current expected termination is
structured rejection/exit2 at the CACHE8 boundary above. Private jobs, source/
binary identities, raw on/off/on reports and test output are retained under
`mmx-native-20261028/xmb-reference-cache-02`. The whole legacy producer
regeneration remains unqualified; the launcher stub does not establish it.
