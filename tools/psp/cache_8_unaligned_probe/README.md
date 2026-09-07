# Allegrex CACHE8 I-cache unaligned operand probe

Status: source-ready package; do not execute on PSP hardware until root accepts the exact ELF/PRX/manifest/static-inspection tuple.

## Evidence boundary

This probe prepares the next PSP-1000 Main CPU kernel question after InterruptMan INTC setup. Direct 6.61 `interruptman.prx` bytes show `ReleaseContextHooks` stores replacement JAL words at low offsets `0x468` and `0x400`, then executes `cache 0x1a,0(a0)` and `cache 0x08,0(a0)` for each patched site. The dumped module is `../dumps/firmware661/out/F0/kd/interruptman.prx`, SHA-256 `0b715829dc182a473375be2f8fe2a0e1120aaf037a1b13fcf653aa18d9ff2c5f`; file offsets `0x1d08` and `0x1d24` contain the reached-form CACHE8 word `0xbc880000`.

uOFW `src/kd/interruptman/interruptman.c` names the hook sites as `mod_0468` and `mod_0400`. Offset `0x28` comes from the current text-base mapping for `mod_0468`; offset `0x3c` is included only as last-word containing-line stress, not observed firmware evidence.

## Matrix

The probe reuses the accepted CACHE4 executable-buffer pattern. A starts at fixed owned-buffer offset `0x1800`; A and B are generated code lines at the same I-cache index separated by `0x2000`; C is an off-index executable control. M is a third same-index code line that is never fetched before CACHE8 and is used only for miss behavior. D is a separate off-index data control line used to check that selector 8 is not producing D-cache writeback or invalidation in this experiment.

The row matrix is:

- operand offset: `0x00`, `0x28`, or `0x3c`;
- target mode: hit A or miss M;
- fill order: A then B, or B then A;
- touch: none or A;
- repeat: two passes.

That is 48 rows. Every row executes one literal `cache 0x08,0(a0)` with `a0 = target + operand_offset`, so the effective address is inside the target containing line. Offset `0x28` corresponds to the currently inferred `mod_0468` containing-line offset; `0x3c` is a last-word stress case, not observed firmware evidence. The probe intentionally does not qualify K1 operands, user mode, ME behavior, nonzero TagLo/TagHi, other I-cache geometries, or multi-line range semantics.

## Safety and observation sequence

The assembly leaf disables interrupts and keeps them disabled across warm, mutation, stale checks, optional touch, CACHE8, and post-CACHE8 observations. It saves TagLo/TagHi before observations, writes zero TagLo/TagHi before the CACHE8 instruction, and restores both registers and the interrupt latch before returning.

For each row the leaf:

1. seeds D backing through K1, dirties its K0 line, records the unchanged K1 backing, then warms C and A/B through cached executable calls in the selected fill order;
2. mutates A/B/C first lines from old to new code through K1 aliases;
3. verifies C/A/B still execute old code before CACHE8;
4. optionally touches A to change recency without accepting new code;
5. executes literal `cache 0x08,0(a0)` and observes C, B, then A;
6. reads the D-control line through K0 and K1 to verify cached data and backing are preserved;
7. writes distinct new code to M through K1 after CACHE8 and fetches M last; the combined A/B/M observations distinguish no fill from eager miss fill. M alone is insufficient because preceding A/B reads can evict a hypothetical M fill;
8. restores CP0/cache-control state and returns to C.

Setup and final cleanup use SDK cache helpers outside the measured selector-8 window. The output path is exclusive `host0:/psprecomp_cache8_unaligned_v1.bin`.

## Build and validation

From an isolated source copy with PSPDEV on PATH:

```sh
make clean all
make inspect
python test_cache8.py
```

The normalizer validates row coordinates, aliases, relocated leaf/return bounds and indices, stale preconditions, declared D patterns and pre-operation backing, interrupt restoration, and record layout. It retains post-operation observations and marks mixed instruction-line results or changed D-control data as anomalies. It does not assign runtime semantics.
