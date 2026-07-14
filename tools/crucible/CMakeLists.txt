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

add_executable(psp-cache-emitted-tests src/emitted_tests.cpp)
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

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-cache-crucible ROLE SHIPPING)
  psprecomp_register_target(psp-cache-crucible-tests ROLE SHIPPING)
  psprecomp_register_target(psp-cache-emitted-tests ROLE SHIPPING)
  psprecomp_register_target(psp-cache-emitted-c-smoke ROLE SHIPPING)
  psprecomp_register_target(psp-cache-crucible-bench ROLE SHIPPING)
  psprecomp_register_target(psp-cache-emitted-bench ROLE SHIPPING)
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
