# mbddf-topic: the topic framework of docs/mbddf-topic-framework.md as a source library on MB_DDF.
# The library is one header, include/mbddf_topic.h; an application only needs that file and MB_DDF.
#
# In an application that uses CMake:
#   add_subdirectory(<this folder> mbddf-topic)
#   target_link_libraries(my_app PRIVATE mbddf_topic MB_DDF::MB_DDF)
#
# Self-test and examples (tests/run_tests.sh does this):
#   cmake -S . -B OUT -DMBDDF_TOPIC_BUILD_TESTS=ON -DMB_DDF_SOURCE_DIR=<MB_DDF source>   # MB_DDF built from its source
#   cmake -S . -B OUT -DMBDDF_TOPIC_BUILD_TESTS=ON -DMB_DDF_DIR=<bundle>/lib/cmake/MB_DDF   # an installed MB_DDF
cmake_minimum_required(VERSION 3.13)
project(mbddf_topic VERSION 1.1.0 LANGUAGES CXX)

add_library(mbddf_topic INTERFACE)
target_include_directories(mbddf_topic INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(mbddf_topic INTERFACE cxx_std_17)

option(MBDDF_TOPIC_BUILD_TESTS "Build the self-test and the examples" OFF)
set(MB_DDF_SOURCE_DIR "" CACHE PATH "MB_DDF source tree to build together with the tests (else find_package(MB_DDF) is used)")

if(MBDDF_TOPIC_BUILD_TESTS)
  if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_CXX_FLAGS)
    set(CMAKE_CXX_FLAGS "-O2 -g")
  endif()
  if(MB_DDF_SOURCE_DIR)
    set(MBDDF_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    get_filename_component(mbddf_source "${MB_DDF_SOURCE_DIR}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_BINARY_DIR}")
    add_subdirectory("${mbddf_source}" mb_ddf EXCLUDE_FROM_ALL)
  else()
    find_package(MB_DDF 1 CONFIG REQUIRED)
  endif()
  foreach(program state_writer state_reader state_standby_reader event_writer event_reader)
    add_executable(${program} examples/${program}.cpp)
    target_link_libraries(${program} PRIVATE mbddf_topic MB_DDF::MB_DDF)
    target_compile_options(${program} PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endforeach()
  add_executable(topic_selftest tests/topic_selftest.cpp)
  target_include_directories(topic_selftest PRIVATE examples)
  target_link_libraries(topic_selftest PRIVATE mbddf_topic MB_DDF::MB_DDF)
  target_compile_options(topic_selftest PRIVATE -Wall -Wextra -Werror)
endif()
