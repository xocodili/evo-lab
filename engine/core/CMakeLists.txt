# engine::core — umbrella over the core modules. Consumers link only the leaf they need
# (e.g. the simulation links engine::core::kinematics and engine::core::random, never SDL/OpenGL).
# kinematics links collision (a body's own cells are kept apart inside its step).
add_subdirectory(collision)
add_subdirectory(kinematics)
add_subdirectory(time)
add_subdirectory(random)
add_subdirectory(gfx)

add_library(engine_core INTERFACE)
target_link_libraries(engine_core INTERFACE
  engine::core::collision
  engine::core::kinematics
  engine::core::time
  engine::core::random
  engine::core::gfx
)
add_library(engine::core ALIAS engine_core)
