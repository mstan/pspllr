cmake_minimum_required(VERSION 3.24)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(psprecomp_profile_tool LANGUAGES NONE)
  enable_testing()
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_test(
  NAME psprecomp-profile-python
  COMMAND "${Python3_EXECUTABLE}" -m unittest discover
          -s "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/m0"
          -p "profile_*.py")
