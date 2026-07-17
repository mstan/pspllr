# Tests

CTest is the common entry point for unit, differential, conformance, and policy
tests. `test_source_policy.py` creates temporary Git repositories and attacks
root validation, topology, ignored/force-staged files, index-only blobs,
symlinks, binary disguises, and unfinished implementation patterns.
`test_cmake_configuration.py` proves clean target-role closure succeeds while
direct/transitive developer-oracle and unclassified imported-binary closure,
full-mode missing components, and in-source builds fail at configure time.

`m0/` exercises the locked profile projection, valid Allegrex address
segments and VRAM views, partial ISA generation/profile/readiness gates, the
PRX/corpus input boundary, and an AddressMap-differential emitted-lease gate
for cached KU0/K0 Main RAM. It executes a synthetic framebuffer writer both
through the interpreter and through one narrowly generated C11 artifact using
the authoritative compiled runtime, then verifies complete CPU-state and VRAM
parity plus exact ABGR8888 scanout output. Compiled-runtime rejection probes
also prove that generated C supplies no privilege/core identity, that live
core, effective privilege, execution provenance, and invocation generation
remain authoritative, and that an eligible `MachineMemory` Main-RAM store is
revalidated without bypassing D-cache visibility. The DEV_ORACLE corpus test
also runs
immutable LSU and `cpu_branch` test-main fixtures, preserving LSU's raw oracle
mismatch while requiring byte-exact branch output and adversarial identity,
boundary, budget, provenance, and fault rejection. These are
executable-specification vertical slices, not a claim that the complete M0
corpus, production compiled tier, or M4a display controller exists.

Platform conformance suites join this directory as their implementations land;
their milestone authority remains the exit gates in `PLAN.md`.
Reviewed, lawful PSP captures from `../docs/HARDWARE_ORACLE.md` become
normalized deterministic vectors here; raw console output and secret-bearing
material never do.
