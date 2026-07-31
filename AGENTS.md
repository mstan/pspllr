# Repository agent notes

- Use Terra as the default subagent and parallel-work driver for this
  repository.
- Do not delegate work to Luna unless the user explicitly requests a new Luna
  comparison or otherwise authorizes Luna for that task.
- Treat delegated output as untrusted until it receives an independent,
  adversarial review against the plan of record and external evidence.
- Reproduce reported tests locally and rerun the original rejection probes
  before accepting or committing delegated work.
