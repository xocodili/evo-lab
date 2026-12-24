# Placenta on the mother (2026-12-19): the one archived test file that is built, on request
# (-DEVOLAB_PLACENTA_TESTS=ON; the root CMakeLists). The rest of tests/archive is not built (Paul,
# 2026-12-14). Catch2 as the archived suite fetches it (an offline build can point
# FETCHCONTENT_SOURCE_DIR_CATCH2 at a local Catch2 v3 tree).
include(FetchContent)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build Catch2 statically" FORCE)

FetchContent_Declare(
  Catch2
  URL https://github.com/catchorg/Catch2/archive/refs/tags/v3.5.4.zip
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(Catch2)

add_executable(evo-lab-placenta-tests ../unit/test_placenta_on_mother.cpp)
target_include_directories(evo-lab-placenta-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(evo-lab-placenta-tests PRIVATE evolab_sim engine::core Catch2::Catch2WithMain)
# The repository root, for data files the tests read (data/genomes/gen0-kite.json).
target_compile_definitions(evo-lab-placenta-tests PRIVATE EVOLAB_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

# HGT is fusion (D259, 2026-12-19): its unit tests, built with the placenta tests (same option).
add_executable(evo-lab-fusion-tests ../unit/test_hgt_fusion.cpp)
target_include_directories(evo-lab-fusion-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(evo-lab-fusion-tests PRIVATE evolab_sim engine::core Catch2::Catch2WithMain)
target_compile_definitions(evo-lab-fusion-tests PRIVATE EVOLAB_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

# The two-socket placenta and the price of waiting (Paul 2026-12-24), same option.
add_executable(evo-lab-two-socket-tests ../unit/test_two_socket_placenta.cpp)
target_include_directories(evo-lab-two-socket-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(evo-lab-two-socket-tests PRIVATE evolab_sim engine::core Catch2::Catch2WithMain)
target_compile_definitions(evo-lab-two-socket-tests PRIVATE EVOLAB_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
