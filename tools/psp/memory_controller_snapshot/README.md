# PSP memory-controller snapshot probe

This package is a tiny read-only kernel probe for twelve exact memory-controller addresses used by, or immediately adjacent to, the reached SysMem startup path:

- `0xbc100040`
- `0xbc000000`
- `0xbc000004`
- `0xbc000008`
- `0xbc00000c`
- `0xbc000030`
- `0xbc000034`
- `0xbc000038`
- `0xbc00003c`
- `0xbc000040`
- `0xbc000044`
- `0xbc000048`

It does not write to MMIO, flash, Memory Stick, or kernel-owned buffers. The only intended external side effect is an exclusive `host0:/psprecomp_memory_controller_snapshot_v2.bin` write containing two back-to-back snapshots of the twelve words. The module returns `0`; the host should unload it explicitly after capture.

The probe is motivated by `docs/SYSMEM_MEMORY_PROTECTION_RESEARCH.md` and `refs/uofw/src/kd/sysmem/memoryop.c`. Those sources establish that the raw SysMem path reads `0xbc100040`, writes the protection words, writes `0xbc000048`, writes `0xbc000030..0x40`, and later reads/modifies `0xbc000044`. This probe records current values only; it makes no reset-value, side-effect, denied-access, user-MMIO-enable, or protection-enforcement claim.

The MMIO reads are isolated in `memory_controller_snapshot_reads.S`. Static inspection requires the exact full 52-word linked leaf, including exactly twelve `lw` instructions from the explicit MMIO addresses and no MMIO stores. The C code only initializes the record, calls the same leaf twice, writes the host0 file with `PSP_O_EXCL`, and returns.

This is payload version 2. The original payload-version-1 capture/source remains preserved separately; its normalizer is not used for this v2 record.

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
