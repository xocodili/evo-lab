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

// --- Drawing pieces shared by the world view and the HUD legend (game/GameLegend.cpp) ---------
// One colour and one shape per element, so the legend can never drift from the world. All are in
// world units on the ground (x, z) at height y, as the world view draws them.

struct ViewColour {
  float r, g, b, a;
};

// A cell body's colour by kind (a = 1; the world multiplies by the body's fuel alpha).
ViewColour cellBodyColour(NeuronType neuron);

void appendCellBillboard(std::vector<CellVertex>& verts, float wx, float wy, float wz, float eyeX,
                         float eyeY, float eyeZ, float r, float g, float b, float a,
                         float halfSize);
void appendMuscleLine(std::vector<OrganismLineVertex>& verts, float x0, float y0, float z0, float x1,
                      float y1, float z1, float r, float g, float b, float a);
void appendGroundLinkStrip(std::vector<CellVertex>& verts, float x0, float z0, float x1, float z1,
                           float y, float halfWidth, float r, float g, float b, float a);
void appendHeadingChevron(std::vector<CellVertex>& verts, float wx, float wy, float wz, float heading,
                          float length, float r, float g, float b, float a);
void appendGroundCircleRing(std::vector<CellVertex>& verts, float cx, float cz, float y,
                            float radius, int segments, float halfWidth, float r, float g, float b,
                            float a);
void appendPerceptorFocusArc(std::vector<CellVertex>& verts, float cx, float cz, float y,
                             float heading, float halfAngle, float radius, float halfWidth,
                             float r, float g, float b, float a);
// The birth burst at a hub, `simTick - celebrationStartTick` ticks into the celebration; its size
// is a third of the smaller viewport side.
void appendBirthFirework(std::vector<CellVertex>& verts, float eyeX, float eyeY, float eyeZ,
                         float hubX, float hubY, float hubZ, float birthHeading,
                         float worldPerPx, float parentAlpha, std::uint64_t simTick,
                         std::uint64_t celebrationStartTick, int viewportW, int viewportH);

// Elements, each in its own colour.
void appendCellBody(std::vector<CellVertex>& verts, NeuronType neuron, float wx, float wy, float wz,
                    float eyeX, float eyeY, float eyeZ, float alpha, float halfSize);
void appendCellMarkerRing(std::vector<CellVertex>& verts, float cx, float cz, float y,
                          float markerRadius, float worldPerPx, float alpha);
void appendBoneStrip(std::vector<CellVertex>& verts, float ax, float az, float bx, float bz,
                     float y, bool open, float alpha);
void appendMuscleLink(std::vector<OrganismLineVertex>& lineVerts, std::vector<CellVertex>& verts,
                      float px, float pz, float cx, float cz, float y, float halfWidth,
                      float alpha);
void appendAxonStub(std::vector<CellVertex>& verts, float sx, float sz, float ex, float ez, float y,
                    float halfWidth, float alpha);
void appendHeadingMark(std::vector<CellVertex>& verts, float wx, float wy, float wz, float heading,
                       float length, bool strokePaid, float alpha);
void appendTasteRing(std::vector<CellVertex>& verts, float cx, float cz, float y, float radius,
                     float lineWidth);
void appendStickyRing(std::vector<CellVertex>& verts, float cx, float cz, float y, float radius,
                      float lineWidth);
void appendBiteRing(std::vector<CellVertex>& verts, float cx, float cz, float y, float radius,
                    float lineWidth);
void appendTasteFlash(std::vector<CellVertex>& verts, float cx, float cz, float y, float biteRadius,
                      float lineWidth);
// The perceptor's cone arc; `intensity` in [0, 1] (brighter = more energon in the cone).
void appendPerceptorCone(std::vector<CellVertex>& verts, float cx, float cz, float y, float heading,
                         float halfAngle, float radius, float lineWidth, float intensity);

// A cell as the world shows it: its sprite (bodies without the CAMP skeleton visual, when the
// atlas is loaded and billboards are not forced) or its coloured disc.
void appendCellVisual(std::vector<CellVertex>& verts, std::vector<OrganismSpriteInstance>& sprites,
                      NeuronType neuron, bool campVisual, const OrganismDrawSpriteSupport& support,
                      float wx, float wy, float wz, float eyeX, float eyeY, float eyeZ, float alpha,
                      float halfSize, float simTimeSec);

OrganismDrawBatch buildOrganismDrawBatch(const std::vector<Organism>& organisms, float eyeX,
                                         float eyeY, float eyeZ, const engine::core::gfx::Mat4& mvp,
                                         int viewportW, int viewportH, std::uint64_t simTick = 0,
                                         float fixedSimHz = 60.0f, float cellSize = 1.0f,
                                         bool showNeuronDiagnostics = false,
                                         OrganismDrawSpriteSupport spriteSupport = {},
                                         OrganismDrawOptions options = {});

}  // namespace evolab::game
