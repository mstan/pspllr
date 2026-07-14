# Shared CMake modules

`psprecomp_warnings.cmake` defines `psprecomp::warnings`. Link it privately to
every first-party compiled target. Vendored dependencies do not inherit the
project's warning policy.

`psprecomp_policy_gates.cmake` installs the mandatory stub lint and purity
audit beneath the `psprecomp-policy` umbrella. Every first-party compiled or
generated target depends on that umbrella, so building an individual target
cannot bypass policy. The same checks are registered with CTest.
Policy logic lives in `audits/source_policy.py`, whose rejection behavior is
covered by `tests/test_source_policy.py`.

`psprecomp_target_roles.cmake` requires every target to declare `SHIPPING`,
`DEV_ORACLE`, or `CLEANROOM_VENDOR` through `psprecomp_register_target`.
Configure-time closure validation prevents shipping targets from reaching a
developer oracle or an unclassified imported binary, directly or transitively.
Create first-party custom/generated targets with
`psprecomp_add_generated_target(<name> <role> ...)`; direct custom targets are
rejected by source policy so they cannot omit the umbrella dependency.
