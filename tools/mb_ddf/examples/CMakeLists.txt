# Example application built against an installed MB_DDF bundle with the RK1 SDK:
#   cmake -S examples -B build-hello -DCMAKE_TOOLCHAIN_FILE=$RK1_SDK_ROOT/rk1-toolchain.cmake \
#         -DMB_DDF_DIR=<bundle>/lib/cmake/MB_DDF
#   cmake --build build-hello
cmake_minimum_required(VERSION 3.16)
project(hello_mbddf LANGUAGES CXX)
find_package(MB_DDF 1 CONFIG REQUIRED)
add_executable(hello_mbddf hello_mbddf.cpp)
target_link_libraries(hello_mbddf PRIVATE MB_DDF::MB_DDF)
