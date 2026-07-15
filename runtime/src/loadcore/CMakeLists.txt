add_library(psp-loadcore-memory-adapter STATIC memory_adapter.cpp)
add_library(psprecomp::loadcore-memory-adapter ALIAS
  psp-loadcore-memory-adapter)

target_include_directories(psp-loadcore-memory-adapter PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-loadcore-memory-adapter PUBLIC cxx_std_17)
target_link_libraries(psp-loadcore-memory-adapter PUBLIC
  psprecomp::machine-memory
  psprecomp::prx-loader)
if(TARGET psprecomp::warnings)
  target_link_libraries(psp-loadcore-memory-adapter PRIVATE
    psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psp-loadcore-memory-adapter PRIVATE
    /W4 /WX /permissive-)
else()
  target_compile_options(psp-loadcore-memory-adapter PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-loadcore-memory-adapter ROLE SHIPPING)
endif()
