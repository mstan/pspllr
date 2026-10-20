cmake_minimum_required(VERSION 3.24)

project(psprecomp-native-aot-bridge LANGUAGES CXX)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(PSPRECOMP_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." CACHE PATH
    "psprecomp source tree containing cpu and native-services sources")
set(PSPRECOMP_DONOR_SOURCE "" CACHE PATH
    "Pinned donor PSPRecomp source tree containing its public headers")
set(PSPRECOMP_GENERATED_DIR "" CACHE PATH
    "Directory produced by donor psp_recomp --auto")
set(PSPRECOMP_SMOKE_SOURCE "" CACHE FILEPATH
    "Generated-driver source; defaults to tools/native_aot/smoke_driver.cpp")

if(NOT EXISTS "${PSPRECOMP_DONOR_SOURCE}/include/psprecomp/allegrex_context.hpp")
  message(FATAL_ERROR "PSPRECOMP_DONOR_SOURCE must contain donor public headers")
endif()
if(NOT EXISTS "${PSPRECOMP_GENERATED_DIR}/generated_registry.cpp")
  message(FATAL_ERROR "PSPRECOMP_GENERATED_DIR must contain donor generated C++")
endif()
if(PSPRECOMP_SMOKE_SOURCE STREQUAL "")
  set(PSPRECOMP_SMOKE_SOURCE "${PSPRECOMP_ROOT}/tools/native_aot/smoke_driver.cpp")
endif()

# The donor ISA generator is used only to produce the header/library needed by
# the shared CpuState ABI.  The bridge never copies donor GuestMemory storage.
add_subdirectory("${PSPRECOMP_ROOT}/recompiler/isa"
                 "${CMAKE_CURRENT_BINARY_DIR}/psprecomp-isa")

add_library(psprecomp_native_services STATIC
  "${PSPRECOMP_ROOT}/runtime/src/native_services/native_services.cpp"
  "${PSPRECOMP_ROOT}/runtime/src/cpu/cpu_state.cpp")
target_include_directories(psprecomp_native_services PUBLIC
  "${PSPRECOMP_ROOT}/runtime/src"
  "${PSPRECOMP_ROOT}/runtime/src/native_services"
  "${CMAKE_CURRENT_BINARY_DIR}/psprecomp-isa/generated")
target_link_libraries(psprecomp_native_services PUBLIC psprecomp::allegrex_isa)
target_compile_features(psprecomp_native_services PUBLIC cxx_std_17)

add_executable(psprecomp_native_aot_smoke
  native_aot_memory.cpp
  "${PSPRECOMP_GENERATED_DIR}/generated_registry.cpp"
  "${PSPRECOMP_SMOKE_SOURCE}")
file(GLOB PSPRECOMP_GENERATED_UNITS CONFIGURE_DEPENDS
     "${PSPRECOMP_GENERATED_DIR}/generated_unit_*.cpp")
target_sources(psprecomp_native_aot_smoke PRIVATE ${PSPRECOMP_GENERATED_UNITS})
target_include_directories(psprecomp_native_aot_smoke PRIVATE
  "${CMAKE_CURRENT_LIST_DIR}/compat_include"
  "${CMAKE_CURRENT_LIST_DIR}"
  "${PSPRECOMP_GENERATED_DIR}"
  "${PSPRECOMP_DONOR_SOURCE}/include"
  "${PSPRECOMP_ROOT}/runtime/src"
  "${PSPRECOMP_ROOT}/runtime/src/native_services"
  "${CMAKE_CURRENT_BINARY_DIR}/psprecomp-isa/generated")
target_link_libraries(psprecomp_native_aot_smoke PRIVATE
  psprecomp_native_services psprecomp::allegrex_isa)
target_compile_features(psprecomp_native_aot_smoke PRIVATE cxx_std_20)

if(MSVC)
  target_compile_options(psprecomp_native_aot_smoke PRIVATE /W4 /permissive-)
else()
  target_compile_options(psprecomp_native_aot_smoke PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()
