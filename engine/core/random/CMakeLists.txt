# engine::core::random — deterministic random streams (world seed -> tick -> keyed streams).
# Standard library only.
add_library(engine_core_random STATIC
  src/Random.cpp
)
target_include_directories(engine_core_random PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
add_library(engine::core::random ALIAS engine_core_random)
