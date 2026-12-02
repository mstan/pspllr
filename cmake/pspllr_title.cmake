# SPDX-License-Identifier: MIT
# A title declares its manifest; all build mechanism lives in the engine.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
  message(FATAL_ERROR "Use a separate build directory")
endif()
find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
get_filename_component(PSPLLR_ENGINE_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(PSPLLR_BUILD_CACHE "$ENV{PSPLLR_BUILD_CACHE}" CACHE PATH "Shared PSP engine build cache")
set(_pspllr_cache_arguments)
if(PSPLLR_BUILD_CACHE)
  list(APPEND _pspllr_cache_arguments --cache "${PSPLLR_BUILD_CACHE}")
endif()
set(PSPLLR_BUILD native CACHE STRING "native, lle, or qa-stop-on-miss")
set_property(CACHE PSPLLR_BUILD PROPERTY STRINGS native lle qa-stop-on-miss)
set(PSPLLR_PROFILE quick CACHE STRING "quick iteration or optimized release")
set_property(CACHE PSPLLR_PROFILE PROPERTY STRINGS quick release)
set(PSPLLR_IMAGE "$ENV{PSPLLR_IMAGE}" CACHE FILEPATH "Original read-only game image")
set(PSPLLR_PACKAGE "" CACHE FILEPATH "Optional optimized player archive")
if(PSPLLR_IMAGE)
  list(APPEND _pspllr_cache_arguments --image "${PSPLLR_IMAGE}")
endif()
if(PSPLLR_PACKAGE)
  list(APPEND _pspllr_cache_arguments --package "${PSPLLR_PACKAGE}")
endif()
include("${PSPLLR_ENGINE_ROOT}/cmake/psprecomp_target_roles.cmake")
include("${PSPLLR_ENGINE_ROOT}/cmake/psprecomp_policy_gates.cmake")
psprecomp_add_policy_gates(ROOT "${PSPLLR_ENGINE_ROOT}")
psprecomp_add_generated_target(pspllr-title SHIPPING ALL
  COMMAND "${Python3_EXECUTABLE}" "${PSPLLR_ENGINE_ROOT}/tools/pspref/native_build.py"
    --title "${CMAKE_SOURCE_DIR}/game.toml"
    ${_pspllr_cache_arguments} --output "${CMAKE_BINARY_DIR}/app" --build "${PSPLLR_BUILD}" --profile "${PSPLLR_PROFILE}"
  USES_TERMINAL VERBATIM)
