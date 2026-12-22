# MB_DDF as a shared library (libMB_DDF.so) plus the board test suite.
#
# Cross-compile for RK1 with the SDK toolchain file (see build-rk1.sh):
#   cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=$RK1_SDK_ROOT/rk1-toolchain.cmake
#   cmake --build build && cmake --install build --prefix out/stage --strip
cmake_minimum_required(VERSION 3.16)
project(MB_DDF VERSION 1.2.0 LANGUAGES CXX)

option(MBDDF_BUILD_TESTS "Build the board test suite (mbddf_selftest, mbddf_perf)" ON)
set(MBDDF_SHM_NAME "/MB_DDF_V2_SHM" CACHE STRING "Default shared memory name; MB_DDF_SHM_NAME overrides it at run time")
set(MBDDF_INSTALL_LIBDIR "lib" CACHE STRING "Library directory below the install prefix")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  # The verified configuration: optimised, with debug info (stripped on install --strip).
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -O2 -g")
endif()

find_package(Threads REQUIRED)

file(GLOB_RECURSE MBDDF_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/MB_DDF/*.cpp")
add_library(MB_DDF SHARED ${MBDDF_SOURCES})
add_library(MB_DDF::MB_DDF ALIAS MB_DDF)
set_target_properties(MB_DDF PROPERTIES
  VERSION ${PROJECT_VERSION}
  SOVERSION ${PROJECT_VERSION_MAJOR}
  CXX_STANDARD 20              # the library itself uses a few C++20 calls
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  POSITION_INDEPENDENT_CODE ON)
# Applications only need C++17 to include the headers.
target_compile_features(MB_DDF PUBLIC cxx_std_17)
target_compile_definitions(MB_DDF PRIVATE
  MB_DDF_VERSION="${PROJECT_VERSION}"
  MB_DDF_SHARED_MEMORY_NAME="${MBDDF_SHM_NAME}")
target_compile_options(MB_DDF PRIVATE -Wall -Wextra)
target_include_directories(MB_DDF PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
  $<INSTALL_INTERFACE:include>)
target_link_libraries(MB_DDF PUBLIC Threads::Threads)
# Every symbol must resolve inside the library or its dependencies; full RELRO.
target_link_options(MB_DDF PRIVATE -Wl,-z,defs -Wl,--as-needed -Wl,-z,relro -Wl,-z,now)
# Symbols keep default visibility: header-only singletons such as Logger::instance()
# must be shared between the library and the application.

include(CMakePackageConfigHelpers)
install(TARGETS MB_DDF EXPORT MB_DDFTargets
  LIBRARY DESTINATION ${MBDDF_INSTALL_LIBDIR})
install(DIRECTORY MB_DDF/ DESTINATION include/MB_DDF FILES_MATCHING PATTERN "*.h")
install(EXPORT MB_DDFTargets NAMESPACE MB_DDF:: DESTINATION ${MBDDF_INSTALL_LIBDIR}/cmake/MB_DDF)
configure_package_config_file(cmake/MB_DDFConfig.cmake.in
  "${CMAKE_CURRENT_BINARY_DIR}/MB_DDFConfig.cmake"
  INSTALL_DESTINATION ${MBDDF_INSTALL_LIBDIR}/cmake/MB_DDF)
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/MB_DDFConfigVersion.cmake"
  COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/MB_DDFConfig.cmake" "${CMAKE_CURRENT_BINARY_DIR}/MB_DDFConfigVersion.cmake"
  DESTINATION ${MBDDF_INSTALL_LIBDIR}/cmake/MB_DDF)
configure_file(cmake/MB_DDF.pc.in "${CMAKE_CURRENT_BINARY_DIR}/MB_DDF.pc" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/MB_DDF.pc" DESTINATION ${MBDDF_INSTALL_LIBDIR}/pkgconfig)
install(FILES etc/dds.ini.example DESTINATION etc)
# Board bundle extras: install/uninstall scripts and the bundle README.
install(PROGRAMS packaging/install.sh packaging/uninstall.sh DESTINATION .)
install(FILES packaging/README.md DESTINATION .)

if(MBDDF_BUILD_TESTS)
  foreach(t mbddf_selftest mbddf_perf)
    add_executable(${t} tests/${t}.cpp)
    target_link_libraries(${t} PRIVATE MB_DDF::MB_DDF)
    set_target_properties(${t} PROPERTIES
      CXX_STANDARD 17             # proves the public headers work for C++17 applications
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS OFF
      INSTALL_RPATH "$ORIGIN/../${MBDDF_INSTALL_LIBDIR}")
    target_compile_options(${t} PRIVATE -Wall -Wextra)
    target_compile_definitions(${t} PRIVATE MBDDF_EXPECTED_VERSION="${PROJECT_VERSION}")
    # RUNPATH rather than RPATH, so that LD_LIBRARY_PATH (run_tests.sh --installed) can override it.
    target_link_options(${t} PRIVATE -Wl,--enable-new-dtags)
  endforeach()
  install(TARGETS mbddf_selftest mbddf_perf RUNTIME DESTINATION tests)
  install(PROGRAMS tests/run_tests.sh DESTINATION tests)
  install(FILES examples/hello_mbddf.cpp examples/CMakeLists.txt DESTINATION examples)
endif()
