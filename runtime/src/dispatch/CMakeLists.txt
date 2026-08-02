add_library(psp-compiled-runtime STATIC
  compiled_dispatcher.cpp
  compiled_program.cpp
  compiled_registry.cpp
  compiled_successors.cpp
  compiled_runtime.cpp
  dispatch_miss_ring.cpp)
add_library(psprecomp::compiled-runtime ALIAS psp-compiled-runtime)

target_include_directories(psp-compiled-runtime PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-compiled-runtime PUBLIC cxx_std_17)
target_link_libraries(psp-compiled-runtime PUBLIC psprecomp::cpu-executor)
target_link_libraries(psp-compiled-runtime PRIVATE psprecomp::warnings)

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-compiled-runtime ROLE SHIPPING)
endif()
