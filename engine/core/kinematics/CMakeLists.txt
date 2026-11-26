# engine::core::kinematics — articulated bodies, forward kinematics, constraints, math.
# Standard library only (plus engine::core::collision, for a body's own excluded volume).
add_library(engine_core_kinematics STATIC
  src/KinematicSkeleton.cpp
)
target_include_directories(engine_core_kinematics PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
add_library(engine::core::kinematics ALIAS engine_core_kinematics)
target_link_libraries(engine_core_kinematics PUBLIC engine::core::collision)
