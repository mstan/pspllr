# PSP memory-controller snapshot probe

This package is a tiny read-only kernel probe for six exact memory-controller addresses used by the reached SysMem startup path:

- `0xbc100040`
- `0xbc000000`
- `0xbc000004`
- `0xbc000008`
- `0xbc00000c`
- `0xbc000044`

It does not write to MMIO, flash, Memory Stick, or kernel-owned buffers. The only intended external side effect is an exclusive `host0:/psprecomp_memory_controller_snapshot_v1.bin` write containing two back-to-back snapshots of the six words. The module returns `0`; the host should unload it explicitly after capture.

The probe is motivated by `docs/SYSMEM_MEMORY_PROTECTION_RESEARCH.md` and `refs/uofw/src/kd/sysmem/memoryop.c`. Those sources establish that the raw SysMem path reads `0xbc100040`, later reads/modifies `0xbc000044`, and writes the protection/configuration registers. This probe records current values only; it makes no reset-value, side-effect, denied-access, or protection-enforcement claim.

The MMIO reads are isolated in `memory_controller_snapshot_reads.S`. Static inspection requires exactly six `lw` instructions from the explicit MMIO addresses in that leaf and no MMIO stores. The C code only initializes the record, calls the leaf twice, writes the host0 file with `PSP_O_EXCL`, and returns.

Build from the staged package with the PSPDEV toolchain:

```sh
export PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev
export PATH="$PSPDEV/bin:$PSPDEV/psp/bin:$PATH"
cd source/tools/psp/memory_controller_snapshot
make clean all
make inspect
make test
```

Do not execute the PRX or ELF from PowerShell. Hardware loading is intentionally a separate manual review step.
