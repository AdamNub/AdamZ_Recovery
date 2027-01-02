cmake_minimum_required(VERSION 3.16)
project(adamz_recovery VERSION 0.1.0 LANGUAGES CXX)

option(ADAMZ_BUILD_TESTS "Build Adamz Core unit tests" ON)
option(ADAMZ_BUILD_FUZZERS "Build Clang libFuzzer targets" OFF)
option(ADAMZ_ENABLE_WERROR "Treat compiler warnings as errors for host builds" OFF)

if(ADAMZ_ENABLE_WERROR)
    add_compile_options(-Wall -Wextra -Werror)
endif()

add_subdirectory(platform/adamz/core)

message(STATUS "Adamz Recovery host configuration:")
message(STATUS "  Build type:    ${CMAKE_BUILD_TYPE}")
message(STATUS "  CXX compiler:  ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "  Build tests:   ${ADAMZ_BUILD_TESTS}")
message(STATUS "  Build fuzzers: ${ADAMZ_BUILD_FUZZERS}")
message(STATUS "  Werror:        ${ADAMZ_ENABLE_WERROR}")
