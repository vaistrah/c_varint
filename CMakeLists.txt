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
# Compile out an instruction-set path. The ifunc resolvers fall back to the
# next implementation (BMI1+BMI2 -> BMI1 -> portable loop).
option(C_VARINT_DISABLE_BMI1 "Compile out BMI1 decoders (also removes BMI1+BMI2)" OFF)
option(C_VARINT_DISABLE_BMI2 "Compile out BMI2 (pext) implementations" OFF)

# ---------------------------------------------------------------------------
# Platform check: the library dispatches via GNU ifunc + __builtin_cpu_supports
# ---------------------------------------------------------------------------
if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  message(FATAL_ERROR "c_varint requires GCC or Clang (uses GNU ifunc), got ${CMAKE_C_COMPILER_ID}")
endif()
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
  message(FATAL_ERROR "c_varint requires an x86-64 target, got ${CMAKE_SYSTEM_PROCESSOR}")
endif()
if(APPLE OR WIN32)
  message(FATAL_ERROR "c_varint requires an ELF platform with ifunc support (e.g. Linux)")
endif()

include(GNUInstallDirs)

# ---------------------------------------------------------------------------
# Library
# ---------------------------------------------------------------------------
add_library(c_varint c_varint.c)
add_library(c_varint::c_varint ALIAS c_varint)

target_include_directories(c_varint
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

target_compile_features(c_varint PUBLIC c_std_23)

# PUBLIC so that consumers (tests, benchmarks) see the same configuration as
# the library they link against.
if(C_VARINT_DISABLE_BMI1)
  target_compile_definitions(c_varint PUBLIC _C_VARINT_DISABLE_BMI1)
endif()
if(C_VARINT_DISABLE_BMI2)
  target_compile_definitions(c_varint PUBLIC _C_VARINT_DISABLE_BMI2)
endif()

set_target_properties(c_varint PROPERTIES
  POSITION_INDEPENDENT_CODE ON
  VERSION ${PROJECT_VERSION}
  SOVERSION ${PROJECT_VERSION_MAJOR}
  PUBLIC_HEADER c_varint.h)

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
