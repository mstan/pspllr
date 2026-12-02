cmake_minimum_required(VERSION 3.20)
project(PspllrInputLoader LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
if(NOT PSPLLR_UPSTREAM)
  message(FATAL_ERROR "Supply the pinned upstream source directory")
endif()
find_package(ZLIB REQUIRED)
add_subdirectory("${PSPLLR_UPSTREAM}/ext/libkirk" kirk)
add_executable(pspllr-input-loader
  input_loader.cpp
  "${CMAKE_CURRENT_LIST_DIR}/../../baremetal/prx_loader.cpp"
  "${PSPLLR_UPSTREAM}/Core/ELF/PrxDecrypter.cpp"
  "${PSPLLR_UPSTREAM}/Core/Util/KL4E.cpp")
target_include_directories(pspllr-input-loader PRIVATE
  "${PSPLLR_UPSTREAM}" "${CMAKE_CURRENT_LIST_DIR}/../../baremetal")
target_link_libraries(pspllr-input-loader PRIVATE kirk ZLIB::ZLIB)
