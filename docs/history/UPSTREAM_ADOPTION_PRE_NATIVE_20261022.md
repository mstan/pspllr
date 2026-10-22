# Historical pre-native donor policy

Archived 2026-10-22. The following assessment records the earlier strict-only
policy and August donor review. Its adoption prohibitions, license restrictions
and reassessment prerequisites are superseded by ../UPSTREAM_ADOPTION.md,
../../PRINCIPLES.md and ../../PLAN.md. It is not current execution guidance.

# External donor adoption firewall

This project may borrow aggressively, but it does not borrow authority.
External code is admitted only when it preserves the LLE-first floor: real PSP
firmware and guest code remain the source of kernel, syscall, import, device,
cache, scheduling, and architectural behavior. A shorter implementation is not
an acceleration if it replaces that behavior with a host-side answer.

“Adopt with prejudice” therefore means **adversarial admission**, not presumed
acceptance. Every candidate starts rejected until its contract, provenance,
license, and validation are recorded.

## Current donor checkpoint

The reviewed donor is
[`sp00nznet/psprecomp`](https://github.com/sp00nznet/psprecomp), pinned for this
review to commit `caca7595251410ae7887aa209ba56397a835d0e1`. The donor declares
the MIT license.

No donor source code is incorporated at this checkpoint. The review found
potentially useful diagnostics, test-vector ideas, and implementation
hypotheses, but no runtime, HLE, loader, compiler, or guest-behavior authority
that can enter the current critical path without first passing the process
below. This is deliberate: the local 191-instruction `cpu_branch.prx`
differential closure is independently implemented and validated.

| Candidate class | Current disposition | Required evidence before adoption |
| --- | --- | --- |
| Diagnostic formatting and inspection ideas | Eligible to reimplement | Golden output, malformed-input rejection, no guest authority |
| Data-only instruction or crypto vectors | Eligible as independent probes | Origin/license, independently reproduced expected result, local negative vectors |
| Host-only algorithms or build plumbing | Case-by-case | Contract-delta review, deterministic output, two-host gate where applicable |
| Decoder, loader, relocation, or compiled-runtime code | Rejected by default | Exact local contract, fetch/identity/rejection probes, differential evidence |
| Syscall, import, kernel, device, timing, or cache HLE | Forbidden as a baseline | Cannot compromise the LLE-first floor |
| Game-specific behavior in `psprecomp/` | Forbidden | Game repositories remain thin siblings; core stays game-agnostic |

## Non-negotiable floor

An adoption must not:

1. answer a guest-visible operation in host code when real recompiled firmware
   is responsible for that operation;
2. make an emulator, donor runtime, trace, or captured transcript the production
   authority;
3. weaken artifact hashes, relocation provenance, live instruction
   fingerprints, instruction-visibility epochs, exact opcode guards, delay
   state, scheduler receipts, or typed failure exits;
4. bypass the interpreter floor or convert an unsupported instruction into a
   guessed/no-op behavior;
5. flatten PSP cache, dual-core, DMA, device, or timing behavior merely because
   a donor models it more simply;
6. place game-specific policy in the game-agnostic `psprecomp/` core; or
7. copy MIT-licensed text without retaining the required copyright and
   permission notice.

If a candidate conflicts with any item above, the candidate loses. We do not
“temporarily” weaken the floor to gain coverage.

## Admission record

Every adopted unit must have a nearby source comment or companion document
containing:

- donor repository URL and immutable commit;
- donor file/function or data origin;
- license and notice treatment;
- the local contract it is permitted to satisfy;
- semantic differences from the donor;
- tests that reject the dangerous alternatives;
- validation status and the exact command/evidence supporting it; and
- an owner-facing note describing what still needs validation.

Use one of these statuses:

- `VALIDATED`: the claimed behavior was reproduced locally with its positive
  and rejection gates.
- `VALIDATION-PENDING`: the material is isolated from production authority and
  the missing evidence is written down.
- `REJECTED`: it conflicts with the architecture or failed a gate.

`VALIDATION-PENDING` is not a softer production approval. Pending material may
live only in documentation, an isolated experiment, or a test fixture that
cannot authorize runtime behavior.

## Required adoption sequence

1. Pin the donor commit and inventory the exact candidate.
2. Record its license and required notices before copying text.
3. Write the local contract and the LLE threat model first.
4. Identify semantic deltas; never assume matching names mean matching PSP
   behavior.
5. Add positive evidence and rejection probes. For execution code this includes
   exact fetch/decode, content mutation, state/provenance drift, delay
   frontiers, and interpreter differential coverage as applicable.
6. Reproduce the result locally. Run both supported host toolchains when the
   code crosses their ABI/compiler boundary.
7. Mark it `VALIDATED`, or isolate and mark it `VALIDATION-PENDING`.
8. Preserve the admission record in review and future refactors.

The burden of proof stays with the donor candidate. Local code may be replaced
when the replacement is demonstrably narrower, clearer, or faster **and**
retains every architectural and rejection guarantee.

## Evaluated donors

### `sal063/PSP-recompilation-project` — REJECTED, re-assess at M4b

- **Donor**: <https://github.com/sal063/PSP-recompilation-project>, evaluated
  2026-08-01 against the then-current `main` (5 commits, head dated
  2026-06-14). No commit was pinned because nothing was adopted.
- **License**: GPL-2.0-or-later, self-described as a derivative of PPSSPP.
- **What it is**: a static recompiler for a single *game* PRX/ELF, linked
  against an HLE kernel. Its own README describes resolving "MIPS NIDs (Name
  IDs) in the ELF to HLE function names". It contains no firmware module
  execution, no COP0 exception entry, no Media Engine, no KIRK, and no cache
  coherency model — verified by reading the README and repository tree, not
  inferred from the summary.

**Why rejected.** The architectural mismatch is total in exactly the places
that are hard here. This project's design premise is that the kernel is
emulated away; ours is that the recompiled firmware *is* the kernel. The three
problems it therefore does not solve — real exception entry, the second CPU,
and cache coherency — are precisely P0 and the COP0 work. It is not a shortcut
past our open questions; it is a project that never had them.

Licence alone would not have settled it, and the decision should not be read as
a licence objection. Even granting a willingness to adopt GPL, two facts remove
the value:

- The components with the most apparent leverage are PPSSPP ports by the
  author's own account: `src/rt/mpeg.c` a "Faithful port", `src/rt/pgf.c` a "C
  port", `src/rt/vfpu_interp.c` "Exact ports of the table-based VFPU
  transcendentals", `src/rt/ge.c` an "Algorithm-for-algorithm reimplementation
  of PPSSPP's software renderer", `src/rt/hle.c` "Modelled on PPSSPP", and
  `src/rt/nid_names.h` "Generated from PPSSPP's HLE NID tables". At identical
  licence cost, PPSSPP upstream is the better-maintained source for all of them.
- The one component the author claims as original — the SDL3 + Vulkan renderer
  under `src/rt/gpu_sdl3vk/` — carries an explicit disclosure that it "was
  written with substantial assistance from a large language model", that
  "**Correctness is not guaranteed**", and that "the 'faithfulness vs PPSSPP'
  claims in the comments are the model's assertions, not an independent audit."

That last point is the decisive one against adoption *into this project
specifically*. Our entire claim to correctness is that behaviour is
transcribed from a specification or measured against an oracle, then pinned by
differential and mutation tests. Importing unaudited generated code whose own
author declines to vouch for it would invert that, and re-validating it to our
standard is not obviously cheaper than writing it.

Supporting condition, independently checked: `CREDITS.md` states "A full copy
of PPSSPP lives under `third_party/ppsspp` (including its test suite
`pspautotests`)", but no `third_party` directory exists in the published tree,
and there is no `.gitignore` explaining the absence. The project's own
verification harness (`tools/microtest_gate.py`, `tools/codegen_gate.py`,
which diff recompiled execution against a PPSSPP headless oracle) therefore
cannot be run as shipped. There is also no `.github` directory, so no CI. The
repository is a single 18,791-line commit plus four same-day cleanups inside one
24-hour window, with no issues, pull requests, releases, named working game, or
independent corroboration found anywhere on the web.

**It does not solve P0; it defines P0 away.** Verified by reading
`src/rt/recomp.h`: the whole cached/uncached alias question is
`#define SR_PHYS(a) ((a) & 0x1FFFFFFFu)`, which folds both views onto the same
host bytes. That is address aliasing, not a coherency model — there is no cache
state, no dirty line, no invalidation anywhere. Its `CpuState` likewise contains
no COP0 registers at all: no status, cause, EPC, or badvaddr. Consistently,
`codegen.py`'s opcode table has no plain MIPS `syscall`, because HLE binding
happens at C-emission time rather than through a runtime trap, and
`sceKernelLoadModule` returns a fake UID without loading or executing the target
module — the pipeline covers only the main EBOOT. Every one of those is a place
where our architecture must do the hard thing and theirs is permitted not to.

**There is no clean subset.** A few files carry no PPSSPP attribution and are
plausibly the author's own — `tools/analyze.py` (seed-based recursive-descent
function discovery) and the overall CFG-driven emission architecture of
`tools/codegen.py` were checked and contain no attribution or foreign copyright
header. That does not help. The author licensed the *combined work* GPL and says
so in `LICENSE`, so his original files reach us GPL-licensed exactly like the
ports. "Original" and "usable under our terms" are different questions here, and
only the second one matters. Note also that GitHub classifies the licence as
"Other (NOASSERTION)" because `LICENSE` prepends a custom preamble to the GPLv2
text; that is a detection artifact, not ambiguity about the intent.

**What is still worth studying, as technique rather than code.** The
oracle-trace-diffing gate is a good idea and independently convergent with our
own cosim approach: recompile, execute, and diff the trace against a reference
emulator up to the first HLE boundary. The pairing of that gate with a
purpose-built reference interpreter emitting the same trace format
(`src/ref/interp.cpp`) is a clean way to get a local oracle. Two further
patterns are worth keeping in mind for our own M4 work: a slow but authoritative
software implementation retained as the semantic ground truth with the
accelerated backend introduced beneath it through a narrow hook seam and
verified by mechanical pixel diffing; and bring-up discipline where an
out-of-range access logs rather than faults and a dispatch miss dumps state for
offline analysis instead of vanishing. Reading a GPL project to learn a
technique is ordinary practice and is not adoption; copying its expression is.
Nothing here may be copied.

**Clean-room hygiene, and a caution that applies to us specifically.** Access
plus similarity is what gets litigated, not intent, so "I read it and then wrote
my own" is not by itself a clean-room defence. Two operational consequences:

- Keep any pass that *reads* GPL sources — this repo, PPSSPP, JPCSP — in a
  different working session from the pass that *writes* our implementation of
  the same subsystem, and derive the implementation from hardware
  documentation, the firmware itself, or measured oracle behaviour rather than
  from another project's rendering of that logic.
- This applies to LLM context as much as to a person. The donor's own
  `CREDITS.md` makes the parallel argument in the other direction — "using an AI
  tool does not change the license of derived code" — and the same reasoning
  binds us. A session that has read this material should not then author our GE
  or renderer code. This evaluation itself was such a session.

**Re-assessment trigger.** Revisit only if we reach **M4b** (GE control plane)
with the GE still unimplemented, *and* the donor has shown sustained
development beyond its single-day drop, *and* the renderer has acquired
validation independent of the model that wrote it. Absent all three, the answer
stays `REJECTED`. Re-assessing earlier would mean paying a viral licence cost
now for a component we could not integrate for several milestones.
