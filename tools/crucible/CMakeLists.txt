cmake_minimum_required(VERSION 3.20)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(psprecomp_cache_crucible LANGUAGES C CXX)
endif()

find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)

if(NOT TARGET psprecomp::warnings)
  add_library(psp-crucible-standalone-warnings INTERFACE)
  add_library(psprecomp::warnings ALIAS psp-crucible-standalone-warnings)
  if(MSVC)
    target_compile_options(psp-crucible-standalone-warnings INTERFACE
      /W4 /WX /permissive-)
  else()
    target_compile_options(psp-crucible-standalone-warnings INTERFACE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
endif()

add_library(psp-cache-crucible
  src/strict_cache.cpp
  src/candidate_cache.cpp
  src/emitted_cache.cpp
  src/trace.cpp)
target_include_directories(psp-cache-crucible PUBLIC include)
target_compile_features(psp-cache-crucible PUBLIC cxx_std_17)
target_link_libraries(psp-cache-crucible PRIVATE psprecomp::warnings)

add_executable(psp-cache-crucible-tests src/tests.cpp)
target_link_libraries(psp-cache-crucible-tests PRIVATE psp-cache-crucible)
target_link_libraries(psp-cache-crucible-tests PRIVATE psprecomp::warnings)

add_executable(psp-cache-emitted-tests
  src/emitted_tests.cpp
  src/emitted_block_workloads.c)
target_compile_features(psp-cache-emitted-tests PRIVATE c_std_99 cxx_std_17)
target_link_libraries(psp-cache-emitted-tests PRIVATE psp-cache-crucible)
target_link_libraries(psp-cache-emitted-tests PRIVATE psprecomp::warnings)

add_executable(psp-cache-emitted-c-smoke src/emitted_c_smoke.c)
target_include_directories(psp-cache-emitted-c-smoke PRIVATE include)
target_link_libraries(psp-cache-emitted-c-smoke PRIVATE psprecomp::warnings)

add_executable(psp-cache-crucible-bench src/benchmark.cpp)
target_link_libraries(psp-cache-crucible-bench PRIVATE psp-cache-crucible)
target_link_libraries(psp-cache-crucible-bench PRIVATE psprecomp::warnings)
target_compile_definitions(psp-cache-crucible-bench PRIVATE
  $<$<CONFIG:Release>:PSP_CRUCIBLE_RELEASE_BENCHMARK=1>)

add_executable(psp-cache-emitted-bench
  src/emitted_benchmark.cpp
  src/emitted_workloads.c)
target_include_directories(psp-cache-emitted-bench PRIVATE include)
target_compile_features(psp-cache-emitted-bench PRIVATE c_std_99 cxx_std_17)
target_link_libraries(psp-cache-emitted-bench PRIVATE psp-cache-crucible)
target_link_libraries(psp-cache-emitted-bench PRIVATE psprecomp::warnings)
target_compile_definitions(psp-cache-emitted-bench PRIVATE
  PSP_EMITTED_C_COMPILER="${CMAKE_C_COMPILER_ID}-${CMAKE_C_COMPILER_VERSION}"
  PSP_EMITTED_CXX_COMPILER="${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}"
  PSP_EMITTED_C_FLAGS="${CMAKE_C_FLAGS_RELEASE}"
  PSP_EMITTED_CXX_FLAGS="${CMAKE_CXX_FLAGS_RELEASE}"
  $<$<CONFIG:Release>:PSP_CRUCIBLE_RELEASE_BENCHMARK=1>)

add_library(psp-cache-emitted-block-workloads OBJECT
  src/emitted_block_workloads.c)
target_include_directories(psp-cache-emitted-block-workloads PRIVATE include)
target_compile_features(psp-cache-emitted-block-workloads PRIVATE c_std_99)
target_link_libraries(psp-cache-emitted-block-workloads PRIVATE psprecomp::warnings)

add_executable(psp-cache-block-lease-bench
  src/emitted_block_benchmark.cpp
  $<TARGET_OBJECTS:psp-cache-emitted-block-workloads>)
target_include_directories(psp-cache-block-lease-bench PRIVATE include)
target_compile_features(psp-cache-block-lease-bench PRIVATE c_std_99 cxx_std_17)
target_link_libraries(psp-cache-block-lease-bench PRIVATE psp-cache-crucible)
target_link_libraries(psp-cache-block-lease-bench PRIVATE psprecomp::warnings)
target_compile_definitions(psp-cache-block-lease-bench PRIVATE
  PSP_BLOCK_C_COMPILER="${CMAKE_C_COMPILER_ID}-${CMAKE_C_COMPILER_VERSION}"
  PSP_BLOCK_CXX_COMPILER="${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}"
  PSP_BLOCK_C_FLAGS="${CMAKE_C_FLAGS_RELEASE}"
  PSP_BLOCK_CXX_FLAGS="${CMAKE_CXX_FLAGS_RELEASE}"
  $<$<CONFIG:Release>:PSP_CRUCIBLE_RELEASE_BENCHMARK=1>)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(psp-cache-block-lease-bench PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-fstack-usage>)
  target_compile_definitions(psp-cache-block-lease-bench PRIVATE
    PSP_BLOCK_STACK_USAGE_ARTIFACT=1)
endif()

set(PSP_CRUCIBLE_EVIDENCE_PLAN
  "${CMAKE_CURRENT_SOURCE_DIR}/evidence_matrix.v1.json")
set(PSP_CRUCIBLE_EVIDENCE_RUNNER
  "${CMAKE_CURRENT_SOURCE_DIR}/run_evidence_matrix.py")
set(PSP_CRUCIBLE_EVIDENCE_OUTPUT
  "${CMAKE_BINARY_DIR}/crucible-evidence/records")
set(PSP_CRUCIBLE_COMPLETE_EVIDENCE_OUTPUT
  "${CMAKE_BINARY_DIR}/crucible-evidence/complete-matrix-v1.json")
set(PSPRECOMP_CRUCIBLE_EVIDENCE_RECORDS "" CACHE STRING
  "Semicolon-separated immutable MinGW/MSVC P0 matrix record JSON paths")
if(CMAKE_CONFIGURATION_TYPES)
  set(_psp_crucible_evidence_configuration Release)
else()
  set(_psp_crucible_evidence_configuration "${CMAKE_BUILD_TYPE}")
endif()
set(_psp_crucible_block_object
  "$<TARGET_OBJECTS:psp-cache-emitted-block-workloads>")
set(_psp_crucible_matrix_args
  --plan "${PSP_CRUCIBLE_EVIDENCE_PLAN}"
  --build-dir "${CMAKE_BINARY_DIR}"
  --record-dir "${PSP_CRUCIBLE_EVIDENCE_OUTPUT}"
  --configuration "${_psp_crucible_evidence_configuration}"
  --size-tool "${CMAKE_OBJDUMP}"
  --block-object "${_psp_crucible_block_object}"
  --semantic strict_candidate=$<TARGET_FILE:psp-cache-crucible-tests>
  --semantic emitted=$<TARGET_FILE:psp-cache-emitted-tests>
  --semantic c_abi=$<TARGET_FILE:psp-cache-emitted-c-smoke>
  --benchmark model_throughput=$<TARGET_FILE:psp-cache-crucible-bench>
  --benchmark emitted_throughput_deopt=$<TARGET_FILE:psp-cache-emitted-bench>
  --benchmark block_lease_throughput_deopt=$<TARGET_FILE:psp-cache-block-lease-bench>)
set(_psp_crucible_complete_matrix_args
  --plan "${PSP_CRUCIBLE_EVIDENCE_PLAN}"
  --output "${PSP_CRUCIBLE_COMPLETE_EVIDENCE_OUTPUT}"
  --merge-record)
foreach(_record IN LISTS PSPRECOMP_CRUCIBLE_EVIDENCE_RECORDS)
  list(APPEND _psp_crucible_complete_matrix_args --record "${_record}")
endforeach()
if(COMMAND psprecomp_add_generated_target)
  psprecomp_add_generated_target(psp-cache-evidence-matrix DEV_ORACLE
    COMMAND "${Python3_EXECUTABLE}" "${PSP_CRUCIBLE_EVIDENCE_RUNNER}"
            ${_psp_crucible_matrix_args}
    DEPENDS psp-cache-crucible-tests psp-cache-emitted-tests
            psp-cache-emitted-c-smoke psp-cache-crucible-bench
            psp-cache-emitted-bench psp-cache-block-lease-bench
            psp-cache-emitted-block-workloads
    COMMENT "Recording fail-closed P0 semantic, throughput, deopt, and code-size evidence"
    VERBATIM)
  psprecomp_add_generated_target(psp-cache-evidence-matrix-complete DEV_ORACLE
    COMMAND "${Python3_EXECUTABLE}" "${PSP_CRUCIBLE_EVIDENCE_RUNNER}"
            ${_psp_crucible_complete_matrix_args}
    COMMENT "Failing closed if required MinGW/MSVC P0 evidence is incomplete"
    VERBATIM)
endif()

if(TARGET psp-cpu-executor)
  add_executable(psp-cache-scheduler-barrier-test
    src/scheduler_barrier_test.cpp)
  target_link_libraries(psp-cache-scheduler-barrier-test PRIVATE
    psp-cache-crucible
    psp-cpu-executor
    psprecomp::warnings)
  target_compile_features(psp-cache-scheduler-barrier-test PRIVATE cxx_std_17)
  add_test(NAME psp-cache-scheduler-barrier
    COMMAND psp-cache-scheduler-barrier-test)
endif()

if(TARGET psp-machine-memory)
  add_executable(psp-runtime-memory-differential-test
    src/runtime_memory_differential_test.cpp)
  target_link_libraries(psp-runtime-memory-differential-test PRIVATE
    psp-cache-crucible
    psp-machine-memory
    psprecomp::warnings)
  target_compile_features(psp-runtime-memory-differential-test PRIVATE
    cxx_std_17)
  add_test(NAME psp-runtime-memory-differential
    COMMAND psp-runtime-memory-differential-test)
endif()

if(TARGET psprecomp::machine-profile)
  add_executable(psp-cache-emitted-address-map-test
    src/emitted_address_map_test.cpp
    src/emitted_block_workloads.c)
  target_link_libraries(psp-cache-emitted-address-map-test PRIVATE
    psp-cache-crucible
    psprecomp::machine-profile
    psprecomp::warnings)
  target_compile_features(psp-cache-emitted-address-map-test PRIVATE cxx_std_17)
  add_test(NAME psp-cache-emitted-address-map
    COMMAND psp-cache-emitted-address-map-test)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-cache-crucible ROLE SHIPPING)
  psprecomp_register_target(psp-cache-crucible-tests ROLE SHIPPING)
  psprecomp_register_target(psp-cache-emitted-tests ROLE SHIPPING)
  psprecomp_register_target(psp-cache-emitted-c-smoke ROLE SHIPPING)
  psprecomp_register_target(psp-cache-crucible-bench ROLE SHIPPING)
  psprecomp_register_target(psp-cache-emitted-bench ROLE SHIPPING)
  psprecomp_register_target(psp-cache-emitted-block-workloads ROLE SHIPPING)
  psprecomp_register_target(psp-cache-block-lease-bench ROLE SHIPPING)
  if(TARGET psp-cache-scheduler-barrier-test)
    psprecomp_register_target(psp-cache-scheduler-barrier-test ROLE SHIPPING)
  endif()
  if(TARGET psp-runtime-memory-differential-test)
    psprecomp_register_target(psp-runtime-memory-differential-test ROLE SHIPPING)
  endif()
  if(TARGET psp-cache-emitted-address-map-test)
    psprecomp_register_target(psp-cache-emitted-address-map-test ROLE SHIPPING)
  endif()
endif()

include(CTest)
if(BUILD_TESTING)
  add_test(NAME psp-cache-crucible-directed-and-random
           COMMAND psp-cache-crucible-tests)
  add_test(NAME psp-cache-emitted-directed-and-random
           COMMAND psp-cache-emitted-tests)
  add_test(NAME psp-cache-emitted-c-abi-smoke
           COMMAND psp-cache-emitted-c-smoke)
  add_test(NAME psp-cache-evidence-matrix-contract
           COMMAND "${Python3_EXECUTABLE}" "${PSP_CRUCIBLE_EVIDENCE_RUNNER}"
                   --plan "${PSP_CRUCIBLE_EVIDENCE_PLAN}" --self-test)
  set_tests_properties(psp-cache-evidence-matrix-contract PROPERTIES
    LABELS "CI;P0;MATRIX")
  add_test(NAME psp-cache-evidence-matrix-active
           COMMAND "${Python3_EXECUTABLE}" "${PSP_CRUCIBLE_EVIDENCE_RUNNER}"
                   ${_psp_crucible_matrix_args})
  set_tests_properties(psp-cache-evidence-matrix-active PROPERTIES
    DISABLED TRUE
    LABELS "CI;P0;MATRIX;BENCHMARK;MANUAL"
    TIMEOUT 900)
endif()
