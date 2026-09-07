add_library(psp-cpu-executor STATIC
  cpu_state.cpp
  guest_clock.cpp
  interpreter.cpp
  scheduler.cpp)
add_library(psprecomp::cpu-executor ALIAS psp-cpu-executor)

target_include_directories(psp-cpu-executor PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-cpu-executor PUBLIC cxx_std_17)
target_link_libraries(psp-cpu-executor PUBLIC psprecomp::allegrex_isa)
target_link_libraries(psp-cpu-executor PRIVATE psprecomp::warnings)

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-cpu-executor ROLE SHIPPING)
endif()
