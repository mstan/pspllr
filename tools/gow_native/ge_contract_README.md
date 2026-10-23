# GoW native GE packet contract probe

This bounded probe pairs synthetic list requests from a recorded external
software reference with the owned donor's actual `rt_ge` list interpreter and
portable `rt_gesoft` renderer. By default it compiles the original portable
source. An optional hash-verified candidate receipt selects that exact candidate
source for the normal GE link closure. The native adapter runs inside one real
donor memory and kernel domain: it loads the corrected-profile image, allocates
list and vertex memory with `k_alloc`, starts a donor `KThread`, dispatches
`sceGeListEnQueue` through `rt_hle`, and reads EDRAM after the HLE call returns
and the scheduler observes thread exit. `RT_GE_THREADS=1` keeps the small
fixture bounded and deterministic.

The packet cases are `sprite`, `clear-sprite`, `transfer`,
`transfer-stride16`, and `textured-sprite`. The sprite cases compare the
complete 32x32 framebuffer region and every changed-pixel sample. The new
`textured-sprite` case draws a 6x6 2D sprite from a synthetic 8x8 32-bit
ABGR8888 texture, with nearest minification and magnification, no swizzling,
and a 16-word texture pitch. Varied source texels must reach multiple output
pixels. The fixture places sentinel guards before and after the texture and in
each padded row, checks the source texture is unchanged, and checks framebuffer
VRAM outside the scissored output rectangle. `transfer-stride16` copies a 2x2
32-bit image using 16-pixel row pitches, with sentinel-filled source and
destination row padding. It compares every destination word and verifies that
all source and destination padding guards remain unchanged. This is the
contract case. The legacy `transfer` case retains the original stride-2 packet
only as a differential diagnostic; it does not gate contract status.

The stride choice follows the source-level compatibility contract in
PSPSDK's `src/gu/sceGuCopyImage.c`, pinned at commit
`6ef2b21dc440ef8d4125f000301faaa2a470975e`:
[pinned source](https://github.com/pspdev/pspsdk/blob/6ef2b21dc440ef8d4125f000301faaa2a470975e/src/gu/sceGuCopyImage.c).
Its `GU_DEBUG` assertions require `srcw` and `destw` to be greater than 8,
no greater than 1024, and divisible by 8. The function encodes those values
directly in the transfer source/destination width commands. A stride of 16 is
the smallest value satisfying those preconditions; stride 2 does not. PSPSDK
is an open-source PSP-compatible SDK, not Sony's proprietary SDK. This source
contract does not establish hardware execution behavior.

The texture case uses the source-level argument contract in PSPSDK's
`src/gu/sceGuTexImage.c`, pinned at the same commit:
[pinned source](https://github.com/pspdev/pspsdk/blob/6ef2b21dc440ef8d4125f000301faaa2a470975e/src/gu/sceGuTexImage.c).
Its `GU_DEBUG` checks require a 16-byte-aligned pointer, power-of-two width and
height in 1..512, and buffer width in 1..1024. This fixture uses 8x8 dimensions,
16-word pitch, and 16-byte alignment. `GU_NEAREST` is value zero in the pinned
[PSPSDK GU header](https://github.com/pspdev/pspsdk/blob/6ef2b21dc440ef8d4125f000301faaa2a470975e/src/gu/pspgu.h).
The source contract is from an open-source PSP-compatible SDK; it is not a
Sony SDK or hardware proof.

The Java reference fixture directly constructs a graphics list and submits it
to the reference software executor; it does not call the PSP GE UID/queue API.
The native probe does call the donor's actual HLE dispatcher and GE enqueue
handler. The pairing therefore qualifies packet processing, renderer memory
effects, and synchronous completion only. The reference observes FINISH/SYNC
boundaries while suppressing callback bodies, and the donor packet does not
register callbacks, so callback registration and lifetime behavior remain
unqualified.

The external reference input is pinned by revision
`cd20cf312b358b4260f26f6754f9c62926c70ba6`, archive SHA-256
`e9ccee62d314db6e5e869b002f6a0493f200f28fcac955340b4cf19a98462297`, and
runtime JAR SHA-256
`cadccaf3c97bc9179b16ddcf5079a7ab81b3d6fc08010a756fb02ae5ecd2d56d`.
The donor source is pinned at
`ef886b037bf936921835f563e03008dea87dfa3e` and uses the corrected UCUS98653
profile image SHA-256
`32edfaf9a10cd3e8a03eb2bc7b47db6f9f267afe9b2528653d3855aed0741eeb`.
The runner rejects changed source, profile, or reference identities and
retains link-input hashes in its private receipt.

Run from the worktree with Python 3.12 and the pinned Visual Studio toolchain:

```powershell
py -3.12 -B tools/gow_native/ge_contract.py `
  --reference-receipt 'G:\Temp\Codex\psprecomp\ge-contract-extension-20261023\reference-final-01\receipt.json' `
  --output 'G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022\ge-contract-native-texture-original-03'

py -3.12 -B tools/gow_native/ge_contract.py `
  --reference-receipt 'G:\Temp\Codex\psprecomp\ge-contract-extension-20261023\reference-final-01\receipt.json' `
  --renderer-receipt 'G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022\renderer-closure-root-review-01\receipt.json' `
  --output 'G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022\ge-contract-native-texture-candidate-03'
```

Create the reference receipt using the separate reference fixture runner, then
pass that receipt to the native comparison command above.

All generated sources, objects, executables, logs, and memory dumps stay under a
fresh `ge-contract-native-*` directory on G:. The runner redirects
process-local temporary/cache paths and sets `RT_GE_THREADS=1`. It never
executes game instructions, opens a window, initializes a GPU, or opens firmware
or the ISO. It does load the hash-bound owned relocated image into native memory.
Public files contain only the small adapter and build/comparison tool;
they do not contain donor runtime, firmware, or game source/data. The donor is
GPL-3.0-or-later; the adapter is GPL-3.0-only.

A candidate receipt is accepted only when its donor/profile/source identity,
candidate source and object hashes, 1,344-case exact corpus output, and injected
wrong-write result all verify against retained private files. With the option,
the candidate source and its `renderer_simple` state/job wiring are compiled in
the normal packet closure. The original generic-path bad-write executable is
kept separate and is recorded as a comparator smoke test, not a candidate
fast-path negative. The packet adapter does not expose the renderer's internal
simple-path hit counter.

A pass qualifies only the pinned software packet behavior exercised by that
run, using either the original portable renderer or the explicitly selected
validated candidate. The texture packet additionally reports native adapter,
reference fixture, and runner source hashes plus the resolved texture address,
format, filters, pitch, full guarded source words, and exact output bytes. It
does not qualify PSP hardware GE behavior, callback
lifetimes, queue UID ownership, performance, or full-game LLE/product acceptance. The stride-2
differential may still mismatch because its pitch violates the compatibility
SDK's debug preconditions; such a mismatch is retained as evidence, not
treated as a donor defect. The accepted transfer comparison is the aligned
stride-16 case. In the retained diagnostic, the reference fills four
contiguous words while the donor writes the first two source words and leaves
the next two at the sentinel. The pinned donor's `ge_block_transfer` derives
pitch using `field & 0x7F8`, so encoded stride 2 becomes zero and both row
iterations reuse row zero. The fixture records that discrepancy without
changing donor code or interpreting it as hardware behavior.
