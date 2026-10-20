# This executable fixes host-service selection at link time. psp-runtime keeps
# executing firmware syscalls and does not link this service implementation.
add_library(psp-native-services STATIC native_services.cpp module_linker.cpp)
add_library(psprecomp::native-services ALIAS psp-native-services)
target_include_directories(psp-native-services PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-native-services PUBLIC cxx_std_17)
target_link_libraries(psp-native-services PUBLIC psprecomp::cpu-executor psprecomp::prx-loader)
target_link_libraries(psp-native-services PRIVATE psprecomp::warnings)
psprecomp_register_target(psp-native-services ROLE SHIPPING)

add_executable(psp-native native_main.cpp)
target_compile_features(psp-native PRIVATE cxx_std_17)
target_link_libraries(psp-native PRIVATE
  psprecomp::native-services psprecomp::machine-profile
  psprecomp::machine-memory psprecomp::loadcore-memory-adapter
  psprecomp::prx-loader psprecomp::prx-image-identity psprecomp::sha256
  psprecomp::warnings)
psprecomp_register_target(psp-native ROLE SHIPPING)

if(BUILD_TESTING)
  add_executable(psprecomp-native-services-test "${PROJECT_SOURCE_DIR}/tests/m0/native_services_test.cpp")
  target_link_libraries(psprecomp-native-services-test PRIVATE psprecomp::native-services psprecomp::warnings)
  psprecomp_register_target(psprecomp-native-services-test ROLE SHIPPING)
  add_test(NAME psprecomp-native-services COMMAND psprecomp-native-services-test)
  add_executable(psprecomp-native-module-linker-test "${PROJECT_SOURCE_DIR}/tests/m0/native_module_linker_test.cpp")
  target_link_libraries(psprecomp-native-module-linker-test PRIVATE psprecomp::native-services psprecomp::warnings)
  psprecomp_register_target(psprecomp-native-module-linker-test ROLE SHIPPING)
  add_test(NAME psprecomp-native-module-linker COMMAND psprecomp-native-module-linker-test)
  add_test(NAME psprecomp-native-runner
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/m0/native_runner_test.py" "$<TARGET_FILE:psp-native>")
endif()
