cmake_minimum_required(VERSION 3.13)
project(RK1_UAV_Health VERSION 0.2.0 LANGUAGES CXX)

option(RK1_UAV_HEALTH_BUILD_TESTS "Build the tests of tests/run_tests.sh" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Nothing from the build folder may get into the files: the same sources give the same bytes wherever they are built.
set(CMAKE_SKIP_RPATH ON)
find_package(Threads REQUIRED)

add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -fvisibility=hidden -ffile-prefix-map=${CMAKE_SOURCE_DIR}=uav-health)
add_compile_definitions(_GNU_SOURCE RK1_UAV_HEALTH_VERSION="${PROJECT_VERSION}")
include_directories(include src)

# The client library: only the calls of rk1/uav_health.h are visible, and it needs no C++ library, so that C programs can
# use it as well. Before version 1.0 every minor version is a new interface, hence the SONAME with two numbers.
add_library(RK1_UAV_Health SHARED src/client.cpp src/transport.cpp)
set_target_properties(RK1_UAV_Health PROPERTIES
  VERSION ${PROJECT_VERSION}
  SOVERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR})
add_library(RK1::UAVHealth ALIAS RK1_UAV_Health)
target_include_directories(RK1_UAV_Health INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(RK1_UAV_Health PRIVATE -fno-exceptions -fno-rtti)
target_link_libraries(RK1_UAV_Health PRIVATE Threads::Threads)
target_link_options(RK1_UAV_Health PRIVATE -Wl,-z,defs -Wl,-z,relro -Wl,-z,now -Wl,--as-needed)

add_executable(rk1-uav-healthd
  src/healthd.cpp src/monitor.cpp src/metrics.cpp src/config.cpp src/transport.cpp)
target_link_options(rk1-uav-healthd PRIVATE -Wl,-z,relro -Wl,-z,now -Wl,--as-needed)

add_executable(rk1-healthctl src/healthctl.cpp)
target_link_libraries(rk1-healthctl PRIVATE RK1_UAV_Health)
target_link_options(rk1-healthctl PRIVATE -Wl,-z,relro -Wl,-z,now -Wl,--as-needed)

if(RK1_UAV_HEALTH_BUILD_TESTS)
  add_executable(health_logic_test tests/logic_test.cpp src/monitor.cpp src/metrics.cpp src/config.cpp src/transport.cpp)
  add_executable(health_client_test tests/client_test.cpp src/transport.cpp)
  target_link_libraries(health_client_test PRIVATE RK1_UAV_Health Threads::Threads ${CMAKE_DL_LIBS})
  set_target_properties(health_client_test PROPERTIES ENABLE_EXPORTS ON)   # the library finds its counting malloc()
endif()

# ---- the installed tree is the root of the board's file system
install(TARGETS RK1_UAV_Health LIBRARY DESTINATION usr/local/lib64)
install(TARGETS rk1-uav-healthd RUNTIME DESTINATION usr/libexec)
install(TARGETS rk1-healthctl RUNTIME DESTINATION usr/bin)
install(DIRECTORY include/rk1 DESTINATION usr/local/include)
install(FILES packaging/rk1-uav-health.service packaging/rk1-uav-health.socket DESTINATION etc/systemd/system)
install(FILES packaging/uav-health.conf DESTINATION etc/rk1)
install(FILES packaging/rk1-uav-health.ld.conf DESTINATION etc/ld.so.conf.d RENAME rk1-uav-health.conf)
foreach(file RK1UAVHealthConfig.cmake RK1UAVHealthConfigVersion.cmake)
  configure_file(cmake/${file}.in ${CMAKE_CURRENT_BINARY_DIR}/${file} @ONLY)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${file} DESTINATION usr/local/lib64/cmake/RK1UAVHealth)
endforeach()
