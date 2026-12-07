cmake_minimum_required(VERSION 3.24)
project(own_limit_order_book LANGUAGES CXX)
# Sanitizer build:
#   cmake -S . -B build-asan -G Ninja -DLOB_SANITIZE=ON
# Slower, but catches memory errors and undefined behaviour that tests miss.
#
# NOTE: on MSYS2/UCRT64 this compiles but fails to link — GCC accepts
# -fsanitize=address,undefined, but the asan and ubsan runtime libraries are
# not packaged for this toolchain (checked with pacman: no such package).
# CI runs this configuration on Linux, where the runtimes exist, and all
# tests pass clean under both sanitizers.
option(LOB_SANITIZE "Build with address and undefined-behaviour sanitizers" OFF)

if(LOB_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=address,undefined)
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)


if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# ---------------------------------------------------------------------------
# Library
# ---------------------------------------------------------------------------
add_library(orderbook
  src/order_book.cpp
  src/matching_engine.cpp
)
target_include_directories(orderbook PUBLIC include)
target_compile_options(orderbook PRIVATE -Wall -Wextra -Wpedantic)

# ---------------------------------------------------------------------------
# Tests (GoogleTest via FetchContent)
# Uses an installed GoogleTest if one is found, otherwise downloads v1.14.0.
# ---------------------------------------------------------------------------
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  FIND_PACKAGE_ARGS NAMES GTest
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

enable_testing()
add_executable(unit_tests
  tests/test_sanity.cpp
  tests/test_order_book.cpp
  tests/test_differential.cpp
  tests/test_matching_engine.cpp
)
target_link_libraries(unit_tests PRIVATE orderbook GTest::gtest_main)
target_compile_options(unit_tests PRIVATE -Wall -Wextra -Wpedantic)
target_include_directories(unit_tests PRIVATE tests)

include(GoogleTest)
gtest_discover_tests(unit_tests)

# ---------------------------------------------------------------------------
# Benchmark
# ---------------------------------------------------------------------------
add_executable(bench_orderbook bench/bench_orderbook.cpp)
target_link_libraries(bench_orderbook PRIVATE orderbook)
target_compile_options(bench_orderbook PRIVATE -Wall -Wextra -Wpedantic)

# Optional: route the benchmark's allocations through mimalloc instead of the
# system allocator. Off by default so CI, which has no mimalloc, is unaffected.
# Enable with: cmake -B build -DLOB_MIMALLOC=ON
option(LOB_MIMALLOC "Link the benchmark against mimalloc" OFF)
if(LOB_MIMALLOC)
  find_library(MIMALLOC_LIB NAMES mimalloc REQUIRED)
  target_sources(bench_orderbook PRIVATE bench/mi_override.cpp)
  target_link_libraries(bench_orderbook PRIVATE ${MIMALLOC_LIB})
  message(STATUS "Benchmark allocator: mimalloc (${MIMALLOC_LIB})")
endif()

# ---------------------------------------------------------------------------
# Command-line tool
# ---------------------------------------------------------------------------
add_executable(ob src/main.cpp)
target_link_libraries(ob PRIVATE orderbook)
target_compile_options(ob PRIVATE -Wall -Wextra -Wpedantic)
# ---------------------------------------------------------------------------
# Market simulation
# ---------------------------------------------------------------------------
add_executable(market_sim sim/market_sim.cpp)
target_link_libraries(market_sim PRIVATE orderbook)
target_compile_options(market_sim PRIVATE -Wall -Wextra -Wpedantic)

