if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.24)
  project(psprecomp_baremetal_loader LANGUAGES CXX)
  enable_testing()
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(_psprecomp_baremetal_standalone TRUE)
else()
  set(_psprecomp_baremetal_standalone FALSE)
endif()

add_library(psprecomp-prx-loader STATIC prx_loader.cpp)
add_library(psprecomp::prx-loader ALIAS psprecomp-prx-loader)
target_include_directories(psprecomp-prx-loader PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psprecomp-prx-loader PUBLIC cxx_std_17)

if(TARGET psprecomp::warnings)
  target_link_libraries(psprecomp-prx-loader PRIVATE psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psprecomp-prx-loader PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(psprecomp-prx-loader PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-prx-loader ROLE SHIPPING)
endif()

if(_psprecomp_baremetal_standalone)
  add_executable(psprecomp-prx-loader-test
    "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/m0/prx_loader_test.cpp")
  target_link_libraries(psprecomp-prx-loader-test PRIVATE psprecomp-prx-loader)
  target_compile_definitions(psprecomp-prx-loader-test PRIVATE
    PSP_ICACHE_PRX="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/icache/icache.prx"
    PSP_ICACHE_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu/icache/icache.expected"
    PSP_CPU_CORPUS="${CMAKE_CURRENT_SOURCE_DIR}/../../../refs/pspautotests/tests/cpu")
  target_compile_features(psprecomp-prx-loader-test PRIVATE cxx_std_17)

  if(MSVC)
    target_compile_options(psprecomp-prx-loader-test PRIVATE /W4 /WX /permissive-)
  else()
    target_compile_options(psprecomp-prx-loader-test PRIVATE
      -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
  endif()

  add_test(NAME psprecomp-prx-loader COMMAND psprecomp-prx-loader-test)
  add_test(
    NAME psprecomp-corpus-discovery
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/m0/corpus_discovery_test.py")
endif()
