# RK1 application project (openEuler 22.03 LTS SP3, Linux 5.10, Arm GNU Toolchain 11.3.rel1).
# Build with build.ps1 / build.bat: it reads config\*.psd1 and passes the RK1 sysroot package's
# toolchain file, which makes the compiler use the board's headers and libraries.
#   - Every .c/.cc/.cpp/.cxx file under src/ is compiled into one program.
#   - libs/include and libs/lib are used automatically (cmake/LocalLibraries.cmake).
#   - Extra include folders: config/user-includes.cmake; MB_DDF and extra libraries:
#     config/user-libraries.cmake.
cmake_minimum_required(VERSION 3.13)

set(RK1_PROJECT_NAME "rk1_app" CACHE STRING "Program name (build.ps1 passes Project.Name)")
if(NOT CMAKE_TOOLCHAIN_FILE)
  message(FATAL_ERROR "Build with build.ps1 (or pass -DCMAKE_TOOLCHAIN_FILE=<RK1 sysroot package>/rk1-toolchain.cmake).")
endif()
project(${RK1_PROJECT_NAME} LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Debug or Release" FORCE)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include("${CMAKE_CURRENT_LIST_DIR}/config/user-includes.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/config/user-libraries.cmake")
set(RK1_LOCAL_LIBS_ROOT "${CMAKE_CURRENT_LIST_DIR}/libs" CACHE PATH "Project-local libraries (include/, lib/)")
include("${CMAKE_CURRENT_LIST_DIR}/cmake/LocalLibraries.cmake")
find_package(Threads REQUIRED)

file(GLOB_RECURSE RK1_APP_SOURCES CONFIGURE_DEPENDS LIST_DIRECTORIES false
     "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc"
     "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cxx")
list(SORT RK1_APP_SOURCES)
if(NOT RK1_APP_SOURCES)
  message(FATAL_ERROR "No source files under src/")
endif()

add_executable(${PROJECT_NAME} ${RK1_APP_SOURCES})
target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_20)
set_target_properties(${PROJECT_NAME} PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" ${RK1_USER_INCLUDE_DIRS})
target_link_libraries(${PROJECT_NAME} PRIVATE rk1_local_libraries Threads::Threads ${RK1_USER_LINK_LIBRARIES})

if(RK1_USE_MB_DDF)
  find_package(MB_DDF 1 CONFIG REQUIRED)
  target_link_libraries(${PROJECT_NAME} PRIVATE MB_DDF::MB_DDF)
  target_compile_definitions(${PROJECT_NAME} PRIVATE RK1_MB_DDF_ENABLED=1)
endif()

# Shared libraries from libs/lib are looked up in lib/ next to the program on the board; no
# folder of this PC may end up in the program.
set_target_properties(${PROJECT_NAME} PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH_USE_LINK_PATH OFF)
if(RK1_LOCAL_SHARED_LIBRARIES)
  set_target_properties(${PROJECT_NAME} PROPERTIES INSTALL_RPATH "$ORIGIN/lib")
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  target_compile_options(${PROJECT_NAME} PRIVATE -g -O0 -Wall -Wextra -pedantic)
else()
  # As in the earlier MB_DDF_v2 project template: optimised, warnings the compiler gives by
  # default are errors, and the program is stripped.
  target_compile_options(${PROJECT_NAME} PRIVATE -O3 -DNDEBUG -Werror)
  target_link_options(${PROJECT_NAME} PRIVATE -s)
endif()
