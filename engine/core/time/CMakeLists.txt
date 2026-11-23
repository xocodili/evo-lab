# engine::core::time — fixed-timestep simulation clock. Standard library only.
add_library(engine_core_time STATIC
  src/FixedTimestepClock.cpp
)
target_include_directories(engine_core_time PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
add_library(engine::core::time ALIAS engine_core_time)
