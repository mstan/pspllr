# Graphics Engine contract

The GE is a bus master over physical RAM/VRAM. It never reads a CPU's private
dirty D-cache line. Display-list commands and textures become visible through
the same cache contract as DMA and KIRK.

The control plane owns list fetch, BASE/OFFSET address formation,
JUMP/CALL/RET, SIGNAL/FINISH/END, stall addresses, interrupts, transfers, and
clears. The display controller independently owns scanout and vblank/hblank
timing. VRAM mirror behavior is part of the physical map rather than a host
renderer convenience.

Conformance is staged: CPU framebuffer scanout, list/control behavior,
untextured primitive state, then complete software rasterization. Exact
framebuffer hashes from hardware microtests gate defined stages. Native GPU
acceleration is a later optimization and remains checked against the software
path.

GE dump replay is a permanent interface. One captured command stream and its
defined input buffers can run against the PSPrecomp software GE, an independent
software renderer, and hardware-derived expected buffers. Ring records include
fetch address, command, list state, physical generation, cycle, and interrupt
effects.

Hardware microtests for command edges, VRAM mirrors, GE interrupts, and display
timing are queued as `HW-MEM-001`, `HW-GE-001`, `HW-GE-002`, and
`HW-DISPLAY-001` in
`HARDWARE_ORACLE.md`. Software GE structure, replay,
renderer comparison, and test-owned display-list construction do not wait for
the device; only uncovered or disputed semantics do.

The current pre-M4a implementation owns a 2 MiB VRAM backing with primary and
second linear views, while both swizzled views reject before effects. A narrow
ABGR8888 scanout turns the 480x272 visible area into deterministic binary PPM
bytes. The integration fixture fills that buffer by executing guest Allegrex
stores through the interpreter; the exact six-word compiled slice now matches
the resulting PPM byte-for-byte and can export it after validation. Display
registers, framebuffer latching,
vblank/hblank timing, other pixel formats, GE commands, and a native window
presenter remain unimplemented, so this checkpoint does not satisfy M4a.
