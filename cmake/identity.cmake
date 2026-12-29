# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Luiz Bizzio
# Additional attribution term under GPLv3 section 7(b): see NOTICE.md.
# Writes identity_build.hpp at every build: commit, state, hash of the sources, compiler, options.
#   cmake -DVALUES=<identity_values.cmake> -P identity.cmake
# VALUES is written by CMakeLists.txt and sets SOURCE, OUTPUT, COMMIT, COMMIT_SOURCES, COMPILER, OPTIONS_PLAIN, OPTIONS_OPTIMIZED.
#
# Commit and state come from
#   1. COMMIT, given by hand, for sources without a Git folder. The state is the result of a comparison: "clean" if the hash of
#      the files here equals COMMIT_SOURCES, the hash of the files of that commit, "modified" if not, "unknown" if none was given.
#   2. the Git folder of the sources.
#   3. nothing: both are "unknown".
cmake_minimum_required(VERSION 3.20)
include("${VALUES}")

# Hash of the list "<SHA-256>  <path>" of every file that this build reads, sorted by path.
file(GLOB_RECURSE FILES LIST_DIRECTORIES false RELATIVE "${SOURCE}" "${SOURCE}/src/*" "${SOURCE}/cmake/*")
list(APPEND FILES CMakeLists.txt)
list(SORT FILES)
set(TEXT "")
foreach(f IN LISTS FILES)
  file(SHA256 "${SOURCE}/${f}" h)
  string(APPEND TEXT "${h}  ${f}\n")
endforeach()
string(SHA256 TREE "${TEXT}")

function(check_hash name value size)
  string(LENGTH "${value}" n)
  if(NOT n EQUAL size OR NOT value MATCHES "^[0-9a-f]+$")
    message(FATAL_ERROR "${name} must have ${size} hexadecimal digits in lower case")
  endif()
endfunction()

set(STATE unknown)
if(NOT COMMIT STREQUAL "")
  check_hash(COVSEARCH_COMMIT "${COMMIT}" 40)
  if(NOT COMMIT_SOURCES STREQUAL "")
    check_hash(COVSEARCH_COMMIT_SOURCES "${COMMIT_SOURCES}" 64)
    if(TREE STREQUAL COMMIT_SOURCES)
      set(STATE clean)
    else()
      set(STATE modified)
    endif()
  endif()
elseif(NOT COMMIT_SOURCES STREQUAL "")
  message(FATAL_ERROR "COVSEARCH_COMMIT_SOURCES needs COVSEARCH_COMMIT")
else()
  set(COMMIT unknown)
  find_program(GIT git)
  if(EXISTS "${SOURCE}/.git" AND GIT)
    set(CALL "${CMAKE_COMMAND}" -E env GIT_OPTIONAL_LOCKS=0 "${GIT}" -C "${SOURCE}")
    execute_process(COMMAND ${CALL} rev-parse --verify HEAD RESULT_VARIABLE r1 OUTPUT_VARIABLE HEAD OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    execute_process(COMMAND ${CALL} status --porcelain --untracked-files=all --ignored -- CMakeLists.txt cmake src RESULT_VARIABLE r2 OUTPUT_VARIABLE CHANGES ERROR_QUIET)
    if(r1 EQUAL 0 AND HEAD MATCHES "^[0-9a-f]+$")
      set(COMMIT "${HEAD}")
      if(r2 EQUAL 0 AND CHANGES STREQUAL "")
        set(STATE clean)
      elseif(r2 EQUAL 0)
        set(STATE modified)
      endif()
    endif()
  endif()
endif()

# Only written if the content changes, so that an unchanged program is not compiled again.
file(CONFIGURE OUTPUT "${OUTPUT}" @ONLY CONTENT [[
// Written by cmake/identity.cmake.
#pragma once
#define COVSEARCH_COMMIT "@COMMIT@"
#define COVSEARCH_COMMIT_STATE "@STATE@"
#define COVSEARCH_SOURCE_TREE_HASH "@TREE@"
#define COVSEARCH_COMPILER R"id(@COMPILER@)id"
#define COVSEARCH_OPTIONS_PLAIN R"id(@OPTIONS_PLAIN@)id"
#define COVSEARCH_OPTIONS_OPTIMIZED R"id(@OPTIONS_OPTIMIZED@)id"
]])
