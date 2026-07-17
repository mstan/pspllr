add_test(
  NAME psprecomp-source-policy-stubs
  COMMAND "${Python3_EXECUTABLE}"
          "${PROJECT_SOURCE_DIR}/cmake/audits/source_policy.py"
          stubs --root "${PROJECT_SOURCE_DIR}")

add_test(
  NAME psprecomp-source-policy-purity
  COMMAND "${Python3_EXECUTABLE}"
          "${PROJECT_SOURCE_DIR}/cmake/audits/source_policy.py"
          purity --root "${PROJECT_SOURCE_DIR}")

add_test(
  NAME psprecomp-source-policy-self-test
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/test_source_policy.py"
          "${PROJECT_SOURCE_DIR}/cmake/audits/source_policy.py")

add_test(
  NAME psprecomp-cmake-policy-self-test
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/test_cmake_configuration.py"
          "${CMAKE_COMMAND}"
          "${PROJECT_SOURCE_DIR}"
          "${CMAKE_GENERATOR}"
          "${CMAKE_CXX_COMPILER_ID}")

add_test(
  NAME psprecomp-hardware-result-record
  COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/hardware_result_record_test.py")

if(PSPRECOMP_BUILD_M0_SPEC)
  add_subdirectory(m0)
endif()
