# Architecture documents

- `BOOT_RECOVERY.md`: active interpreter-first recovery sequence, canonical
  firmware command, manifest/report interface and current real boot failure.
- `history/`: superseded chronological foundation notes; not the work queue.

These files turn the decisions in `PLAN.md` into implementation contracts:

- `EXECUTION_MODEL.md`: CPU state, dispatch tiers, and call boundaries.
- `CACHE_VISIBILITY.md`: authoritative memory/cache value semantics.
- `DYNAMIC-CODE.md`: PRX templates, instances, mutation, and native shards.
- `TIMING.md`: shared cycle ruler, scheduling, and deterministic promotion.
- `CP0_CONFIG.md`: bounded CP0 Config seed-read tranche and adjacent
  rd24/CACHE evidence limits.
- `KIRK_BOOT.md`: reached crypto dependency and input-personalization boundary.
- `ALLEGREX_CACHE_CAPTURE.md`: exact reviewed hardware probe and minimal device action.
- `COSIM_ORACLE.md`: engine lockstep and independent oracle roles.
- `JPCSP_ORACLE.md`: pinned Jpcsp capability, authority, and qualification
  gates for test and LLE boot use.
- `VFPU.md`: architected prefix/FCSR state and validation posture.
- `ME.md`: the distinct Media Engine profile and cross-CPU rules.
- `GE.md`: display-list visibility, control plane, and conformance stages.
- `BOOT_HANDOFF.md`: clean-room synthetic handoff and full-boot convergence.
- `HARDWARE_ORACLE.md`: durable PSP-1000 availability note, prioritized probe
  queue, software-only fallbacks, and the trigger for asking the user again.
- `hardware-results/`: reviewed or explicitly unreviewed normalized records;
  raw console captures remain outside Git.

They describe binding rules even where implementation belongs to a later
milestone. A behavioral change is incomplete until the affected contract and
its test change together.
