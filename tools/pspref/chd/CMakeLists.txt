# The CHD reader of pspllr_image.py, a small program of its own: the build needs it before there is a runtime.
# libchdr (BSD-3-Clause) and its zlib, LZMA and zstd come from the pinned donor source, as in the runtime itself.
cmake_minimum_required(VERSION 3.24)
project(pspllr_chd C)
set(PSPLLR_LIBCHDR "" CACHE PATH "ext/libchdr of the exported donor source")
set(BUILD_SHARED_LIBS OFF)
add_subdirectory("${PSPLLR_LIBCHDR}" libchdr EXCLUDE_FROM_ALL)
add_executable(pspllr-chd pspllr_chd.c)
target_link_libraries(pspllr-chd PRIVATE chdr-static)
if(MINGW)
  target_link_options(pspllr-chd PRIVATE -static)
endif()
