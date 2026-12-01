include_guard(GLOBAL)

function(psprecomp_add_policy_gates)
  set(_audit "${PROJECT_SOURCE_DIR}/cmake/audits/source_policy.py")

  add_custom_target(psprecomp-stub-lint
    COMMAND "${Python3_EXECUTABLE}" "${_audit}" stubs --root "${PROJECT_SOURCE_DIR}"
    COMMENT "Rejecting unfinished first-party implementation paths"
    VERBATIM)

  add_custom_target(psprecomp-purity-audit
    COMMAND "${Python3_EXECUTABLE}" "${_audit}" purity --root "${PROJECT_SOURCE_DIR}"
    COMMENT "Enforcing firmware/game hygiene and oracle separation"
    VERBATIM)

  # Historical clean-room source linters remain explicit developer tools.
  # Quick player/research builds do not run repository-wide lint suites.
  add_custom_target(psprecomp-policy)
  add_dependencies(psprecomp-policy
    psprecomp-stub-lint
    psprecomp-purity-audit)

  foreach(_target IN ITEMS psprecomp-stub-lint psprecomp-purity-audit psprecomp-policy)
    set_property(TARGET "${_target}" PROPERTY PSPRECOMP_POLICY_INTERNAL TRUE)
  endforeach()
endfunction()
