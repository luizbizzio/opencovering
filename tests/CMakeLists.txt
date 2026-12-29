# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
# The unit tests U1 to U5, which call the engine code directly. The driver builds and runs them (tests/README.md).
# Separate from the main CMakeLists.txt, which builds only the engine.
# Windows: use an x64 prompt of the Microsoft C++ tools, and a build folder outside the repository (Linux: -G Ninja):
#   cmake -S tests -B <BUILD> -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release
#   cmake --build <BUILD>
cmake_minimum_required(VERSION 3.20)
# The name of the program stands only in src/identity.hpp (PROGRAM); it is read from there.
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../src/identity.hpp" NAME_LINE REGEX "^constexpr const char\\* PROGRAM = \"[a-z0-9_]+\"")
string(REGEX REPLACE "^.*PROGRAM = \"([a-z0-9_]+)\".*$" "\\1" PROGRAM "${NAME_LINE}")      # no semicolon in the patterns: CMake reads it as a list
if(NOT PROGRAM MATCHES "^[a-z0-9_]+$")
  message(FATAL_ERROR "no line PROGRAM = \"...\"; in ../src/identity.hpp")
endif()
project(${PROGRAM}_tests CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
find_package(Threads REQUIRED)

# The same definitions and options as the two engine programs.
set(OPTIMIZED OPT_ULIST OPT_EVAL OPT_PRUNE OPT_PREFETCH OPT_PRIVSUM OPT_FASTCHECK OPT_BULK)
foreach(t u1_gains u2_limits u3_rules u5_resume_w0)
  add_executable(${t}_plain engine/${t}.cpp)
  add_executable(${t}_optimized engine/${t}.cpp)
  target_compile_definitions(${t}_optimized PRIVATE ${OPTIMIZED})
  foreach(p ${t}_plain ${t}_optimized)
    target_link_libraries(${p} PRIVATE Threads::Threads)
    if(MSVC)
      target_compile_options(${p} PRIVATE /W3 /O2 /Ob3 /GL /arch:AVX2 /EHsc)
      target_compile_definitions(${p} PRIVATE _CRT_SECURE_NO_WARNINGS)
      target_link_options(${p} PRIVATE /LTCG)
    else()
      target_compile_options(${p} PRIVATE -O3 -march=x86-64-v3 -ffp-contract=off -Wall)
    endif()
  endforeach()
endforeach()

# U4 needs the checked library: the normal build has no defined behaviour for this case.
if(MSVC)
  add_executable(u4_deletion_checked engine/u4_deletion.cpp)
  set_target_properties(u4_deletion_checked PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreadedDebugDLL)
  target_compile_options(u4_deletion_checked PRIVATE /W3 /arch:AVX2 /EHsc)
  target_compile_definitions(u4_deletion_checked PRIVATE _CRT_SECURE_NO_WARNINGS _ITERATOR_DEBUG_LEVEL=2)
  target_link_libraries(u4_deletion_checked PRIVATE Threads::Threads)
else()   # GCC and Clang with libstdc++: the checked library is _GLIBCXX_DEBUG
  add_executable(u4_deletion_checked engine/u4_deletion.cpp)
  target_compile_options(u4_deletion_checked PRIVATE -O0 -march=x86-64-v3 -Wall)
  target_compile_definitions(u4_deletion_checked PRIVATE _GLIBCXX_DEBUG _GLIBCXX_ASSERTIONS)
  target_link_libraries(u4_deletion_checked PRIVATE Threads::Threads)
endif()
