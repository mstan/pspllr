cmake_minimum_required(VERSION 3.24)

# Developer-only measurement frontend. It is not a registered test: the sweep
# root-plans every catalog entry in every Flash0 module and takes minutes,
# which is far beyond what the suite should carry. It is retained as a target
# so the prioritisation measurement is reproducible rather than a scratch
# program that has to be rewritten from prose each time it is questioned.
add_executable(psprecomp-root-plan-census root_plan_census.cpp)
target_link_libraries(psprecomp-root-plan-census PRIVATE
  psprecomp::prx-entry-catalog)
target_compile_features(psprecomp-root-plan-census PRIVATE cxx_std_17)

if(TARGET psprecomp::warnings)
  target_link_libraries(psprecomp-root-plan-census PRIVATE psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psprecomp-root-plan-census PRIVATE
    /W4 /WX /permissive-)
else()
  target_compile_options(psprecomp-root-plan-census PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-root-plan-census ROLE DEV_ORACLE)
endif()

# The corpus sweep stays unregistered, but the tool's own pinned validation case
# does not have to be. Running it against one module takes seconds and asserts
# the exact accounting the prioritisation numbers are read from, so a regression
# in the measurement instrument fails the suite instead of silently changing
# what the census reports. This is the gate that would have caught the earlier
# defect where window exhaustion was attributed to SLL, because the totals line
# and the full-accounting assertion are both checked.
set(PSPRECOMP_FIRMWARE_THREADMAN
  "${CMAKE_CURRENT_SOURCE_DIR}/../../../dumps/firmware661/out/F0/kd/threadman.prx"
  CACHE FILEPATH "Optional decrypted threadman.prx used only as a loader test oracle")
if(EXISTS "${PSPRECOMP_FIRMWARE_THREADMAN}")
  add_test(NAME psprecomp-root-plan-census-pinned
    COMMAND psprecomp-root-plan-census "${PSPRECOMP_FIRMWARE_THREADMAN}")
  set_tests_properties(psprecomp-root-plan-census-pinned PROPERTIES
    PASS_REGULAR_EXPRESSION
      "total_roots=169 planned_roots=125 blocked_roots=44 unattributed_roots=0"
    FAIL_REGULAR_EXPRESSION "MISMATCH")
endif()

# closure_census answers the stricter M0 authoritative-CFG question: not
# "does the root's first block plan" but "does the root's whole reachable
# closure decode holelessly". Same developer-only-sweep posture as the
# root-plan census above; its own pinned single-module cases are cheap enough
# to register.
add_executable(psprecomp-closure-census closure_census.cpp)
target_link_libraries(psprecomp-closure-census PRIVATE
  psprecomp::prx-entry-catalog)
target_compile_features(psprecomp-closure-census PRIVATE cxx_std_17)

if(TARGET psprecomp::warnings)
  target_link_libraries(psprecomp-closure-census PRIVATE psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psprecomp-closure-census PRIVATE
    /W4 /WX /permissive-)
else()
  target_compile_options(psprecomp-closure-census PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-closure-census ROLE DEV_ORACLE)
endif()

set(PSPRECOMP_CPU_BRANCH_PRX
  "${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/cpu_alu/cpu_branch.prx")
if(EXISTS "${PSPRECOMP_CPU_BRANCH_PRX}")
  add_test(NAME psprecomp-closure-census-pinned-cpu-branch
    COMMAND psprecomp-closure-census --budget=4000 "${PSPRECOMP_CPU_BRANCH_PRX}")
  # cpu_branch.prx's single Main-profile catalog root is the same closure
  # tests/m0/prx_entry_catalog_test.cpp's real_cpu_branch_module_entry_is_planned
  # reaches from its 146-node checkpoint: nodes=2187 matches
  # kDeepCompletionNodes there exactly. actions=3128 differs from that test's
  # own 2,949 because run_rooted_discovery_worklist is called once here from
  # a fresh one-node graph, so it also pays the cost of the incremental steps
  # the test built by hand to reach its checkpoint; the node-count match is
  # the cross-check, not the action count.
  set_tests_properties(psprecomp-closure-census-pinned-cpu-branch PROPERTIES
    PASS_REGULAR_EXPRESSION
      "TOTAL: total_roots=1 complete=1 budget_exhausted=0 requires_policy=0 unplanned=0 invalid_graph=0 accounted=1 of 1 OK nodes=2187 actions=3128"
    FAIL_REGULAR_EXPRESSION "MISMATCH")
endif()

if(EXISTS "${PSPRECOMP_FIRMWARE_THREADMAN}")
  add_test(NAME psprecomp-closure-census-pinned-threadman
    COMMAND psprecomp-closure-census --budget=4000 "${PSPRECOMP_FIRMWARE_THREADMAN}")
  # Reproduces the threadman sanity vector from
  # tests/m0/prx_entry_catalog_test.cpp's firmware_threadman_discovery_frontier
  # (kCompletedRoots=56, kUnplannedRoots=44) at the closure level rather than
  # the budget=200 first-divergence sweep that test runs: 68 CFC0-index-13
  # stops plus the single MFC0-reg-22 decode hole (0x4007b000) both land in
  # requires_policy here (69 total) via general ISA-row attribution instead of
  # the test's CFC0-only regex, so the hole is now counted rather than falling
  # into an "unattributed residual" bucket.
  set_tests_properties(psprecomp-closure-census-pinned-threadman PROPERTIES
    PASS_REGULAR_EXPRESSION
      "TOTAL: total_roots=169 complete=56 budget_exhausted=0 requires_policy=69 unplanned=44 invalid_graph=0 accounted=169 of 169 OK"
    FAIL_REGULAR_EXPRESSION "MISMATCH")
endif()
