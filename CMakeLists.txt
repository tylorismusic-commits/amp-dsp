cmake_minimum_required(VERSION 3.16)
project(amp_dsp VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_library(amp_dsp STATIC
  src/guitarix_tables.cpp
  src/power_table.cpp)

target_include_directories(amp_dsp
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/guitarix/DSP"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/guitarix/DSP/tube_tables")

set_target_properties(amp_dsp PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_features(amp_dsp PUBLIC cxx_std_17)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(amp_dsp PRIVATE -Wall -Wextra -Werror=return-type)
endif()

option(AMP_DSP_BUILD_TESTS "Build the amp-dsp tests" ON)

if(AMP_DSP_BUILD_TESTS)
  enable_testing()

  add_executable(amp_dsp_test test/engine_test.cpp)
  target_link_libraries(amp_dsp_test PRIVATE amp_dsp)
  target_compile_features(amp_dsp_test PRIVATE cxx_std_17)
  if(AMP_DSP_IR_DIR)
    target_compile_definitions(amp_dsp_test PRIVATE
      AMP_DSP_IR_DIR="${AMP_DSP_IR_DIR}")
  endif()
  add_test(NAME amp_dsp_engine COMMAND amp_dsp_test "${AMP_DSP_IR_DIR}")
endif()
