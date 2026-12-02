cmake_minimum_required(VERSION 3.30)

project(c_varint
  VERSION 0.1.0
  DESCRIPTION "Fast varint encoding/decoding library"
  LANGUAGES C)

set(CMAKE_C_STANDARD 23)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(CMAKE_C_STANDARD_REQUIRED ON)
  set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
endif()

