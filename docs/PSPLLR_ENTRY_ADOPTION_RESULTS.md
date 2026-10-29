# PSPLLR native entry and adopted runtime domain

October28,2026. PLAN A1; `beads-qqtl` under `beads-tud.30.17`.
[Structured receipt](reference-results/PSPLLR-ENTRY-ADOPTION-20261028.json).
This is a bounded headless entry/admission slice. It does not complete an
interactive frontend, service qualification, runnable LLE opt-out or delivery.

The native PSPLLR entry accepts only `--session <session.json>` or `--describe`.
It requires one absolute regular input file and validates the session before
entering the adopted lifecycle, fixes the CPU
policy to the built selection, defaults services to `native-adopted`, and
rejects unavailable LLE selection. General donor CLI commands, application
navigation and automatic backend selection are not exposed. The installed
entry is `PSPLLR.exe`; its behavior, rather than its filename, defines this
boundary. Existing legacy headless/desktop builds retain their interfaces.

The donor's headless lifecycle is deliberately adopted as an internal adapter.
It still initializes and shuts down the existing native core. This is real
licensed reuse, not an independently implemented kernel or proof of LLE
correctness. No second kernel, guest allocator, UID pool or scheduler is added.

| Boundary | Owner and adopted implementation | Contract / remaining scope |
|---|---|---|
| Product entry/admission | PSPLLR native session entry, emitted from `tools/pspref/pspllr_entry.py` | Bounded typed configuration; reject unknown/duplicate fields, mismatched CPU and unavailable service selection before lifecycle entry |
| Platform/core lifecycle | Adopted `headless/Headless.cpp`, `HeadlessApplication`, `MainThreadFunc`, `PSP_InitStart/Update`, `PSP_Shutdown` | One boot/run/teardown domain; headless graphics/context and debugger remain donor implementations |
| Guest CPU | Generated static batch plus adopted Allegrex semantic primitives and explicit residual interpreter | Existing accepted route99.839769% native/0.160231% interpreted; no coverage conversion, JIT disabled |
| Memory/CPU state | Adopted `Core/MemMap.cpp`, `Core/MIPS/MIPS.cpp`, `Core/System.cpp` | Existing memory/address-space and `currentMIPS` authority; no shadow RAM or second guest CPU |
| Kernel/UID/lifetime | Adopted `Core/HLE/sceKernel.cpp` and existing service/object implementations | Existing `kernelObjects` pool and allocator; broad service lifetime agreement remains unqualified |
| Guest scheduling/time | Adopted ThreadMan and CoreTiming through the same core | One guest scheduler; host thread pool is platform infrastructure, not a second guest scheduler |
| HLE/service policy | Explicit `native-adopted` default module group | Native default; whole-game LLE counterpart unavailable and rejected, so A3/A4 remain open |
| Graphics/media/audio | Existing donor GPU/HLE/media modules over the same guest memory | D3D11/software selection is explicit; no renderer-equivalence, audio/A-V or performance pass |
| Reporting | PSPLLR entry completion report plus existing CPU terminal report | Preserve selected entry/domain/service identity and actual completion/exit; a started or foreign report cannot pass |

The dependency closure is the pinned PPSSPP source revision
`31e94fcf68e55d4794e436236dfcde10c817c0fb`, its exact selected submodule
revisions and changed source pins in the build/overlay receipts. The compiler
donor remains `ef886b037bf936921835f563e03008dea87dfa3e`. The owned entry/helper
is GPL-3.0-only; original donor notices remain intact. These source/build pins
identify the adopted implementation; they are not a completed component-level
distribution/license audit. No game/firmware/derived native content is committed.

The session supplies owned input, isolated config/memstick/NAND/report paths,
explicit graphics, debugger port and bounded guest/wall limits. Optional input,
screenshots and PCM requests pass through as typed fields, without shell
execution or arbitrary donor arguments. Function replacements and vertex JIT
are disabled, and caller HLE selector flags are cleared after appended
configuration is loaded; CPU admission stays fixed
by the build policy. The validation harness uses fresh private directories.

Independent review rejected the initial08 candidate despite its functional
route: batch-image syntax, escaped-NUL truncation and caller INI HLE selectors
could bypass admission. Corrected09 rejects the first two before lifecycle
entry and resets `iDisableHLE`/`iForceEnableHLE` after appended configuration.
The group preserves pinned donor default module behavior; it is not independent
per-service HLE/LLE qualification. The original08 rejection evidence is retained.
Compiled controls also reject the original1015602 behavior.

Review then rejected09 for an input-preservation defect: a report could name
the image itself and truncate it. The final10 entry checks every report, audio
and screenshot destination against the image, config, session file and other
outputs before any write or lifecycle entry. Canonical paths, Windows case,
existing-file identity and link aliases are checked; unresolved identity rejects.
Ordinary nonconflicting existing output files remain usable. This adds no
directory sandbox or fresh-output requirement. Dummy-input controls reject
the original4a6b8a0 behavior and verify preserved bytes.

The C++ entry/parser tests link the actual pinned gason parser. The adopted
lifecycle/config store are declared spies; the actual transformed post-INI
policy block runs against hostile selector values. No CPU, renderer or kernel runs in those
tests. Root45 methods pass with no skips;10 affected entry methods were rerun
after adding a Windows path-spelling case. Windows file-symlink creation is
unavailable here; a native directory junction tests a real parent-link alias,
alongside hard-link checks. The built final10 entry also passes26
actual executable probes: description, missing session, donor navigation/backend,
unavailable LLE, mismatched CPU, unknown fields, batch paths, NULs and output
aliases. Those probes create
no guest profile/report directories and enter no core lifecycle.

`pspllr-headless-10-entry` builds successfully with the unchanged68,550 static
sites and normal `aot-with-residual` policy. It has not run the game. The adopted
host function's source exactly matches09; this is source equality, not binary
or performance equality. The retained `route-pspllr-entry-09` runs the
existing110guest-second startup/New Game/highway input once, muted and capacity
reserved. It executes `PSPLLR.exe --session ...`, exits0 and writes completed
entry/domain and CPU-policy reports plus14 scheduled captures. Eleven PNG
files match capture07 exactly. The three differing pairs are save14's timestamp
and highway80/90; root reviewed the scenes, without a pixel-equivalence claim.
The final110 image also matches capture07 exactly.

This run is unprofiled. Its process-terminal interpreter count2,023,991 includes
post-checkpoint execution and supplies no native-coverage denominator. Keep the
accepted capture07 percentage scoped to that earlier profile. Its32.250-second
wall time includes the observer and differs in diagnostics from capture07;
there is no matched performance comparison or new performance pass. No visible
game/desktop launch, new gameplay exploration or CPU conversion occurred.

PSPLLR still needs an interactive host with its own presentation/input/audio
experience, explicit service counterparts/selection and eventual LLE/native
agreement. The strict standalone firmware route remains pre-kernel. Adopting
this native domain does not convert that strict route into a game-capable floor.
