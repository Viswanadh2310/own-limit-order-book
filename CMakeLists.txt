cmake_minimum_required(VERSION 3.24)
project(own_limit_order_book LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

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

# ---------------------------------------------------------------------------
# Benchmarks
# ---------------------------------------------------------------------------
add_executable(bench_orderbook bench/bench_orderbook.cpp)
target_link_libraries(bench_orderbook PRIVATE orderbook)
target_compile_options(bench_orderbook PRIVATE -Wall -Wextra -Wpedantic)
add_executable(ob src/main.cpp)
target_link_libraries(ob PRIVATE orderbook)
target_compile_options(ob PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(unit_tests PRIVATE orderbook GTest::gtest_main)
target_compile_options(unit_tests PRIVATE -Wall -Wextra -Wpedantic)
target_include_directories(unit_tests PRIVATE tests)

include(GoogleTest)
gtest_discover_tests(unit_tests)
