#pragma once

#include "engine/core/gfx/Camera.hpp"
#include "engine/core/gfx/ShaderProgram.hpp"
#include "engine/core/gfx/sprites/SpriteAtlasLibrary.hpp"
#include "engine/core/gfx/sprites/SpriteRenderer.hpp"
#include "game/OrganismDrawer.hpp"
#include "game/TerrainMesh.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/Energon.hpp"
#include "sim/Organism.hpp"

#include <functional>
#include <string>
#include <vector>

namespace evolab::game {

class GameRenderer {
public:
  static constexpr int kRenderDebugEnergonCap = 512;

  GameRenderer();
  ~GameRenderer();

  GameRenderer(const GameRenderer&) = delete;
  GameRenderer& operator=(const GameRenderer&) = delete;

  bool init(const std::function<void()>& heartbeat = {},
            const std::string& exeBasePath = {});
  void shutdown();

  void beginFrame(float clearR, float clearG, float clearB);
  void uploadTerrainGeometry(const TerrainMesh& mesh);
  void uploadTerrainColors(const TerrainMesh& mesh);
  void drawTerrain(const engine::core::gfx::OrbitCamera& camera, int viewportW, int viewportH, int viewportX = 0,
                   int viewportY = 0);
  void drawWaterPlane(const TerrainMesh& mesh, float waterLevelScaled, const engine::core::gfx::OrbitCamera& camera,
                      int viewportW, int viewportH, int viewportX = 0, int viewportY = 0);
  void drawEnergon(const std::vector<EnergonBlob>& blobs, const engine::core::gfx::OrbitCamera& camera,
                   int viewportW, int viewportH, int viewportX = 0, int viewportY = 0,
                   int maxBlobs = 0);
  void drawOrganisms(const std::vector<Organism>& organisms, const engine::core::gfx::OrbitCamera& camera,
                     int viewportW, int viewportH, std::uint64_t simTick = 0,
                     float fixedSimHz = 60.0f, const BarrenWorld* world = nullptr,
                     int viewportX = 0, int viewportY = 0);

  void setRenderDebug(bool enabled) { renderDebug_ = enabled; }
  bool renderDebug() const { return renderDebug_; }
  void setShowNeuronDiagnostics(bool enabled) { showNeuronDiagnostics_ = enabled; }
  bool showNeuronDiagnostics() const { return showNeuronDiagnostics_; }

  bool spritesLoaded() const { return spritesLoaded_; }

  // Which cells the world draws as sprites (also used by the HUD legend to draw them the same way).
  OrganismDrawSpriteSupport organismSpriteSupport() const;
  // Draw organism sprites with any view-projection (the world's, or a legend icon's).
  void drawOrganismSprites(const std::vector<OrganismSpriteInstance>& sprites,
                           const engine::core::gfx::Mat4& mvp, float eyeX, float eyeY, float eyeZ);

private:
  engine::core::gfx::Mat4 viewProjMatrix(const engine::core::gfx::OrbitCamera& camera, int viewportW, int viewportH) const;

  bool initialized_ = false;
  bool terrainGeometryUploaded_ = false;
  bool spritesLoaded_ = false;
  bool mouthAtlasLoaded_ = false;
  bool perceptorAtlasLoaded_ = false;
  bool actuatorAtlasLoaded_ = false;
  bool showNeuronDiagnostics_ = false;
  bool renderDebug_ = false;

  engine::core::gfx::ShaderProgram terrainProgram_;
  engine::core::gfx::ShaderProgram waterProgram_;
  engine::core::gfx::ShaderProgram energonProgram_;
  engine::core::gfx::ShaderProgram cellProgram_;
  engine::core::gfx::sprites::SpriteAtlasLibrary spriteLibrary_;
  engine::core::gfx::sprites::SpriteRenderer spriteRenderer_;
  unsigned terrainVao_ = 0;
  unsigned terrainVbo_ = 0;
  unsigned terrainEbo_ = 0;
  int indexCount_ = 0;
  unsigned waterVao_ = 0;
  unsigned waterVbo_ = 0;
  unsigned energonVao_ = 0;
  unsigned energonVbo_ = 0;
  int energonVertexCount_ = 0;
  unsigned cellVao_ = 0;
  unsigned cellVbo_ = 0;
  int cellVertexCount_ = 0;
};

}  // namespace evolab::game
