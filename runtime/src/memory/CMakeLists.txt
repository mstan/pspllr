add_library(psp-machine-memory STATIC machine_memory.cpp)
add_library(psprecomp::machine-memory ALIAS psp-machine-memory)

target_include_directories(psp-machine-memory PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-machine-memory PUBLIC cxx_std_17)
target_link_libraries(psp-machine-memory PUBLIC
  psprecomp::cpu-executor
  psprecomp::machine-profile
  psprecomp::sha256)
target_link_libraries(psp-machine-memory PRIVATE psprecomp::warnings)

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-machine-memory ROLE SHIPPING)
endif()
