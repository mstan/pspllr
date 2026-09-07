# CACHE8 I-cache hit-invalidate capture, 2026-09-07

Probe `psprecomp-cache8-icache-v1` ran on the connected PSP-1000 under the recorded PSPLink profile. It targets the selector reached by the current 6.61 SysMem path at `PC=0x88000f60`: instruction word `0xbc88ffc0`, decoded as `CACHE 0x08,-64(a0)`, with the reached effective address `0x8801e700`.

The capture package is `F:/Projects/psprecomp/psp-probe-host/cache8-icache-range-20260907-01/capture-01`. The raw 8,152-byte record has SHA-256 `a54b30badea5baf9f0bc6666c628ee770ebad86597200c2e05acd6c937846b73`; the normalized JSON has SHA-256 `0f8cbe13215eaf0a6898e07309f2375c45c430fdc177ea2d94bf755de3fc7151` and reports zero anomalies. The [lossless raw export](hardware-results/HW-CACHE-008-20260907.raw.json) preserves every captured byte. The [root-review JSON](hardware-results/HW-CACHE-008-20260907.root-review.json) records artifact hashes, capture-log hashes, root's direct struct review, and an independent worker decode from the raw bytes.

## Firmware boundary

The executing module is the relocated 6.61 SysMem image:

- file: `../dumps/firmware661/out/F0/kd/sysmem.prx`
- size: 87,956 bytes
- SHA-256: `8e91e1968d2608da5f752e47be72b92d54fac5274bb1dae2b54979340dde8af9`
- ELF PH0: file offset `0x000000c0`, vaddr `0x00000000`, filesz `0x00013b0c`, flags RX, align `0x40`
- loaded base used by the boot run: `0x88000000`
- branch word `0x1485fffe` at file offset `0x0000101c` owns the delay-slot CACHE8 word at file offset `0x00001020`
- reached word: `0xbc88ffc0`

Local uOFW source maps this routine to `sceKernelL1IcacheInvalidateRange`: `../refs/uofw/src/kd/sysmem/start.S`, uOFW repository HEAD `5e192e75a83d043d5a65db21128d62758e5741f5`, file SHA-256 `8c2ef1e27d16989f9d7caf7b767c8049d4147dd77924b7b71bafccfdea394cdd`, lines 1190-1218. That source aligns the range to 64-byte boundaries and executes selector `0x08` in the loop branch delay slot. This capture measures the instruction-side effect directly; D-cache-only evidence is not used as the basis for this boundary.

## Probe shape

The probe uses an owned executable K0 code window and K1 writes for code mutation. Each row disables interrupts and saves TagLo/TagHi at entry, establishes stale I-fetch preconditions, zeros TagLo/TagHi immediately before the tested CACHE instruction, executes exactly one `CACHE 0x08,-64(a0)` instruction with `a0 = target + 64`, observes fetch results, and restores the saved control state.

The matrix has 16 rows:

- target mode: hit A or cold miss M;
- fill order: A then B or B then A;
- touch mode: none or A;
- repeat count: two.

A and B share an I-cache index. C is an off-index I-cache control. M is a third same-index line that is never fetched before the tested operation; after the operation it is overwritten through K1 with a distinct return value of 48 and fetched last. M alone does not prove no-fill; the no-fill conclusion comes from the combined miss rows where A and B remain stale and M returns only the post-operation K1 code. D is a separate dirty data-cache control line.

## Observed effects

| Target mode | Rows | A after | B after | C after | M after | D control |
|---|---:|---|---|---|---|---|
| Hit A | 8 | New code, returns 32 | Old code, returns 16 | Old code, returns 16 | Post-operation code, returns 48 | Cached dirty value and K1 backing seed preserved |
| Cold miss M | 8 | Old code, returns 16 | Old code, returns 16 | Old code, returns 16 | Post-operation code, returns 48 | Cached dirty value and K1 backing seed preserved |

The bounded measured effect is: for the Main-kernel K0 line-aligned selector `0x08` form under zero TagLo/TagHi, a matching I-cache hit is invalidated. The combined cold-miss rows have no observed eager fill and no observed global or same-index invalidation effect. Same-index nonmatching B and off-index C remain stale, and the off-index dirty D-cache control shows no observed D-cache writeback/invalidate side effect.

## Provenance

Root and worker final-source builds were byte-identical for the common final artifacts. The final root-source ELF SHA-256 is `91829a1eae1f9874a19c792995c9acc73223d10aec3a5954878cc590a612c4dd`; the PRX SHA-256 is `a3b50ab5dbe3a1c1c6c22fe2c20628106a17c7a0220484e82bed3b644f1caf4d`. The loaded module UID was `0x04064a3d`; the module base was `0x88230900`; the relocated critical leaf was `0x88231024..0x88231430` and corresponds to linked offsets `0x724..0xb30`.

Root's direct struct review checked all 16 rows, all D-control words, and the exact relocated spans (`0x88231024..0x88231430`, storage `0x88232900..0x8823a900`, aligned window `0x88234000`, A `0x88235800`). The independent worker decoder read the raw format directly with `struct`, used the final manifest, and found no row discrepancies; root reproduced that worker decode in `capture-01/root-reproduced-worker-review.json`. The load/unload transport was clean: `stop-unload.log` reports success, and before/after module, memory, and version logs are byte-identical.

## Limits

This capture qualifies only the measured aligned K0 selector `0x08` shape under the stated Main-kernel, zero-tag, IRQ-disabled, Config `0x480` conditions. It does not qualify replacement age changes, invalid-line data or tag state, lock behavior, nonzero tags, K1 or bare operands, user mode, Media Engine behavior, other cache geometries, DMA interactions, Count timing, or interrupt delivery. The opt-in runtime profile `psp-1000-hw-cache8-20260907` now implements this bounded effect with exact Config `0x480`, aligned K0 Main RAM and full-line RAM-protection qualification before effects. Root independently replayed all 936 physical observations through the runtime and passed all 85 active CTests. Two canonical runs advance to the next CACHE1B boundary with identical reports/identities; CACHE8-off preserves the previous report. Retained invalid-line bytes and replacement age are explicit internal representation choices, not hardware measurements. See [the current command](BOOT_RECOVERY.md). No XMB frame exists.
