# engine::core::gfx — OpenGL context/loader, shaders, camera/viewport, text, sprites.
# Depends on the platform layer (SDL GL proc loading) and OpenGL.
add_library(engine_core_gfx STATIC
  src/Camera.cpp
  src/Viewport.cpp
  src/gl/GlContext.cpp
  src/ShaderProgram.cpp
  src/UiAssets.cpp
  src/UiFont.cpp
  src/TextOverlay.cpp
  src/TextPanel.cpp
  src/sprites/SpriteAnimator.cpp
  src/sprites/SpriteAtlas.cpp
  src/sprites/SpriteBillboardBuilder.cpp
  src/sprites/SpriteAtlasLibrary.cpp
  src/sprites/SpriteRenderer.cpp
)
target_include_directories(engine_core_gfx PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(engine_core_gfx PRIVATE ${CMAKE_SOURCE_DIR}/third_party)
target_link_libraries(engine_core_gfx PUBLIC evolab_platform)

if(WIN32)
  target_link_libraries(engine_core_gfx PUBLIC opengl32)
else()
  find_package(OpenGL REQUIRED)
  target_link_libraries(engine_core_gfx PUBLIC OpenGL::GL)
endif()

add_library(engine::core::gfx ALIAS engine_core_gfx)
