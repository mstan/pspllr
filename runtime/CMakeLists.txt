if(NOT PSPRECOMP_BUILD_M0_SPEC)
  message(FATAL_ERROR
    "psp-runtime requires PSPRECOMP_BUILD_M0_SPEC=ON because it links the "
    "interpreter-first M0 machine components")
endif()

set(_psprecomp_runtime_boot_main "${CMAKE_CURRENT_SOURCE_DIR}/src/boot/boot_main.cpp")
if(NOT EXISTS "${_psprecomp_runtime_boot_main}")
  message(FATAL_ERROR
    "psp-runtime requested, but interpreter entry source is absent: "
    "${_psprecomp_runtime_boot_main}")
endif()

add_executable(psp-runtime "${_psprecomp_runtime_boot_main}")
target_compile_features(psp-runtime PRIVATE cxx_std_17)
target_link_libraries(psp-runtime PRIVATE
  psprecomp::machine-profile
  psprecomp::machine-memory
  psprecomp::cpu-executor
  psprecomp::prx-loader
  psprecomp::prx-image-identity
  psprecomp::psp-personalization
  psprecomp::kirk-device
  psprecomp::sha256)
target_link_libraries(psp-runtime PRIVATE psprecomp::warnings)
psprecomp_register_target(psp-runtime ROLE SHIPPING)

if(BUILD_TESTING)
  add_test(NAME psprecomp-boot-runtime
    COMMAND "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/tests/m0/boot_runtime_test.py"
      "$<TARGET_FILE:psp-runtime>")
  add_test(NAME psprecomp-boot-firmware-frontier
    COMMAND "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/tests/m0/boot_firmware_test.py"
      "$<TARGET_FILE:psp-runtime>")
  set_tests_properties(psprecomp-boot-firmware-frontier PROPERTIES SKIP_RETURN_CODE 77)
  add_test(NAME psprecomp-boot-encrypted-frontier
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/../tests/m0/boot_firmware_test.py"
      "$<TARGET_FILE:psp-runtime>" --encrypted)
  set_tests_properties(psprecomp-boot-encrypted-frontier PROPERTIES SKIP_RETURN_CODE 77)
  add_test(NAME psprecomp-boot-cache14-frontier
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/../tests/m0/boot_firmware_test.py"
      "$<TARGET_FILE:psp-runtime>" --cache14)
  set_tests_properties(psprecomp-boot-cache14-frontier PROPERTIES SKIP_RETURN_CODE 77)
  add_test(NAME psprecomp-boot-cache18-frontier
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/../tests/m0/boot_firmware_test.py"
      "$<TARGET_FILE:psp-runtime>" --cache18)
  set_tests_properties(psprecomp-boot-cache18-frontier PROPERTIES SKIP_RETURN_CODE 77)
  add_test(NAME psprecomp-boot-sysmem-frontier
    COMMAND "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/tests/m0/boot_sysmem_frontier_test.py"
      "$<TARGET_FILE:psp-runtime>")
  set_tests_properties(psprecomp-boot-sysmem-frontier PROPERTIES SKIP_RETURN_CODE 77)
  add_test(NAME psprecomp-boot-protection-frontier
    COMMAND "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/tests/m0/boot_sysmem_frontier_test.py"
      "$<TARGET_FILE:psp-runtime>" --protection)
  set_tests_properties(psprecomp-boot-protection-frontier PROPERTIES SKIP_RETURN_CODE 77)
endif()
