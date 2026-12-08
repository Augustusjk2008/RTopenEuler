# MB_DDF example: one program that publishes or subscribes on the topic "demo://hello".
# MB_DDF 1.1.0 (headers, libMB_DDF.so and its CMake package) is part of the rk1-irtos-1.0 sysroot,
# so find_package needs no extra settings. On the board, install MB_DDF first (install.sh in the
# mb_ddf-1.1.0-rk1-aarch64 package), or copy libMB_DDF.so.1 next to the program.
cmake_minimum_required(VERSION 3.16)
project(mbddf_demo LANGUAGES CXX)
find_package(MB_DDF 1 CONFIG REQUIRED)
add_executable(mbddf-demo mbddf_demo.cpp)
target_compile_features(mbddf-demo PRIVATE cxx_std_17)
target_link_libraries(mbddf-demo PRIVATE MB_DDF::MB_DDF)
