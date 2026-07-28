if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.24)
  project(psprecomp_baremetal_loader LANGUAGES CXX)
  enable_testing()
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(_psprecomp_baremetal_standalone TRUE)
  if(NOT TARGET psprecomp::warnings)
    add_library(psprecomp-baremetal-standalone-warnings INTERFACE)
    add_library(psprecomp::warnings ALIAS
      psprecomp-baremetal-standalone-warnings)
    if(MSVC)
      target_compile_options(psprecomp-baremetal-standalone-warnings
        INTERFACE /W4 /WX /permissive-)
    else()
      target_compile_options(psprecomp-baremetal-standalone-warnings
        INTERFACE -Wall -Wextra -Wpedantic -Werror)
    endif()
  endif()
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/crypto"
                   "${CMAKE_CURRENT_BINARY_DIR}/crypto")
else()
  set(_psprecomp_baremetal_standalone FALSE)
endif()

add_library(psprecomp-prx-loader STATIC
  prx_loader.cpp
  prx_linker.cpp
  prx_registry.cpp)
add_library(psprecomp::prx-loader ALIAS psprecomp-prx-loader)
target_include_directories(psprecomp-prx-loader PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psprecomp-prx-loader PUBLIC cxx_std_17)

if(TARGET psprecomp::warnings)
  target_link_libraries(psprecomp-prx-loader PRIVATE psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psprecomp-prx-loader PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(psprecomp-prx-loader PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-prx-loader ROLE SHIPPING)
endif()

add_library(psprecomp-prx-image-identity STATIC
  prx_image_identity.cpp)
add_library(psprecomp::prx-image-identity ALIAS
  psprecomp-prx-image-identity)
target_include_directories(psprecomp-prx-image-identity PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psprecomp-prx-image-identity PUBLIC cxx_std_17)
target_link_libraries(psprecomp-prx-image-identity PUBLIC
  psprecomp::prx-loader
  psprecomp::sha256)

if(TARGET psprecomp::warnings)
  target_link_libraries(psprecomp-prx-image-identity PRIVATE
    psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psprecomp-prx-image-identity PRIVATE
    /W4 /WX /permissive-)
else()
  target_compile_options(psprecomp-prx-image-identity PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-prx-image-identity ROLE SHIPPING)
endif()

if(_psprecomp_baremetal_standalone)
  add_executable(psprecomp-prx-loader-test
    "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/m0/prx_loader_test.cpp")
  target_link_libraries(psprecomp-prx-loader-test PRIVATE psprecomp-prx-loader)
  target_compile_definitions(psprecomp-prx-loader-test PRIVATE
    PSP_ICACHE_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/icache/icache.prx"
    PSP_ICACHE_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/icache/icache.expected"
    PSP_CPU_CORPUS="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu")
  set(PSPRECOMP_FIRMWARE_THREADMAN
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../dumps/firmware661/out/F0/kd/threadman.prx"
    CACHE FILEPATH "Optional decrypted threadman.prx used only as a loader test oracle")
  if(EXISTS "${PSPRECOMP_FIRMWARE_THREADMAN}")
    target_compile_definitions(psprecomp-prx-loader-test PRIVATE
      PSP_FIRMWARE_THREADMAN="${PSPRECOMP_FIRMWARE_THREADMAN}")
  endif()
  set(PSPRECOMP_FIRMWARE_FLASH0
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../dumps/firmware661/out/F0"
    CACHE PATH "Optional decrypted 6.61 Flash0 used only as a loader test corpus")
  if(IS_DIRECTORY "${PSPRECOMP_FIRMWARE_FLASH0}")
    target_compile_definitions(psprecomp-prx-loader-test PRIVATE
      PSP_FIRMWARE_FLASH0="${PSPRECOMP_FIRMWARE_FLASH0}")
  endif()
  set(PSPRECOMP_FIRMWARE_REBOOT_01G
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../dumps/firmware661/out/PSARDUMPER/reboot_01g.bin"
    CACHE FILEPATH "Optional decrypted reboot_01g.bin used only as a loader test oracle")
  if(EXISTS "${PSPRECOMP_FIRMWARE_REBOOT_01G}")
    target_compile_definitions(psprecomp-prx-loader-test PRIVATE
      PSP_FIRMWARE_REBOOT_01G="${PSPRECOMP_FIRMWARE_REBOOT_01G}")
  endif()
  target_compile_features(psprecomp-prx-loader-test PRIVATE cxx_std_17)

  if(MSVC)
    target_compile_options(psprecomp-prx-loader-test PRIVATE /W4 /WX /permissive-)
  else()
    target_compile_options(psprecomp-prx-loader-test PRIVATE
      -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
  endif()

  add_test(NAME psprecomp-prx-loader COMMAND psprecomp-prx-loader-test)
  add_test(
    NAME psprecomp-corpus-discovery
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/m0/corpus_discovery_test.py")
endif()
