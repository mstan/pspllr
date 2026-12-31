# SPDX-License-Identifier: GPL-3.0-only
# Tests for the optional Visual Remix presentation adapter (docs/VISUAL_REMIX.md).
# A project of its own: the native player build has no compiler of its own, so
# the engine's CTest entry `pspllr-visual-remix` configures, builds and runs
# this. It can also be configured directly:
#   cmake -S tests/visual_remix -B <build dir> && cmake --build <build dir>
#   ctest --test-dir <build dir> --output-on-failure
cmake_minimum_required(VERSION 3.20)
project(pspllr_visual_remix_tests LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
include(CTest)
find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
find_package(Threads REQUIRED)

get_filename_component(PSPLLR_ENGINE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(PSPLLR_ENABLE_VISUAL_REMIX ON CACHE BOOL "The adapter under test" FORCE)
include("${PSPLLR_ENGINE_ROOT}/cmake/pspllr_visual_remix.cmake")
option(PSPLLR_REMIX_TEST_SANITIZE "Build these tests with the address sanitizer" OFF)

set(_adapter_root "${PSPLLR_ENGINE_ROOT}/tools/pspref/runtime")
set(_examples "${PSPLLR_REMIX_API_ROOT}/examples")

# The adapter with one implementation of the API linked, as the runtime does.
function(pspllr_remix_test_executable name)
  add_executable(${name} ${ARGN} "${_adapter_root}/Core/PspllrRemix.cpp")
  target_include_directories(${name} PRIVATE "${_adapter_root}" "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_definitions(${name} PRIVATE
    PSPLLR_ENABLE_VISUAL_REMIX=1 RRMX_TEST_EXAMPLES_DIR="${_examples}")
  if(MSVC)
    target_compile_options(${name} PRIVATE /W4)
    target_compile_definitions(${name} PRIVATE _CRT_SECURE_NO_WARNINGS)
  else()
    target_compile_options(${name} PRIVATE -Wall -Wextra)
  endif()
  if(PSPLLR_REMIX_TEST_SANITIZE)
    target_compile_options(${name} PRIVATE -fsanitize=address -fno-omit-frame-pointer)
    target_link_options(${name} PRIVATE -fsanitize=address)
  endif()
endfunction()

# Recording core defined by the test: exactly what the adapter submits.
pspllr_remix_test_executable(visual_remix_capture_test remix_capture_test.cpp)
target_link_libraries(visual_remix_capture_test PRIVATE recomp-remix-api::headers Threads::Threads)
add_test(NAME visual_remix_capture_test COMMAND visual_remix_capture_test)

# The default link of a build with the option on.
pspllr_remix_test_executable(visual_remix_stub_test remix_adapter_test.cpp)
target_compile_definitions(visual_remix_stub_test PRIVATE RRMX_TEST_CORE=0 RRMX_TEST_CORE_NAME="stub")
target_link_libraries(visual_remix_stub_test PRIVATE recomp-remix-api::stub)
add_test(NAME visual_remix_stub_test COMMAND visual_remix_stub_test)

# The public sample core and the public packs.
pspllr_remix_test_executable(visual_remix_sample_test remix_adapter_test.cpp)
target_compile_definitions(visual_remix_sample_test PRIVATE RRMX_TEST_CORE=1 RRMX_TEST_CORE_NAME="sample")
target_link_libraries(visual_remix_sample_test PRIVATE recomp-remix-api::sample_core)
add_test(NAME visual_remix_sample_test COMMAND visual_remix_sample_test)

# The route through the launcher's plan runtime, package on disk to picture.
pspllr_remix_test_executable(visual_remix_route_driver remix_route_driver.cpp)
target_link_libraries(visual_remix_route_driver PRIVATE recomp-remix-api::sample_core)
add_test(NAME visual_remix_plans_test
  COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/remix_plans_test.py"
    "$<TARGET_FILE:visual_remix_route_driver>" "${_examples}")

# Whatever the build selected (pspllr_remix_impl), when that is a core from
# RECOMP_REMIX_CORE_DIR.
if(RECOMP_REMIX_CORE_DIR)
  pspllr_remix_test_executable(visual_remix_core_test remix_adapter_test.cpp)
  target_compile_definitions(visual_remix_core_test PRIVATE RRMX_TEST_CORE=2 RRMX_TEST_CORE_NAME="core")
  target_link_libraries(visual_remix_core_test PRIVATE pspllr_remix_impl)
  add_test(NAME visual_remix_core_test COMMAND visual_remix_core_test)
endif()
