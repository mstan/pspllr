cmake_minimum_required(VERSION 3.20)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(psprecomp_cache_crucible LANGUAGES C CXX)
endif()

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

add_executable(psp-cache-block-lease-bench
  src/emitted_block_benchmark.cpp
  src/emitted_block_workloads.c)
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
endif()
