# find_package(RK1UAVHealth 0.2 REQUIRED), then target_link_libraries(app PRIVATE RK1::UAVHealth)
# Written by hand: what CMake generates depends on its version, and what old versions generate is refused by CMake 4.
if(NOT TARGET RK1::UAVHealth)
  get_filename_component(_rk1_health_local "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)   # usr/local of the board
  add_library(RK1::UAVHealth SHARED IMPORTED)
  set_target_properties(RK1::UAVHealth PROPERTIES
    IMPORTED_LOCATION "${_rk1_health_local}/lib64/libRK1_UAV_Health.so.0.2.1"
    IMPORTED_SONAME "libRK1_UAV_Health.so.0.2"
    INTERFACE_INCLUDE_DIRECTORIES "${_rk1_health_local}/include")
  unset(_rk1_health_local)
endif()
