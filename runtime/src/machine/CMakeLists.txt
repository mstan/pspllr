if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.24)
  project(psprecomp_machine_profile LANGUAGES CXX)
endif()

add_library(psp-machine-profile STATIC
  address_map.cpp
  profile.cpp)
add_library(psprecomp::machine-profile ALIAS psp-machine-profile)

target_include_directories(psp-machine-profile PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-machine-profile PUBLIC cxx_std_17)

if(TARGET psprecomp::warnings)
  target_link_libraries(psp-machine-profile PRIVATE psprecomp::warnings)
else()
  if(MSVC)
    target_compile_options(psp-machine-profile PRIVATE /W4 /WX /permissive-)
  else()
    target_compile_options(psp-machine-profile PRIVATE
      -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
  endif()
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-machine-profile ROLE SHIPPING)
endif()
