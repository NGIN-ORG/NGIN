if(NOT DEFINED NGIN_WORKSPACE_ROOT)
  message(FATAL_ERROR "NGIN_WORKSPACE_ROOT is required")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/NGINWorkspace.cmake")

foreach(_c IN LISTS NGIN_WORKSPACE_KNOWN_COMPONENTS)
  ngin_workspace_component_dir(_dir "${_c}" "${NGIN_WORKSPACE_ROOT}")
  if(_dir)
    message(STATUS "[present] ${_c}")
  else()
    message(STATUS "[missing] ${_c}")
  endif()
endforeach()
