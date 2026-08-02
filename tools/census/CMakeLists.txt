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
