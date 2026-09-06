add_library(psp-sha1 STATIC sha1.cpp)
add_library(psprecomp::sha1 ALIAS psp-sha1)
target_include_directories(psp-sha1 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-sha1 PUBLIC cxx_std_17)
target_link_libraries(psp-sha1 PRIVATE psprecomp::warnings)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-sha1 ROLE SHIPPING)
endif()

add_library(psp-kirk-sha1 STATIC kirk_sha1.cpp)
add_library(psprecomp::kirk-sha1 ALIAS psp-kirk-sha1)
target_include_directories(psp-kirk-sha1 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-kirk-sha1 PUBLIC cxx_std_17)
target_link_libraries(psp-kirk-sha1
  PUBLIC psprecomp::sha1
  PRIVATE psprecomp::warnings)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-kirk-sha1 ROLE SHIPPING)
endif()

add_library(psp-sha256 STATIC sha256.cpp)
add_library(psprecomp::sha256 ALIAS psp-sha256)
target_include_directories(psp-sha256 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-sha256 PUBLIC cxx_std_17)
target_link_libraries(psp-sha256 PRIVATE psprecomp::warnings)

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-sha256 ROLE SHIPPING)
endif()

add_library(psp-aes128 STATIC aes128.cpp)
add_library(psprecomp::aes128 ALIAS psp-aes128)
target_include_directories(psp-aes128 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-aes128 PUBLIC cxx_std_17)
target_link_libraries(psp-aes128 PRIVATE psprecomp::warnings)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-aes128 ROLE SHIPPING)
endif()

add_library(psp-kirk-personalization STATIC kirk_personalization.cpp)
add_library(psprecomp::kirk-personalization ALIAS psp-kirk-personalization)
target_include_directories(psp-kirk-personalization PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-kirk-personalization PUBLIC cxx_std_17)
target_link_libraries(psp-kirk-personalization
  PUBLIC psprecomp::aes128
  PRIVATE psprecomp::warnings)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-kirk-personalization ROLE SHIPPING)
endif()

add_library(psp-personalization STATIC psp_personalization.cpp)
add_library(psprecomp::psp-personalization ALIAS psp-personalization)
target_include_directories(psp-personalization PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-personalization PUBLIC cxx_std_17)
target_link_libraries(psp-personalization
  PUBLIC psprecomp::aes128 psprecomp::kirk-personalization
  PRIVATE psprecomp::warnings)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-personalization ROLE SHIPPING)
endif()
