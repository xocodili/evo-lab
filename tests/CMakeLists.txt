include(FetchContent)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build Catch2 statically" FORCE)

FetchContent_Declare(
  Catch2
  URL https://github.com/catchorg/Catch2/archive/refs/tags/v3.5.4.zip
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(Catch2)

add_executable(evo-lab-tests
  unit/test_heightmap.cpp
  unit/test_physics_baseline.cpp
  unit/test_single_camper_plumbing.cpp
  unit/test_hgt_graft.cpp
  unit/test_budding.cpp
  unit/test_death_recycling.cpp
  unit/test_tide.cpp
  unit/test_wetness.cpp
  unit/test_barren_world.cpp
  unit/test_camera.cpp
  unit/test_engine_scaffold.cpp
  unit/test_kinematics.cpp
  unit/test_collision.cpp
  unit/test_spawn_pose.cpp
  unit/test_steric_exclusion.cpp
  unit/test_muscle_bundle.cpp
  unit/test_body_continuity.cpp
  unit/test_axon_bones.cpp
  unit/test_sprite_animator.cpp
  unit/test_tide_advection.cpp
  unit/test_hydrology.cpp
  unit/test_water_column.cpp
  unit/test_axon_short_term.cpp
  unit/test_push_rule.cpp
  unit/test_growth_placement.cpp
  unit/test_stem_taste.cpp
  unit/test_dead_cell_deletion.cpp
  unit/test_handedness.cpp
  unit/test_wiring_rent.cpp
  unit/test_socket_types.cpp
  unit/test_energon_ligation.cpp
  unit/test_gen0_kite.cpp
  unit/test_redock.cpp
  unit/test_perceptor_cone.cpp
)

target_include_directories(evo-lab-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(evo-lab-tests PRIVATE evolab_harness evolab_sim evolab_game engine::core Catch2::Catch2WithMain)

if(WIN32)
  target_link_libraries(evo-lab-tests PRIVATE opengl32 imm32 version setupapi winmm)
endif()

include(Catch)
catch_discover_tests(evo-lab-tests DISCOVERY_MODE PRE_TEST)

# Tiered regression gates — see tests/TEST_PLAN.md
add_test(
  NAME tier3_marathon
  COMMAND evo-lab-tests "[tier3][marathon]"
)
set_tests_properties(tier3_marathon PROPERTIES LABELS "tier3;marathon")

add_test(
  NAME tier2_nursery
  COMMAND evo-lab-tests "[nursery]"
)
set_tests_properties(tier2_nursery PROPERTIES LABELS "tier2;nursery")

add_test(
  NAME tier1_diagnostic
  COMMAND evo-lab-tests "~[nursery]~[marathon]~[ultra-marathon]~[maxathon]~[long]~[drift]~[optional]"
)
set_tests_properties(tier1_diagnostic PROPERTIES LABELS "tier1;diagnostic")

add_test(
  NAME smoke_headless
  COMMAND evo-lab --headless --frames 120 --seed 42 --exit
)

add_test(
  NAME smoke_headless_debug_session
  COMMAND evo-lab --headless --debug 250 --frames 400 --seed 42 --exit
)

target_compile_definitions(evo-lab-tests PRIVATE EVOLAB_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
