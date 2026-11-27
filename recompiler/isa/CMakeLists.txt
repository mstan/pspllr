cmake_minimum_required(VERSION 3.24)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(psprecomp-allegrex-isa LANGUAGES CXX)
  enable_testing()
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

if(NOT TARGET psprecomp::warnings)
  add_library(psprecomp-isa-standalone-warnings INTERFACE)
  add_library(psprecomp::warnings ALIAS psprecomp-isa-standalone-warnings)
  if(MSVC)
    target_compile_options(psprecomp-isa-standalone-warnings INTERFACE /W4 /WX /permissive-)
  else()
    target_compile_options(psprecomp-isa-standalone-warnings INTERFACE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
endif()

set(PSP_ISA_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(PSP_ISA_GENERATED_HEADER "${PSP_ISA_GENERATED_DIR}/allegrex_isa.generated.h")
set(PSP_ISA_GENERATED_SOURCE "${PSP_ISA_GENERATED_DIR}/allegrex_isa.generated.cpp")

add_custom_command(
  OUTPUT "${PSP_ISA_GENERATED_HEADER}" "${PSP_ISA_GENERATED_SOURCE}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${PSP_ISA_GENERATED_DIR}"
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/gen_allegrex_isa.py"
          "${PSP_ISA_GENERATED_DIR}"
  DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/gen_allegrex_isa.py"
          "${CMAKE_CURRENT_SOURCE_DIR}/allegrex_isa.py"
          "${CMAKE_CURRENT_SOURCE_DIR}/../../external/mips-recomp-core/bindings/python/mips_integer.py"
  VERBATIM)

add_library(psprecomp_allegrex_isa STATIC "${PSP_ISA_GENERATED_SOURCE}")
add_library(psprecomp::allegrex_isa ALIAS psprecomp_allegrex_isa)
target_include_directories(psprecomp_allegrex_isa PUBLIC "${PSP_ISA_GENERATED_DIR}")
target_compile_features(psprecomp_allegrex_isa PUBLIC cxx_std_17)
target_link_libraries(psprecomp_allegrex_isa PRIVATE psprecomp::warnings)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp_allegrex_isa ROLE SHIPPING)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  add_executable(isa_fixture "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/m0/isa_fixture.cpp")
  target_link_libraries(isa_fixture PRIVATE psprecomp::allegrex_isa psprecomp::warnings)
  add_test(NAME isa_fixture COMMAND isa_fixture)
  add_test(NAME isa_generator_negative
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/m0/isa_generator_negative.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/gen_allegrex_isa.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/allegrex_isa.py")
endif()
