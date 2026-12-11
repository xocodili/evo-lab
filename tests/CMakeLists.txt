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
  unit/test_contraction.cpp
  unit/test_body_continuity.cpp
  unit/test_axon_bones.cpp
  unit/test_sprite_animator.cpp
  unit/test_tide_advection.cpp
  unit/test_shore_collider.cpp
  unit/test_shore_integrity.cpp
  unit/test_hydrology.cpp
  unit/test_water_column.cpp
  unit/test_push_rule.cpp
  unit/test_emission.cpp
  unit/test_body_physics.cpp
  unit/test_bite_gene.cpp
  unit/test_growth_placement.cpp
  unit/test_stem_taste.cpp
  unit/test_dead_cell_deletion.cpp
  unit/test_handedness.cpp
  unit/test_wiring_rent.cpp
  unit/test_socket_types.cpp
  unit/test_energon_ligation.cpp
  unit/test_sunfall.cpp
  unit/test_gen0_kite.cpp
  unit/test_local_frames.cpp
  unit/test_socket_count.cpp
  unit/test_redock.cpp
  unit/test_perceptor_cone.cpp
  unit/test_laws.cpp
  unit/test_axon_growth.cpp
  unit/test_germline.cpp
  unit/test_capacity_price.cpp
  unit/test_identity.cpp
  unit/test_genome_io.cpp
  unit/test_life.cpp
  unit/test_stage1.cpp
  unit/test_stage2.cpp
  unit/test_stage3.cpp
  unit/test_signal_levels.cpp
  unit/test_shearing.cpp
  unit/test_entropy_rate.cpp
  unit/test_self_weight.cpp
  unit/test_joint_rest.cpp
  unit/test_storage_tank.cpp
  unit/test_senses.cpp
  unit/test_bitfield.cpp
  unit/test_signal_word.cpp
  unit/test_build_program.cpp
  unit/test_genome_program.cpp
  unit/test_program_world.cpp
  unit/test_founder_set.cpp
  unit/test_panel.cpp
)

target_include_directories(evo-lab-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# The repository root, for data files the tests read (data/genomes/gen0-kite.json).
target_compile_definitions(evo-lab-tests PRIVATE EVOLAB_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

target_link_libraries(evo-lab-tests PRIVATE evolab_panel evolab_harness evolab_sim evolab_game engine::core Catch2::Catch2WithMain)

if(WIN32)
  target_link_libraries(evo-lab-tests PRIVATE opengl32 imm32 version setupapi winmm)
endif()

# Gates (tests/TEST_PLAN.md, D87). Every TEST_CASE carries one layer tag ([law], [part] or
# [life1]..[life7]) and one gate tag. The gates are disjoint: run all three before a commit.
#   gate1   fast parts and fast laws (every agent, every change; target under ~30 s)
#   gate2   clean-room life-scale runs (the integrator, once per wave of merges)
#   gate3   world-scale runs and world-scale laws (before Paul's end-of-day commit)
#   [.measure] hidden long measurement runs (on request: evo-lab-tests "[measure]")
#   [.aspire]  hidden reproduction tests (budding, placenta, gestation, birth): aspirational,
#              on request (evo-lab-tests "[aspire]"), expected to fail until stage 3 rebuilds
#              the reproduction floor (Paul 2026-12-02); never run by a bare ctest
# Each case is registered once, in its gate, so a bare `ctest` runs the suite once (no per-case
# discovery). The gates run from the build directory: life tests write their CSVs there.
foreach(gate gate1 gate2 gate3)
  add_test(
    NAME ${gate}
    COMMAND evo-lab-tests "[${gate}]"
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
  )
  set_tests_properties(${gate} PROPERTIES LABELS "${gate}")
  # A gate that matches no test gates nothing: this check fails if the filter matches 0 cases.
  add_test(
    NAME ${gate}_not_empty
    COMMAND ${CMAKE_COMMAND} -DTEST_EXE=$<TARGET_FILE:evo-lab-tests> "-DFILTER=[${gate}]"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckGateNotEmpty.cmake
  )
  set_tests_properties(${gate}_not_empty PROPERTIES LABELS "${gate};gate-check")
endforeach()

# The hidden measurement runs are not part of any gate, but their filter must match too.
add_test(
  NAME measure_not_empty
  COMMAND ${CMAKE_COMMAND} -DTEST_EXE=$<TARGET_FILE:evo-lab-tests> "-DFILTER=[measure]"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckGateNotEmpty.cmake
)
set_tests_properties(measure_not_empty PROPERTIES LABELS "gate-check")

# Nor are the hidden aspirational reproduction tests (only their filter is checked, not run).
add_test(
  NAME aspire_not_empty
  COMMAND ${CMAKE_COMMAND} -DTEST_EXE=$<TARGET_FILE:evo-lab-tests> "-DFILTER=[aspire]"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckGateNotEmpty.cmake
)
set_tests_properties(aspire_not_empty PROPERTIES LABELS "gate-check")

add_test(
  NAME smoke_headless
  COMMAND evo-lab --headless --frames 120 --seed 42 --exit
)

add_test(
  NAME smoke_headless_debug_session
  COMMAND evo-lab --headless --debug 250 --frames 400 --seed 42 --exit
)

target_compile_definitions(evo-lab-tests PRIVATE EVOLAB_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
