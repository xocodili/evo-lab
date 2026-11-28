# engine::core::collision — colliders (circle, capsule), spatial-hash broad phase, discrete and
# continuous narrow phase, contact list, resolution helpers, grid signed distance field (swept
# circle query). Standard library only.
add_library(engine_core_collision STATIC
  src/GridDistanceField.cpp
  src/NarrowPhase.cpp
  src/SpatialHash.cpp
)
target_include_directories(engine_core_collision PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
add_library(engine::core::collision ALIAS engine_core_collision)
