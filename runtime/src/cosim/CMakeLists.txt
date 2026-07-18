add_library(psp-cosim-checkpoint STATIC checkpoint.cpp)
add_library(psprecomp::cosim-checkpoint ALIAS psp-cosim-checkpoint)
target_include_directories(psp-cosim-checkpoint PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-cosim-checkpoint PUBLIC cxx_std_17)
target_link_libraries(psp-cosim-checkpoint PUBLIC
  psprecomp::cpu-executor
  psprecomp::machine-memory
  psprecomp::sha256)
target_link_libraries(psp-cosim-checkpoint PRIVATE psprecomp::warnings)

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-cosim-checkpoint ROLE DEV_ORACLE)
endif()
