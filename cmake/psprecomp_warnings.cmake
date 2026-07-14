if(TARGET psprecomp_warnings)
  return()
endif()

add_library(psprecomp_warnings INTERFACE)
add_library(psprecomp::warnings ALIAS psprecomp_warnings)

if(MSVC)
  target_compile_options(psprecomp_warnings INTERFACE /W4 /WX /permissive-)
else()
  target_compile_options(psprecomp_warnings INTERFACE
    -Wall
    -Wextra
    -Wpedantic
    -Werror)
endif()
