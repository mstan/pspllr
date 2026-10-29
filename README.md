# PSPLLR

PSPLLR is the product/runtime owner; `psprecomp` remains the repository and
toolchain identifier. This is a game-agnostic PSP static recompilation framework. Its strict
research executable runs real PSP-1000 / 6.61 firmware; its native product
route pairs recompiled guest code with implemented caller services. Thin game
repositories live beside this core.

**[PLAN.md](PLAN.md) is the sole authoritative execution plan and burndown.**

The current MMX preview is a modified PPSSPP donor application with generated
static CPU code. Its measured startup/highway route runs98.40650% of guest CPU
instructions natively; that is not98% of the runtime replaced. Its frontend,
kernel/HLE and renderer substantially remain donor implementations. The own
standalone runtime has not run MMX or produced a genuine XMB frame.

The target is PSPLLR-owned execution and presentation: AOT CPU with an explicitly
accounted residual, native HLE enabled by default with explicit coherent
LLE opt-out, and a runnable LLE correctness floor. Substantial licensed donor
reuse is welcome. These ownership/selection gates remain open. PLAN records
the full37-row optimization burndown, which takes priority over further gameplay
exploration. New Game is the current bounded validation workload.

The owner accepts the measured99.839769% native /0.160231% interpreted MMX route
and has stopped further CPU-coverage work. The normal policy is explicitly
`aot-with-residual`; strict `aot-only` remains a diagnostic. No JIT is selected.
This is not whole-game coverage or completed runtime ownership.

A native PSPLLR headless session entry now owns admission/configuration and
reporting over an explicitly adopted donor core domain. It runs the existing
New Game validation input without exposing donor application navigation; an
interactive owned frontend and HLE/LLE selection remain open.
[Entry boundary and evidence](docs/PSPLLR_ENTRY_ADOPTION_RESULTS.md).

A separate native PSPLLR window host now builds over that same adopted domain,
with owned presentation/input/audio paths and no donor application navigation.
It is prepared and never opened; actual interactive behavior and performance
remain Unverified. [Window host evidence](docs/PSPLLR_WINDOW_HOST_RESULTS.md).

The first explicit service group is ATRAC streaming: new owned builds default
to native HLE and can select a separately built original-library counterpart
over the same kernel and native codec. Whole-game LLE opt-out and final
agreement remain open. [Selected group and limits](docs/PSPLLR_SERVICE_SELECTION_RESULTS.md).

New owned builds also report a frozen reference-boundary inventory. Optional
session requirements must match the compiled ATRAC/native-SAS choices;
unavailable movie, original-SAS and whole-game LLE requests reject before output
or lifecycle changes. The original movie prefix and missing original SAS/ME
closure stay explicit, with final comparison required and deferred.
[Inventory and admission](docs/PSPLLR_REFERENCE_ADMISSION_RESULTS.md).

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
Product work adopts useful donor components under explicit native AOT/HLE
contracts. The active pilot is *Mega Man Maverick Hunter X* ULUS10068 v1.01;
*Chains of Olympus* is parked with its builds, evidence and saves preserved.
Owned game/firmware inputs remain private. The old VSH/PAF host-service harness remains
exploratory dependency research and is not the product implementation.
The native VSH route is not a full firmware boot and does not close strict
firmware gates on its own.

Native product services may be implemented NID dispatcher services. They must
preserve caller-observable guest pointer, allocation, memory-ordering and
memory-range contracts, and must not fabricate success or silently fall back to
strictly unsupported behavior. Route selection is build/startup-time and fixed
for the run. Licensed emulator implementations, including GPL components, may
be adopted with their applicable notices, source/build and other obligations;
their use is not evidence of independent LLE correctness. Strict targets retain
their separate guest-executed firmware contract.

`PLAN.md`, `PRINCIPLES.md`, `CLAUDE.md`, and `DEBUG.md` define the architecture and
investigation rules. Live issues use the central Beads database. The previous
long-form README is preserved as a [historical foundation journal](docs/history/README_FOUNDATION_20260822.md).

Firmware, games, keys, private media, reference emulator trees, and generated
native artifacts remain local inputs outside source control. Shared core code
belongs in `runtime/` and `recompiler/`; title-specific metadata belongs in the
thin sibling game repositories.
