cmake_minimum_required(VERSION 3.24)

project(psprecomp-native-video LANGUAGES CXX)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(NATIVE_VIDEO_FFMPEG_PREFIX "" CACHE PATH
    "FFmpeg 9.x prefix containing the LGPL-only avcodec and avutil libraries")
if(NATIVE_VIDEO_FFMPEG_PREFIX STREQUAL "")
  message(FATAL_ERROR
    "Set NATIVE_VIDEO_FFMPEG_PREFIX to the audited LGPL-only FFmpeg prefix")
endif()

find_path(NATIVE_VIDEO_FFMPEG_INCLUDE_DIR libavcodec/avcodec.h
  PATHS "${NATIVE_VIDEO_FFMPEG_PREFIX}/include" NO_DEFAULT_PATH REQUIRED)
find_library(NATIVE_VIDEO_AVCODEC_LIBRARY avcodec
  PATHS "${NATIVE_VIDEO_FFMPEG_PREFIX}/lib" NO_DEFAULT_PATH REQUIRED)
find_library(NATIVE_VIDEO_AVUTIL_LIBRARY avutil
  PATHS "${NATIVE_VIDEO_FFMPEG_PREFIX}/lib" NO_DEFAULT_PATH REQUIRED)
find_package(Threads REQUIRED)

add_library(psprecomp_native_video STATIC h264_decoder.cpp)
target_include_directories(psprecomp_native_video PUBLIC
  "${CMAKE_CURRENT_LIST_DIR}"
  "${NATIVE_VIDEO_FFMPEG_INCLUDE_DIR}")
target_compile_features(psprecomp_native_video PUBLIC cxx_std_17)
target_link_libraries(psprecomp_native_video PUBLIC
  "${NATIVE_VIDEO_AVCODEC_LIBRARY}"
  "${NATIVE_VIDEO_AVUTIL_LIBRARY}"
  Threads::Threads)
if(UNIX AND NOT APPLE)
  target_link_libraries(psprecomp_native_video PUBLIC m ${CMAKE_DL_LIBS})
  find_library(NATIVE_VIDEO_ATOMIC_LIBRARY atomic)
  if(NATIVE_VIDEO_ATOMIC_LIBRARY)
    target_link_libraries(psprecomp_native_video PUBLIC
      "${NATIVE_VIDEO_ATOMIC_LIBRARY}")
  endif()
endif()

if(MSVC)
  target_compile_options(psprecomp_native_video PRIVATE /W4 /permissive-)
else()
  target_compile_options(psprecomp_native_video PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

option(NATIVE_VIDEO_BUILD_SMOKE "Build the private PES smoke driver" ON)
if(NATIVE_VIDEO_BUILD_SMOKE)
  add_executable(psprecomp_native_video_smoke
    "${CMAKE_CURRENT_LIST_DIR}/../../../tools/native_video/smoke_driver.cpp")
  target_link_libraries(psprecomp_native_video_smoke PRIVATE
    psprecomp_native_video)
  target_compile_features(psprecomp_native_video_smoke PRIVATE cxx_std_17)

  add_executable(psprecomp_native_video_license_test
    "${CMAKE_CURRENT_LIST_DIR}/../../../tools/native_video/license_check.cpp")
  target_link_libraries(psprecomp_native_video_license_test PRIVATE
    psprecomp_native_video)
  target_compile_features(psprecomp_native_video_license_test PRIVATE cxx_std_17)
endif()
