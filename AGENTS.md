# Repository agent notes

- Use Astra as orchestrator and adversarial reviewer. Delegate useful bounded
  tasks to Terra-named GPT-5.5 subagents at high reasoning, per the user.
- [PLAN.md](PLAN.md) is the sole authoritative execution plan and burndown.
  Mirror demonstrated progress in central Beads and the supporting gate checklist.
  Historical plans and deferred host-service harness work are not active queues.
- Do not delegate work to Luna unless the user explicitly requests a new Luna
  comparison or otherwise authorizes Luna for that task.
- Treat delegated output as untrusted until it receives an independent,
  adversarial review against the plan of record and external evidence.
- Reproduce reported tests locally and rerun the original rejection probes
  before accepting or committing delegated work.
