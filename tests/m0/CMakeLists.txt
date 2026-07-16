if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.24)
  project(psprecomp_m0_spec_tests LANGUAGES CXX)
  enable_testing()
  find_package(Python3 REQUIRED COMPONENTS Interpreter)

  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/machine"
                   "${CMAKE_CURRENT_BINARY_DIR}/machine")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../recompiler/isa"
                   "${CMAKE_CURRENT_BINARY_DIR}/isa")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/cpu"
                   "${CMAKE_CURRENT_BINARY_DIR}/cpu")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/memory"
                   "${CMAKE_CURRENT_BINARY_DIR}/memory")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/display"
                   "${CMAKE_CURRENT_BINARY_DIR}/display")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../tools/baremetal"
                   "${CMAKE_CURRENT_BINARY_DIR}/baremetal")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/loadcore"
                   "${CMAKE_CURRENT_BINARY_DIR}/loadcore")
endif()

function(psprecomp_m0_test_warnings target)
  if(TARGET psprecomp::warnings)
    target_link_libraries("${target}" PRIVATE psprecomp::warnings)
  elseif(MSVC)
    target_compile_options("${target}" PRIVATE /W4 /WX /permissive-)
  else()
    target_compile_options("${target}" PRIVATE
      -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
  endif()
endfunction()

add_executable(psprecomp-address-map-test address_map_test.cpp)
target_link_libraries(psprecomp-address-map-test PRIVATE psprecomp::machine-profile)
target_compile_features(psprecomp-address-map-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-address-map-test)

add_executable(psprecomp-isa-fixture isa_fixture.cpp)
target_link_libraries(psprecomp-isa-fixture PRIVATE psprecomp::allegrex_isa)
target_compile_features(psprecomp-isa-fixture PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-isa-fixture)

add_executable(psprecomp-prx-loader-test prx_loader_test.cpp)
target_link_libraries(psprecomp-prx-loader-test PRIVATE psprecomp::prx-loader)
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
psprecomp_m0_test_warnings(psprecomp-prx-loader-test)

add_executable(psprecomp-cpu-executor-test cpu_executor_test.cpp)
target_link_libraries(psprecomp-cpu-executor-test PRIVATE
  psprecomp::cpu-executor
  psprecomp::machine-memory
  psprecomp::prx-loader)
target_compile_definitions(psprecomp-cpu-executor-test PRIVATE
  PSP_ICACHE_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/icache/icache.prx")
target_compile_features(psprecomp-cpu-executor-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-cpu-executor-test)

add_executable(psprecomp-machine-memory-test machine_memory_test.cpp)
target_link_libraries(psprecomp-machine-memory-test PRIVATE
  psprecomp::machine-memory)
target_compile_features(psprecomp-machine-memory-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-machine-memory-test)

add_executable(psprecomp-display-scanout-test display_scanout_test.cpp)
target_link_libraries(psprecomp-display-scanout-test PRIVATE
  psprecomp::display-scanout)
target_compile_features(psprecomp-display-scanout-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-display-scanout-test)

add_executable(psprecomp-display-pipeline-test display_pipeline_test.cpp)
target_link_libraries(psprecomp-display-pipeline-test PRIVATE
  psprecomp::cpu-executor
  psprecomp::machine-memory
  psprecomp::display-scanout)
target_compile_features(psprecomp-display-pipeline-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-display-pipeline-test)

add_executable(psprecomp-loadcore-memory-adapter-test
  loadcore_memory_adapter_test.cpp)
target_link_libraries(psprecomp-loadcore-memory-adapter-test PRIVATE
  psprecomp::loadcore-memory-adapter)
target_compile_features(psprecomp-loadcore-memory-adapter-test PRIVATE
  cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-loadcore-memory-adapter-test)

if(COMMAND psprecomp_register_target)
  foreach(_target IN ITEMS
      psprecomp-address-map-test
      psprecomp-isa-fixture
      psprecomp-prx-loader-test
      psprecomp-cpu-executor-test
      psprecomp-machine-memory-test
      psprecomp-display-scanout-test
      psprecomp-display-pipeline-test
      psprecomp-loadcore-memory-adapter-test)
    psprecomp_register_target("${_target}" ROLE SHIPPING)
  endforeach()
endif()

add_test(NAME psprecomp-address-map COMMAND psprecomp-address-map-test)
add_test(NAME psprecomp-isa-fixture COMMAND psprecomp-isa-fixture)
add_test(
  NAME psprecomp-isa-generator-negative
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/isa_generator_negative.py"
          "${CMAKE_CURRENT_SOURCE_DIR}/../../recompiler/isa/gen_allegrex_isa.py"
          "${CMAKE_CURRENT_SOURCE_DIR}/../../recompiler/isa/allegrex_isa.py")
add_test(
  NAME psprecomp-profile-tool
  COMMAND "${Python3_EXECUTABLE}" -m unittest discover
          -s "${CMAKE_CURRENT_SOURCE_DIR}"
          -p "profile_*.py")
add_test(NAME psprecomp-prx-loader COMMAND psprecomp-prx-loader-test)
add_test(NAME psprecomp-cpu-executor COMMAND psprecomp-cpu-executor-test)
add_test(NAME psprecomp-machine-memory COMMAND psprecomp-machine-memory-test)
add_test(NAME psprecomp-display-scanout COMMAND psprecomp-display-scanout-test)
add_test(NAME psprecomp-display-pipeline COMMAND psprecomp-display-pipeline-test)
add_test(NAME psprecomp-loadcore-memory-adapter
  COMMAND psprecomp-loadcore-memory-adapter-test)
add_test(
  NAME psprecomp-corpus-discovery
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/corpus_discovery_test.py")
add_test(
  NAME psprecomp-instruction-census
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/instruction_census_test.py")
add_test(
  NAME psprecomp-firmware-instruction-census
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/firmware_instruction_census_test.py")
