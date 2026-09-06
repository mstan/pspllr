# PSPrecomp

PSPrecomp is a game-agnostic PSP static recompilation framework with an
interpreter-first LLE runtime. Real PSP-1000 / 6.61 firmware owns the kernel,
loader, threads and syscalls. Thin game repositories live beside this core.

## Build and run the current firmware checkpoint

```powershell
.\build.ps1 -RuntimeOnly -BuildDirectory build-recovery
.\tools\boot\run_boot.ps1
```

The SHIPPING `psp-runtime` executable now exists. It runs the real verified
`reboot_01g.bin` entry at `0x88600000` using the shared interpreter and functional
cache model. It retires six instructions, then reports unsupported `MTC0 Status`
at `0x88600018` (`HW-CP0-001`). This is a reproducible firmware failure, not
completed boot, XMB rendering, or hardware-qualified reset state.

The launcher verifies the locked firmware inventory, writes a manifest/evidence
record, and preserves a structured `build-recovery/boot/last_run_report.json`.
It uses the native Python recorded by CMake, avoiding MSYS PATH shims. See
[BOOT_RECOVERY](docs/BOOT_RECOVERY.md) for the command, exit codes, report fields,
current boundary, and implementation sequence.

`build.ps1` without switches retains the foundation build. `-Full` still requires
both recompiler tools and the runtime; the public recompiler tools remain
absent. Passing the component suite does not claim a bootable PSP.

## Development direction

The next work advances the real kernel boot command at its first unsupported
operation. Compiled coverage and optimization follow measured execution.
Core XMB navigation plus homebrew launch/return unlocks Maverick Hunter X work.
The existing VSH/PAF host-service harness remains exploratory dependency research
and is excluded from the SHIPPING runtime.

`PLAN.md`, `PRINCIPLES.md`, `CLAUDE.md`, and `DEBUG.md` define the architecture and
investigation rules. Live issues use the central Beads database. The previous
long-form README is preserved as a [historical foundation journal](docs/history/README_FOUNDATION_20260822.md).

Firmware, games, keys, private media, reference emulator trees, and generated
native artifacts remain local inputs outside source control. Shared core code
belongs in `runtime/` and `recompiler/`; title-specific metadata belongs in the
thin sibling game repositories.
