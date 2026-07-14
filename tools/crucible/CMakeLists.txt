cmake_minimum_required(VERSION 3.20)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(psprecomp_cache_crucible LANGUAGES CXX)
endif()

if(NOT TARGET psprecomp::warnings)
  add_library(psp-crucible-standalone-warnings INTERFACE)
  add_library(psprecomp::warnings ALIAS psp-crucible-standalone-warnings)
  if(MSVC)
    target_compile_options(psp-crucible-standalone-warnings INTERFACE
      /W4 /WX /permissive-)
  else()
    target_compile_options(psp-crucible-standalone-warnings INTERFACE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
endif()

add_library(psp-cache-crucible
  src/strict_cache.cpp
  src/candidate_cache.cpp
  src/trace.cpp)
target_include_directories(psp-cache-crucible PUBLIC include)
target_compile_features(psp-cache-crucible PUBLIC cxx_std_17)
target_link_libraries(psp-cache-crucible PRIVATE psprecomp::warnings)

add_executable(psp-cache-crucible-tests src/tests.cpp)
target_link_libraries(psp-cache-crucible-tests PRIVATE psp-cache-crucible)
target_link_libraries(psp-cache-crucible-tests PRIVATE psprecomp::warnings)

add_executable(psp-cache-crucible-bench src/benchmark.cpp)
target_link_libraries(psp-cache-crucible-bench PRIVATE psp-cache-crucible)
target_link_libraries(psp-cache-crucible-bench PRIVATE psprecomp::warnings)
target_compile_definitions(psp-cache-crucible-bench PRIVATE
  $<$<CONFIG:Release>:PSP_CRUCIBLE_RELEASE_BENCHMARK=1>)

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-cache-crucible ROLE SHIPPING)
  psprecomp_register_target(psp-cache-crucible-tests ROLE SHIPPING)
  psprecomp_register_target(psp-cache-crucible-bench ROLE SHIPPING)
endif()

include(CTest)
if(BUILD_TESTING)
  add_test(NAME psp-cache-crucible-directed-and-random
           COMMAND psp-cache-crucible-tests)
endif()
