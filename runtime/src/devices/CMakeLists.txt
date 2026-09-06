add_library(psp-kirk-device STATIC kirk_device.cpp)
add_library(psprecomp::kirk-device ALIAS psp-kirk-device)

target_include_directories(psp-kirk-device PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-kirk-device PUBLIC cxx_std_17)
target_link_libraries(psp-kirk-device PUBLIC
  psprecomp::cpu-executor
  psprecomp::machine-memory
  psprecomp::kirk-personalization
  psprecomp::kirk-static
  psprecomp::kirk-private
  psprecomp::kirk-sha1
  psprecomp::kirk-ecdsa
  psprecomp::sha256)
target_link_libraries(psp-kirk-device PRIVATE psprecomp::warnings)

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-kirk-device ROLE SHIPPING)
endif()