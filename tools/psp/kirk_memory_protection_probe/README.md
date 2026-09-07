# KIRK memory-protection probe

This kernel PRX is a bounded controller-read-only probe for one question: can the firmware KIRK service DMA from/to an owned kernel buffer that lies in memory-protection table slots whose recorded nibbles are `0xC`?

It does not program memory-controller registers, does not drive raw KIRK MMIO registers directly, does not disable interrupts around the blocking service call, does not touch flash/MS storage, and does not scan arbitrary memory. It writes one exclusive `host0:/psprecomp_kirk_memory_protection_v1.bin` record.

The probe performs read-only snapshots of controller registers `0xbc100040`, `0xbc000000/4/8/c`, `0xbc000044`, and `0xbc000048` before and after the service call. It computes the physical addresses and 256 KiB protection slots for static module-owned aligned input and output buffers. Each service pointer is placed in the middle line of a three-line buffer; prefix and suffix guard lines are recorded before and after the service. If the input or output service span is not inside physical `0x08000000..0x083fffff`, or if either recorded protection nibble is not `0xC`, the probe records a fatal precondition and skips the KIRK service call.

When the precondition holds, it runs only `sceUtilsBufferCopyWithRange(output, 20, input, 36, 11)` with a deterministic 32-byte SHA-1 payload. The host normalizer verifies that KIRK returned success, that the 20-byte output equals host SHA-1 of the payload, that the input command buffer is unchanged, and that all guard lines survived. This qualifies the firmware service transport for this owned buffer and protection state only. It does not prove GE, ME, arbitrary DMA, user-mode access, denied-access exceptions, raw KIRK-register programming behavior, or CPU/DMA cache noncoherence; the firmware service performs its own cache maintenance.

Primary local source anchors:

- `../refs/uofw/src/kd/sysmem/memoryop.c` for the four protection words and 256 KiB slot layout.
- `../refs/uofw/src/kd/memlmd/memlmd.c` and `../refs/uofw/src/kd/memlmd/exports.exp` for the firmware `sceUtilsBufferCopyWithRange` service path and `semaphore` NID `0x4C537C72`.
- `../refs/uofw/src/kirk/kirk-rom.c` for the CPU-visible KIRK register map and command 11 behavior.

Static inspection note: the host inspector includes a conservative raw-MMIO-store backstop based on linked instruction words, but that scan is not a control-flow proof. Root review must still check actual linked code and pointer provenance before hardware loading.
