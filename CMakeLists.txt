# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
cmake_minimum_required(VERSION 3.20)
# The name of the program stands only in src/identity.hpp (PROGRAM); it is read from there.
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/src/identity.hpp" NAME_LINE REGEX "^constexpr const char\\* PROGRAM = \"[a-z0-9_]+\"")
string(REGEX REPLACE "^.*PROGRAM = \"([a-z0-9_]+)\".*$" "\\1" PROGRAM "${NAME_LINE}")      # no semicolon in the patterns: CMake reads it as a list
if(NOT PROGRAM MATCHES "^[a-z0-9_]+$")
  message(FATAL_ERROR "no line PROGRAM = \"...\"; in src/identity.hpp")
endif()
project(${PROGRAM} CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
find_package(Threads REQUIRED)
string(TOUPPER "${CMAKE_BUILD_TYPE}" TYPE)
# Distribution. x86-64-v3: AVX2 and the other instructions of that level, for every computer that has them; the programs
# check them at the start (src/cpu_check.cpp). native: only for the computer that builds, without the check (GCC and Clang).
set(OPENCOVERING_ARCH "x86-64-v3" CACHE STRING "Processor level: x86-64-v3 or native")
set_property(CACHE OPENCOVERING_ARCH PROPERTY STRINGS x86-64-v3 native)
if(NOT OPENCOVERING_ARCH MATCHES "^(x86-64-v3|native)$")
  message(FATAL_ERROR "OPENCOVERING_ARCH must be x86-64-v3 or native")
endif()
if(MSVC AND OPENCOVERING_ARCH STREQUAL "native")
  message(FATAL_ERROR "OPENCOVERING_ARCH=native needs GCC or Clang; MSVC builds for x86-64-v3 (/arch:AVX2)")
endif()
# MSVC: the whole C and C++ runtime goes into the programs (/MT). GCC and Clang: only libstdc++ and libgcc, which the GCC Runtime Library
# Exception allows; the C library (glibc) stays a shared library of the system, so the programs need a glibc at least as new as that of
# the computer that built them (review of 1.0.0, B3: no part of glibc is distributed).
option(OPENCOVERING_STATIC "Link the C++ runtime into the programs, so that they run on other computers" ON)
if(MSVC)   # the runtime library, named here so that its option can be recorded
  if(OPENCOVERING_STATIC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded$<$<CONFIG:Debug>:Debug>)
    set(RUNTIME_NAME MultiThreaded)
  else()
    set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded$<$<CONFIG:Debug>:Debug>DLL)
    set(RUNTIME_NAME MultiThreadedDLL)
  endif()
  if(TYPE STREQUAL "DEBUG")
    string(REPLACE "MultiThreaded" "MultiThreadedDebug" RUNTIME_NAME "${RUNTIME_NAME}")
  endif()
  set(RUNTIME ${CMAKE_CXX_COMPILE_OPTIONS_MSVC_RUNTIME_LIBRARY_${RUNTIME_NAME}})
endif()
add_executable(${PROGRAM} src/main.cpp)
add_executable(${PROGRAM}_fast src/main.cpp)
set(OPTIMIZED OPT_ULIST OPT_EVAL OPT_PRUNE OPT_PREFETCH OPT_PRIVSUM OPT_FASTCHECK OPT_BULK)
target_compile_definitions(${PROGRAM}_fast PRIVATE ${OPTIMIZED})
if(MSVC)
  set(OPTIONS /W3 /O2 /Ob3 /GL /arch:AVX2 /EHsc)
  set(BASIC /W3 /O2 /EHsc)
  set(DEFINITIONS _CRT_SECURE_NO_WARNINGS)
  set(LINK /LTCG)
else()   # no contraction into FMA: the same rounding as MSVC on every level
  set(OPTIONS -O3 -march=${OPENCOVERING_ARCH} -Wall -ffp-contract=off)
  set(BASIC -O3 -march=x86-64 -mtune=generic -Wall)
  if(OPENCOVERING_STATIC)
    set(LINK -static-libstdc++ -static-libgcc)
  endif()
endif()
# The check of the processor (src/cpu_check.cpp) is a library of its own, compiled for the basic x86-64 level without AVX,
# so that it can run on any x86-64 processor. The options of the programs, which their log records, stay those above.
if(NOT OPENCOVERING_ARCH STREQUAL "native")
  add_library(cpu_check OBJECT src/cpu_check.cpp)
  target_compile_options(cpu_check PRIVATE ${BASIC})
  target_compile_definitions(cpu_check PRIVATE OPENCOVERING_CPU_CHECK)
  foreach(t ${PROGRAM} ${PROGRAM}_fast)
    target_sources(${t} PRIVATE $<TARGET_OBJECTS:cpu_check>)
  endforeach()
endif()

# Identity of the build, written again at every build. See cmake/identity.cmake.
# Sources without a Git folder: give the commit and the hash of the source files of that commit.
set(COVSEARCH_COMMIT "" CACHE STRING "Commit of the sources, only for sources without a Git folder")
set(COVSEARCH_COMMIT_SOURCES "" CACHE STRING "Hash of the source files of that commit, as cmake/identity.cmake computes it")
set(COMMON ${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${TYPE}} ${CMAKE_CXX20_STANDARD_COMPILE_OPTION} ${RUNTIME} ${OPTIONS})
set(LINKER ${CMAKE_EXE_LINKER_FLAGS} ${CMAKE_EXE_LINKER_FLAGS_${TYPE}} ${CMAKE_CXX_CREATE_CONSOLE_EXE} ${LINK})
list(JOIN COMMON " " COMMON)
list(JOIN LINKER " " LINKER)
list(JOIN DEFINITIONS " " PLAIN_TEXT)
list(JOIN OPTIMIZED " " OPTIMIZED_TEXT)
file(WRITE "${CMAKE_BINARY_DIR}/identity_values.cmake" "\
set(SOURCE [==[${CMAKE_SOURCE_DIR}]==])
set(OUTPUT [==[${CMAKE_BINARY_DIR}/identity/identity_build.hpp]==])
set(COMMIT [==[${COVSEARCH_COMMIT}]==])
set(COMMIT_SOURCES [==[${COVSEARCH_COMMIT_SOURCES}]==])
set(COMPILER [==[${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}]==])
set(OPTIONS_PLAIN [==[${CMAKE_BUILD_TYPE}: ${COMMON}; definitions: ${PLAIN_TEXT}; linker: ${LINKER}]==])
set(OPTIONS_OPTIMIZED [==[${CMAKE_BUILD_TYPE}: ${COMMON}; definitions: ${PLAIN_TEXT} ${OPTIMIZED_TEXT}; linker: ${LINKER}]==])
")
add_custom_target(identity COMMAND ${CMAKE_COMMAND} "-DVALUES=${CMAKE_BINARY_DIR}/identity_values.cmake" -P "${CMAKE_SOURCE_DIR}/cmake/identity.cmake"
  BYPRODUCTS "${CMAKE_BINARY_DIR}/identity/identity_build.hpp" VERBATIM)

foreach(t ${PROGRAM} ${PROGRAM}_fast)
  add_dependencies(${t} identity)
  target_include_directories(${t} PRIVATE "${CMAKE_BINARY_DIR}/identity")
  target_link_libraries(${t} PRIVATE Threads::Threads)
  target_compile_options(${t} PRIVATE ${OPTIONS})
  target_compile_definitions(${t} PRIVATE ${DEFINITIONS})
  target_link_options(${t} PRIVATE ${LINK})
endforeach()
