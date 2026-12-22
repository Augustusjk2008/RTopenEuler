# CMake toolchain file of the RK1 sysroot package (openEuler 22.03 LTS SP3, Linux 5.10 kernel
# headers), for Windows hosts.
#
# Compiler: Arm GNU Toolchain 11.3.rel1 aarch64-none-linux-gnu, found through RK1_ARM_TOOLCHAIN or
#   PATH (either its install folder or its bin folder may be on PATH).
# Headers and libraries: the board's own, from ./sysroot (glibc 2.34, libstdc++ 10.3.1 with
#   GLIBCXX_3.4.28, Linux 5.10 UAPI headers, MB_DDF 1.2.0). The compiler's own glibc 2.35 and
#   libstdc++ 11 (GLIBCXX_3.4.29) are newer than the board's, so they must not be used:
#   -nostdinc++ with the board's C++ headers, and the board's library folders searched first.
#
# Use:  cmake -S <src> -B <build> -G Ninja -DCMAKE_TOOLCHAIN_FILE=<this file>
#       (the project template's build.ps1 does this).

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

get_filename_component(RK1_SYSROOT_PKG "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
if(RK1_SYSROOT_PKG MATCHES "[ ]")
  message(FATAL_ERROR "rk1-sysroot: move the package to a folder without spaces, "
                      "for example D:/tc/rk1-sysroot (now: ${RK1_SYSROOT_PKG})")
endif()

set(RK1_TRIPLE aarch64-none-linux-gnu)
if(NOT CMAKE_C_COMPILER)
  set(_rk1_hints "")
  if(DEFINED ENV{RK1_ARM_TOOLCHAIN})
    file(TO_CMAKE_PATH "$ENV{RK1_ARM_TOOLCHAIN}" _rk1_env)
    list(APPEND _rk1_hints "${_rk1_env}")
  endif()
  # PATH_SUFFIXES bin also covers the case where PATH holds the install folder itself.
  find_program(RK1_GCC NAMES ${RK1_TRIPLE}-gcc
               HINTS ${_rk1_hints}
               PATHS "D:/Program Files (x86)/Arm GNU Toolchain aarch64-none-linux-gnu/11.3 rel1"
                     "C:/Program Files (x86)/Arm GNU Toolchain aarch64-none-linux-gnu/11.3 rel1"
               PATH_SUFFIXES bin
               NO_CMAKE_FIND_ROOT_PATH)
  if(NOT RK1_GCC)
    message(FATAL_ERROR "rk1-sysroot: ${RK1_TRIPLE}-gcc not found. Add the Arm GNU Toolchain "
                        "11.3.rel1 folder (or its bin folder) to PATH, or set RK1_ARM_TOOLCHAIN.")
  endif()
  get_filename_component(_rk1_bin "${RK1_GCC}" DIRECTORY)
  get_filename_component(_rk1_ext "${RK1_GCC}" EXT)
  set(CMAKE_C_COMPILER "${_rk1_bin}/${RK1_TRIPLE}-gcc${_rk1_ext}")
  set(CMAKE_CXX_COMPILER "${_rk1_bin}/${RK1_TRIPLE}-g++${_rk1_ext}")
  execute_process(COMMAND "${CMAKE_C_COMPILER}" -dumpfullversion
                  OUTPUT_VARIABLE _rk1_version OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT _rk1_version STREQUAL "11.3.1")
    message(WARNING "rk1-sysroot was tested with Arm GNU Toolchain 11.3.rel1 (GCC 11.3.1); "
                    "found GCC ${_rk1_version} at ${CMAKE_C_COMPILER}.")
  endif()
endif()

set(CMAKE_SYSROOT "${RK1_SYSROOT_PKG}/sysroot")
set(_rk1_cxx "${CMAKE_SYSROOT}/usr/include/c++/10.3.1")
set(CMAKE_CXX_FLAGS_INIT
    "-nostdinc++ -isystem ${_rk1_cxx} -isystem ${_rk1_cxx}/aarch64-linux-gnu -isystem ${_rk1_cxx}/backward")
# The explicit -L folders come before the compiler's own lib64 folder (which holds its newer
# libstdc++). Libraries needed by those libraries are found through the linker's built-in
# =/usr/lib64 and =/usr/local/lib search folders, which are relative to the sysroot.
set(_rk1_link "-L${CMAKE_SYSROOT}/usr/lib64 -L${CMAKE_SYSROOT}/usr/local/lib")
set(CMAKE_EXE_LINKER_FLAGS_INIT "${_rk1_link}")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "${_rk1_link}")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "${_rk1_link}")

set(CMAKE_FIND_ROOT_PATH "${CMAKE_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Replacing this package by another version must rebuild every object of a project. The build tools compare file
# dates, and the headers of a newer package can be older than the objects: without this, the project would keep
# the code from the previous headers. The definition changes with the package, so the compile commands do too.
file(SHA256 "${RK1_SYSROOT_PKG}/manifest.json" _rk1_package)
string(SUBSTRING "${_rk1_package}" 0 12 _rk1_package)
add_compile_definitions(RK1_SYSROOT_PACKAGE=0x${_rk1_package})
