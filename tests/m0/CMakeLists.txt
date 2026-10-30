if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.24)
  project(psprecomp_m0_spec_tests LANGUAGES C CXX)
  enable_testing()
  find_package(Python3 REQUIRED COMPONENTS Interpreter)

  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/machine"
                   "${CMAKE_CURRENT_BINARY_DIR}/machine")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../recompiler/isa"
                   "${CMAKE_CURRENT_BINARY_DIR}/isa")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../recompiler/c_emitter"
                   "${CMAKE_CURRENT_BINARY_DIR}/c_emitter")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/cpu"
                   "${CMAKE_CURRENT_BINARY_DIR}/cpu")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/dispatch"
                   "${CMAKE_CURRENT_BINARY_DIR}/dispatch")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/crypto"
                   "${CMAKE_CURRENT_BINARY_DIR}/crypto")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/memory"
                   "${CMAKE_CURRENT_BINARY_DIR}/memory")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/devices"
                   "${CMAKE_CURRENT_BINARY_DIR}/devices")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/runtime"
                   "${CMAKE_CURRENT_BINARY_DIR}/runtime")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/cosim"
                   "${CMAKE_CURRENT_BINARY_DIR}/cosim")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/display"
                   "${CMAKE_CURRENT_BINARY_DIR}/display")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../tools/baremetal"
                   "${CMAKE_CURRENT_BINARY_DIR}/baremetal")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../recompiler/discovery"
                   "${CMAKE_CURRENT_BINARY_DIR}/discovery")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/loadcore"
                   "${CMAKE_CURRENT_BINARY_DIR}/loadcore")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/corpus"
                   "${CMAKE_CURRENT_BINARY_DIR}/corpus")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../tools/fixture_measure"
                   "${CMAKE_CURRENT_BINARY_DIR}/fixture_measure")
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

add_executable(psprecomp-sha1-test sha1_test.cpp)
target_link_libraries(psprecomp-sha1-test PRIVATE psprecomp::sha1)
target_compile_features(psprecomp-sha1-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-sha1-test)
add_test(NAME psprecomp-sha1 COMMAND psprecomp-sha1-test)

add_executable(psprecomp-kirk-sha1-test kirk_sha1_test.cpp)
target_link_libraries(psprecomp-kirk-sha1-test PRIVATE psprecomp::kirk-sha1)
target_compile_features(psprecomp-kirk-sha1-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-kirk-sha1-test)
add_test(NAME psprecomp-kirk-sha1 COMMAND psprecomp-kirk-sha1-test)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-sha1-test ROLE DEV_ORACLE)
  psprecomp_register_target(psprecomp-kirk-sha1-test ROLE DEV_ORACLE)
endif()

add_executable(psprecomp-ec160-test ec160_test.cpp)
target_link_libraries(psprecomp-ec160-test PRIVATE psprecomp::ec160)
target_compile_features(psprecomp-ec160-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-ec160-test)
add_test(NAME psprecomp-ec160 COMMAND psprecomp-ec160-test)

add_executable(psprecomp-kirk-ecdsa-test kirk_ecdsa_test.cpp)
target_link_libraries(psprecomp-kirk-ecdsa-test PRIVATE psprecomp::kirk-ecdsa)
target_compile_features(psprecomp-kirk-ecdsa-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-kirk-ecdsa-test)
add_test(NAME psprecomp-kirk-ecdsa COMMAND psprecomp-kirk-ecdsa-test)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-ec160-test ROLE DEV_ORACLE)
  psprecomp_register_target(psprecomp-kirk-ecdsa-test ROLE DEV_ORACLE)
endif()

add_executable(psprecomp-aes128-test aes128_test.cpp)
target_link_libraries(psprecomp-aes128-test PRIVATE psprecomp::aes128)
target_compile_features(psprecomp-aes128-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-aes128-test)
add_test(NAME psprecomp-aes128 COMMAND psprecomp-aes128-test)

add_executable(psprecomp-aes-cmac-test aes_cmac_test.cpp)
target_link_libraries(psprecomp-aes-cmac-test PRIVATE psprecomp::aes-cmac)
target_compile_features(psprecomp-aes-cmac-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-aes-cmac-test)
add_test(NAME psprecomp-aes-cmac COMMAND psprecomp-aes-cmac-test)

add_executable(psprecomp-kirk-static-test kirk_static_test.cpp)
target_link_libraries(psprecomp-kirk-static-test PRIVATE psprecomp::kirk-static)
target_compile_features(psprecomp-kirk-static-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-kirk-static-test)
add_test(NAME psprecomp-kirk-static COMMAND psprecomp-kirk-static-test)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-kirk-static-test ROLE DEV_ORACLE)
endif()

add_executable(psprecomp-kirk-private-test kirk_private_test.cpp)
target_link_libraries(psprecomp-kirk-private-test PRIVATE psprecomp::kirk-private)
target_compile_features(psprecomp-kirk-private-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-kirk-private-test)
add_test(NAME psprecomp-kirk-private COMMAND psprecomp-kirk-private-test)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-kirk-private-test ROLE DEV_ORACLE)
endif()

add_executable(psprecomp-kirk-personalization-test
  kirk_personalization_test.cpp)
target_link_libraries(psprecomp-kirk-personalization-test PRIVATE
  psprecomp::kirk-personalization)
target_compile_features(psprecomp-kirk-personalization-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-kirk-personalization-test)
add_test(NAME psprecomp-kirk-personalization
  COMMAND psprecomp-kirk-personalization-test)

add_executable(psprecomp-psp-personalization-test
  psp_personalization_test.cpp)
target_link_libraries(psprecomp-psp-personalization-test PRIVATE
  psprecomp::psp-personalization
  psprecomp::kirk-personalization)
target_compile_features(psprecomp-psp-personalization-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-psp-personalization-test)
add_test(NAME psprecomp-psp-personalization
  COMMAND psprecomp-psp-personalization-test)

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

add_executable(psprecomp-prx-entry-catalog-test
  prx_entry_catalog_test.cpp)
target_link_libraries(psprecomp-prx-entry-catalog-test PRIVATE
  psprecomp::prx-entry-catalog)
target_compile_definitions(psprecomp-prx-entry-catalog-test PRIVATE
  PSP_CPU_BRANCH_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/cpu_alu/cpu_branch.prx")
target_compile_features(psprecomp-prx-entry-catalog-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-prx-entry-catalog-test)
# The entry catalog test reuses the same optional decrypted dump to pin where
# rooted discovery first stops on real firmware. It reads the dump only;
# nothing derived from it is copied into the source or build tree.
if(EXISTS "${PSPRECOMP_FIRMWARE_THREADMAN}")
  target_compile_definitions(psprecomp-prx-entry-catalog-test PRIVATE
    PSP_FIRMWARE_THREADMAN="${PSPRECOMP_FIRMWARE_THREADMAN}")
endif()

add_executable(psprecomp-cpu-executor-test cpu_executor_test.cpp)
target_link_libraries(psprecomp-cpu-executor-test PRIVATE
  psprecomp::cpu-executor
  psprecomp::machine-memory
  psprecomp::prx-loader)
target_compile_definitions(psprecomp-cpu-executor-test PRIVATE
  PSP_ICACHE_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/icache/icache.prx")
target_compile_features(psprecomp-cpu-executor-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-cpu-executor-test)

add_executable(psprecomp-guest-clock-test guest_clock_test.cpp)
target_link_libraries(psprecomp-guest-clock-test PRIVATE
  psprecomp::cpu-executor)
target_compile_features(psprecomp-guest-clock-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-guest-clock-test)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-guest-clock-test ROLE DEV_ORACLE)
endif()
add_test(NAME psprecomp-guest-clock COMMAND psprecomp-guest-clock-test)

add_executable(psprecomp-machine-memory-test machine_memory_test.cpp)
target_link_libraries(psprecomp-machine-memory-test PRIVATE
  psprecomp::machine-memory)
target_compile_features(psprecomp-machine-memory-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-machine-memory-test)

add_executable(psprecomp-mmio-memory-test mmio_memory_test.cpp)
target_link_libraries(psprecomp-mmio-memory-test PRIVATE
  psprecomp::machine-memory psprecomp::cpu-executor)
target_compile_features(psprecomp-mmio-memory-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-mmio-memory-test)
add_test(NAME psprecomp-mmio-memory COMMAND psprecomp-mmio-memory-test)
add_executable(psprecomp-boot-peripherals-test boot_peripherals_test.cpp)
target_link_libraries(psprecomp-boot-peripherals-test PRIVATE
  psprecomp::machine-memory
  psprecomp::kirk-device)
target_compile_features(psprecomp-boot-peripherals-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-boot-peripherals-test)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-boot-peripherals-test ROLE DEV_ORACLE)
endif()
add_test(NAME psprecomp-boot-peripherals COMMAND psprecomp-boot-peripherals-test)

add_executable(psprecomp-boot-memory-controller-test
  boot_memory_controller_test.cpp)
target_link_libraries(psprecomp-boot-memory-controller-test PRIVATE
  psprecomp::machine-memory)
target_compile_features(psprecomp-boot-memory-controller-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-boot-memory-controller-test)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-boot-memory-controller-test ROLE DEV_ORACLE)
endif()
add_test(NAME psprecomp-boot-memory-controller
  COMMAND psprecomp-boot-memory-controller-test)

add_executable(psprecomp-kirk-device-test kirk_device_test.cpp)
target_link_libraries(psprecomp-kirk-device-test PRIVATE
  psprecomp::kirk-device
  psprecomp::machine-memory
  psprecomp::cpu-executor)
target_compile_features(psprecomp-kirk-device-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-kirk-device-test)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-kirk-device-test ROLE DEV_ORACLE)
endif()
add_test(NAME psprecomp-kirk-device COMMAND psprecomp-kirk-device-test)

add_executable(psprecomp-compiled-runtime-test
  compiled_runtime_test.cpp
  compiled_runtime_c_header_test.c)
target_link_libraries(psprecomp-compiled-runtime-test PRIVATE
  psprecomp::compiled-runtime)
target_compile_features(psprecomp-compiled-runtime-test PRIVATE
  c_std_11
  cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-compiled-runtime-test)

add_executable(psprecomp-compiled-registry-test compiled_registry_test.cpp)
target_link_libraries(psprecomp-compiled-registry-test PRIVATE
  psprecomp::compiled-runtime)
target_compile_features(psprecomp-compiled-registry-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-compiled-registry-test)

add_executable(psprecomp-compiled-dispatcher-test compiled_dispatcher_test.cpp)
target_link_libraries(psprecomp-compiled-dispatcher-test PRIVATE
  psprecomp::compiled-runtime
  psprecomp::machine-memory)
target_compile_features(psprecomp-compiled-dispatcher-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-compiled-dispatcher-test)

add_executable(psprecomp-dispatch-miss-ring-test dispatch_miss_ring_test.cpp)
target_link_libraries(psprecomp-dispatch-miss-ring-test PRIVATE
  psprecomp::compiled-runtime
  psprecomp::machine-memory)
target_compile_features(psprecomp-dispatch-miss-ring-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-dispatch-miss-ring-test)

add_executable(psprecomp-display-scanout-test display_scanout_test.cpp)
target_link_libraries(psprecomp-display-scanout-test PRIVATE
  psprecomp::display-scanout)
target_compile_features(psprecomp-display-scanout-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-display-scanout-test)

add_executable(psprecomp-display-controller-test display_controller_test.cpp)
target_link_libraries(psprecomp-display-controller-test PRIVATE
  psprecomp::display-scanout
  psprecomp::machine-memory)
target_compile_features(psprecomp-display-controller-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-display-controller-test)

add_executable(psprecomp-display-pipeline-test display_pipeline_test.cpp)
target_link_libraries(psprecomp-display-pipeline-test PRIVATE
  psprecomp::cpu-executor
  psprecomp::machine-memory
  psprecomp::display-scanout)
target_compile_features(psprecomp-display-pipeline-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-display-pipeline-test)

add_executable(psprecomp-runtime-topology-test runtime_topology_test.cpp)
target_link_libraries(psprecomp-runtime-topology-test PRIVATE
  psprecomp::runtime-topology)
target_compile_features(psprecomp-runtime-topology-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-runtime-topology-test)

add_executable(psprecomp-runtime-display-surface-test
  runtime_display_surface_test.cpp)
target_link_libraries(psprecomp-runtime-display-surface-test PRIVATE
  psprecomp::runtime-display-surface)
target_compile_features(psprecomp-runtime-display-surface-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-runtime-display-surface-test)

add_executable(psprecomp-display-import-service-test
  display_import_service_test.cpp)
target_link_libraries(psprecomp-display-import-service-test PRIVATE
  psprecomp::runtime-display-import-service)
target_compile_features(psprecomp-display-import-service-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-display-import-service-test)

add_executable(psprecomp-display-prx-boundary-test
  display_prx_boundary_test.cpp)
target_link_libraries(psprecomp-display-prx-boundary-test PRIVATE
  psprecomp::loadcore-memory-adapter
  psprecomp::runtime-display-import-service
  psprecomp::sha256)
target_compile_definitions(psprecomp-display-prx-boundary-test PRIVATE
  PSP_DISPLAY_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/display/display.prx"
  PSP_SETFRAMEBUF_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/display/setframebuf.prx")
target_compile_features(psprecomp-display-prx-boundary-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-display-prx-boundary-test)

add_executable(psprecomp-vshmain-inventory-test
  vshmain_inventory_test.cpp)
target_link_libraries(psprecomp-vshmain-inventory-test PRIVATE
  psprecomp::loadcore-memory-adapter
  psprecomp::runtime-display-import-service
  psprecomp::runtime-display-surface
  psprecomp::runtime-flash0-host-path
  psprecomp::sha256)
set(PSPRECOMP_VSHMAIN_PRX
  "${CMAKE_CURRENT_SOURCE_DIR}/../../../dumps/firmware661/out/F0/vsh/module/vshmain.prx"
  CACHE FILEPATH "Optional decrypted vshmain.prx used only as a VSH inventory test oracle")
if(EXISTS "${PSPRECOMP_VSHMAIN_PRX}")
  target_compile_definitions(psprecomp-vshmain-inventory-test PRIVATE
    PSP_VSHMAIN_PRX="${PSPRECOMP_VSHMAIN_PRX}")
endif()
set(PSPRECOMP_PAF_PRX
  "${CMAKE_CURRENT_SOURCE_DIR}/../../../dumps/firmware661/out/F0/vsh/module/paf.prx"
  CACHE FILEPATH "Optional decrypted paf.prx used only as a VSH inventory test oracle")
if(EXISTS "${PSPRECOMP_PAF_PRX}")
  target_compile_definitions(psprecomp-vshmain-inventory-test PRIVATE
    PSP_PAF_PRX="${PSPRECOMP_PAF_PRX}")
endif()
if(IS_DIRECTORY "${PSPRECOMP_FIRMWARE_FLASH0}")
  target_compile_definitions(psprecomp-vshmain-inventory-test PRIVATE
    PSP_FIRMWARE_FLASH0="${PSPRECOMP_FIRMWARE_FLASH0}")
endif()
target_compile_features(psprecomp-vshmain-inventory-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-vshmain-inventory-test)

add_executable(psprecomp-loader-interpreter-session-test
  loader_interpreter_session_test.cpp)
target_link_libraries(psprecomp-loader-interpreter-session-test PRIVATE
  psprecomp::loader-interpreter-session)
target_compile_definitions(psprecomp-loader-interpreter-session-test PRIVATE
  PSP_ICACHE_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/icache/icache.prx")
target_compile_features(psprecomp-loader-interpreter-session-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-loader-interpreter-session-test)

add_executable(psprecomp-c-emitter-test c_emitter_test.cpp)
target_link_libraries(psprecomp-c-emitter-test PRIVATE
  psprecomp::c-emitter)
target_compile_features(psprecomp-c-emitter-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-c-emitter-test)

add_executable(psprecomp-c-emitter-generate c_emitter_generate.cpp)
target_link_libraries(psprecomp-c-emitter-generate PRIVATE
  psprecomp::c-emitter)
target_compile_features(psprecomp-c-emitter-generate PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-c-emitter-generate)

add_executable(psprecomp-general-block-c-emitter-generate
  general_block_c_emitter_generate.cpp)
target_link_libraries(psprecomp-general-block-c-emitter-generate PRIVATE
  psprecomp::c-emitter
  psprecomp::prx-entry-catalog)
target_compile_features(psprecomp-general-block-c-emitter-generate
  PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-general-block-c-emitter-generate)

set(PSPRECOMP_GENERAL_BLOCK_DIR
  "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(PSPRECOMP_GENERAL_BLOCK_SOURCE
  "${PSPRECOMP_GENERAL_BLOCK_DIR}/general_block_emitted.c")
add_custom_command(
  OUTPUT "${PSPRECOMP_GENERAL_BLOCK_SOURCE}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory
          "${PSPRECOMP_GENERAL_BLOCK_DIR}"
  COMMAND "$<TARGET_FILE:psprecomp-general-block-c-emitter-generate>"
          "${PSPRECOMP_GENERAL_BLOCK_SOURCE}"
  DEPENDS psprecomp-general-block-c-emitter-generate
  VERBATIM)
set_source_files_properties("${PSPRECOMP_GENERAL_BLOCK_SOURCE}"
  PROPERTIES GENERATED TRUE)
add_library(psprecomp-general-block-generated-c OBJECT
  "${PSPRECOMP_GENERAL_BLOCK_SOURCE}")
target_include_directories(psprecomp-general-block-generated-c PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/dispatch")
target_compile_features(psprecomp-general-block-generated-c PRIVATE c_std_11)
psprecomp_m0_test_warnings(psprecomp-general-block-generated-c)

add_executable(psprecomp-general-block-compiled-test
  general_block_compiled_test.cpp
  $<TARGET_OBJECTS:psprecomp-general-block-generated-c>)
target_link_libraries(psprecomp-general-block-compiled-test PRIVATE
  psprecomp::compiled-runtime)
target_compile_features(psprecomp-general-block-compiled-test PRIVATE
  cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-general-block-compiled-test)

set(PSPRECOMP_COMPILED_FRAMEBUFFER_DIR
  "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(PSPRECOMP_COMPILED_FRAMEBUFFER_SOURCE
  "${PSPRECOMP_COMPILED_FRAMEBUFFER_DIR}/framebuffer_emitted.c")
add_custom_command(
  OUTPUT "${PSPRECOMP_COMPILED_FRAMEBUFFER_SOURCE}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory
          "${PSPRECOMP_COMPILED_FRAMEBUFFER_DIR}"
  COMMAND "$<TARGET_FILE:psprecomp-c-emitter-generate>"
          "${PSPRECOMP_COMPILED_FRAMEBUFFER_SOURCE}"
  DEPENDS psprecomp-c-emitter-generate
  VERBATIM)
set_source_files_properties("${PSPRECOMP_COMPILED_FRAMEBUFFER_SOURCE}"
  PROPERTIES GENERATED TRUE)
add_library(psprecomp-compiled-framebuffer-generated-c OBJECT
  "${PSPRECOMP_COMPILED_FRAMEBUFFER_SOURCE}")
target_include_directories(psprecomp-compiled-framebuffer-generated-c PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/dispatch")
target_compile_features(psprecomp-compiled-framebuffer-generated-c PRIVATE
  c_std_11)
psprecomp_m0_test_warnings(psprecomp-compiled-framebuffer-generated-c)

add_executable(psprecomp-compiled-framebuffer-differential-test
  compiled_framebuffer_differential_test.cpp
  $<TARGET_OBJECTS:psprecomp-compiled-framebuffer-generated-c>)
target_link_libraries(psprecomp-compiled-framebuffer-differential-test PRIVATE
  psprecomp::cpu-executor
  psprecomp::machine-memory
  psprecomp::compiled-runtime
  psprecomp::display-scanout)
target_compile_features(psprecomp-compiled-framebuffer-differential-test
  PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-compiled-framebuffer-differential-test)

add_executable(psprecomp-cosim-checkpoint-test
  cosim_checkpoint_test.cpp
  $<TARGET_OBJECTS:psprecomp-compiled-framebuffer-generated-c>)
target_link_libraries(psprecomp-cosim-checkpoint-test PRIVATE
  psprecomp::cosim-checkpoint
  psprecomp::compiled-runtime
  psprecomp::machine-memory)
target_compile_features(psprecomp-cosim-checkpoint-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-cosim-checkpoint-test)

add_executable(psprecomp-loadcore-memory-adapter-test
  loadcore_memory_adapter_test.cpp)
target_link_libraries(psprecomp-loadcore-memory-adapter-test PRIVATE
  psprecomp::loadcore-memory-adapter)
target_compile_features(psprecomp-loadcore-memory-adapter-test PRIVATE
  cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-loadcore-memory-adapter-test)

set(PSPRECOMP_LIFECYCLE_PRX ""
  CACHE FILEPATH "Locally generated no-import lifecycle.prx for the explicit admission test")
set(PSPRECOMP_FRAMEBUFFER_BLIT_PRX ""
  CACHE FILEPATH "Locally generated no-import framebuffer_blit.prx for the explicit admission test")
if(PSPRECOMP_ENABLE_GENERATED_LIFECYCLE_FIXTURE_TEST OR
   PSPRECOMP_ENABLE_GENERATED_FRAMEBUFFER_FIXTURE_TEST)
  if(NOT PSPRECOMP_LIFECYCLE_PRX OR NOT EXISTS "${PSPRECOMP_LIFECYCLE_PRX}")
    message(FATAL_ERROR
      "PSPRECOMP_ENABLE_GENERATED_LIFECYCLE_FIXTURE_TEST requires an existing PSPRECOMP_LIFECYCLE_PRX; generate and verify tools/psp/m4a_fixtures first")
  endif()
  if(NOT PSPRECOMP_FRAMEBUFFER_BLIT_PRX OR NOT EXISTS "${PSPRECOMP_FRAMEBUFFER_BLIT_PRX}")
    message(FATAL_ERROR
      "Generated m4a fixture test requires an existing PSPRECOMP_FRAMEBUFFER_BLIT_PRX; generate and verify tools/psp/m4a_fixtures first")
  endif()
  add_executable(psprecomp-dynamic-prx-admission-test
    dynamic_prx_admission_test.cpp)
  target_link_libraries(psprecomp-dynamic-prx-admission-test PRIVATE
    psprecomp::loadcore-dynamic-prx-admission
    psprecomp::loadcore-memory-adapter
    psprecomp::runtime-display-surface)
  target_compile_definitions(psprecomp-dynamic-prx-admission-test PRIVATE
    PSP_LIFECYCLE_PRX="${PSPRECOMP_LIFECYCLE_PRX}"
    PSP_FRAMEBUFFER_BLIT_PRX="${PSPRECOMP_FRAMEBUFFER_BLIT_PRX}"
    PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING=1)
  target_compile_features(psprecomp-dynamic-prx-admission-test PRIVATE cxx_std_17)
  psprecomp_m0_test_warnings(psprecomp-dynamic-prx-admission-test)
endif()

add_executable(psprecomp-corpus-runner-test corpus_runner_test.cpp)
target_link_libraries(psprecomp-corpus-runner-test PRIVATE
  psprecomp::corpus-runner)
set(PSPRECOMP_CPU_BRANCH_PRX_PATH
  "${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/cpu_alu/cpu_branch.prx")
target_compile_definitions(psprecomp-corpus-runner-test PRIVATE
  PSP_LSU_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/lsu/lsu.prx"
  PSP_LSU_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/lsu/lsu.expected"
  PSP_CPU_ALU_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/cpu_alu/cpu_alu.prx"
  PSP_CPU_ALU_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/cpu_alu/cpu_alu.expected"
  PSP_CPU_BRANCH_PRX="${PSPRECOMP_CPU_BRANCH_PRX_PATH}"
  PSP_CPU_BRANCH_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/cpu_alu/cpu_branch.expected"
  PSP_CPU_BRANCH2_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/cpu_alu/cpu_branch2.prx"
  PSP_CPU_BRANCH2_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/cpu_alu/cpu_branch2.expected"
  PSP_FPU_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/fpu/fpu.prx"
  PSP_FPU_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/fpu/fpu.expected")
target_compile_features(psprecomp-corpus-runner-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-corpus-runner-test)

add_executable(psprecomp-fixture-measure-test fixture_measure_test.cpp)
target_link_libraries(psprecomp-fixture-measure-test PRIVATE
  psprecomp::corpus-runner
  psprecomp::fixture-measure)
target_compile_definitions(psprecomp-fixture-measure-test PRIVATE
  PSP_LSU_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/lsu/lsu.prx"
  PSP_LSU_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/lsu/lsu.expected"
  PSP_CPU_ALU_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/cpu_alu/cpu_alu.prx"
  PSP_CPU_ALU_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/cpu_alu/cpu_alu.expected"
  PSP_CPU_BRANCH_PRX="${PSPRECOMP_CPU_BRANCH_PRX_PATH}"
  PSP_CPU_BRANCH_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/cpu_alu/cpu_branch.expected"
  PSP_CPU_BRANCH2_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/cpu_alu/cpu_branch2.prx"
  PSP_CPU_BRANCH2_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/cpu_alu/cpu_branch2.expected"
  PSP_FPU_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/fpu/fpu.prx"
  PSP_FPU_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/fpu/fpu.expected")
target_compile_features(psprecomp-fixture-measure-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-fixture-measure-test)

add_executable(psprecomp-cpu-branch-c-emitter-generate
  cpu_branch_c_emitter_generate.cpp)
target_link_libraries(psprecomp-cpu-branch-c-emitter-generate PRIVATE
  psprecomp::c-emitter
  psprecomp::corpus-runner)
target_compile_features(psprecomp-cpu-branch-c-emitter-generate
  PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-cpu-branch-c-emitter-generate)

set(PSPRECOMP_COMPILED_CPU_BRANCH_DIR
  "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(PSPRECOMP_COMPILED_CPU_BRANCH_SOURCE
  "${PSPRECOMP_COMPILED_CPU_BRANCH_DIR}/cpu_branch_emitted.c")
add_custom_command(
  OUTPUT "${PSPRECOMP_COMPILED_CPU_BRANCH_SOURCE}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory
          "${PSPRECOMP_COMPILED_CPU_BRANCH_DIR}"
  COMMAND "$<TARGET_FILE:psprecomp-cpu-branch-c-emitter-generate>"
          "${PSPRECOMP_CPU_BRANCH_PRX_PATH}"
          "${PSPRECOMP_COMPILED_CPU_BRANCH_SOURCE}"
  DEPENDS psprecomp-cpu-branch-c-emitter-generate
          "${PSPRECOMP_CPU_BRANCH_PRX_PATH}"
  VERBATIM)
set_source_files_properties("${PSPRECOMP_COMPILED_CPU_BRANCH_SOURCE}"
  PROPERTIES GENERATED TRUE)
add_library(psprecomp-compiled-cpu-branch-generated-c OBJECT
  "${PSPRECOMP_COMPILED_CPU_BRANCH_SOURCE}")
target_include_directories(psprecomp-compiled-cpu-branch-generated-c PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/dispatch")
target_compile_features(psprecomp-compiled-cpu-branch-generated-c PRIVATE
  c_std_11)
psprecomp_m0_test_warnings(psprecomp-compiled-cpu-branch-generated-c)

add_executable(psprecomp-compiled-cpu-branch-test
  cpu_branch_compiled_test.cpp
  $<TARGET_OBJECTS:psprecomp-compiled-cpu-branch-generated-c>)
target_link_libraries(psprecomp-compiled-cpu-branch-test PRIVATE
  psprecomp::compiled-runtime
  psprecomp::corpus-runner
  psprecomp::cosim-checkpoint)
target_compile_definitions(psprecomp-compiled-cpu-branch-test PRIVATE
  PSP_CPU_BRANCH_PRX="${PSPRECOMP_CPU_BRANCH_PRX_PATH}")
target_compile_features(psprecomp-compiled-cpu-branch-test PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-compiled-cpu-branch-test)

add_executable(psprecomp-corpus-compiled-manifest-test
  corpus_compiled_manifest_test.cpp
  $<TARGET_OBJECTS:psprecomp-compiled-cpu-branch-generated-c>)
target_link_libraries(psprecomp-corpus-compiled-manifest-test PRIVATE
  psprecomp::corpus-runner)
target_compile_definitions(psprecomp-corpus-compiled-manifest-test PRIVATE
  PSP_CPU_BRANCH_PRX="${PSPRECOMP_CPU_BRANCH_PRX_PATH}")
target_compile_features(psprecomp-corpus-compiled-manifest-test PRIVATE
  cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-corpus-compiled-manifest-test)

add_executable(psprecomp-cpu-branch-general-c-emitter-generate
  cpu_branch_general_block_c_emitter_generate.cpp)
target_link_libraries(
  psprecomp-cpu-branch-general-c-emitter-generate PRIVATE
  psprecomp::c-emitter
  psprecomp::corpus-runner)
target_compile_features(
  psprecomp-cpu-branch-general-c-emitter-generate PRIVATE cxx_std_17)
psprecomp_m0_test_warnings(
  psprecomp-cpu-branch-general-c-emitter-generate)

set(PSPRECOMP_CPU_BRANCH_GENERAL_SOURCE
  "${PSPRECOMP_COMPILED_CPU_BRANCH_DIR}/cpu_branch_general_first_emitted.c")
add_custom_command(
  OUTPUT "${PSPRECOMP_CPU_BRANCH_GENERAL_SOURCE}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory
          "${PSPRECOMP_COMPILED_CPU_BRANCH_DIR}"
  COMMAND
          "$<TARGET_FILE:psprecomp-cpu-branch-general-c-emitter-generate>"
          "${PSPRECOMP_CPU_BRANCH_PRX_PATH}"
          "${PSPRECOMP_CPU_BRANCH_GENERAL_SOURCE}"
  DEPENDS psprecomp-cpu-branch-general-c-emitter-generate
          "${PSPRECOMP_CPU_BRANCH_PRX_PATH}"
  VERBATIM)
set_source_files_properties("${PSPRECOMP_CPU_BRANCH_GENERAL_SOURCE}"
  PROPERTIES GENERATED TRUE)
add_library(psprecomp-cpu-branch-general-generated-c OBJECT
  "${PSPRECOMP_CPU_BRANCH_GENERAL_SOURCE}")
target_include_directories(psprecomp-cpu-branch-general-generated-c PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/dispatch")
target_compile_features(psprecomp-cpu-branch-general-generated-c PRIVATE
  c_std_11)
psprecomp_m0_test_warnings(psprecomp-cpu-branch-general-generated-c)

add_executable(psprecomp-cpu-branch-general-bridge-test
  cpu_branch_general_block_test.cpp
  $<TARGET_OBJECTS:psprecomp-cpu-branch-general-generated-c>)
target_link_libraries(psprecomp-cpu-branch-general-bridge-test PRIVATE
  psprecomp::compiled-runtime
  psprecomp::corpus-runner
  psprecomp::cosim-checkpoint)
target_compile_definitions(psprecomp-cpu-branch-general-bridge-test PRIVATE
  PSP_CPU_BRANCH_PRX="${PSPRECOMP_CPU_BRANCH_PRX_PATH}")
target_compile_features(psprecomp-cpu-branch-general-bridge-test PRIVATE
  cxx_std_17)
psprecomp_m0_test_warnings(psprecomp-cpu-branch-general-bridge-test)

if(COMMAND psprecomp_register_target)
  foreach(_target IN ITEMS
      psprecomp-address-map-test
      psprecomp-aes128-test
      psprecomp-aes-cmac-test
      psprecomp-kirk-personalization-test
      psprecomp-psp-personalization-test
      psprecomp-isa-fixture
      psprecomp-prx-loader-test
      psprecomp-prx-entry-catalog-test
      psprecomp-cpu-executor-test
      psprecomp-machine-memory-test
      psprecomp-mmio-memory-test
      psprecomp-compiled-runtime-test
      psprecomp-compiled-registry-test
      psprecomp-compiled-dispatcher-test
      psprecomp-dispatch-miss-ring-test
      psprecomp-display-scanout-test
      psprecomp-display-controller-test
      psprecomp-display-pipeline-test
      psprecomp-c-emitter-test
      psprecomp-c-emitter-generate
      psprecomp-general-block-c-emitter-generate
      psprecomp-general-block-generated-c
      psprecomp-general-block-compiled-test
      psprecomp-compiled-framebuffer-generated-c
      psprecomp-compiled-framebuffer-differential-test
      psprecomp-cosim-checkpoint-test
      psprecomp-loadcore-memory-adapter-test)
    if(_target STREQUAL "psprecomp-cosim-checkpoint-test" OR
       _target STREQUAL "psprecomp-c-emitter-test")
      psprecomp_register_target("${_target}" ROLE DEV_ORACLE)
    else()
      psprecomp_register_target("${_target}" ROLE SHIPPING)
    endif()
  endforeach()
  if(TARGET psprecomp-dynamic-prx-admission-test)
    psprecomp_register_target(psprecomp-dynamic-prx-admission-test ROLE DEV_ORACLE)
  endif()
  psprecomp_register_target(psprecomp-corpus-runner-test ROLE DEV_ORACLE)
  psprecomp_register_target(psprecomp-fixture-measure-test ROLE DEV_ORACLE)
  psprecomp_register_target(psprecomp-runtime-topology-test ROLE DEV_ORACLE)
  psprecomp_register_target(psprecomp-runtime-display-surface-test ROLE DEV_ORACLE)
  psprecomp_register_target(psprecomp-display-import-service-test ROLE DEV_ORACLE)
  psprecomp_register_target(psprecomp-display-prx-boundary-test ROLE DEV_ORACLE)
  psprecomp_register_target(psprecomp-vshmain-inventory-test ROLE DEV_ORACLE)
  psprecomp_register_target(psprecomp-loader-interpreter-session-test ROLE DEV_ORACLE)
  foreach(_target IN ITEMS
      psprecomp-cpu-branch-c-emitter-generate
      psprecomp-compiled-cpu-branch-generated-c
      psprecomp-compiled-cpu-branch-test
      psprecomp-corpus-compiled-manifest-test
      psprecomp-cpu-branch-general-c-emitter-generate
      psprecomp-cpu-branch-general-generated-c
      psprecomp-cpu-branch-general-bridge-test)
    psprecomp_register_target("${_target}" ROLE DEV_ORACLE)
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
add_test(NAME psprecomp-prx-entry-catalog
  COMMAND psprecomp-prx-entry-catalog-test)
add_test(NAME psprecomp-cpu-executor COMMAND psprecomp-cpu-executor-test)
add_test(NAME psprecomp-machine-memory COMMAND psprecomp-machine-memory-test)
add_test(NAME psprecomp-compiled-runtime COMMAND psprecomp-compiled-runtime-test)
add_test(NAME psprecomp-compiled-registry COMMAND psprecomp-compiled-registry-test)
add_test(NAME psprecomp-compiled-dispatcher
  COMMAND psprecomp-compiled-dispatcher-test)
# Named with the "compiled-runtime" substring (rather than
# "dispatch-miss-ring") so it runs under the same targeted CTest -R filter as
# the rest of the psp-compiled-runtime library's tests.
add_test(NAME psprecomp-compiled-runtime-dispatch-miss-ring
  COMMAND psprecomp-dispatch-miss-ring-test)
add_test(NAME psprecomp-display-scanout COMMAND psprecomp-display-scanout-test)
add_test(NAME psprecomp-display-controller
  COMMAND psprecomp-display-controller-test)
add_test(NAME psprecomp-display-pipeline COMMAND psprecomp-display-pipeline-test)
add_test(NAME psprecomp-runtime-topology COMMAND psprecomp-runtime-topology-test)
add_test(NAME psprecomp-runtime-display-surface
  COMMAND psprecomp-runtime-display-surface-test)
add_test(NAME psprecomp-display-import-service
  COMMAND psprecomp-display-import-service-test)
add_test(NAME psprecomp-display-prx-boundary
  COMMAND psprecomp-display-prx-boundary-test)
add_test(NAME psprecomp-vshmain-inventory
  COMMAND psprecomp-vshmain-inventory-test)
add_test(NAME psprecomp-loader-interpreter-session
  COMMAND psprecomp-loader-interpreter-session-test)
add_test(NAME psprecomp-c-emitter COMMAND psprecomp-c-emitter-test)
add_test(NAME psprecomp-general-block-compiled
  COMMAND psprecomp-general-block-compiled-test)
add_test(NAME psprecomp-compiled-framebuffer-differential
  COMMAND psprecomp-compiled-framebuffer-differential-test)
add_test(NAME psprecomp-cosim-checkpoint
  COMMAND psprecomp-cosim-checkpoint-test)
add_test(NAME psprecomp-loadcore-memory-adapter
  COMMAND psprecomp-loadcore-memory-adapter-test)
if(TARGET psprecomp-dynamic-prx-admission-test)
  add_test(NAME psprecomp-dynamic-prx-admission
    COMMAND psprecomp-dynamic-prx-admission-test)
endif()
add_test(NAME psprecomp-corpus-runner COMMAND psprecomp-corpus-runner-test)
add_test(NAME psprecomp-fixture-measure COMMAND psprecomp-fixture-measure-test)
add_test(NAME psprecomp-compiled-cpu-branch
  COMMAND psprecomp-compiled-cpu-branch-test)
add_test(NAME psprecomp-corpus-compiled-manifest
  COMMAND psprecomp-corpus-compiled-manifest-test)
# The complete twenty-seven-block cosimulation takes ~1300-1500 s of CPU on
# the reference Windows machine, which had outgrown CTest's implicit 1500 s
# default timeout; give the known-long run explicit headroom instead.
set_tests_properties(psprecomp-compiled-cpu-branch PROPERTIES TIMEOUT 3600)
add_test(NAME psprecomp-cpu-branch-general-bridge
  COMMAND psprecomp-cpu-branch-general-bridge-test)
add_test(
  NAME psprecomp-corpus-discovery
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/corpus_discovery_test.py")
add_test(
  NAME psprecomp-instruction-census
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/instruction_census_test.py")
add_test(
  NAME psprecomp-block-topology-census
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/block_topology_census_test.py")
add_test(
  NAME psprecomp-firmware-instruction-census
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/firmware_instruction_census_test.py")
add_test(
  NAME psprecomp-boot-layout-derivation
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/boot_layout_derivation_test.py")
set_tests_properties(psprecomp-boot-layout-derivation
  PROPERTIES SKIP_RETURN_CODE 77)
add_test(
  NAME psprecomp-boot-module-buffer-layout
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/boot_module_buffer_layout_test.py")
add_test(
  NAME psprecomp-cp0-status-probe
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/cp0_status_probe_test.py")

if(TARGET psp-runtime)
  add_test(
    NAME psprecomp-boot-loadcore-cache4-frontier
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/boot_sysmem_frontier_test.py"
            "$<TARGET_FILE:psp-runtime>" --loadcore)
  set_tests_properties(psprecomp-boot-loadcore-cache4-frontier
    PROPERTIES SKIP_RETURN_CODE 77)
  add_test(
    NAME psprecomp-boot-loadcore-count-frontier
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/boot_sysmem_frontier_test.py"
            "$<TARGET_FILE:psp-runtime>" --count)
  set_tests_properties(psprecomp-boot-loadcore-count-frontier
    PROPERTIES SKIP_RETURN_CODE 77)
  add_test(
    NAME psprecomp-boot-loadcore-count-on-ctc0-frontier
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/boot_sysmem_frontier_test.py"
            "$<TARGET_FILE:psp-runtime>" --count-on)
  set_tests_properties(psprecomp-boot-loadcore-count-on-ctc0-frontier
    PROPERTIES SKIP_RETURN_CODE 77)
  add_test(
    NAME psprecomp-boot-exceptionman-control-cache26-frontier
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/boot_sysmem_frontier_test.py"
            "$<TARGET_FILE:psp-runtime>" --exception-control)
  set_tests_properties(psprecomp-boot-exceptionman-control-cache26-frontier
    PROPERTIES SKIP_RETURN_CODE 77)
  add_test(
    NAME psprecomp-boot-exceptionman-control-cache1a-nmi-store-frontier
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/boot_sysmem_frontier_test.py"
            "$<TARGET_FILE:psp-runtime>" --exception-control-cache1a)
  set_tests_properties(psprecomp-boot-exceptionman-control-cache1a-nmi-store-frontier
    PROPERTIES SKIP_RETURN_CODE 77)
  add_test(
    NAME psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-frontier
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/boot_sysmem_frontier_test.py"
            "$<TARGET_FILE:psp-runtime>" --exception-control-cache1a-nmi)
  set_tests_properties(psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-frontier
    PROPERTIES SKIP_RETURN_CODE 77)
  add_test(
    NAME psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-cache1b-frontier
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/boot_sysmem_frontier_test.py"
            "$<TARGET_FILE:psp-runtime>" --exception-control-cache1a-nmi-cache8)
  set_tests_properties(psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-cache1b-frontier
    PROPERTIES SKIP_RETURN_CODE 77)
  add_test(
    NAME psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-cache1b-control14-frontier
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/boot_sysmem_frontier_test.py"
            "$<TARGET_FILE:psp-runtime>" --exception-control-cache1a-nmi-cache8-cache1b)
  set_tests_properties(psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-cache1b-control14-frontier
    PROPERTIES SKIP_RETURN_CODE 77)
  add_test(
    NAME psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-cache1b-control14-on-frontier
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/boot_sysmem_frontier_test.py"
            "$<TARGET_FILE:psp-runtime>" --exception-control-cache1a-nmi-cache8-cache1b-control14)
  set_tests_properties(psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-cache1b-control14-on-frontier
    PROPERTIES SKIP_RETURN_CODE 77)
  add_test(
    NAME psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-cache1b-control14-intc-frontier
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/boot_sysmem_frontier_test.py"
            "$<TARGET_FILE:psp-runtime>" --exception-control-cache1a-nmi-cache8-cache1b-control14-intc)
  set_tests_properties(psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-cache1b-control14-intc-frontier
    PROPERTIES SKIP_RETURN_CODE 77)
  add_test(
    NAME psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-frontier
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/boot_sysmem_frontier_test.py"
            "$<TARGET_FILE:psp-runtime>" --exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc)
  set_tests_properties(psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-frontier
    PROPERTIES SKIP_RETURN_CODE 77)
  add_test(
    NAME psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-im-frontier
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/boot_sysmem_frontier_test.py"
            "$<TARGET_FILE:psp-runtime>" --exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-im)
  set_tests_properties(psprecomp-boot-exceptionman-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-im-frontier
    PROPERTIES SKIP_RETURN_CODE 77)
endif()
