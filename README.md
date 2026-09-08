# PSPrecomp

PSPrecomp is a game-agnostic PSP static recompilation framework with an
interpreter-first LLE runtime. Real PSP-1000 / 6.61 firmware owns the kernel,
loader, threads and syscalls. Thin game repositories live beside this core.

**[PLAN.md](PLAN.md) is the sole authoritative execution plan and burndown.**

## Build and run the current firmware checkpoint

Build with `.\build.ps1 -RuntimeOnly -BuildDirectory build-recovery`, then use
the full profiled command under the latest checkpoint in
[BOOT_RECOVERY.md](docs/BOOT_RECOVERY.md). The bare launcher omits the qualified
profiles and intentionally preserves an earlier rejection checkpoint.

The canonical interpreter path currently reaches InterruptMan's `MTC0 Status`
at `0x88023ef4` after 13,780,365 instructions and 32 completed KIRK jobs, using
the accepted CACHE8 integration in `089bf68`. No PSPRecomp
XMB frame exists. The three demonstrated XMB boots belong to the separate
[Jpcsp reference](docs/JPCSP_ORACLE.md).

The launcher verifies the locked firmware inventory and records input identities
and structured execution reports. The command reference retains the exact
options, output paths, assumptions and earlier rejection regressions.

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
