cmake_minimum_required(VERSION 3.24)

# Developer-only measurement frontend. It is not a registered test: the sweep
# root-plans every catalog entry in every Flash0 module and takes minutes,
# which is far beyond what the suite should carry. It is retained as a target
# so the prioritisation measurement is reproducible rather than a scratch
# program that has to be rewritten from prose each time it is questioned.
add_executable(psprecomp-root-plan-census root_plan_census.cpp)
target_link_libraries(psprecomp-root-plan-census PRIVATE
  psprecomp::prx-entry-catalog)
target_compile_features(psprecomp-root-plan-census PRIVATE cxx_std_17)

if(TARGET psprecomp::warnings)
  target_link_libraries(psprecomp-root-plan-census PRIVATE psprecomp::warnings)
elseif(MSVC)
  target_compile_options(psprecomp-root-plan-census PRIVATE
    /W4 /WX /permissive-)
else()
  target_compile_options(psprecomp-root-plan-census PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
endif()

if(COMMAND psprecomp_register_target)
  psprecomp_register_target(psprecomp-root-plan-census ROLE DEV_ORACLE)
endif()
