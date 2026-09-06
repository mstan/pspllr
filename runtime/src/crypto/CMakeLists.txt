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

add_library(psp-ec160 STATIC ec160.cpp)
add_library(psprecomp::ec160 ALIAS psp-ec160)
target_include_directories(psp-ec160 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-ec160 PUBLIC cxx_std_17)
target_link_libraries(psp-ec160
  PRIVATE psprecomp::sha256 psprecomp::warnings)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-ec160 ROLE SHIPPING)
endif()

add_library(psp-kirk-ecdsa STATIC kirk_ecdsa.cpp)
add_library(psprecomp::kirk-ecdsa ALIAS psp-kirk-ecdsa)
target_include_directories(psp-kirk-ecdsa PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-kirk-ecdsa PUBLIC cxx_std_17)
target_link_libraries(psp-kirk-ecdsa
  PUBLIC psprecomp::ec160
  PRIVATE psprecomp::warnings)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-kirk-ecdsa ROLE SHIPPING)
endif()

add_library(psp-aes128 STATIC aes128.cpp)
add_library(psprecomp::aes128 ALIAS psp-aes128)
target_include_directories(psp-aes128 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-aes128 PUBLIC cxx_std_17)
target_link_libraries(psp-aes128 PRIVATE psprecomp::warnings)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-aes128 ROLE SHIPPING)
endif()

add_library(psp-aes-cmac STATIC aes_cmac.cpp)
add_library(psprecomp::aes-cmac ALIAS psp-aes-cmac)
target_include_directories(psp-aes-cmac PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-aes-cmac PUBLIC cxx_std_17)
target_link_libraries(psp-aes-cmac
  PUBLIC psprecomp::aes128
  PRIVATE psprecomp::warnings)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-aes-cmac ROLE SHIPPING)
endif()

add_library(psp-kirk-static STATIC kirk_static.cpp)
add_library(psprecomp::kirk-static ALIAS psp-kirk-static)
target_include_directories(psp-kirk-static PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-kirk-static PUBLIC cxx_std_17)
target_link_libraries(psp-kirk-static
  PUBLIC psprecomp::aes128
  PRIVATE psprecomp::warnings)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-kirk-static ROLE SHIPPING)
endif()

add_library(psp-kirk-private STATIC kirk_private.cpp)
add_library(psprecomp::kirk-private ALIAS psp-kirk-private)
target_include_directories(psp-kirk-private PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-kirk-private PUBLIC cxx_std_17)
target_link_libraries(psp-kirk-private
  PUBLIC psprecomp::aes128 psprecomp::aes-cmac
  PRIVATE psprecomp::warnings)
if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-kirk-private ROLE SHIPPING)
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
