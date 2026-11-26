#pragma once

#include "engine/core/gfx/Camera.hpp"
#include "engine/core/gfx/sprites/SpriteTypes.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/Organism.hpp"

#include <vector>

namespace evolab::game {

struct CellVertex {
  float x, y, z;
  float r, g, b, a;
  float lx, ly;
};

struct OrganismLineVertex {
  float x, y, z;
  float r, g, b, a;
};

struct OrganismSpriteInstance {
  engine::core::gfx::sprites::SpriteDrawInstance draw;
  const char* atlasId = "mouth";
  const char* clipName = "mouth_idle";
};

struct OrganismDrawBatch {
  std::vector<CellVertex> cellVerts;
  std::vector<OrganismLineVertex> boneLineVerts;
  std::vector<OrganismLineVertex> neuralLineVerts;
  std::vector<OrganismSpriteInstance> spriteInstances;
};

// Cells are drawn at their true world size, the collider radius (sim/CollisionRules.hpp), at
// every zoom: what you see is what collides. When a cell is smaller than this on screen, a thin
// ring of this diameter marks it (an overlay for legibility, not the body).
inline constexpr float kCellMarkerMinDiameterPx = 12.0f;
inline constexpr float kNeuralAxonMaxLengthPx = 12.0f;
inline constexpr float kNeuralAxonWidthPx = 2.5f;
// Lift campers above energon pillar lines to reduce alpha depth fighting.
inline constexpr float kOrganismRenderLiftY = 0.14f;

struct OrganismDrawOptions {
  const BarrenWorld* world = nullptr;
  bool billboardsOnly = false;
};

// Per-atlas sprite availability. When a neuron type lacks sprite support, billboards are used.
struct OrganismDrawSpriteSupport {
  bool rendererReady = false;
  bool mouthAtlas = false;
  bool perceptorAtlas = false;
  bool actuatorAtlas = false;
  bool billboardsOnly = false;

  bool mouthSprites() const { return !billboardsOnly && rendererReady && mouthAtlas; }
  bool perceptorSprites() const { return !billboardsOnly && rendererReady && perceptorAtlas; }
  bool actuatorSprites() const { return !billboardsOnly && rendererReady && actuatorAtlas; }
};

OrganismDrawBatch buildOrganismDrawBatch(const std::vector<Organism>& organisms, float eyeX,
                                         float eyeY, float eyeZ, const engine::core::gfx::Mat4& mvp,
                                         int viewportW, int viewportH, std::uint64_t simTick = 0,
                                         float fixedSimHz = 60.0f, float cellSize = 1.0f,
                                         bool showNeuronDiagnostics = false,
                                         OrganismDrawSpriteSupport spriteSupport = {},
                                         OrganismDrawOptions options = {});

}  // namespace evolab::game
