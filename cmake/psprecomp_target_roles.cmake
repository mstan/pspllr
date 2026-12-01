include_guard(GLOBAL)

set(_PSPRECOMP_VALID_TARGET_ROLES SHIPPING DEV_ORACLE CLEANROOM_VENDOR)
set(_PSPRECOMP_ALLOWED_RAW_PLATFORM_LIBRARIES
  m pthread dl rt
  ws2_32 winmm user32 advapi32 shell32 ole32 uuid)

set(_PSPRECOMP_CTEST_DASHBOARD_TARGETS)
foreach(_prefix IN ITEMS Experimental Nightly Continuous)
  list(APPEND _PSPRECOMP_CTEST_DASHBOARD_TARGETS "${_prefix}")
  foreach(_suffix IN ITEMS
      Start Update Configure Build Test Coverage MemCheck MemoryCheck Submit Notes Upload)
    list(APPEND _PSPRECOMP_CTEST_DASHBOARD_TARGETS "${_prefix}${_suffix}")
  endforeach()
endforeach()

function(psprecomp_register_target target)
  if(NOT TARGET "${target}")
    message(FATAL_ERROR "Cannot classify missing target: ${target}")
  endif()

  cmake_parse_arguments(ARG "" "ROLE" "" ${ARGN})
  if(NOT ARG_ROLE IN_LIST _PSPRECOMP_VALID_TARGET_ROLES)
    message(FATAL_ERROR
      "Target ${target} requires ROLE SHIPPING, DEV_ORACLE, or CLEANROOM_VENDOR")
  endif()

  get_property(_existing TARGET "${target}" PROPERTY PSPRECOMP_ROLE)
  if(_existing AND NOT _existing STREQUAL ARG_ROLE)
    message(FATAL_ERROR
      "Target ${target} was already classified ${_existing}, not ${ARG_ROLE}")
  endif()
  set_property(TARGET "${target}" PROPERTY PSPRECOMP_ROLE "${ARG_ROLE}")

  get_property(_imported TARGET "${target}" PROPERTY IMPORTED)
  get_property(_type TARGET "${target}" PROPERTY TYPE)
  if(NOT _imported AND NOT _type STREQUAL "INTERFACE_LIBRARY")
    if(NOT TARGET psprecomp-policy)
      message(FATAL_ERROR
        "psprecomp-policy must exist before classifying compiled/generated target ${target}")
    endif()
    # Classification/link-closure checks apply at configure time. Source
    # linters are invoked explicitly through the psprecomp-policy target.
  endif()
endfunction()

function(psprecomp_add_generated_target target role)
  if(NOT role IN_LIST _PSPRECOMP_VALID_TARGET_ROLES)
    message(FATAL_ERROR
      "Generated target ${target} requires role as its second argument")
  endif()
  add_custom_target("${target}" ${ARGN})
  psprecomp_register_target("${target}" ROLE "${role}")
endfunction()

function(_psprecomp_collect_targets directory output)
  get_property(_local DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
  set(_all ${_local})
  get_property(_children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
  foreach(_child IN LISTS _children)
    _psprecomp_collect_targets("${_child}" _child_targets)
    list(APPEND _all ${_child_targets})
  endforeach()
  set("${output}" "${_all}" PARENT_SCOPE)
endfunction()

function(_psprecomp_unwrap_link_item item output)
  set(_item "${item}")
  if(_item MATCHES "^\\$<LINK_ONLY:([^>]+)>$")
    set(_item "${CMAKE_MATCH_1}")
  elseif(_item MATCHES "^\\$<BUILD_INTERFACE:([^>]+)>$")
    set(_item "${CMAKE_MATCH_1}")
  elseif(_item MATCHES "^\\$<TARGET_NAME_IF_EXISTS:([^>]+)>$")
    set(_item "${CMAKE_MATCH_1}")
  elseif(_item MATCHES "^\\$<")
    message(FATAL_ERROR
      "Unsupported generator expression in auditable link closure: ${item}. "
      "Use a classified target without an opaque link expression.")
  endif()
  set("${output}" "${_item}" PARENT_SCOPE)
endfunction()

function(_psprecomp_check_shipping_closure root current chain)
  set(_chain ${chain})
  list(FIND _chain "${current}" _cycle)
  if(NOT _cycle EQUAL -1)
    return()
  endif()
  list(APPEND _chain "${current}")

  get_property(_role TARGET "${current}" PROPERTY PSPRECOMP_ROLE)
  get_property(_imported TARGET "${current}" PROPERTY IMPORTED)
  if(NOT _role)
    if(_imported)
      message(FATAL_ERROR
        "Shipping target ${root} reaches unclassified imported target ${current}")
    endif()
    message(FATAL_ERROR
      "Shipping target ${root} reaches unclassified first-party target ${current}")
  endif()
  if(_role STREQUAL "DEV_ORACLE")
    string(JOIN " -> " _rendered ${_chain})
    message(FATAL_ERROR
      "Shipping closure reaches DEV_ORACLE target: ${_rendered}")
  endif()

  get_property(_links TARGET "${current}" PROPERTY LINK_LIBRARIES)
  get_property(_interface_links TARGET "${current}" PROPERTY INTERFACE_LINK_LIBRARIES)
  get_property(_direct_links TARGET "${current}" PROPERTY INTERFACE_LINK_LIBRARIES_DIRECT)
  get_property(_direct_excludes TARGET "${current}" PROPERTY INTERFACE_LINK_LIBRARIES_DIRECT_EXCLUDE)
  get_property(_link_options TARGET "${current}" PROPERTY LINK_OPTIONS)
  get_property(_interface_link_options TARGET "${current}" PROPERTY INTERFACE_LINK_OPTIONS)
  get_property(_link_directories TARGET "${current}" PROPERTY LINK_DIRECTORIES)
  get_property(_interface_link_directories TARGET "${current}" PROPERTY INTERFACE_LINK_DIRECTORIES)

  set(_raw_link_properties
    LINK_FLAGS
    LINK_FLAGS_DEBUG
    LINK_FLAGS_RELEASE
    LINK_FLAGS_RELWITHDEBINFO
    LINK_FLAGS_MINSIZEREL
    STATIC_LIBRARY_OPTIONS
    STATIC_LIBRARY_FLAGS
    LINK_INTERFACE_LIBRARIES
    LINK_INTERFACE_LIBRARIES_DEBUG
    LINK_INTERFACE_LIBRARIES_RELEASE
    LINK_INTERFACE_LIBRARIES_RELWITHDEBINFO
    LINK_INTERFACE_LIBRARIES_MINSIZEREL
    IMPORTED_LINK_INTERFACE_LIBRARIES
    IMPORTED_LINK_INTERFACE_LIBRARIES_DEBUG
    IMPORTED_LINK_INTERFACE_LIBRARIES_RELEASE
    IMPORTED_LINK_INTERFACE_LIBRARIES_RELWITHDEBINFO
    IMPORTED_LINK_INTERFACE_LIBRARIES_MINSIZEREL)
  foreach(_property IN LISTS _raw_link_properties)
    get_property(_raw_value TARGET "${current}" PROPERTY "${_property}")
    if(_raw_value)
      message(FATAL_ERROR
        "Shipping target ${root} reaches target ${current} with raw ${_property}. "
        "Wrap exact dependencies in classified targets.")
    endif()
  endforeach()

  if(_link_options OR _interface_link_options)
    message(FATAL_ERROR
      "Shipping target ${root} reaches target ${current} with raw LINK_OPTIONS. "
      "Shipping closure requires classified targets, not linker command injection.")
  endif()
  if(_link_directories OR _interface_link_directories)
    message(FATAL_ERROR
      "Shipping target ${root} reaches target ${current} with LINK_DIRECTORIES. "
      "Wrap the exact binary in a classified imported target.")
  endif()

  if(_direct_excludes)
    message(FATAL_ERROR
      "Shipping target ${root} reaches target ${current} with "
      "INTERFACE_LINK_LIBRARIES_DIRECT_EXCLUDE. Direct-link rewriting is not "
      "admitted in a fail-closed shipping graph.")
  endif()

  list(APPEND _links ${_interface_links} ${_direct_links})
  foreach(_raw IN LISTS _links)
    if(NOT _raw OR _raw IN_LIST _PSPRECOMP_LINK_KEYWORDS)
      continue()
    endif()
    if(_raw STREQUAL "debug" OR _raw STREQUAL "optimized" OR _raw STREQUAL "general")
      continue()
    endif()
    _psprecomp_unwrap_link_item("${_raw}" _link)
    if(NOT _link)
      continue()
    endif()
    if(TARGET "${_link}")
      _psprecomp_check_shipping_closure("${root}" "${_link}" "${_chain}")
    elseif(_link IN_LIST _PSPRECOMP_ALLOWED_RAW_PLATFORM_LIBRARIES)
      continue()
    else()
      message(FATAL_ERROR
        "Shipping target ${root} has unclassified raw link item ${_link}. "
        "Only centrally allowlisted platform libraries may be raw; wrap every "
        "other dependency in a classified target.")
    endif()
  endforeach()

  get_property(_sources TARGET "${current}" PROPERTY SOURCES)
  get_property(_interface_sources TARGET "${current}" PROPERTY INTERFACE_SOURCES)
  list(APPEND _sources ${_interface_sources})
  foreach(_source IN LISTS _sources)
    string(REGEX MATCHALL "\\$<TARGET_OBJECTS:([A-Za-z0-9_.:+-]+)>" _object_expressions "${_source}")
    foreach(_expression IN LISTS _object_expressions)
      string(REGEX REPLACE "^\\$<TARGET_OBJECTS:([^>]+)>$" "\\1" _object_target "${_expression}")
      if(NOT TARGET "${_object_target}")
        message(FATAL_ERROR
          "Shipping target ${root} has TARGET_OBJECTS injection from missing/unclassified "
          "target ${_object_target}")
      endif()
      _psprecomp_check_shipping_closure("${root}" "${_object_target}" "${_chain}")
    endforeach()
    if(_source MATCHES "\\.(o|obj|a|lib)(\\.in)?$")
      message(FATAL_ERROR
        "Shipping target ${root} injects raw object/archive source ${_source}; "
        "use a classified target")
    endif()
  endforeach()
endfunction()

function(_psprecomp_mark_cmake_internal_targets)
  foreach(_target IN LISTS _PSPRECOMP_CTEST_DASHBOARD_TARGETS)
    if(TARGET "${_target}")
      set_property(TARGET "${_target}" PROPERTY PSPRECOMP_POLICY_INTERNAL TRUE)
    endif()
  endforeach()
endfunction()

function(psprecomp_finalize_target_policy)
  _psprecomp_mark_cmake_internal_targets()

  foreach(_kind IN ITEMS EXE SHARED MODULE STATIC)
    foreach(_suffix IN ITEMS "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
      set(_variable "CMAKE_${_kind}_LINKER_FLAGS${_suffix}")
      if(DEFINED "${_variable}" AND NOT "${${_variable}}" STREQUAL "")
        message(FATAL_ERROR
          "Raw global linker injection through ${_variable} is forbidden: ${${_variable}}")
      endif()
    endforeach()
  endforeach()

  _psprecomp_collect_targets("${CMAKE_SOURCE_DIR}" _targets)
  list(REMOVE_DUPLICATES _targets)

  foreach(_target IN LISTS _targets)
    get_property(_internal TARGET "${_target}" PROPERTY PSPRECOMP_POLICY_INTERNAL)
    if(_internal)
      continue()
    endif()
    get_property(_role TARGET "${_target}" PROPERTY PSPRECOMP_ROLE)
    get_property(_type TARGET "${_target}" PROPERTY TYPE)
    if(NOT _role)
      message(FATAL_ERROR
        "First-party target ${_target} has no explicit PSPrecomp role")
    endif()

    get_property(_imported TARGET "${_target}" PROPERTY IMPORTED)
    if(NOT _imported AND NOT _type STREQUAL "INTERFACE_LIBRARY")
      get_property(_dependencies TARGET "${_target}" PROPERTY MANUALLY_ADDED_DEPENDENCIES)
      if(NOT "psprecomp-policy" IN_LIST _dependencies)
        message(FATAL_ERROR
          "First-party compiled/generated target ${_target} does not depend on psprecomp-policy")
      endif()
    endif()
  endforeach()

  foreach(_target IN LISTS _targets)
    get_property(_role TARGET "${_target}" PROPERTY PSPRECOMP_ROLE)
    if(_role STREQUAL "SHIPPING")
      _psprecomp_check_shipping_closure("${_target}" "${_target}" "")
    endif()
  endforeach()
endfunction()
