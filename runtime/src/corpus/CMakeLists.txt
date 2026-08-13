add_library(psp-corpus-runner STATIC corpus_runner.cpp)
add_library(psprecomp::corpus-runner ALIAS psp-corpus-runner)

target_include_directories(psp-corpus-runner PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-corpus-runner PUBLIC cxx_std_17)
target_link_libraries(psp-corpus-runner PUBLIC
  psprecomp::cpu-executor
  psprecomp::loadcore-memory-adapter
  psprecomp::machine-memory
  psprecomp::prx-image-identity
  psprecomp::prx-loader
  psprecomp::compiled-runtime
  psprecomp::cosim-checkpoint
  psprecomp::sha256)
if(TARGET psprecomp::warnings)
  target_link_libraries(psp-corpus-runner PRIVATE psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psp-corpus-runner PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(psp-corpus-runner PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-corpus-runner ROLE DEV_ORACLE)
endif()
