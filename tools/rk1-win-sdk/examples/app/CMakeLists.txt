# Application skeleton for RK1 / 智能实时操作系统 1.0. Copy this folder to start a new project.
#  - Every .c/.cpp file under src/ is compiled into one program: add files and build again.
#  - Prebuilt libraries of your own go in libs/: headers in libs/include, libraries in libs/lib
#    (a .a is preferred over a .so of the same name). Build them with this toolchain package too,
#    and check them with tools\check-binary.cmd: libraries built with the compiler's own C++
#    library need GLIBCXX_3.4.29 and cannot run on the board.
#  - MB_DDF is part of the toolchain package: see the two commented lines at the end.
cmake_minimum_required(VERSION 3.16)
project(app LANGUAGES C CXX)

file(GLOB_RECURSE APP_SOURCES CONFIGURE_DEPENDS LIST_DIRECTORIES false
     "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc"
     "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cxx")
add_executable(app ${APP_SOURCES})
target_include_directories(app PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(app PRIVATE cxx_std_20)
set_target_properties(app PROPERTIES CXX_EXTENSIONS OFF)
target_compile_options(app PRIVATE -Wall -Wextra $<$<CONFIG:Debug>:-O0 -g3>)
find_package(Threads REQUIRED)
target_link_libraries(app PRIVATE Threads::Threads)

# Project-local prebuilt libraries (libs/include, libs/lib).
if(IS_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/libs/include")
  target_include_directories(app PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/libs/include")
endif()
file(GLOB _app_static CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/libs/lib/*.a")
file(GLOB _app_shared CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/libs/lib/*.so")
set(_app_seen "")
foreach(_lib IN LISTS _app_static _app_shared)
  get_filename_component(_name "${_lib}" NAME_WE)
  if(NOT _name IN_LIST _app_seen)
    list(APPEND _app_seen "${_name}")
    target_link_libraries(app PRIVATE "${_lib}")
  endif()
endforeach()

# MB_DDF 1.1.0 (on the board, install it first with install.sh from the mb_ddf package):
# find_package(MB_DDF 1 CONFIG REQUIRED)
# target_link_libraries(app PRIVATE MB_DDF::MB_DDF)
