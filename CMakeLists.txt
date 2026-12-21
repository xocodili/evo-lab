cmake_minimum_required(VERSION 3.20)
project(evo-lab VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_subdirectory(platform)
add_subdirectory(engine)
add_subdirectory(src)
add_subdirectory(tools/barnacle)
add_subdirectory(tools/longrun)

# The unit tests are archived (Paul, 2026-12-14): tests/archive is kept for inspiration and is not
# built. The baseline test of the vent world is the barnacle (tools/barnacle).
# Placenta on the mother (2026-12-19): its unit tests, built on request only
# (cmake -DEVOLAB_PLACENTA_TESTS=ON; target evo-lab-placenta-tests). The same option builds the
# HGT-is-fusion unit tests (D259; target evo-lab-fusion-tests).
option(EVOLAB_PLACENTA_TESTS "Build the placenta-on-mother unit tests (Catch2)" OFF)
if(EVOLAB_PLACENTA_TESTS)
  add_subdirectory(tests/archive/placenta)
endif()
