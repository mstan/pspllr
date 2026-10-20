cmake_minimum_required(VERSION 3.24)

project(psprecomp-native-audio LANGUAGES CXX)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
include(CTest)

# This is deliberately an external, private dependency.  No codec source or
# binary is copied into PSPRecomp.  The selected root must contain the pinned
# at3_decoders.h and an already-built unmodified LGPL at3_standalone library.
set(NATIVE_AUDIO_AT3_ROOT "" CACHE PATH
    "Private root containing at3_standalone headers and the LGPL library")
set(NATIVE_AUDIO_AT3_LIBRARY "" CACHE FILEPATH
    "Private full path to the unmodified LGPL ATRAC3+ library")
if(NATIVE_AUDIO_AT3_ROOT STREQUAL "" AND NATIVE_AUDIO_AT3_LIBRARY STREQUAL "")
  message(FATAL_ERROR
    "Set NATIVE_AUDIO_AT3_ROOT or NATIVE_AUDIO_AT3_LIBRARY to the audited private LGPL dependency")
endif()

if(NATIVE_AUDIO_AT3_ROOT STREQUAL "")
  get_filename_component(NATIVE_AUDIO_AT3_ROOT
    "${NATIVE_AUDIO_AT3_LIBRARY}" DIRECTORY)
endif()

find_path(NATIVE_AUDIO_AT3_INCLUDE_DIR at3_decoders.h
  PATHS
    "${NATIVE_AUDIO_AT3_ROOT}/at3_standalone"
    "${NATIVE_AUDIO_AT3_ROOT}/include"
  NO_DEFAULT_PATH REQUIRED)

if(NATIVE_AUDIO_AT3_LIBRARY STREQUAL "")
  foreach(_candidate
      "${NATIVE_AUDIO_AT3_ROOT}/build/libpspweb_at3.a"
      "${NATIVE_AUDIO_AT3_ROOT}/build/libat3_standalone.a"
      "${NATIVE_AUDIO_AT3_ROOT}/lib/libpspweb_at3.a"
      "${NATIVE_AUDIO_AT3_ROOT}/lib/libat3_standalone.a"
      "${NATIVE_AUDIO_AT3_ROOT}/build/pspweb_at3.lib"
      "${NATIVE_AUDIO_AT3_ROOT}/build/at3_standalone.lib")
    if(EXISTS "${_candidate}")
      set(NATIVE_AUDIO_AT3_LIBRARY "${_candidate}")
      break()
    endif()
  endforeach()
endif()
if(NATIVE_AUDIO_AT3_LIBRARY STREQUAL "")
  message(FATAL_ERROR
    "Could not find an explicit private pspweb_at3 or at3_standalone library under ${NATIVE_AUDIO_AT3_ROOT}")
endif()

add_library(psprecomp_native_audio STATIC native_audio.cpp)
target_include_directories(psprecomp_native_audio PUBLIC
  "${CMAKE_CURRENT_LIST_DIR}"
  "${NATIVE_AUDIO_AT3_INCLUDE_DIR}")
target_compile_features(psprecomp_native_audio PUBLIC cxx_std_17)
target_compile_options(psprecomp_native_audio PRIVATE
  $<$<CXX_COMPILER_ID:MSVC>:/W4;/permissive->
  $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-Wconversion;-Wshadow>)
target_link_libraries(psprecomp_native_audio PUBLIC "${NATIVE_AUDIO_AT3_LIBRARY}")
if(UNIX AND NOT APPLE)
  target_link_libraries(psprecomp_native_audio PUBLIC m ${CMAKE_DL_LIBS})
endif()

option(NATIVE_AUDIO_BUILD_FIXTURE_RUNNER
  "Build the private PMF fixture runner" ON)
if(NATIVE_AUDIO_BUILD_FIXTURE_RUNNER)
  add_executable(psprecomp_native_audio_fixture
    "${CMAKE_CURRENT_LIST_DIR}/../../../tools/native_audio/fixture_runner.cpp")
  target_compile_features(psprecomp_native_audio_fixture PRIVATE cxx_std_17)
  target_compile_options(psprecomp_native_audio_fixture PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4;/permissive->
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-Wconversion;-Wshadow>)
  target_link_libraries(psprecomp_native_audio_fixture PRIVATE
    psprecomp_native_audio)

  add_executable(psprecomp_native_audio_contract_test
    "${CMAKE_CURRENT_LIST_DIR}/../../../tools/native_audio/contract_test.cpp")
  target_compile_features(psprecomp_native_audio_contract_test PRIVATE cxx_std_17)
  target_compile_options(psprecomp_native_audio_contract_test PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4;/permissive->
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-Wconversion;-Wshadow>)
  target_link_libraries(psprecomp_native_audio_contract_test PRIVATE
    psprecomp_native_audio)
  if(BUILD_TESTING)
    add_test(NAME psprecomp_native_audio_contract
      COMMAND psprecomp_native_audio_contract_test)
  endif()
endif()
