cmake_minimum_required(VERSION 3.24)

# Offline DEV_ORACLE measurement tool: given a pspautotests .prx and its
# .expected sibling, measures every constant corpus_runner.cpp's
# FixtureDescriptor pins (identity, relocated-image digest, entry points and
# code fingerprints, format/static strings, and the resulting transcript) by
# free-running the real PrxImage through the real Interpreter/
# CooperativeScheduler/MachineMemory, exactly as the corpus runner does. See
# fixture_measure.hpp for the measurement contract.
add_library(psprecomp-fixture-measure STATIC fixture_measure.cpp)
add_library(psprecomp::fixture-measure ALIAS psprecomp-fixture-measure)
target_include_directories(psprecomp-fixture-measure PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psprecomp-fixture-measure PUBLIC cxx_std_17)
target_link_libraries(psprecomp-fixture-measure PUBLIC
  psprecomp::cpu-executor
  psprecomp::loadcore-memory-adapter
  psprecomp::machine-memory
  psprecomp::machine-profile
  psprecomp::prx-image-identity
  psprecomp::prx-loader
  psprecomp::sha256)

add_executable(psprecomp-fixture-measure-cli fixture_measure_main.cpp)
target_link_libraries(psprecomp-fixture-measure-cli PRIVATE
  psprecomp::fixture-measure)
target_compile_features(psprecomp-fixture-measure-cli PRIVATE cxx_std_17)

foreach(_target IN ITEMS psprecomp-fixture-measure psprecomp-fixture-measure-cli)
  if(TARGET psprecomp::warnings)
    target_link_libraries("${_target}" PRIVATE psprecomp::warnings)
  elseif(MSVC)
    target_compile_options("${_target}" PRIVATE /W4 /WX /permissive-)
  else()
    target_compile_options("${_target}" PRIVATE
      -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
  endif()
endforeach()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-fixture-measure ROLE DEV_ORACLE)
  psprecomp_register_target(psprecomp-fixture-measure-cli ROLE DEV_ORACLE)
endif()
