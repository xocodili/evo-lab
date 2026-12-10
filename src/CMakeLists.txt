add_library(evolab_game STATIC
  game/TerrainMesh.cpp
  game/GameShaders.cpp
  game/OrganismDrawer.cpp
  game/OrganismInspector.cpp
  game/EnergonDrawer.cpp
  game/GameRenderer.cpp
  game/GameHud.cpp
  game/GameLegend.cpp
  game/CellPicker.cpp
  game/GameInspector.cpp
)

target_include_directories(evolab_game PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(evolab_game PUBLIC evolab_sim engine::core)

add_library(evolab_sim STATIC
  sim/Noise.cpp
  sim/Heightmap.cpp
  sim/Tide.cpp
  sim/BarrenWorld.cpp
  sim/DayCycle.cpp
  sim/Energon.cpp
  sim/EnergonString.cpp
  sim/EnergonInformation.cpp
  sim/EnergonSpatialIndex.cpp
  sim/EnergonStats.cpp
  sim/SimDiagnostics.cpp
  sim/SimConfig.cpp
  sim/Organism.cpp
  sim/EnergonReceptor.cpp
  sim/NeuronSignal.cpp
  sim/CampTopology.cpp
  sim/CampLocomotionBody.cpp
  sim/NeuronStem.cpp
  sim/OrganismKinematics.cpp
  sim/OrganismKinematicBirth.cpp
  sim/OrganismFactories.cpp
  sim/NeuralAxon.cpp
  sim/AxonBones.cpp
  sim/GrowthPlacement.cpp
  sim/AxonGrowth.cpp
  sim/Contraction.cpp
  sim/LocalFrames.cpp
  sim/Identity.cpp
  sim/Chaos.cpp
  sim/OrganismHgt.cpp
  sim/WorldBinding.cpp
  sim/StemBinding.cpp
  sim/OrganismParthenogenesis.cpp
  sim/Genome.cpp
  sim/GenomeIO.cpp
  sim/CellPopulation.cpp
  sim/StemPhysics.cpp
  sim/Capacities.cpp
  sim/TideAdvection.cpp
  sim/ShoreBoundary.cpp
  sim/Hydrology.cpp
  sim/WaterColumn.cpp
  sim/BuildProgram.cpp
)

target_include_directories(evolab_sim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(evolab_sim PUBLIC engine::core::collision engine::core::kinematics engine::core::random)

# Experiment harnesses (e.g. the feedbag food supply). Depends on the sim; the sim never
# depends on it.
add_library(evolab_harness STATIC
  harness/FeedbagHarness.cpp
  harness/LifeObjectives.cpp
  harness/CleanRoom.cpp
  harness/Stage1.cpp
  harness/Stage2.cpp
  harness/Stage3.cpp
  harness/FoodPatch.cpp
  harness/MiniJson.cpp
  harness/GeneCatalog.cpp
  harness/Nsga2.cpp
  harness/SeedSearch.cpp
)
target_include_directories(evolab_harness PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
find_package(Threads REQUIRED)
target_link_libraries(evolab_harness PUBLIC evolab_sim Threads::Threads)

# The stage-1 seed search (D106): headless, no viewer or platform layer.
add_executable(evo-lab-search
  app/SearchMain.cpp
)
target_link_libraries(evo-lab-search PRIVATE evolab_harness evolab_sim)

# The second-generation test (life 4c) on any genome, without the test framework.
add_executable(evo-lab-gen2
  app/Gen2Main.cpp
)
target_link_libraries(evo-lab-gen2 PRIVATE evolab_harness evolab_sim)

add_executable(evo-lab
  app/main.cpp
  app/CliArgs.cpp
  app/SmokeTest.cpp
  app/StartupTrace.cpp
  app/VisualApp.cpp
)
target_link_libraries(evo-lab PRIVATE evolab_harness evolab_sim evolab_game engine::core evolab_platform)
# The smoke's world state hash (app/SmokeTest.cpp) is the tests' (tests/support/WorldStateHash.hpp,
# header only).
target_include_directories(evo-lab PRIVATE ${CMAKE_SOURCE_DIR}/tests)

add_custom_command(
  TARGET evo-lab POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:evo-lab>/assets/fonts"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_SOURCE_DIR}/assets/fonts/LexendDeca-Regular.ttf"
          "$<TARGET_FILE_DIR:evo-lab>/assets/fonts/LexendDeca-Regular.ttf"
  COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:evo-lab>/resources/sprites"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_SOURCE_DIR}/resources/sprites/mouth_sprites.json"
          "$<TARGET_FILE_DIR:evo-lab>/resources/sprites/mouth_sprites.json"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_SOURCE_DIR}/resources/sprites/mouth_sprites.png"
          "$<TARGET_FILE_DIR:evo-lab>/resources/sprites/mouth_sprites.png"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_SOURCE_DIR}/resources/sprites/perceptor_sprites.json"
          "$<TARGET_FILE_DIR:evo-lab>/resources/sprites/perceptor_sprites.json"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_SOURCE_DIR}/resources/sprites/perceptor_sprites.png"
          "$<TARGET_FILE_DIR:evo-lab>/resources/sprites/perceptor_sprites.png"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_SOURCE_DIR}/resources/sprites/actuator_sprites.json"
          "$<TARGET_FILE_DIR:evo-lab>/resources/sprites/actuator_sprites.json"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_SOURCE_DIR}/resources/sprites/actuator_sprites.png"
          "$<TARGET_FILE_DIR:evo-lab>/resources/sprites/actuator_sprites.png"
  COMMENT "Copy UI font and sprite resources next to evo-lab.exe"
)

if(WIN32)
  target_link_libraries(evo-lab PRIVATE imm32 version setupapi winmm)
endif()
