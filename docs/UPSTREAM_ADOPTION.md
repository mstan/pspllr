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
