# A static C++ library standing in for a vendored dependency. The archive's
# objects need libstdc++; linking them into the consuming program checks that
# the subproject was compiled with the program's C++ library, not libc++.
cmake_minimum_required(VERSION 3.16)
project(greet LANGUAGES CXX)

add_library(greet STATIC greet.cpp)
target_include_directories(greet PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)

install(TARGETS greet ARCHIVE DESTINATION lib)
install(FILES include/greet.h DESTINATION include)
