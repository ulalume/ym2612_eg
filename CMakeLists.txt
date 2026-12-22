cmake_minimum_required(VERSION 3.20)
project(ym2612_eg VERSION 0.10.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# --- Options ---
option(YM2612_EG_BUILD_TESTS "Build tests" OFF)
option(YM2612_EG_BUILD_BENCH "Build the curve benchmark" OFF)
# The generator links Nuked-OPN2 (LGPL 2.1); the library and its tests never do.
option(YM2612_EG_BUILD_GOLDEN_GEN "Build the Nuked-OPN2 golden-vector generator" OFF)

# --- Library (header-only) ---
add_library(ym2612_eg INTERFACE)
add_library(ym2612_eg::ym2612_eg ALIAS ym2612_eg)

target_include_directories(ym2612_eg INTERFACE
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
)

target_compile_features(ym2612_eg INTERFACE cxx_std_20)

# --- Tests ---
if(YM2612_EG_BUILD_TESTS)
  enable_testing()
  include(FetchContent)

  set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
  FetchContent_Declare(doctest
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG v2.5.3
    GIT_SHALLOW ON)
  FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.12.0
    GIT_SHALLOW ON)
  FetchContent_MakeAvailable(doctest nlohmann_json)

  add_executable(ym2612_eg_tests
    test/main.cpp
    test/golden_test.cpp
    test/simulator_test.cpp
    test/trace_test.cpp
    test/graph_test.cpp
    test/voice_test.cpp
    test/cache_test.cpp
    test/handles_test.cpp)
  target_link_libraries(ym2612_eg_tests
    PRIVATE ym2612_eg doctest::doctest nlohmann_json::nlohmann_json)
  target_compile_definitions(ym2612_eg_tests
    PRIVATE GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden")
  if(NOT MSVC)
    target_compile_options(ym2612_eg_tests
      PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
  endif()
  add_test(NAME ym2612_eg_tests COMMAND ym2612_eg_tests)
endif()

# --- Golden-vector generator (links Nuked-OPN2, LGPL 2.1) ---
if(YM2612_EG_BUILD_GOLDEN_GEN)
  add_subdirectory(tools/golden_gen)
endif()

# --- Benchmark ---
if(YM2612_EG_BUILD_BENCH)
  add_executable(ym2612_eg_bench bench/curve_bench.cpp)
  target_link_libraries(ym2612_eg_bench PRIVATE ym2612_eg)
endif()
