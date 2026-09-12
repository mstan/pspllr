# KIRK command-15 seed capture, 2026-09-08

The reviewed `psprecomp-kirk-cmd15-seed-v1` kernel PRX was built twice from the
pinned PSPDEV bundle. Both builds produced the 3,618-byte PRX with SHA-256
`19d57dfc5962cd18eaa9c6db93ff6e36483e1a770a920b9ab50fa6aadc1b32e5`.
Static inspection found no raw KIRK or memory-controller MMIO setup.

The PRX was loaded once through PSPLink 3.2.1 on the PSP-1000 / 6.60 ME-1.6
as UID `0x0405EF0B`, then stopped and unloaded successfully. It invoked only
`semaphore:sceUtilsBufferCopyWithRange(output, 0x1c, input, 0x1c, 15)` on
owned, aligned kernel buffers. The raw record is
`F:\Projects\psprecomp\psp-probe-host\kirk-cmd15-seed-20260908-01\capture-01\raw-record.bin`,
1,084 bytes, SHA-256
`4c06b7e8e5f32767df587ab07e7391ad03ef47250773b7ade00471105782e861`.

Normalization confirms a service result of zero, matching cached/physical
buffer addresses, unchanged source and guard lines, and an output change
confined to the requested `0x1c` bytes. The retained output digest is
`5187c26763d9eedea27c7c627afba27e04c00c0c7de9a5f1235edf69f19254dd`.
PSP version, module list, and memory information were byte-identical before
loading and after unload.

This qualifies command-15 service transport and its DMA span. It does not
qualify a reset RNG state, deterministic entropy, or the per-console keyseed-6
material, so it cannot justify a copied output or a silent-success runtime
model. uOFW `src/kirk/kirk-rom.c:kirk_cmd15_init` remains the behavioral source
for an explicit device implementation.