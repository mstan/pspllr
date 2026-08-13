add_library(psp-display-scanout STATIC
  controller.cpp
  scanout.cpp)
add_library(psprecomp::display-scanout ALIAS psp-display-scanout)

target_include_directories(psp-display-scanout PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-display-scanout PUBLIC cxx_std_17)

if(TARGET psprecomp::warnings)
  target_link_libraries(psp-display-scanout PRIVATE psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psp-display-scanout PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(psp-display-scanout PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-display-scanout ROLE SHIPPING)
endif()
