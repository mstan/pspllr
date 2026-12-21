cmake_minimum_required(VERSION 3.24)
project(pspllr_launcher VERSION 0.2.0 LANGUAGES C CXX)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(PSPLLR_UI_SOURCE "" CACHE PATH "Pinned PSP-profile recomp-ui prepared by pspllr_launcher.py")
if(NOT EXISTS "${PSPLLR_UI_SOURCE}/pspllr-ui.json")
  message(FATAL_ERROR "Run pspllr_launcher.py prepare with the pinned recomp-ui source first")
endif()
find_package(Python3 COMPONENTS Interpreter REQUIRED)
get_filename_component(PSPLLR_DEFAULT_ENGINE "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(PSPLLR_ENGINE_ROOT "${PSPLLR_DEFAULT_ENGINE}" CACHE PATH "Engine providing the verified launcher adapter")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${PSPLLR_ENGINE_ROOT}/tools/pspref/pspllr_launcher.py"
  verify --output "${PSPLLR_UI_SOURCE}" COMMAND_ERROR_IS_FATAL ANY OUTPUT_QUIET)
find_package(SDL2 CONFIG REQUIRED)
set(PSPLLR_MOD_HASH_ROOT "${PSPLLR_ENGINE_ROOT}/external/recomp-mod-core")
include("${PSPLLR_MOD_HASH_ROOT}/cmake/RecompModHash.cmake")
set(RECOMP_UI_ENABLE_MODS ON CACHE BOOL "PSPLLR typed mod provider" FORCE)
set(RECOMP_UI_SDL3 OFF CACHE BOOL "Pinned shared SDL2 launcher" FORCE)
# A reconfigured build directory must follow the newly verified export rather
# than retain recomp-ui's cached path to a previous prepared source tree.
set(RECOMP_UI_ROOT "${PSPLLR_UI_SOURCE}" CACHE PATH "Verified PSP recomp-ui export" FORCE)
include("${PSPLLR_UI_SOURCE}/recomp_ui.cmake")
# UMD reads use only the MIT compressed/plain ISO reader of the pinned image core.
set(PSPLLR_IMAGE_CORE "${PSPLLR_ENGINE_ROOT}/external/recomp-image-core")
add_executable(pspllr_launcher launcher.cpp "${PSPLLR_IMAGE_CORE}/src/compressed_iso.cpp")
target_include_directories(pspllr_launcher PRIVATE "${PSPLLR_IMAGE_CORE}/include")
if(WIN32)
  if(PSPLLR_ICON_RC)
    target_sources(pspllr_launcher PRIVATE "${PSPLLR_ICON_RC}")
  endif()
  # recomp-ui defines SDL_MAIN_HANDLED. Keep that real main entry while using
  # the GUI subsystem so opening the menu does not create a console window.
  set_target_properties(pspllr_launcher PROPERTIES WIN32_EXECUTABLE TRUE)
  if(MINGW)
    target_link_options(pspllr_launcher PRIVATE -Wl,-e,mainCRTStartup)
  elseif(MSVC)
    target_link_options(pspllr_launcher PRIVATE /ENTRY:mainCRTStartup)
  endif()
endif()
target_include_directories(pspllr_launcher PRIVATE "${PSPLLR_UI_SOURCE}/src/common" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(pspllr_launcher PRIVATE SDL2::SDL2 recomp-mod-core::hash)
add_custom_command(TARGET pspllr_launcher POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:pspllr_launcher>/third_party/recomp-mod-core"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PSPLLR_MOD_HASH_ROOT}/LICENSE"
    "$<TARGET_FILE_DIR:pspllr_launcher>/third_party/recomp-mod-core/LICENSE"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:pspllr_launcher>/third_party/recomp-image-core"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PSPLLR_IMAGE_CORE}/LICENSES/MATTHEW-STANLEY-MIT.txt"
    "${PSPLLR_IMAGE_CORE}/LICENSE-SCOPE.md" "$<TARGET_FILE_DIR:pspllr_launcher>/third_party/recomp-image-core")
if(MINGW)
  target_link_options(pspllr_launcher PRIVATE -static-libgcc -static-libstdc++)
endif()
if(WIN32 AND MINGW)
  # The supported MinGW build still imports winpthread despite the static
  # GCC/C++ flags. Stage the selected toolchain's DLL, not a PATH lookup at run.
  get_filename_component(PSPLLR_MINGW_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)
  get_filename_component(PSPLLR_MINGW_PREFIX "${PSPLLR_MINGW_BIN}/.." ABSOLUTE)
  find_file(PSPLLR_WINPTHREAD_DLL NAMES libwinpthread-1.dll
    PATHS "${PSPLLR_MINGW_BIN}" NO_DEFAULT_PATH REQUIRED)
  find_path(PSPLLR_MINGW_LICENSE_ROOT NAMES libwinpthread/COPYING
    PATHS "${PSPLLR_MINGW_PREFIX}/share/licenses" NO_DEFAULT_PATH REQUIRED)
  add_custom_command(TARGET pspllr_launcher POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${PSPLLR_WINPTHREAD_DLL}" "$<TARGET_FILE_DIR:pspllr_launcher>")
  foreach(NOTICE libwinpthread/COPYING winpthreads/COPYING
      gcc-libs/COPYING.RUNTIME gcc-libs/COPYING3 gcc-libs/COPYING.LIB gcc-libs/README)
    if(NOT EXISTS "${PSPLLR_MINGW_LICENSE_ROOT}/${NOTICE}")
      message(FATAL_ERROR "Missing selected MinGW runtime notice: ${PSPLLR_MINGW_LICENSE_ROOT}/${NOTICE}")
    endif()
    get_filename_component(NOTICE_DIR "${NOTICE}" DIRECTORY)
    add_custom_command(TARGET pspllr_launcher POST_BUILD COMMAND "${CMAKE_COMMAND}" -E make_directory
      "$<TARGET_FILE_DIR:pspllr_launcher>/third_party/mingw/${NOTICE_DIR}"
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PSPLLR_MINGW_LICENSE_ROOT}/${NOTICE}"
      "$<TARGET_FILE_DIR:pspllr_launcher>/third_party/mingw/${NOTICE}")
  endforeach()
endif()
recomp_target_launcher_ui(pspllr_launcher CONSOLE psp)
if(WIN32)
  get_target_property(SDL_KIND SDL2::SDL2 TYPE)
  if(SDL_KIND STREQUAL "SHARED_LIBRARY")
    add_custom_command(TARGET pspllr_launcher POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:SDL2::SDL2>" "$<TARGET_FILE_DIR:pspllr_launcher>")
  endif()
endif()
set(UI_NOTICES LICENSE src/third_party/imgui/LICENSE.txt src/third_party/stb_image.h
    src/third_party/stb_image_write.h src/third_party/tinyfiledialogs.c
    assets/common/fonts/NOTICE.md assets/common/img/NOTICE.md pspllr-ui.json)
file(GLOB_RECURSE FONT_LICENSES RELATIVE "${PSPLLR_UI_SOURCE}"
    "${PSPLLR_UI_SOURCE}/assets/*LICENSE*" "${PSPLLR_UI_SOURCE}/assets/*OFL*")
list(APPEND UI_NOTICES ${FONT_LICENSES})
foreach(NOTICE IN LISTS UI_NOTICES)
  get_filename_component(NOTICE_DIR "${NOTICE}" DIRECTORY)
  add_custom_command(TARGET pspllr_launcher POST_BUILD COMMAND "${CMAKE_COMMAND}" -E make_directory
    "$<TARGET_FILE_DIR:pspllr_launcher>/third_party/recomp-ui/${NOTICE_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PSPLLR_UI_SOURCE}/${NOTICE}"
    "$<TARGET_FILE_DIR:pspllr_launcher>/third_party/recomp-ui/${NOTICE}")
endforeach()
foreach(SDL_LICENSE "${SDL2_DIR}/../LICENSE.txt" "${SDL2_DIR}/../../../share/licenses/SDL2/LICENSE.txt")
  if(EXISTS "${SDL_LICENSE}")
    add_custom_command(TARGET pspllr_launcher POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${SDL_LICENSE}" "$<TARGET_FILE_DIR:pspllr_launcher>/SDL2-LICENSE.txt")
  endif()
endforeach()
add_custom_command(TARGET pspllr_launcher POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
  "${CMAKE_CURRENT_SOURCE_DIR}/NOTICE.md" "$<TARGET_FILE_DIR:pspllr_launcher>/PSPLLR-LAUNCHER-NOTICE.md")
