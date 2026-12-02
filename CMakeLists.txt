cmake_minimum_required(VERSION 3.20)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
  message(FATAL_ERROR
    "In-source builds are forbidden. Configure with -S <source> -B <separate-build-dir>.")
endif()

set(PSPLLR_BUILD "native" CACHE STRING "native, lle, or qa-stop-on-miss")
set_property(CACHE PSPLLR_BUILD PROPERTY STRINGS native lle qa-stop-on-miss)
if(NOT PSPLLR_BUILD STREQUAL "lle")
  if(NOT PSPLLR_BUILD STREQUAL "native" AND NOT PSPLLR_BUILD STREQUAL "qa-stop-on-miss")
    message(FATAL_ERROR "Unknown PSPLLR_BUILD selection")
  endif()
  project(PSPLLR LANGUAGES NONE)
  find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
  set(PSPLLR_BUILD_CACHE "$ENV{PSPLLR_BUILD_CACHE}" CACHE PATH "Shared PSP engine cache")
  set(PSPLLR_PROFILE quick CACHE STRING "quick iteration or optimized release")
  set_property(CACHE PSPLLR_PROFILE PROPERTY STRINGS quick release)
  set(PSPLLR_NAND "$ENV{PSPLLR_NAND}" CACHE PATH "Original read-only PSP firmware directory")
  set(PSPLLR_PACKAGE "" CACHE FILEPATH "Optional optimized player archive")
  set(_pspllr_cache_arguments)
  if(PSPLLR_BUILD_CACHE)
    list(APPEND _pspllr_cache_arguments --cache "${PSPLLR_BUILD_CACHE}")
  endif()
  if(PSPLLR_NAND)
    list(APPEND _pspllr_cache_arguments --nand "${PSPLLR_NAND}")
  endif()
  if(PSPLLR_PACKAGE)
    list(APPEND _pspllr_cache_arguments --package "${PSPLLR_PACKAGE}")
  endif()
  include("${CMAKE_SOURCE_DIR}/cmake/psprecomp_target_roles.cmake")
  include("${CMAKE_SOURCE_DIR}/cmake/psprecomp_policy_gates.cmake")
  psprecomp_add_policy_gates()
  psprecomp_add_generated_target(pspllr-player SHIPPING ALL
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/pspref/native_build.py"
      ${_pspllr_cache_arguments} --output "${CMAKE_BINARY_DIR}/app" --build "${PSPLLR_BUILD}" --profile "${PSPLLR_PROFILE}"
    USES_TERMINAL VERBATIM)
  return()
endif()

project(psprecomp
  VERSION 0.0.1
  DESCRIPTION "Faithful PSP Allegrex static recompiler and LLE runtime"
  LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

option(PSPRECOMP_FOUNDATION_ONLY
  "Configure the policy/docs/P0 scaffold without requiring M0 runtime/recompiler targets"
  ON)
if(PSPRECOMP_FOUNDATION_ONLY)
  set(_psprecomp_component_default OFF)
else()
  set(_psprecomp_component_default ON)
endif()
option(PSPRECOMP_BUILD_RECOMPILER
  "Build the required psprecomp-fw and psprecomp-game targets"
  ${_psprecomp_component_default})
option(PSPRECOMP_BUILD_RUNTIME
  "Build the required psp-runtime target"
  ${_psprecomp_component_default})
option(PSPRECOMP_BUILD_CRUCIBLE "Build the P0 cache-coherency crucible" ON)
option(PSPRECOMP_BUILD_M0_SPEC
  "Build the game-agnostic M0 executable-specification components"
  ON)

if(NOT PSPRECOMP_FOUNDATION_ONLY)
  if(NOT PSPRECOMP_BUILD_RECOMPILER OR NOT PSPRECOMP_BUILD_RUNTIME)
    message(FATAL_ERROR
      "Full mode requires PSPRECOMP_BUILD_RECOMPILER=ON and "
      "PSPRECOMP_BUILD_RUNTIME=ON; cached or explicit OFF values are forbidden")
  endif()
endif()

include(psprecomp_warnings)
include(psprecomp_target_roles)
include(psprecomp_policy_gates)
include(CTest)
find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)

psprecomp_add_policy_gates()
psprecomp_register_target(psprecomp_warnings ROLE SHIPPING)

set(_psprecomp_recompiler_status "NOT_PRESENT")
set(_psprecomp_runtime_status "NOT_PRESENT")
set(_psprecomp_m0_status "NOT_PRESENT")

if(PSPRECOMP_BUILD_M0_SPEC)
  foreach(_component IN ITEMS
      runtime/src/machine
      recompiler/isa
      recompiler/c_emitter
      runtime/src/cpu
      runtime/src/dispatch
      runtime/src/crypto
      runtime/src/memory
      runtime/src/devices
      runtime/src/cosim
      runtime/src/display
      runtime/src/runtime
      tools/baremetal
      recompiler/discovery
      tools/census
      runtime/src/loadcore
      runtime/src/corpus
      tools/fixture_measure)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_component}/CMakeLists.txt")
      message(FATAL_ERROR
        "M0 executable specification requested, but ${_component}/CMakeLists.txt is absent")
    endif()
    add_subdirectory("${_component}")
  endforeach()
  set(_psprecomp_m0_status "PRESENT")
  add_subdirectory(runtime/src/native_services)
endif()

if(PSPRECOMP_BUILD_RECOMPILER AND NOT PSPRECOMP_FOUNDATION_ONLY)
  if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/recompiler/CMakeLists.txt")
    message(FATAL_ERROR
      "Full mode requested the recompiler, but recompiler/CMakeLists.txt is not present")
  endif()
  add_subdirectory(recompiler)
  foreach(_target IN ITEMS psprecomp-fw psprecomp-game)
    if(NOT TARGET "${_target}")
      message(FATAL_ERROR "Recompiler did not define required target ${_target}")
    endif()
  endforeach()
  set(_psprecomp_recompiler_status "PRESENT")
endif()

if(PSPRECOMP_BUILD_RUNTIME)
  if(NOT PSPRECOMP_BUILD_M0_SPEC)
    message(FATAL_ERROR
      "psp-runtime requires PSPRECOMP_BUILD_M0_SPEC=ON because it links the "
      "interpreter-first M0 machine components")
  endif()
  if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/runtime/CMakeLists.txt")
    message(FATAL_ERROR
      "Runtime requested, but runtime/CMakeLists.txt is not present")
  endif()
  add_subdirectory(runtime)
  if(NOT TARGET psp-runtime)
    message(FATAL_ERROR "Runtime did not define required target psp-runtime")
  endif()
  set(_psprecomp_runtime_status "PRESENT")
endif()

if(PSPRECOMP_BUILD_CRUCIBLE AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/crucible/CMakeLists.txt")
  add_subdirectory(tools/crucible)
endif()

if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

psprecomp_finalize_target_policy()

message(STATUS
  "psprecomp ${PROJECT_VERSION}: foundation_only=${PSPRECOMP_FOUNDATION_ONLY}, "
  "recompiler=${_psprecomp_recompiler_status}, runtime=${_psprecomp_runtime_status}, "
  "m0_spec=${_psprecomp_m0_status}, crucible_requested=${PSPRECOMP_BUILD_CRUCIBLE}")
