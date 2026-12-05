cmake_minimum_required(VERSION 3.30)

project(c_varint
  VERSION 0.1.0
  DESCRIPTION "Fast varint encoding/decoding library"
  LANGUAGES C)

set(CMAKE_C_STANDARD 23)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(CMAKE_C_STANDARD_REQUIRED ON)
  set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
  set(C_VARINT_IS_TOP_LEVEL ON)
else()
  set(C_VARINT_IS_TOP_LEVEL OFF)
endif()

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
option(BUILD_SHARED_LIBS "Build c_varint as a shared library instead of static" OFF)
option(C_VARINT_BUILD_TESTS "Build the c_varint test suite" ${C_VARINT_IS_TOP_LEVEL})
option(C_VARINT_INSTALL "Generate install rules for c_varint" ${C_VARINT_IS_TOP_LEVEL})
option(C_VARINT_BUILD_BENCHMARKS "Build the c_varint benchmarks" OFF)

# ---------------------------------------------------------------------------
# Platform check: the BMI paths use __attribute__((target)) and <immintrin.h>
# ---------------------------------------------------------------------------
if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  message(FATAL_ERROR "c_varint requires GCC or Clang, got ${CMAKE_C_COMPILER_ID}")
endif()
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
  message(FATAL_ERROR "c_varint requires an x86-64 target, got ${CMAKE_SYSTEM_PROCESSOR}")
endif()

# ---------------------------------------------------------------------------
# CPU detection
#
# Implementations are selected at compile time. Each instruction-set path is
# compiled in only if the build host's CPU supports it; the matching
# C_VARINT_DISABLE_* option defaults accordingly and can be overridden. When
# the probe cannot run (e.g. cross-compiling) the path is disabled.
# ---------------------------------------------------------------------------
include(CheckCSourceRuns)

function(c_varint_detect_cpu_feature feature result_var)
  check_c_source_runs("
    int main(void) {
      __builtin_cpu_init();
      return __builtin_cpu_supports(\"${feature}\") ? 0 : 1;
    }" ${result_var})
endfunction()

c_varint_detect_cpu_feature(bmi  C_VARINT_CPU_HAS_BMI1)
c_varint_detect_cpu_feature(bmi2 C_VARINT_CPU_HAS_BMI2)
c_varint_detect_cpu_feature(ssse3 C_VARINT_CPU_HAS_SSSE3)

if(C_VARINT_CPU_HAS_BMI1)
  set(_c_varint_no_bmi1 OFF)
else()
  set(_c_varint_no_bmi1 ON)
endif()
if(C_VARINT_CPU_HAS_BMI2)
  set(_c_varint_no_bmi2 OFF)
else()
  set(_c_varint_no_bmi2 ON)
endif()
if(C_VARINT_CPU_HAS_SSSE3)
  set(_c_varint_no_ssse3 OFF)
else()
  set(_c_varint_no_ssse3 ON)
endif()

option(C_VARINT_DISABLE_BMI1 "Compile out BMI1 decoders (also removes BMI1+BMI2 and SSSE3+BMI1); default: auto-detected" ${_c_varint_no_bmi1})
option(C_VARINT_DISABLE_BMI2 "Compile out BMI2 (pext) implementations; default: auto-detected" ${_c_varint_no_bmi2})
option(C_VARINT_DISABLE_SSSE3 "Compile out SSSE3 implementations; default: auto-detected" ${_c_varint_no_ssse3})

if(NOT C_VARINT_DISABLE_BMI1 AND NOT C_VARINT_CPU_HAS_BMI1)
  message(WARNING "c_varint: BMI1 path enabled but the build host CPU lacks BMI1; "
                  "calling the *_bmi1* functions on this machine will fault")
endif()
if(NOT C_VARINT_DISABLE_BMI2 AND NOT C_VARINT_CPU_HAS_BMI2)
  message(WARNING "c_varint: BMI2 path enabled but the build host CPU lacks BMI2; "
                  "calling the *_bmi2* functions on this machine will fault")
endif()
if(NOT C_VARINT_DISABLE_SSSE3 AND NOT C_VARINT_CPU_HAS_SSSE3)
  message(WARNING "c_varint: SSSE3 path enabled but the build host CPU lacks SSSE3; "
                  "calling the *_ssse3* functions on this machine will fault")
endif()

# Variables read by #cmakedefine in c_varint_config.h.in.
set(_C_VARINT_DISABLE_BMI1 ${C_VARINT_DISABLE_BMI1})
set(_C_VARINT_DISABLE_BMI2 ${C_VARINT_DISABLE_BMI2})
set(_C_VARINT_DISABLE_SSSE3 ${C_VARINT_DISABLE_SSSE3})
message(STATUS "c_varint: CPU has bmi1=${C_VARINT_CPU_HAS_BMI1} bmi2=${C_VARINT_CPU_HAS_BMI2} "
               "ssse3=${C_VARINT_CPU_HAS_SSSE3}; "
               "C_VARINT_DISABLE_BMI1=${C_VARINT_DISABLE_BMI1} C_VARINT_DISABLE_BMI2=${C_VARINT_DISABLE_BMI2} "
               "C_VARINT_DISABLE_SSSE3=${C_VARINT_DISABLE_SSSE3}")

configure_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/cmake/c_varint_config.h.in
  ${CMAKE_CURRENT_BINARY_DIR}/include/c_varint_config.h)

include(GNUInstallDirs)

# ---------------------------------------------------------------------------
# Library
# ---------------------------------------------------------------------------
add_library(c_varint c_varint.c)
add_library(c_varint::c_varint ALIAS c_varint)

target_include_directories(c_varint
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

target_compile_features(c_varint PUBLIC c_std_23)

set_target_properties(c_varint PROPERTIES
  POSITION_INDEPENDENT_CODE ON
  VERSION ${PROJECT_VERSION}
  SOVERSION ${PROJECT_VERSION_MAJOR}
  # c_varint_config.h carries this build's _C_VARINT_DISABLE_* macros, so
  # installed consumers see the same configuration as the library.
  PUBLIC_HEADER "c_varint.h;${CMAKE_CURRENT_BINARY_DIR}/include/c_varint_config.h")

if(C_VARINT_IS_TOP_LEVEL)
  target_compile_options(c_varint PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(C_VARINT_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# ---------------------------------------------------------------------------
# Benchmarks
# ---------------------------------------------------------------------------
if(C_VARINT_BUILD_BENCHMARKS)
  add_subdirectory(bench)
endif()

# ---------------------------------------------------------------------------
# Install
# ---------------------------------------------------------------------------
if(C_VARINT_INSTALL)
  include(CMakePackageConfigHelpers)

  set(C_VARINT_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/c_varint)

  install(TARGETS c_varint
    EXPORT c_varintTargets
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

  install(EXPORT c_varintTargets
    NAMESPACE c_varint::
    DESTINATION ${C_VARINT_CMAKE_DIR})

  configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/c_varintConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/c_varintConfig.cmake
    INSTALL_DESTINATION ${C_VARINT_CMAKE_DIR})

  write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/c_varintConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)

  install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/c_varintConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/c_varintConfigVersion.cmake
    DESTINATION ${C_VARINT_CMAKE_DIR})

  # Make the .pc file relocatable so `cmake --install --prefix ...` works.
  file(RELATIVE_PATH C_VARINT_PC_TO_PREFIX
    /${CMAKE_INSTALL_LIBDIR}/pkgconfig /)
  string(REGEX REPLACE "/$" "" C_VARINT_PC_TO_PREFIX "${C_VARINT_PC_TO_PREFIX}")
  configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/c_varint.pc.in
    ${CMAKE_CURRENT_BINARY_DIR}/c_varint.pc
    @ONLY)

  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/c_varint.pc
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()
