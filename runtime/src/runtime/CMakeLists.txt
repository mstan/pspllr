add_library(psp-runtime-topology STATIC runtime_host.cpp)
add_library(psprecomp::runtime-topology ALIAS psp-runtime-topology)

target_include_directories(psp-runtime-topology PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-runtime-topology PUBLIC cxx_std_17)
target_link_libraries(psp-runtime-topology PUBLIC
  psprecomp::machine-profile
  psprecomp::machine-memory
  psprecomp::cpu-executor
  psprecomp::sha256)
if(TARGET psprecomp::warnings)
  target_link_libraries(psp-runtime-topology PRIVATE psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psp-runtime-topology PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(psp-runtime-topology PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-runtime-topology ROLE DEV_ORACLE)
endif()

add_library(psp-loader-interpreter-session STATIC
  loader_interpreter_session.cpp)
add_library(psprecomp::loader-interpreter-session ALIAS
  psp-loader-interpreter-session)
target_include_directories(psp-loader-interpreter-session PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-loader-interpreter-session PUBLIC cxx_std_17)
target_link_libraries(psp-loader-interpreter-session PUBLIC
  psprecomp::machine-profile
  psprecomp::machine-memory
  psprecomp::cpu-executor
  psprecomp::loadcore-memory-adapter
  psprecomp::prx-loader
  psprecomp::prx-image-identity
  psprecomp::sha256)
if(TARGET psprecomp::warnings)
  target_link_libraries(psp-loader-interpreter-session PRIVATE
    psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psp-loader-interpreter-session PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(psp-loader-interpreter-session PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-loader-interpreter-session ROLE DEV_ORACLE)
endif()

add_library(psp-runtime-display-surface STATIC
  display_debug_presenter.cpp
  display_surface.cpp)
add_library(psprecomp::runtime-display-surface ALIAS
  psp-runtime-display-surface)
target_include_directories(psp-runtime-display-surface PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-runtime-display-surface PUBLIC cxx_std_17)
target_link_libraries(psp-runtime-display-surface PUBLIC
  psprecomp::machine-memory
  psprecomp::display-scanout)
if(TARGET psprecomp::warnings)
  target_link_libraries(psp-runtime-display-surface PRIVATE
    psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psp-runtime-display-surface PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(psp-runtime-display-surface PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-runtime-display-surface ROLE DEV_ORACLE)
endif()

add_library(psp-runtime-display-import-service STATIC
  display_import_service.cpp)
add_library(psprecomp::runtime-display-import-service ALIAS
  psp-runtime-display-import-service)
target_include_directories(psp-runtime-display-import-service PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-runtime-display-import-service PUBLIC cxx_std_17)
target_link_libraries(psp-runtime-display-import-service PUBLIC
  psprecomp::cpu-executor
  psprecomp::runtime-display-surface)
if(TARGET psprecomp::warnings)
  target_link_libraries(psp-runtime-display-import-service PRIVATE
    psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psp-runtime-display-import-service PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(psp-runtime-display-import-service PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-runtime-display-import-service ROLE DEV_ORACLE)
endif()

add_library(psp-runtime-flash0-host-path STATIC
  firmware_asset_path.cpp)
add_library(psprecomp::runtime-flash0-host-path ALIAS
  psp-runtime-flash0-host-path)
target_include_directories(psp-runtime-flash0-host-path PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(psp-runtime-flash0-host-path PUBLIC cxx_std_17)
if(TARGET psprecomp::warnings)
  target_link_libraries(psp-runtime-flash0-host-path PRIVATE
    psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psp-runtime-flash0-host-path PRIVATE /W4 /WX /permissive-)
else()
  target_compile_options(psp-runtime-flash0-host-path PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psp-runtime-flash0-host-path ROLE DEV_ORACLE)
endif()

target_link_libraries(psp-loader-interpreter-session PUBLIC
  psprecomp::runtime-display-import-service)
