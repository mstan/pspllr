add_library(psp-sha256 STATIC sha256.cpp)
add_library(psprecomp::sha256 ALIAS psp-sha256)
target_include_directories(psp-sha256 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-sha256 PUBLIC cxx_std_17)
target_link_libraries(psp-sha256 PRIVATE psprecomp::warnings)

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-sha256 ROLE SHIPPING)
endif()
