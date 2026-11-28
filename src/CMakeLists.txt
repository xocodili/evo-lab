add_library(evolab_game STATIC
  game/TerrainMesh.cpp
  game/GameShaders.cpp
  game/OrganismDrawer.cpp
  game/OrganismInspector.cpp
  game/GameRenderer.cpp
  game/GameHud.cpp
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
  sim/CloacaSignal.cpp
  sim/CampTopology.cpp
  sim/CampLocomotionBody.cpp
  sim/NeuronStem.cpp
  sim/NeuronMusculature.cpp
  sim/OrganismKinematics.cpp
  sim/OrganismKinematicBirth.cpp
  sim/OrganismFactories.cpp
  sim/NeuralAxon.cpp
  sim/AxonBones.cpp
  sim/GrowthPlacement.cpp
  sim/AxonGrowth.cpp
  sim/Contraction.cpp
  sim/LocalFrames.cpp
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
)

target_include_directories(evolab_sim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(evolab_sim PUBLIC engine::core::collision engine::core::kinematics engine::core::random)

# Experiment harnesses (e.g. the feedbag food supply). Depends on the sim; the sim never
# depends on it.
add_library(evolab_harness STATIC
  harness/FeedbagHarness.cpp
  harness/LifeObjectives.cpp
)
target_include_directories(evolab_harness PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(evolab_harness PUBLIC evolab_sim)

add_executable(evo-lab
  app/main.cpp
  app/CliArgs.cpp
  app/SmokeTest.cpp
  app/StartupTrace.cpp
  app/VisualApp.cpp
)
target_link_libraries(evo-lab PRIVATE evolab_harness evolab_sim evolab_game engine::core evolab_platform)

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
