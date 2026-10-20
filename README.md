# PSPrecomp

PSPrecomp is a game-agnostic PSP static recompilation framework. Its strict
research executable runs real PSP-1000 / 6.61 firmware; its native product
route pairs recompiled guest code with implemented caller services. Thin game
repositories live beside this core.

**[PLAN.md](PLAN.md) is the sole authoritative execution plan and burndown.**

## Current routes and status

The strict research route is built with
`.\build.ps1 -RuntimeOnly -BuildDirectory build-recovery`, then run with the
full profiled command under the latest checkpoint in
[BOOT_RECOVERY.md](docs/BOOT_RECOVERY.md). The bare launcher omits qualified
profiles and intentionally preserves an earlier rejection checkpoint.

The strict canonical path is an accuracy research checkpoint and does not yet
produce a PSPRecomp XMB frame. The three demonstrated XMB boots belong to the
separate [Jpcsp reference](docs/JPCSP_ORACLE.md), which is a qualified external
floor rather than native or strict completion.

The launcher verifies the locked firmware inventory and records input identities
and structured execution reports. The command reference retains the exact
options, output paths, assumptions and earlier rejection regressions.

`build.ps1` without switches retains the foundation build. `-Full` still requires
both recompiler tools and the runtime; the public recompiler tools remain
absent. Passing the component suite does not claim a bootable PSP.

## Development direction

Two routes develop as separate compile/link configurations. Strict work
advances the real kernel boot command at its first unsupported operation and
keeps guest exceptions, unsupported errors and memory ownership visible.
Product work stages a genuine native VSH surface, then explicit native AOT/HLE
service contracts. The first product pilot is *Chains of Olympus*. The owner-supplied
image is locally at `E:\Downloads\God of War - Chains of Olympus (USA).zip` and
is being validated with its manifest; it remains outside version control. The old VSH/PAF host-service harness remains
exploratory dependency research and is not the product implementation.
The native VSH route is not a full firmware boot and does not close strict
firmware gates on its own.

Native product services may be implemented NID dispatcher services. They must
preserve caller-observable guest pointer, allocation, memory-ordering and
memory-range contracts, and must not fabricate success or silently fall back to
strictly unsupported behavior. Route selection is compile/link-time; separate
built executables may be launched without live switching. GPL emulator code
remains developer-only; compliant LGPL dependencies require a license audit and
their applicable relinking/replacement obligations.

`PLAN.md`, `PRINCIPLES.md`, `CLAUDE.md`, and `DEBUG.md` define the architecture and
investigation rules. Live issues use the central Beads database. The previous
long-form README is preserved as a [historical foundation journal](docs/history/README_FOUNDATION_20260822.md).

Firmware, games, keys, private media, reference emulator trees, and generated
native artifacts remain local inputs outside source control. Shared core code
belongs in `runtime/` and `recompiler/`; title-specific metadata belongs in the
thin sibling game repositories.
