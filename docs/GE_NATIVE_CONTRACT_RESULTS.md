# Bounded native GE comparison

The retained portable renderer and a separate pixel optimization both match
four runnable reference packets: a 6x6 sprite, the same sprite in clear mode,
a 2x2 32-bit transfer with 16-pixel row strides, and a textured sprite. The root reproduced both
native paths and the independent software reference. Pixel regions, transfer
data, row-padding guards and synchronous completion match. An injected one-bit
framebuffer write is rejected.

The [textured follow-up](reference-results/GE-TEXTURE-CONTRACT-20261023.json)
uses a nearest-filtered, non-swizzled 8x8 ABGR8888 texture with 16-word pitch.
Both native paths match the reference's 36 distinct output colors exactly.
All 136 texture words, row/boundary padding and framebuffer guards remain
unchanged. The combined runs retain every preceding case and its original
bad-write rejection. This does not qualify additional texture formats/filtering,
general triangles or GPU ownership.

The native adapter calls the actual GoW `rt_hle` GE enqueue handler from a real
donor Kernel thread, using its allocator and memory domain. The reference
interprets GE commands in its software executor; it constructs the list directly
and suppresses callback bodies. This qualifies the exercised packet behavior,
not queue UID ownership, callback lifetime, general GE behavior or PSP hardware.

An earlier stride-2 transfer differs between implementations. The pinned
[PSPSDK copy-image source](https://github.com/pspdev/pspsdk/blob/6ef2b21dc440ef8d4125f000301faaa2a470975e/src/gu/sceGuCopyImage.c)
requires source/destination strides greater than 8, at most 1024 and divisible
by 8. The accepted fixture uses the smallest supported stride, 16, and checks
every destination word plus source padding. Stride 2 remains diagnostic-only;
this discrepancy does not justify changing donor behavior.

The pixel candidate preserves the original generic routine and specializes
states with alpha/color tests, blending and logic operations disabled. Fog,
depth, stencil, masks and framebuffer conversion keep the original order.
All 1,344 deterministic cases match exactly; 897 exercise the specialized path,
and the wrong-write variant fails. Unexpected GPU dependencies abort in the
standalone corpus. The actual candidate list path also passes the four packets.

Five alternating, single-threaded benchmark pairs measured a 1.103x median
kernel throughput on the root run, with a gain in all five pairs. The four
profiled eligible state rows cover an estimated 31.4% of pixel area. Missing
profile parameters use declared synthetic values; this is a pixel-kernel
measurement, not game frame speed or a whole-process CPU reduction. A complete
candidate executable was linked with the corrected UCUS98653 profile and the
matched coroutine helper, but was not launched. Full game playtests remain
suspended. No GPU was initialized.

The [structured receipt](reference-results/GE-NATIVE-CONTRACT-20261023.json)
pins the source, build, reference, comparisons and benchmark. Reproduce using
the [reference fixture](../tools/pspref/ge/README.md),
[native packet fixture](../tools/gow_native/ge_contract_README.md) and
[pixel benchmark commands](../tools/gow_native/README.md).
