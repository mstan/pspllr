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

add_library(psp-loadcore-dynamic-prx-admission STATIC
  dynamic_prx_admission.cpp
  framebuffer_execution.cpp
  lifecycle_execution.cpp)
add_library(psprecomp::loadcore-dynamic-prx-admission ALIAS
  psp-loadcore-dynamic-prx-admission)
target_include_directories(psp-loadcore-dynamic-prx-admission PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-loadcore-dynamic-prx-admission PUBLIC cxx_std_17)
target_link_libraries(psp-loadcore-dynamic-prx-admission PUBLIC
  psprecomp::machine-profile
  psprecomp::machine-memory
  psprecomp::cpu-executor
  psprecomp::prx-loader
  psprecomp::prx-image-identity
  psprecomp::sha256)
option(PSPRECOMP_ENABLE_GENERATED_LIFECYCLE_FIXTURE_TEST
  "Build the opt-in test that consumes a locally verified m4a lifecycle.prx" OFF)
option(PSPRECOMP_ENABLE_GENERATED_FRAMEBUFFER_FIXTURE_TEST
  "Build the opt-in test that consumes a locally verified m4a framebuffer_blit.prx" OFF)
if(PSPRECOMP_ENABLE_GENERATED_LIFECYCLE_FIXTURE_TEST OR
   PSPRECOMP_ENABLE_GENERATED_FRAMEBUFFER_FIXTURE_TEST)
  target_compile_definitions(psp-loadcore-dynamic-prx-admission PRIVATE
    PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING=1)
endif()
if(TARGET psprecomp::warnings)
  target_link_libraries(psp-loadcore-dynamic-prx-admission PRIVATE
    psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psp-loadcore-dynamic-prx-admission PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(psp-loadcore-dynamic-prx-admission PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-loadcore-dynamic-prx-admission ROLE SHIPPING)
endif()
