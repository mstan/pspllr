# GE CPU-write RTT software-reference result

The corrected RTT fixture passes through JPCSP's maintained software GE
interpreter and renderer. Root reproduced both completed display lists using
the source-derived UCUS98653 packet addresses and confirmed all five full
1 MiB output-span hashes match the earlier worker reference. This qualifies
the synthetic software observation only; it is not a native GPU comparison or
a PSP cache-coherence result.

The authored sequence renders a source surface with a first list, performs an
ordered set of 64 CPU `Memory.write32` writes into an 8x8 ABGR8888 region after
that list completes, then executes a second nearest-filtered,
non-swizzled-texture list into a separate destination surface. Both 512x512-word
surfaces occupy disjoint 1 MiB spans. The lists each report status zero and
finished, ended, and done; finish and sync callback attempts are recorded, but
callback bodies are suppressed. The destination has the expected 6x6 pattern
and the surrounding guard words remain intact.

The CPU patch overwrites all colored pixels from the first draw. This case
does not exercise preservation of colored GPU results outside a partial CPU
write. The reference orders list completion before the write; asynchronous
PSP enqueue, queue lifetime and callback semantics remain separate contracts.

The packet words, vertices, sentinels, and CPU-write formula are authored by
the GPL-3.0-only Java adapter and mirror the inputs in
[`gpu_contract.c`](../tools/gow_native/gpu_contract.c). The data fixture is
therefore shared; the independent implementation is the pinned JPCSP
`VideoEngine` list interpreter and `RESoftware` renderer. JPCSP writes its
emulated VRAM directly. It cannot execute donor `rt_ge_cpu_wrote`, demonstrate
GPU ownership, or establish hardware cache coherence. No firmware, kernel
boot, GoW image/assets, GPU context, device, hardware, or
`VideoEngine.start()` is used.

The run used JPCSP revision `cd20cf312b358b4260f26f6754f9c62926c70ba6`,
source archive SHA-256
`e9ccee62d314db6e5e869b002f6a0493f200f28fcac955340b4cf19a98462297`, and
runtime JAR SHA-256
`cadccaf3c97bc9179b16ddcf5079a7ab81b3d6fc08010a756fb02ae5ecd2d56d`.
The root receipt records compiler and Java exit code 0, the exact two packet
lists, and the observation. The Java adapter SHA-256 is
`ad7891a575c38c00bfbe080f1093eda6f4b4548b8b9a3b6610b464a1c89a1c9c`; the
runner SHA-256 is
`d5dcddd44e5d4cde8808b46ec2fe6859c668832af60350303bcddaac878fc221`. The
packet-input source `gpu_contract.c` is SHA-256
`bf25f061029e29918ccbfbdffdef2431b0f2f066c6009a71e30f5ae1b64a9127`.

## Source-derived packet addresses

The selected profile receipt is for `UCUS98653`. Its generated `module_info.c`
sets `RT_IMAGE_BASE=0x08804000` and `RT_IMAGE_SIZE=0x0036CA7C`, so the heap
start passed by `rt_hle_init` is `0x08B70A7C`. `k_mem_init` rounds that address
up to `0x100`, producing `0x08B70B00`. The fixture's first four low allocator
requests are two 48-word lists followed by 8-word and 12-word vertex blocks.
The donor allocator rounds each to a 0x100-byte block, yielding:

| Allocation | Address |
| --- | --- |
| Source list | `0x08B70B00` |
| Target list | `0x08B70C00` |
| Source vertices | `0x08B70D00` |
| Target vertices | `0x08B70E00` |

These are source-derived addresses supplied to the software reference, not
addresses observed from a GPU execution.

## Full raw spans

The root receipt is
`G:\Temp\Codex\psprecomp\ge-rtt-20261023\root-reference-01\receipt.json`
(SHA-256
`02a009f8ac2fbb6de02182874ab2c61a7fa281fa1b73f35e6b72ba16ba6f7fd3`). Root
review confirms the five full-span hashes match the earlier worker reference
after the corrected address inputs were applied.

| Span | Bytes | SHA-256 |
| --- | ---: | --- |
| Initial source, before first list | 1,048,576 | `16c7f1d8a38b4b84560e558ab03b13c82e2ff374d87eaacb4df22f03604e7a4f` |
| Initial destination, before first list | 1,048,576 | `bf63d8a95fcc2e64619813aae35fdcbe871fdd9264caa3f365eb3aed0f679129` |
| Source, after first list and before CPU write | 1,048,576 | `328e1a7bf660bd9ecf6bb4f58e95bc85404029060bf36d1851da1e55b9cb3cd9` |
| Source texture, after CPU write and second list | 1,048,576 | `9d5ed68f573d7ed2887eb92cf7d9b4e684c10208a988e7db8c6976ad13bcb4d3` |
| Destination, after second list | 1,048,576 | `2327faa998a56baf8e1e3e604c0a784fe9c72f07cce4a39f0830df55babb3a84` |

The machine-readable record includes the source pins, profile/allocator
derivation, receipt/observation identities, all raw-span hashes, and root
review probes:
[`GE-RTT-REFERENCE-20261023.json`](reference-results/GE-RTT-REFERENCE-20261023.json).

## Comparator and native-output limits

The root's positive comparator smoke compared the reference destination file
against that same file and passed with one compared span (`scope=partial`).
That is a comparator self-check, not an independent output comparison. The
corruption probe changed one destination byte; the comparison rejected it
(CLI exit 1, first difference at byte offset 4104: expected `0x24`, candidate
`0x25`). Its receipt is
`G:\Temp\Codex\psprecomp\ge-rtt-20261023\root-rejection-01\receipt.json`
(SHA-256
`f64f987f1f0075dcebd49f52644403e0d522c50a5a383bab2bc0ea0ce1827e10`). The
root review JSON is
`G:\Temp\Codex\psprecomp\ge-rtt-20261023\root-review.json` (SHA-256
`1d0b73e3ea5bc159cb4a5a849aab445afbdae2c197d1dd60bbb21c47fad7473e`).

The current native RTT binary dumps only the destination 1 MiB span, and no
native executable or GPU device was run for this result. The reference runner
can accept up to three explicit candidate spans for a future comparison, but
this evidence contains no native GPU pixel comparison and no three-span
agreement. No performance claim follows.

## Reproduction

Use the native Python 3.12 executable with `-X utf8`, JDK 17, and a fresh output
under `G:\Temp\Codex\psprecomp\ge-rtt-20261023`. The runnable PowerShell
command, including process-local G: cache and profile redirects, is in
[`tools/pspref/ge/README.md`](../tools/pspref/ge/README.md#run-the-rtt-reference-separately-with-the-native-python-312-executable).

A separate [partial-write case](GE_RTT_PARTIAL_RESULTS.md) now preserves colored
source pixels outside its smaller CPU patch in the software reference. Its GPU
candidate is built but unexecuted; the original case and records above are unchanged.
