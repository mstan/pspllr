# CP0 Status IM probe

This probe measures the InterruptMan initialization Status IM-mask writes without touching Count, Compare, cache, LL/SC, MMIO, or kernel data beyond the statically owned output record.

Each row disables the firmware IRQ latch, saves the entry Status and Cause, prepares Status with IM bits cleared while preserving non-IM bits, applies the exact firmware `(Status & 0xffff00ff) | 0x00000400` form, then applies the later `Status | 0x00008000` enable form. Rows record immediate and four-NOP readbacks with repeats, then restore and verify the exact entry Status before restoring the saved IRQ latch.

The normalizer preserves raw immediate and delayed readback observations. Per-row outcome flags report whether each observed IM byte matches the requested narrow value, but a mismatch is measurement data rather than a structural parse failure. The observations are intended to qualify this narrow Status datapath. They do not prove interrupt delivery, generic execution hazards, Count/Compare behavior, or broader Status-bit semantics.
