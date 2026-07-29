# Recompiler

This directory owns the C++17 Allegrex decoder, CPU-profile validation,
PRX/module parsing, relocation-neutral templates, control-flow discovery, and
the project's single C emitter. Its public command-line targets are
`psprecomp-fw` and `psprecomp-game`.

The first discovery component is deliberately narrower than a CFG walk. It
builds an evidence-only, deterministic catalog from the relocated PRX module
entry and exported function addresses, rejecting roots outside executable
file-backed `PT_LOAD` bytes. From one exact offline root it can now bind
canonical module/segment/origin/image identity, select one emitter-supported
terminal block, and classify one outgoing frontier. One separate seam can
revalidate the full parent and consume exactly one static candidate into a
canonical child plan; it returns that child's frontier unconsumed. It does not
walk recursively, split overlapping blocks, emit, or register code.
A second bounded seam can consume exactly one two-candidate child frontier
when the higher candidate is an exact interior suffix of the lower host. It
returns one grouped-alias host plus two wrapper identities, preserving the
plan-of-record rule that an interior entry is never a hard cap or independent
walk root. A replayable graph authority now generalizes that seam across
ordinary children, suffix groups, self/cross-owner wrappers, exact-entry
convergence, and stable-ID backward owner expansion. The hash-pinned
`cpu_branch.prx` regression retains 146 nodes, four expansions, and 29
converged edges. A final replay can now derive every consumed static edge as
an exact source/shared-target provenance binding, using the expanded shared
host identity wherever an owner grew backward. Implementation-ID assignment,
shared-body/wrapper emission, registry construction, indirect resolution, and
recursive completion remain separate work.

The decoder is shared with the runtime interpreter and canonical re-encoder.
Main Allegrex and Media Engine select distinct profiles. Authoritative or
high-confidence reachable code must decode without holes; unknown executed
instructions are fatal structured diagnostics.

Generated sources are written under `generated/`, sharded by module and size,
and never edited by hand. Changes here require regeneration plus the relevant
interpreter/compiled differential tests.
