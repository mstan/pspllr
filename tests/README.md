# Tests

CTest is the common entry point for unit, differential, conformance, and policy
tests. `test_source_policy.py` creates temporary Git repositories and attacks
root validation, topology, ignored/force-staged files, index-only blobs,
symlinks, binary disguises, and unfinished implementation patterns.
`test_cmake_configuration.py` proves clean target-role closure succeeds while
direct/transitive developer-oracle and unclassified imported-binary closure,
full-mode missing components, and in-source builds fail at configure time.

`m0/` exercises the locked profile projection, valid Allegrex address
segments and VRAM views, partial ISA generation/profile/readiness gates, and
the PRX/corpus input boundary. It also executes bounded guest CPU slices and a
synthetic framebuffer writer through the interpreter, then verifies exact
linear-VRAM and ABGR8888 scanout output. These are executable-specification
vertical slices, not a claim that the complete M0 corpus, compiled tier, or
M4a display controller exists.

Platform conformance suites join this directory as their implementations land;
their milestone authority remains the exit gates in `PLAN.md`.
Reviewed, lawful PSP captures from `../docs/HARDWARE_ORACLE.md` become
normalized deterministic vectors here; raw console output and secret-bearing
material never do.
