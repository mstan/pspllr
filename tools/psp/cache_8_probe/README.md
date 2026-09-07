# Allegrex CACHE8 I-cache range probe

Status: source-ready package; do not execute on PSP hardware until root accepts the exact ELF/PRX/manifest/static-inspection tuple.

## Evidence boundary

This probe targets the PSP-1000 Main CPU kernel path reached by the 6.61 boot run at `PC=0x88000f60`, word `0xbc88ffc0`, effective address `0x8801e700`. The bytes are in the decompressed SysMem image, not immutable reboot text: local `../dumps/firmware661/out/F0/kd/sysmem.prx` has SHA-256 `8e91e1968d2608da5f752e47be72b92d54fac5274bb1dae2b54979340dde8af9`, and file offset `0x1020` contains the same word.

Local uOFW `src/kd/sysmem/start.S:1197..1218` names the reached routine as `sceKernelL1IcacheInvalidateRange`. It aligns the start address, computes the end from Config, then loops with `addiu a0,a0,64`, `bne a0,a1`, and the delay-slot instruction `cache 0x08,-64(a0)`. That source proves the routine shape and selector, not the hardware effect.

## Matrix

The probe reuses the accepted CACHE4 executable-buffer pattern. A starts at fixed owned-buffer offset `0x1800`; A and B are generated code lines at the same I-cache index separated by `0x2000`; C is an off-index executable control. M is a third same-index code line that is never fetched before CACHE8 and is used only for miss behavior. D is a separate off-index data control line used to check that selector 8 is not producing D-cache writeback or invalidation in this experiment.

The row matrix is:

- target mode: hit A or miss M;
- fill order: A then B, or B then A;
- touch: none or A;
- repeat: two passes.

That is 16 rows. Every row executes one literal `cache 0x08,-64(a0)` with `a0 = target + 64`, so the effective address is the target line. The probe intentionally does not qualify K1 operands, user mode, ME behavior, nonzero TagLo/TagHi, other I-cache geometries, or multi-line range semantics.

## Safety and observation sequence

The assembly leaf disables interrupts and keeps them disabled across warm, mutation, stale checks, optional touch, CACHE8, and post-CACHE8 observations. It saves TagLo/TagHi before observations, writes zero TagLo/TagHi before the CACHE8 instruction, and restores both registers and the interrupt latch before returning.

For each row the leaf:

1. seeds D backing through K1, dirties its K0 line, records the unchanged K1 backing, then warms C and A/B through cached executable calls in the selected fill order;
2. mutates A/B/C first lines from old to new code through K1 aliases;
3. verifies C/A/B still execute old code before CACHE8;
4. optionally touches A to change recency without accepting new code;
5. executes literal `cache 0x08,-64(a0)` and observes C, B, then A;
6. reads the D-control line through K0 and K1 to verify cached data and backing are preserved;
7. writes distinct new code to M through K1 after CACHE8 and fetches M last; the combined A/B/M observations distinguish no fill from eager miss fill. M alone is insufficient because preceding A/B reads can evict a hypothetical M fill;
8. restores CP0/cache-control state and returns to C.

Setup and final cleanup use SDK cache helpers outside the measured selector-8 window. The output path is exclusive `host0:/psprecomp_cache8_icache_v1.bin`.

## Build and validation

From an isolated source copy with PSPDEV on PATH:

```sh
make clean all
make inspect
python test_cache8.py
```

The normalizer validates row coordinates, aliases, relocated leaf/return bounds and indices, stale preconditions, declared D patterns and pre-operation backing, interrupt restoration, and record layout. It retains post-operation observations and marks mixed instruction-line results or changed D-control data as anomalies. It does not assign runtime semantics.