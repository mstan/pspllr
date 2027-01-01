# Loaded through CMAKE_PROJECT_PPSSPP_INCLUDE in an exported PSPLLR runtime.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch" AND NOT NINTENDO_SWITCH)
    message(FATAL_ERROR "Select devkitPro's Switch toolchain")
endif()
foreach(required PSPLLR_PLATFORM_ROOT PSPLLR_SWITCH_TITLE PSPLLR_SWITCH_VERSION)
    if(NOT ${required})
        message(FATAL_ERROR "Missing ${required}")
    endif()
endforeach()
set(CMAKE_DL_LIBS "")
add_library(OSDependent STATIC "${CMAKE_SOURCE_DIR}/ext/glslang/glslang/OSDependent/Unix/ossource.cpp")
target_link_libraries(OSDependent PRIVATE pthread)
add_subdirectory("${PSPLLR_PLATFORM_ROOT}" "${CMAKE_BINARY_DIR}/platform")
set(RECOMP_UI_ROOT "${PSPLLR_UI_SOURCE}" CACHE PATH "" FORCE)
include("${RECOMP_UI_ROOT}/recomp_ui.cmake")
function(pspllr_switch_host)
    target_sources(aemu_postoffice_client PRIVATE
        "${CMAKE_SOURCE_DIR}/ext/aemu_postoffice/client/sock_impl_linux.c")
    target_sources(PPSSPPHeadless PRIVATE headless/SwitchHost.cpp
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/gl.c")
    set_property(SOURCE "${RECOMP_UI_ROOT}/src/common/launcher_cover.c"
        APPEND PROPERTY COMPILE_OPTIONS "-include;${CMAKE_CURRENT_FUNCTION_LIST_DIR}/cover.h")
    target_link_libraries(PPSSPPHeadless recomp::platform)
    foreach(lib glew Common Core GPU PPSSPPHeadless)
        target_compile_definitions(${lib} PRIVATE GLEW_NO_GLU GLEW_EGL)
    endforeach()
    set_property(SOURCE "${CMAKE_SOURCE_DIR}/ext/recomp-persistence-core/src/atomic_file.c"
        TARGET_DIRECTORY Common APPEND PROPERTY COMPILE_DEFINITIONS SSIZE_MAX=__PTRDIFF_MAX__)
    set(RECOMP_UI_ROOT "${PSPLLR_UI_SOURCE}" CACHE PATH "" FORCE)
    set(CMAKE_FIND_PACKAGE_PREFER_CONFIG ON)
    find_package(SDL2 CONFIG REQUIRED)
    find_package(OpenGL CONFIG REQUIRED)

    set(adapter "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../psp_launcher")
    add_library(pspllr_switch_launcher STATIC "${adapter}/launcher.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/picker.c"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/touch.cpp")
    target_include_directories(pspllr_switch_launcher PRIVATE
        "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/ext/recomp-mod-core/include"
        "${RECOMP_UI_ROOT}/src/common" "${adapter}")
    target_link_libraries(pspllr_switch_launcher PRIVATE recomp::platform SDL2::SDL2 glad)
    recomp_target_launcher_ui(pspllr_switch_launcher CONSOLE psp)
    get_target_property(sources pspllr_switch_launcher SOURCES)
    list(FILTER sources EXCLUDE REGEX "/(launcher_files|tinyfiledialogs)[.]c$")
    set_property(TARGET pspllr_switch_launcher PROPERTY SOURCES "${sources}")
    target_compile_definitions(pspllr_switch_launcher PRIVATE IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS)
    set_property(SOURCE "${RECOMP_UI_ROOT}/src/third_party/imgui/backends/imgui_impl_opengl3.cpp"
        APPEND PROPERTY COMPILE_OPTIONS "-DIMGUI_IMPL_OPENGL_LOADER_CUSTOM;-include;glad/glad.h")
    foreach(src common/launcher_gl.c common/launcher_debug.c common/backends/imgui/launcher_imgui.cpp)
        set_property(SOURCE "${RECOMP_UI_ROOT}/src/${src}" APPEND PROPERTY COMPILE_OPTIONS "-include;glad/glad.h")
    endforeach()
    # Route only the UI event loop through the touch adapter. The SDL
    # backend itself and the PSP gameplay input loop keep their normal APIs.
    set_property(SOURCE "${RECOMP_UI_ROOT}/src/common/backends/imgui/launcher_imgui.cpp"
        APPEND PROPERTY COMPILE_DEFINITIONS ImGui_ImplSDL2_ProcessEvent=PspllrSwitchUIEvent)
    target_link_libraries(PPSSPPHeadless pspllr_switch_launcher)
    target_link_options(PPSSPPHeadless PRIVATE "-Wl,--wrap=SDL_GL_CreateContext")
    recomp_switch_nro(PPSSPPHeadless "${PSPLLR_SWITCH_TITLE}" "PSPLLR" "${PSPLLR_SWITCH_VERSION}")
endfunction()
cmake_language(DEFER CALL pspllr_switch_host)
