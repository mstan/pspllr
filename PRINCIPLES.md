# PSPrecomp principles

These principles specialize the recomp-family rules for PSP. `PLAN.md` records
the frozen architecture and milestone gates; this document governs how the
implementation is judged.

## Ground truth and evidence

The user's exact firmware and game bytes are the program being represented.
PSP hardware-derived tests and PSPLink observations are behavioral ground
truth. PPSSPP and JPCSP are external references with documented blind spots;
shared donor ancestry limits independence. Qualified, compatibly licensed
components may also be reused in production. uOFW, SDK headers, NID databases, disassemblers,
and generated C are evidence, not execution authority.

Every tool is untrusted on first use. Cross-check its first useful output
against a known case or an independent source. Record input identity, machine
profile, CPU profile, and visibility epoch with evidence that can otherwise be
misattributed.

An uncaptured hardware question is registered under a stable ID in
`docs/HARDWARE_ORACLE.md`; it is never settled by emulator agreement or an
invented default. Enqueueing does not stop adjacent work. Only the exact scope
named by the queue may wait after its local alternatives are exhausted.

## One machine before breadth

The baseline is PSP-1000 (`01g`), firmware 6.61, and 32 MiB RAM. Machine
profile identity includes the flash manifest and explicit idstorage selection;
the optional pre-IPL digest participates when present. Cache keys, traces,
oracle records, and generated artifacts carry the profile digest. Multi-model
or multi-firmware claims wait until M5 passes.

## Separate strict and product routes

The strict route is the accuracy baseline. The real recompiled kernel owns guest
kernel state. Guest syscalls enter the architected exception machinery and the
guest dispatcher. PRX relocation, import binding, thread creation, and module
lifecycle are guest operations over real guest memory.

Owner clarification, 2026-10-28, after the MMX donor preview: PSPLLR owns the
product, execution policy and presentation. Borrowing substantial licensed
kernel/renderer/audio/platform code is permitted; a renamed donor application
is not owned-runtime completion. The owner subsequently accepts the current
MMX route99.839769% native /0.160231% interpreted and directs work past CPU
coverage. AOT with an explicitly measured/recorded residual is permitted for
that scope; JIT remains disabled and strict AOT-only remains a diagnostic.
Native HLE is enabled by default and can be explicitly
opted out to runnable LLE counterparts at build/startup; selection remains fixed
for the run. Combined dependency groups share one authoritative memory,
UID/kernel and scheduler domain. Missing counterparts must be reported, not
silently replaced. The existing standalone floor remains pre-kernel; bounded
original-firmware fixtures do not imply game-capable HLE opt-out. Final LLE
agreement stays required and deferred during the current native bring-up.

The native product route is a separate build/startup-selected target. It may stage a
genuine VSH-facing surface and implement a real NID dispatcher with explicit,
versioned native AOT/HLE services for a selected pilot. Each service must
preserve caller-observable guest ownership, pointer validity, allocation
lifetime, memory ordering/ranges and asset identity. It may not fabricate
success, silently fall back when the strict service is unsupported, or switch
between HLE and LLE while a title is running. A separately built executable may
be launched normally; there is no live implementation switching.

The default clean-room strict handoff may synthesize only documented pre-kernel
state from the user's own inputs. It must converge with the full boot path at
the M1.5 checkpoint. It may not contain a post-decryption snapshot or results
lifted from a later boot phase. An unsupported operation remains a structured
error on the strict route; the native route must define a separate contract and
test it rather than weakening that error.

Native AOT/HLE work is permissible as an explicit product contract with
independent checks against a working original-firmware counterpart, including
the qualified external Jpcsp floor, and against caller-observable behavior. It
does not wait for strict full-firmware completion, and it need not reproduce
strict internal cache or cycle history unless that behavior is visible through
the service contract. Returning a convenient answer to reach a milestone is
never allowed.

Owner clarification, 2026-10-22: follow the XboxLLE/Blinx method. Any routine
family or subsystem, including kernel services and identified title routines,
may have a complete native/HLE replacement once its bounded LLE counterpart
works and comparable cases establish the observable contract. Many LLE
operations may collapse into one HLE operation. Internal mechanisms, private
state, instruction history and unobservable intermediate work need not match;
caller-visible effects, errors, ownership, callback/completion order and stated
time/numerical tolerances must. Keep the reference runnable and select the
implementation when building. No live switching or cross-build save-state
compatibility is required. Native persistent game saves remain protected.
Image-specific mappings belong in the thin title repository; shared core
mechanisms remain game-agnostic.

The delivery target includes at least one title-to-basic-gameplay route and the
genuine PSP XMB. HLE must match the runnable LLE contract and meet the selected
consumer's performance target. LLE is an accuracy scaffold and may be slow.
Performance is measured at normal guest time and the original simulation/content
cadence, with actual fresh frames and input/audio effects; it cannot waive
contract agreement. A constant-return or no-op handler is valid only when the
performed native work and supported caller observations justify it. Unknown
success is never such a proof. PLAN records the bounded gates and evidence.

## Cache visibility is value semantics

The following physical cache and cycle requirements govern the strict machine
route. Native product services retain caller-observable ordering and visibility
under their declared memory contract; they need not simulate unobservable
cache history or use the strict instruction-cost model. A functional native
clock must state its epoch, advancement rule and unsupported timing scope.

Physical RAM, main CPU caches, ME caches, and bus masters are distinct
visibility agents. Cached and uncached aliases may correctly disagree. Dirty
D-cache lines do not reach DMA, GE, KIRK, or the other CPU until writeback;
device writes do not replace a valid cached line until invalidate; executable
data is not instruction-visible until the required D-side and I-side sequence.

Line data, tags, validity, dirtiness, and natural eviction determine values.
Epochs and range summaries accelerate invalidation and provenance but never
decide an individual cached load. The strict model remains the correctness
oracle even after an optimized path passes P0.

Generic memory accessors remain faithful and boring. They do not repair stale
reads, suppress MMIO, rewrite addresses, or hide control-flow errors.

## One ISA description, two CPU profiles

On the strict route, the decoder is shared by discovery, interpreter, validator, and recompiler.
Main Allegrex and Media Engine are distinct profiles: the main CPU owns VFPU;
ME owns VME state and ME-specific operations. Each CPU has its own exception
state, reset path, memory view, cache state, and call-return tracking.

A compatibly licensed external AOT generator may be qualified for the native
product route through reached instruction and caller-contract comparisons.
Reusing it does not require an up-front rewrite around the strict decoder.
Compilation and menu pixels alone do not establish complete ISA equivalence.

Unknown statically inventoried words may be classified as data only with
evidence. Authoritative and high-confidence reachable control flow has no
decode holes. An unknown executed word is fatal and reports the complete
provenance required by `PLAN.md` D6.

## Preserve control flow and time

Delay-slot ownership, branch-likely annulment, exception EPC/Cause.BD, HI/LO,
LL/SC reservation, COP0/COP1/VFPU/VME state, pending exceptions, cycle count,
event deadline, and cache state survive every engine boundary. A call cannot be
represented as a bare PC assignment.

Both CPUs and all devices advance on one guest-cycle ruler. Interpreter and
compiled tiers use the same instruction-cost source. Resynchronize at every
cross-CPU boundary; never use frame alignment or debugger stepping as a clock.
Runtime shard completion affects host readiness, not guest-visible promotion
time.

## Discovery is evidence, not wishful coverage

All entry evidence passes through one classifier. Module metadata and observed
vectors are authoritative; direct calls and relocation-backed pointers are
high-confidence; pattern matches remain speculative. Interior addresses are
legal block roots and overlapping aliases, never automatic function-walk roots.

Dispatch misses and interpreter-harvested edges are leads. Promote only
independently validated blocks, authorize targets through the classifier, and
investigate ambiguous execution. Unknown dispatch paths fail loudly rather
than returning normally.

## Dynamic code is content-identified

Runtime code capture uses bytes visible to that CPU's instruction fetch at
dispatch, after relocation and binding visibility. Identity includes content,
relative entry, segment layout, CPU profile, relocation and binding state,
emitter/compiler/runtime ABI, and machine profile. Address alone is never
identity. Persist manifests and recompile; do not trust saved native blobs.

## Observability is part of correctness

Always-on bounded rings begin at boot. They cover frames, syscalls and module
events, MMIO, IRQ raises, main/ME handoffs, cache operations and visibility,
dispatch misses, and watched-word writers. The TCP server queries history; it
does not arm observation. A crash-safe `last_run_report.json` preserves the
terminal window.

If the structured surface cannot answer the next debugging question, extend
the surface and test it before continuing. Do not substitute console output or
an unstructured log. Capture and inspect a screenshot before any claim about
pixels.

## Independent oracles, licenses and clean-room separation

Interpreter/compiled cosimulation proves engine agreement, not PSP accuracy.
Separately authored emulator processes and hardware-derived corpora catch
shared-model errors. Compare only surfaces each oracle can authoritatively
represent, and document undefined masks.

Prefer permissive licenses when the available behavior and integration cost
are comparable. GPL is acceptable when its reuse benefit warrants adopting
compatible distribution terms. A shipping dependency requires component-level
license review and the applicable notices, corresponding source, build and
relinking/replacement materials. Study, candidate execution and qualified
production reuse are distinct decisions; GPL is not automatically developer-only.
Preserve upstream terms and do not infer that all files share the root license.
Firmware, game content, keys, idstorage,
boot configuration, post-decryption snapshots, private images and derived
native objects never enter version control or release artifacts. The repository
ships transforms, explicit service contracts, original framework code and
identified, compatibly licensed upstream components.

## Fix the class and close the loop

Find the first divergence. Decide whether a value is wrong or behavior is
missing. For a wrong value, trace the first writer and its visibility path. For
missing behavior, trace why the producer or dispatch edge never ran. Classify
the fault as discovery/codegen, CPU semantics, memory/cache, scheduler/timing,
device, bootstrap, loader, oracle, or genuine target metadata.

Prefer a class-level correction and mechanically audit siblings. A change is
complete only when the full consumer-visible result matches its independent
reference and the deterministic regression test passes.
