# The long open-world run (tools/longrun/LongrunMain.cpp): headless; links the sim and the harness
# as the app does. A measuring tool: it reads the sim and changes no sim behaviour.
add_executable(evo-lab-longrun
  LongrunMain.cpp
)
target_link_libraries(evo-lab-longrun PRIVATE evolab_harness evolab_sim)

# The passage driver's mutation step (tools/longrun/PassageMutate.cpp, 2026-12-16): the seed
# search's variation (harness) on single parents. A tool: no sim behaviour changes.
add_executable(evo-lab-passage-mutate
  PassageMutate.cpp
)
target_link_libraries(evo-lab-passage-mutate PRIVATE evolab_harness evolab_sim)

# The two-socket placenta (tools/longrun/TwoSocket.cpp, Paul 2026-12-24): the genome converter and
# its measurements. A tool: no sim behaviour changes.
add_executable(evo-lab-two-socket
  TwoSocket.cpp
)
target_link_libraries(evo-lab-two-socket PRIVATE evolab_harness evolab_sim)

# The camper checkpoint's acceptance test (tools/longrun/CheckpointCheck.cpp, 2026-12-16): save,
# load, hash, and a swap run against the reference. A test tool: no sim behaviour changes.
add_executable(evo-lab-checkpoint-check
  CheckpointCheck.cpp
)
target_link_libraries(evo-lab-checkpoint-check PRIVATE evolab_harness evolab_sim)
