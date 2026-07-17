cmake_minimum_required(VERSION 3.24)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(psprecomp-c-emitter LANGUAGES CXX)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../isa"
                   "${CMAKE_CURRENT_BINARY_DIR}/isa")
endif()

add_library(psprecomp_c_emitter STATIC c_emitter.cpp)
add_library(psprecomp::c-emitter ALIAS psprecomp_c_emitter)
target_include_directories(psprecomp_c_emitter PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psprecomp_c_emitter PUBLIC cxx_std_17)
target_link_libraries(psprecomp_c_emitter
  PUBLIC psprecomp::allegrex_isa
  PRIVATE psprecomp::warnings)

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp_c_emitter ROLE SHIPPING)
endif()
