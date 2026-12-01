# Shared CMake modules

`psprecomp_warnings.cmake` defines `psprecomp::warnings`. Link it privately to
every first-party compiled target. Vendored dependencies do not inherit the
project's warning policy.

`psprecomp_policy_gates.cmake` retains the historical source lint and purity
audit beneath the explicit `psprecomp-policy` target. Quick player and named
LLE builds compile their selected target without running repository-wide lint
suites. These predate the adopted native foundation and shared submodules.
Policy logic lives in `audits/source_policy.py`, whose rejection behavior is
covered by `tests/test_source_policy.py`.

`psprecomp_target_roles.cmake` requires every target to declare `SHIPPING`,
`DEV_ORACLE`, or `CLEANROOM_VENDOR` through `psprecomp_register_target`.
Configure-time closure validation prevents shipping targets from reaching a
developer oracle or an unclassified imported binary, directly or transitively.
Create first-party custom/generated targets with
`psprecomp_add_generated_target(<name> <role> ...)` for the research LLE graph.
The shared player pipeline is owned by `pspllr_title.cmake` and
`tools/pspref/native_build.py`.
