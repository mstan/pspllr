cmake_minimum_required(VERSION 3.24)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(psprecomp-prx-entry-catalog LANGUAGES CXX)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../isa"
                   "${CMAKE_CURRENT_BINARY_DIR}/isa")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../c_emitter"
                   "${CMAKE_CURRENT_BINARY_DIR}/c_emitter")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/crypto"
                   "${CMAKE_CURRENT_BINARY_DIR}/crypto")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../tools/baremetal"
                   "${CMAKE_CURRENT_BINARY_DIR}/baremetal")
endif()

add_library(psprecomp_prx_entry_catalog STATIC
  prx_entry_catalog.cpp
  rooted_block_planner.cpp)
add_library(psprecomp::prx-entry-catalog ALIAS
  psprecomp_prx_entry_catalog)
target_include_directories(psprecomp_prx_entry_catalog PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psprecomp_prx_entry_catalog PUBLIC cxx_std_17)
target_link_libraries(psprecomp_prx_entry_catalog PUBLIC
  psprecomp::prx-loader
  psprecomp::prx-image-identity
  psprecomp::c-emitter)

if(TARGET psprecomp::warnings)
  target_link_libraries(psprecomp_prx_entry_catalog PRIVATE
    psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psprecomp_prx_entry_catalog PRIVATE
    /W4 /WX /permissive-)
else()
  target_compile_options(psprecomp_prx_entry_catalog PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp_prx_entry_catalog ROLE SHIPPING)
endif()
