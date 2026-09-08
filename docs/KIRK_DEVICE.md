# Interpreter KIRK device: commands 8 and 11

> Historical research/contract record: frontier and next-step statements below describe the investigation at that time. [PLAN.md](../PLAN.md) is the sole current execution plan; [BOOT_RECOVERY.md](BOOT_RECOVERY.md) records the latest canonical checkpoint. Preserve the technical evidence without treating it as a live work queue.

The bounded native device implements the first transaction predicted by the
6.61 reboot producer. Actual firmware execution still stops at CACHE 0x14
before MMIO. Its register sequence is taken from the original reboot helper
at 0x88600b10 and uOFW's KIRK ROM model; the crypto derivation is recorded in
[KIRK_PERSONALIZATION_RESEARCH.md](KIRK_PERSONALIZATION_RESEARCH.md).

Command 8 admits the reached unsigned header: little-endian
words `[5, 0, 0, 0x100, 0xd0]`, followed by 208 ciphertext bytes. Unknown
commands, registers, header forms and unsupported accesses stop at the model
boundary. They do not return successful firmware-service results.

At physical base 0x1de00000, firmware programs command at +0x10, source at
+0x2c, destination at +0x30, and starts phase 1 by writing 1 to +0x0c. The
device snapshots physical RAM input and schedules completion at the start
instruction's retired-cycle timestamp plus an explicitly supplied positive
latency. Completion writes 208 output bytes at the physical destination,
publishes phase pattern 1 at +0x1c and valid result 0 at +0x14. Acknowledging
the exact phase pattern at +0x28 clears phase and result validity. Result reads
before completion reject. Command 11 additionally requires its own explicit
latency and evidence. It reads a four-byte little-endian length, snapshots that
many following physical bytes and writes the 20-byte SHA-1 result at scheduled
completion. Zero length completes with result 16 and no destination write.
Source/destination programming requires a RAM address; the full command-specific
DMA span is validated at start, before scheduling or output mutation.

The source and destination may overlap. Input snapshotting and atomic output
publication are explicit functional model assumptions; DMA burst timing and
hardware cycle latency have not been measured. Dirty CPU cache lines remain
invisible to DMA, and DMA writes do not invalidate cached CPU values. No hidden
cache flush or successful CACHE implementation is introduced.

The device requires explicit mesh material/identity, latency/evidence, and an
initialized idle CPU-interface assumption. It binds once to its owning memory.
Its scheduler hook accepts only Main-to-Main scheduled-event barriers and the
exact pending event; unrelated interrupt admission rejects. Unknown, busy,
malformed and overflowing requests preserve device state. A completion-write
failure preserves the pending record, latches a fatal model error, and rejects
subsequent accesses. With static 01g RAM extents and start-time span validation,
that failure requires an internal memory invariant to have broken.

The v2 checkpoint includes configuration identity, binding validity, register state,
pending input/output and deadline, fatal state, and the last completed
transaction. The boot JSON exposes phase/result validity, pending transaction,
fatal state, and input/output hashes without extra guest memory reads. Generic
transaction reports identify the command and its result. The legacy command-8
report is present only when the latest completed transaction was command 8.

Root reproduced device tests for known AES output, scheduled completion,
in-place input/output overlap, source mutation after start, stale cache behavior,
overflow rejection, missing/incorrect event hooks, interrupt rejection, and
deterministic checkpoints. The native CLI test independently stages the input
with guest instructions and verifies the complete output hash and guest reads;
repeated reports match. A further guest sequence runs command 11 over bytes
produced by command 8 and verifies the SHA-1 output; its zero-length variant
checks result 16 and the absence of an output write. These are synthetic
mechanism tests, not XMB evidence.
