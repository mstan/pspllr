# Interpreter peripheral bus

`MachineMemory` owns an optional `MmioDevice` supplied at construction. It
routes Main-core kernel uncached scalar accesses to the physical MMIO region
through that endpoint. It does not admit instruction fetches, cached peripheral
aliases, user-mode access, or vector transactions. These are explicit scope
limits, not claims about their complete hardware behavior. An unattached bus
continues to reject peripheral addresses.

The endpoint receives the original CPU context, translated physical address,
access size and store value. Concrete devices own register behavior. Every
unknown register/width must reject before mutation; rejected reads leave the
caller's output unchanged. Guest faults retain the original virtual address.
No import library, NID handler, or firmware return value participates.

Device access revokes compiled memory capabilities without draining caches.
Ordinary cached RAM continues to use functional caches, and bus-master reads
continue to see physical backing until guest writeback. MMIO does not create a
coherent RAM alias. Events that mutate a device asynchronously still require
the scheduler's existing pre-effect barrier.

Device checkpoints are non-destructive, canonical bytes that include schema
and device identities, seed validity, registers and pending events. Attached
device state is length-delimited in the memory control checkpoint; it changes
the aggregate memory digest. No host pointers or wall time may enter it.
The no-device checkpoint encoding is retained for existing conformance tests.

The bus is plumbing for reached firmware devices. It does not by itself
provide register reset values, IRQ timing, a display latch or a rendered frame.
The first concrete devices must record their independent evidence and their
remaining hardware questions before they are enabled in the firmware recipe.

## Bounded existing RAM configuration

`BootMemoryController` serves only 32-bit accesses to physical `0x1c100040`.
It requires an explicit word whose low two bits are mode 1 and preserves all
upper bits. Firmware may read and reassert that exact word. Every transition,
partial access, and other register rejects. The seed is recorded and contributes
to checkpoint identity; attaching this endpoint does not flush caches.

The source contract is `refs/uofw/src/kd/sysmem/memoryop.c` in the surrounding
workspace: `MemoryProtectInit` selects mode 1 for model 0 with DIP10/DIP12 clear.
The original 6.61 SysMem diagnostic corroborates the consumer at `0x8800a4dc`.
The initial word remains an explicit experiment, not a hardware reset value.
Dynamic memory extension and protection registers require bus effects before
their writes can be admitted; they are not register-storage placeholders.

The contemporary [YAPSPD hardware-register notes](https://hitmen.c02.at/files/yapspd/psp_doc/chap8.html)
also identify RAM-size mode 1 as 32 MiB and describe four protection words
at `0xbc000000..0xbc00000c`. Each word covers 2 MiB in eight 256 KiB fields;
the four bits select user read/write and kernel read/write. uOFW's
`sceKernelSetDdrMemoryProtection` independently corroborates that indexing.
The source table contains extra hexadecimal digits in some printed range ends;
the firmware's shifts and strides establish the bounds used here.

That evidence does not settle whether a warm cache hit bypasses the controller,
the privilege carried by dirty-line eviction, or the precise exception on a
denied bus transaction. The next protection tranche must preserve those open
questions explicitly and enforce admitted permissions in the memory path,
including aliases and cache visibility. Storing the register words alone would
leave firmware's protection requests ineffective.
