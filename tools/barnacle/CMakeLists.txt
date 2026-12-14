# The barnacle test (tools/barnacle/README.md): the baseline test of the vent world. Headless;
# links the sim and the harness as the app does.
add_executable(evo-lab-barnacle
  BarnacleMain.cpp
)
target_link_libraries(evo-lab-barnacle PRIVATE evolab_harness evolab_sim)
