include_guard(GLOBAL)

function(psprecomp_add_policy_gates)
  cmake_parse_arguments(ARG "" "ROOT" "" ${ARGN})
  if(NOT ARG_ROOT)
    set(ARG_ROOT "${PROJECT_SOURCE_DIR}")
  endif()
  set(_audit "${ARG_ROOT}/cmake/audits/source_policy.py")

  add_custom_target(psprecomp-stub-lint
    COMMAND "${Python3_EXECUTABLE}" "${_audit}" stubs --root "${ARG_ROOT}"
    COMMENT "Rejecting unfinished first-party implementation paths"
    VERBATIM)

  add_custom_target(psprecomp-purity-audit
    COMMAND "${Python3_EXECUTABLE}" "${_audit}" purity --root "${ARG_ROOT}"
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
