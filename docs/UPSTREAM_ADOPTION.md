# Donor adoption and contract qualification

Updated 2026-10-22. [PLAN.md](../PLAN.md) is the sole execution plan.
The owner permits complete native/HLE routine or subsystem implementations,
including many-to-one replacement of original guest work, with a functioning
bounded LLE counterpart and demonstrated compatible caller behavior.

Prefer permissive licenses when capability and integration cost are comparable.
GPL is acceptable where useful reuse warrants its obligations. Substantial
components and forks are eligible; a rewrite is not an admission requirement.
Keep the accuracy reference runnable and select implementations at build time.

The [earlier strict-only policy and August donor review](history/UPSTREAM_ADOPTION_PRE_NATIVE_20261022.md)
are historical. Their blanket host-service prohibition, GPL exclusion and M4b
reassessment gate no longer govern native product work. The strict route still
executes the real guest kernel and retains its architectural guards.

## Current candidates

| Candidate | Current disposition | What is still required |
|---|---|---|
| Existing MIT donor Runtime/GuestMemory/Kernel and generated GoW path | Functional native menu/movie/Attica evidence; frozen identity | Paired LLE/native qualification of reached services and actual product acceptance |
| Nakagawa, pinned `42eb5a7a133e42f6b4dd3b4f21224e4b0bd5b95e` | Source-reviewed candidate; no production import or local execution | Reproduce selected fixtures and compare reached contracts; allocator High/aligned forms need corrections |
| Other compatibly licensed CPU/device/renderer/service implementations | Eligible by demonstrated integration benefit | Exact component provenance, runnable reference scope, supported-case comparison and consumer regression |
| Diagnostic, parser, build and test tooling | Eligible with proportional review | Meaningful valid/invalid cases, source/license identity and correct input handling |
| Title-specific native replacements | Eligible with explicit image/profile identity | Qualified caller contract; mappings/configuration remain in thin title repositories |

The [October 22 assessment](NATIVE_CONTRACT_REASSESSMENT_20261022.md) records
source findings and the XboxLLE/Blinx precedent. An upstream function name,
registration count or playable screenshot does not establish its full contract.
The [expanded donor information list](DONOR_INVENTORY.md) pins exact-game GoW,
Killzone's D3D12 runtime submodule, Yakumo and related candidates. PLAN owns the
investigation order and the separate matching-contract/performance gates.
A donor may provide useful working code while still having wrong error paths,
unsupported inputs or shared-model bugs. Review the body actually called.

## Admission sequence

1. Pin the donor revision and exact component; inventory its license, ancestry,
   dependencies, notices and local modifications before copying code.
2. Identify the reached consumer and its actual memory/allocator/UID/scheduler
   authority. Avoid testing an unused helper or introducing duplicate live state.
3. Define the supported caller contract and a runnable bounded LLE counterpart.
   Record what actually executes, substitutions and shared implementation ancestry.
   Full OS boot, perfect ISA coverage and unrelated devices are not prerequisites.
4. Compare equivalent legal input/state sequences at return, wait, callback and
   completion boundaries: results, memory, ownership, errors, ordering and stated
   time/numerical/presentation tolerances. Many LLE steps may become one HLE step;
   preserve observations available between them, not unobservable private work.
5. Reproduce positive and meaningful rejection cases, including a deliberately
   incorrect result/effect that the comparison detects. Source assertions and
   native-only tests remain useful evidence, not paired conformance.
6. Integrate the selected implementation and rerun the actual consumer plus the
   affected reference case. Measure the claimed benefit against the retained
   baseline with matching inputs and relevant frame/event/latency metrics.
7. Record supported scope, unresolved cases, effective build choice and exact
   commands/receipts. Maintain the reference build and exercise it regularly.

Run focused checks proportional to the changed boundary. Two-host or additional
platform checks are needed when a change crosses those supported ABI/platform
contracts; they are not a mandatory precondition for every documentation edit.
No runtime HLE/LLE toggle, continuous shadow execution, live state transfer or
save-state backward compatibility is required. Current-build snapshot correctness
and persistent in-game saves remain separate contracts.

## What cannot be replaced with a claim

- A native/HLE implementation performs the actual supported work; it cannot
  return a convenient success or replay a captured result in place of execution.
- A donor does not become hardware truth, and shared code agreement is not an
  independent accuracy result. Use hardware for concrete unresolved questions.
- Native optimization does not weaken the strict implementation's unsupported
  exits, instruction identity, provenance, cache/device model or error guards.
- A simplified native memory/cache/time mechanism is permitted when the promised
  observable behavior holds; its private state need not duplicate strict state.
- Unknown cases are implemented, honestly excluded from the supported scope, or
  exercised in the reference build. A general live fallback is not required.
- Firmware, game content, keys and derived proprietary binaries stay outside
  source and release artifacts. Preserve applicable upstream copyright/notices.

## Evidence and license record

An adopted component records its immutable source URL, file/function origin,
applicable terms and dependency closure, local contract/deltas, commands and
receipts, supported cases, remaining uncertainty and consumer result.
`VALIDATION-PENDING` means source-reviewed or functionally exercised without
completed reference qualification; it is not a conformance claim. `QUALIFIED`
is limited to the explicitly compared scope. Reject a candidate when its actual
behavior or integration cost loses against the alternatives, not merely because
it uses HLE or GPL.

Before distributing a combined artifact, verify compatible distribution terms,
notices, corresponding source/build instructions and applicable LGPL
relinking/replacement obligations for the actual components. Preserve existing
permissive terms; accepting a GPL component does not erase its upstream licenses
or automatically relicense unrelated components.
