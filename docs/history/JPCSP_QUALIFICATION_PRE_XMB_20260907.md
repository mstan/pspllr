> Historical assessment superseded by [current reference qualification](../JPCSP_ORACLE.md). Execution priorities live only in [PLAN.md](../../PLAN.md). Relative links below were originally rooted in docs/.

## Earlier qualification assessment

Jpcsp is a useful independent emulator, but it is not currently an operational
PSPrecomp oracle. Its admissible role is narrower: developer-only leads for
6.61 boot structure, module load/fail order, reached MMIO, and selected
software-visible probes. It cannot settle PSP hardware semantics, cache
visibility, exact interrupt boundaries, or timing.

This assessment is pinned to Jpcsp commit
[`cd20cf312b358b4260f26f6754f9c62926c70ba6`](https://github.com/jpcsp/jpcsp/commit/cd20cf312b358b4260f26f6754f9c62926c70ba6),
dated 2024-12-01. The local shallow checkout and upstream `HEAD` matched on
2026-08-09. The host had OpenJDK 17, no Ant executable, and no built
`bin/jpcsp.jar`; upstream documents JRE 8 and an Ant build. No emulator result
is claimed from this assessment.

## Two distinct execution paths

The built-in `--tests` path is a useful starting point, but it is not LLE:

- `AutoTestsRunner` uses a dummy GUI and disables screen creation;
- it hard-codes firmware 6.30, starts HLE modules, and uses a fixed
  `input/cube.cso`;
- it discovers `pspautotests` only by walking ancestors of the process working
  directory, while the local Jpcsp and pspautotests checkouts are siblings;
- it recursively runs the whole `.expected` tree; the focused examples are
  commented source, not command-line filters;
- it uses host wall time and `Thread.sleep(1)` for its timeout; and
- it prints mismatches but catches failures and always exits with status zero.

Only a first argument exactly equal to `--tests` selects this runner. It cannot
be combined with `--reboot`, directory mappings, or a declared settings file.
An external wrapper could normalize its console output and enforce a real exit
status, but selectable cases and provenance require a more deliberate adapter.

The separate `--reboot` path starts Jpcsp's experimental complete-reboot/LLE
mode. Upstream documents 6.61 as its most-tested firmware and supports either a
simulated pre-IPL handoff or an optional model-specific 4 KiB pre-IPL dump.
That path remains mixed rather than pure hardware execution: HLE modules are
started during reboot, and compiled syscalls use mapped HLE functions when one
exists before falling back to an LLE exception path. A trace must therefore
record which events came from firmware/LLE and which were substituted by HLE.

## Capability and authority

| Surface | Practical value | Authority |
|---|---|---|
| 01g/6.61 boot checkpoints, module topology, reached MMIO | High after qualification | Ordering lead only |
| Syscall and exception-flow experiments | Medium; HLE substitution must be visible | Disagreement detector only |
| Scalar CPU, COP0/COP1, and defined VFPU cases | Medium as a third implementation | Never closes a disputed semantic row |
| GE/API/frame output | Secondary to the planned PPSSPP visible-surface lane | Narrow lead only |
| Cache visibility and `CACHE` behavior | None; Jpcsp's D-cache model is intentionally insufficient | Excluded |
| Cycle counts, interrupt boundaries, scheduler timing | None; clock and scheduling depend on host time/threads | Excluded |
| Snapshots | Developer convenience | Not a deterministic replay contract |

Jpcsp has strong exploratory observability: log4j syscall and compiled-block
logs, debugger/register/memory views, instruction counts, GE capture/replay,
memory access logging, and serialization of CPU, RAM, HLE, LLE/MMIO, and ME
state. These are debugging facilities, not a stable machine-readable trace
protocol. Snapshot save/load is exposed through Swing actions, the CLI option
only selects a filename, and scheduler completeness has not been established.

## Qualification experiment

The first adapter experiment is intentionally bounded and nonshipping:

1. Build the pinned revision in an isolated directory with pinned JDK 8 and
   Ant versions. Record the Jpcsp commit, Java/Ant versions, native libraries,
   settings, log configuration, firmware/profile digests, and all directory
   mappings.
2. Make one named pspautotests CPU case selectable. Capture its expected and
   actual text, timeout, Jpcsp mode, HLE/LLE provenance, and a trustworthy
   process result. Compare only test-owned output against the frozen transcript
   and the PSPrecomp interpreter. Do not use cache, timing, or undefined VFPU
   bits for the pilot.
3. Separately run a fixed 01g/6.61 reboot with no pre-IPL dump, using Jpcsp's
   simulated-pre-IPL/direct-IPL route and recording that fact in provenance.
   Stop at declared checkpoints and normalize only ordered events:
   `(sequence, checkpoint, module, load_or_fail, caller, address_or_nid,
   mmio_width, mmio_address, value, provenance)`.
4. Repeat the boot run at least three times. Any event-order or provenance
   difference is a qualification failure to explain, not a PSPrecomp defect.
5. Compare the resulting hypotheses with uOFW and the exact PSPLink/hardware
   queue scope. Jpcsp agreement may prioritize a probe; it may not resolve a
   `HW-*` item or manufacture a 6.61 hardware claim.

The wrapper must remain a developer-only external process under the licensing
boundary in `PRINCIPLES.md`. It must not link Jpcsp GPL code into a shipping
target or copy emulator behavior into the runtime without independent evidence.

## Effect on the roadmap

Jpcsp does not change the present project state: foundation libraries, tests,
and bounded vertical slices have landed, while P0, M0, and M1 remain open and
the full runtime/recompiler targets are absent. Once qualified, Jpcsp can:

- add a third-model disagreement signal to represented M0 CPU cases;
- provide the qualified external comparison required by later M1 cosim work;
- narrow M1.5/M2 bootstrap, firmware, module, and MMIO investigation; and
- supply the module-order lead used by M2b before exact hardware validation.

It cannot choose P0's memory ABI, prove cache coherency, complete M0 hardware
semantics, replace the compiled/interpreter lockstep gates, or replace PSPLink.
Its main contribution is earlier and better localization of questions on the
path to real firmware bring-up, not a shortcut around hardware truth.
