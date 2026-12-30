# SPDX-License-Identifier: GPL-3.0-only
include_guard(GLOBAL)
# Optional Visual Remix presentation adapter (recomp-remix-api).
#
# Off by default. A build without this option contains none of the adapter,
# needs no extra submodule and behaves exactly as before. With it, the adapter
# stays inert until the player enables a data-only plan package that names the
# trusted hook "pspllr.visual_remix". See docs/VISUAL_REMIX.md.
#
# Defines the interface target pspllr_remix_impl: the API headers plus the one
# implementation chosen here at configure time. Nothing is loaded at run time.
option(PSPLLR_ENABLE_VISUAL_REMIX
  "Build the optional Visual Remix presentation adapter" OFF)
set(RECOMP_REMIX_CORE_DIR "" CACHE PATH
  "Optional path to a separately distributed recomp-remix-core checkout (empty links the public stub)")
option(PSPLLR_REMIX_USE_SAMPLE_CORE
  "Link the small public recomp-remix-api sample core instead of the stub (public tests only)" OFF)

if(NOT PSPLLR_ENABLE_VISUAL_REMIX)
  return()
endif()

# Not a required shared core: only this option reads the submodule. The player
# build points PSPLLR_REMIX_API_ROOT at its exported copy of the same files.
if(NOT PSPLLR_REMIX_API_ROOT)
  set(PSPLLR_REMIX_API_ROOT "${CMAKE_CURRENT_LIST_DIR}/../external/recomp-remix-api")
endif()
get_filename_component(PSPLLR_REMIX_API_ROOT "${PSPLLR_REMIX_API_ROOT}" ABSOLUTE)

# The API project's and a core's own tests stay out of this build.
macro(_pspllr_remix_add_subdirectory source binary)
  set(_pspllr_remix_had_testing FALSE)
  if(DEFINED BUILD_TESTING)
    set(_pspllr_remix_had_testing TRUE)
    set(_pspllr_remix_saved_testing "${BUILD_TESTING}")
  endif()
  set(BUILD_TESTING OFF)
  add_subdirectory("${source}" "${binary}" EXCLUDE_FROM_ALL)
  if(_pspllr_remix_had_testing)
    set(BUILD_TESTING "${_pspllr_remix_saved_testing}")
  else()
    unset(BUILD_TESTING)
  endif()
endmacro()

if(NOT TARGET recomp-remix-api::headers)
  if(NOT EXISTS "${PSPLLR_REMIX_API_ROOT}/CMakeLists.txt")
    message(FATAL_ERROR
      "Missing recomp-remix-api at '${PSPLLR_REMIX_API_ROOT}'. In the engine checkout run "
      "`git submodule update --init external/recomp-remix-api` and configure again.")
  endif()
  # The sample core is only compiled when a target links it.
  set(RECOMP_REMIX_API_BUILD_SAMPLE ON CACHE BOOL "" FORCE)
  _pspllr_remix_add_subdirectory("${PSPLLR_REMIX_API_ROOT}"
    "${CMAKE_BINARY_DIR}/pspllr-recomp-remix-api")
endif()

if(NOT TARGET pspllr_remix_impl)
  add_library(pspllr_remix_impl INTERFACE)
  if(RECOMP_REMIX_CORE_DIR)
    if(NOT EXISTS "${RECOMP_REMIX_CORE_DIR}/CMakeLists.txt")
      message(FATAL_ERROR
        "RECOMP_REMIX_CORE_DIR='${RECOMP_REMIX_CORE_DIR}' does not contain CMakeLists.txt")
    endif()
    if(NOT TARGET recomp-remix-core::core)
      # Player configuration only; the core's developer tooling stays out.
      set(RECOMP_REMIX_BUILD_PURPOSE "player" CACHE STRING "Build purpose" FORCE)
      set(RECOMP_REMIX_ENABLE_DEV_TOOLS OFF CACHE BOOL "" FORCE)
      _pspllr_remix_add_subdirectory("${RECOMP_REMIX_CORE_DIR}"
        "${CMAKE_BINARY_DIR}/pspllr-recomp-remix-core")
    endif()
    target_link_libraries(pspllr_remix_impl INTERFACE
      recomp-remix-api::headers recomp-remix-core::core)
    message(STATUS "pspllr: Visual Remix linked: recomp-remix-core (${RECOMP_REMIX_CORE_DIR})")
  elseif(PSPLLR_REMIX_USE_SAMPLE_CORE)
    target_link_libraries(pspllr_remix_impl INTERFACE recomp-remix-api::sample_core)
    message(STATUS "pspllr: Visual Remix linked: recomp-remix-api::sample_core")
  else()
    target_link_libraries(pspllr_remix_impl INTERFACE recomp-remix-api::stub)
    message(STATUS "pspllr: Visual Remix linked: recomp-remix-api::stub")
  endif()
endif()
