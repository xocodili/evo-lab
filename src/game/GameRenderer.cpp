#include "game/GameRenderer.hpp"

#include "engine/core/gfx/gl/GlContext.hpp"
#include "engine/core/gfx/sprites/SpriteAtlasLibrary.hpp"
#include "game/EnergonDrawer.hpp"
#include "game/GameShaders.hpp"
#include "game/OrganismDrawer.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonInformation.hpp"
#include "sim/EnergonString.hpp"
#include "sim/Organism.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

namespace evolab::game {

namespace {

using engine::core::gfx::gl::GlContext;

}  // namespace

GameRenderer::GameRenderer() = default;

GameRenderer::~GameRenderer() { shutdown(); }

bool GameRenderer::init(const std::function<void()>& heartbeat, const std::string& exeBasePath) {
  if (initialized_) {
    return true;
  }

  const auto beat = [&heartbeat]() {
    if (heartbeat) {
      heartbeat();
    }
  };

  terrainProgram_ = engine::core::gfx::ShaderProgram::create(kTerrainVert, kTerrainFrag);
  beat();
  waterProgram_ = engine::core::gfx::ShaderProgram::create(kWaterVert, kWaterFrag);
  beat();
  energonProgram_ = engine::core::gfx::ShaderProgram::create(kEnergonVert, kEnergonFrag);
  beat();
  cellProgram_ = engine::core::gfx::ShaderProgram::create(kCellVert, kCellFrag);
  beat();

  if (!spriteRenderer_.init()) {
    std::cerr << "WARNING: sprite renderer init failed\n";
  }

  engine::core::gfx::gl::GlContext& g = engine::core::gfx::gl::gl();
  g.genVertexArrays(1, &terrainVao_);
  g.genBuffers(1, &terrainVbo_);
  g.genBuffers(1, &terrainEbo_);
  g.genVertexArrays(1, &waterVao_);
  g.genBuffers(1, &waterVbo_);
  g.genVertexArrays(1, &energonVao_);
  g.genBuffers(1, &energonVbo_);
  g.genVertexArrays(1, &ventVao_);
  g.genBuffers(1, &ventVbo_);
  g.genVertexArrays(1, &poemVao_);
  g.genBuffers(1, &poemVbo_);
  g.genVertexArrays(1, &cellVao_);
  g.genBuffers(1, &cellVbo_);

  if (!exeBasePath.empty()) {
    mouthAtlasLoaded_ = spriteLibrary_.loadAtlas(
        "mouth", engine::core::gfx::sprites::kDefaultMouthSpriteManifestRelPath, exeBasePath);
    perceptorAtlasLoaded_ = spriteLibrary_.loadAtlas(
        "perceptor", engine::core::gfx::sprites::kDefaultPerceptorSpriteManifestRelPath, exeBasePath);
    actuatorAtlasLoaded_ = spriteLibrary_.loadAtlas(
        "actuator", engine::core::gfx::sprites::kDefaultActuatorSpriteManifestRelPath, exeBasePath);
    spritesLoaded_ = mouthAtlasLoaded_ || perceptorAtlasLoaded_ || actuatorAtlasLoaded_;
    if (spritesLoaded_) {
      spriteLibrary_.uploadAll();
    }
    if (!mouthAtlasLoaded_) {
      std::cerr << "WARNING: mouth sprite atlas failed to load — mouths render as solid circles\n";
    }
    if (!perceptorAtlasLoaded_) {
      std::cerr << "WARNING: perceptor sprite atlas failed to load\n";
    }
    if (!actuatorAtlasLoaded_) {
      std::cerr << "WARNING: actuator sprite atlas failed to load\n";
    }
  }

  initialized_ = true;
  return true;
}

void GameRenderer::shutdown() {
  if (!initialized_) {
    return;
  }

  engine::core::gfx::gl::GlContext& g = engine::core::gfx::gl::gl();
  if (terrainEbo_) {
    g.deleteBuffers(1, &terrainEbo_);
    terrainEbo_ = 0;
  }
  if (terrainVbo_) {
    g.deleteBuffers(1, &terrainVbo_);
    terrainVbo_ = 0;
  }
  if (terrainVao_) {
    g.deleteVertexArrays(1, &terrainVao_);
    terrainVao_ = 0;
  }
  if (waterVbo_) {
    g.deleteBuffers(1, &waterVbo_);
    waterVbo_ = 0;
  }
  if (waterVao_) {
    g.deleteVertexArrays(1, &waterVao_);
    waterVao_ = 0;
  }
  if (ventVbo_) {
    g.deleteBuffers(1, &ventVbo_);
    ventVbo_ = 0;
  }
  if (poemVbo_) {
    g.deleteBuffers(1, &poemVbo_);
    poemVbo_ = 0;
  }
  if (poemVao_) {
    g.deleteVertexArrays(1, &poemVao_);
    poemVao_ = 0;
  }
  if (ventVao_) {
    g.deleteVertexArrays(1, &ventVao_);
    ventVao_ = 0;
  }
  ventVertexCount_ = 0;
  ventKey_.clear();
  if (energonVbo_) {
    g.deleteBuffers(1, &energonVbo_);
    energonVbo_ = 0;
  }
  if (energonVao_) {
    g.deleteVertexArrays(1, &energonVao_);
    energonVao_ = 0;
  }
  if (cellVbo_) {
    g.deleteBuffers(1, &cellVbo_);
    cellVbo_ = 0;
  }
  if (cellVao_) {
    g.deleteVertexArrays(1, &cellVao_);
    cellVao_ = 0;
  }
  spriteRenderer_.shutdown();
  spriteLibrary_.shutdown();
  spritesLoaded_ = false;
  mouthAtlasLoaded_ = false;
  perceptorAtlasLoaded_ = false;
  actuatorAtlasLoaded_ = false;

  terrainProgram_ = engine::core::gfx::ShaderProgram{};
  waterProgram_ = engine::core::gfx::ShaderProgram{};
  energonProgram_ = engine::core::gfx::ShaderProgram{};
  cellProgram_ = engine::core::gfx::ShaderProgram{};
  terrainGeometryUploaded_ = false;
  initialized_ = false;
}

void GameRenderer::beginFrame(float clearR, float clearG, float clearB) {
  engine::core::gfx::gl::GlContext& g = engine::core::gfx::gl::gl();
  g.clearColor(clearR, clearG, clearB, 1.0f);
  g.clear(engine::core::gfx::gl::GlEnum::kColorBufferBit | engine::core::gfx::gl::GlEnum::kDepthBufferBit);
  g.enable(engine::core::gfx::gl::GlEnum::kDepthTest);
  g.enable(engine::core::gfx::gl::GlEnum::kBlend);
  g.blendFunc(engine::core::gfx::gl::GlEnum::kSrcAlpha, engine::core::gfx::gl::GlEnum::kOneMinusSrcAlpha);
}

engine::core::gfx::Mat4 GameRenderer::viewProjMatrix(const engine::core::gfx::OrbitCamera& camera, int viewportW,
                                          int viewportH) const {
  const float aspect =
      viewportW > 0 ? static_cast<float>(viewportW) / static_cast<float>(viewportH) : 1.0f;
  const engine::core::gfx::Mat4 proj =
      engine::core::gfx::mat4Perspective(60.0f * 3.1415926535f / 180.0f, aspect, 0.1f, 800.0f);
  return engine::core::gfx::mat4Multiply(proj, camera.viewMatrix());
}

void GameRenderer::uploadTerrainGeometry(const TerrainMesh& mesh) {
  if (!initialized_) {
    return;
  }

  engine::core::gfx::gl::GlContext& g = engine::core::gfx::gl::gl();
  indexCount_ = static_cast<int>(mesh.indices.size());

  g.bindVertexArray(terrainVao_);
  g.bindBuffer(engine::core::gfx::gl::GlEnum::kArrayBuffer, terrainVbo_);
  g.bufferData(engine::core::gfx::gl::GlEnum::kArrayBuffer,
               static_cast<engine::core::gfx::gl::GLsizeiptr>(mesh.vertices.size() * sizeof(TerrainVertex)),
               mesh.vertices.data(), engine::core::gfx::gl::GlEnum::kDynamicDraw);

  g.bindBuffer(engine::core::gfx::gl::GlEnum::kElementArrayBuffer, terrainEbo_);
  g.bufferData(engine::core::gfx::gl::GlEnum::kElementArrayBuffer,
               static_cast<engine::core::gfx::gl::GLsizeiptr>(mesh.indices.size() * sizeof(std::uint32_t)),
               mesh.indices.data(), engine::core::gfx::gl::GlEnum::kStaticDraw);

  g.enableVertexAttribArray(0);
  g.vertexAttribPointer(0, 3, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse, sizeof(TerrainVertex),
                        reinterpret_cast<void*>(0));
  g.enableVertexAttribArray(1);
  g.vertexAttribPointer(1, 3, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse, sizeof(TerrainVertex),
                        reinterpret_cast<void*>(3 * sizeof(float)));
  g.bindVertexArray(0);

  terrainGeometryUploaded_ = indexCount_ > 0;
}

void GameRenderer::uploadTerrainColors(const TerrainMesh& mesh) {
  if (!initialized_ || !terrainGeometryUploaded_) {
    return;
  }

  engine::core::gfx::gl::GlContext& g = engine::core::gfx::gl::gl();
  g.bindBuffer(engine::core::gfx::gl::GlEnum::kArrayBuffer, terrainVbo_);
  g.bufferData(engine::core::gfx::gl::GlEnum::kArrayBuffer,
               static_cast<engine::core::gfx::gl::GLsizeiptr>(mesh.vertices.size() * sizeof(TerrainVertex)),
               mesh.vertices.data(), engine::core::gfx::gl::GlEnum::kDynamicDraw);
  g.bindBuffer(engine::core::gfx::gl::GlEnum::kArrayBuffer, 0);
}

void GameRenderer::drawTerrain(const engine::core::gfx::OrbitCamera& camera, int viewportW, int viewportH,
                               int viewportX, int viewportY) {
  if (!initialized_ || !terrainGeometryUploaded_) {
    return;
  }

  engine::core::gfx::gl::GlContext& g = engine::core::gfx::gl::gl();
  g.viewport(viewportX, viewportY, viewportW, viewportH);
  const engine::core::gfx::Mat4 mvp = viewProjMatrix(camera, viewportW, viewportH);

  g.enable(engine::core::gfx::gl::GlEnum::kDepthTest);
  terrainProgram_.use();
  terrainProgram_.setMat4("uMvp", mvp);

  g.bindVertexArray(terrainVao_);
  g.drawElements(engine::core::gfx::gl::GlEnum::kTriangles, indexCount_, engine::core::gfx::gl::GlEnum::kUnsignedInt, nullptr);
  g.bindVertexArray(0);
}

void GameRenderer::drawWaterPlane(const TerrainMesh& mesh, float waterLevelScaled,
                                  const engine::core::gfx::OrbitCamera& camera, int viewportW, int viewportH,
                                  int viewportX, int viewportY) {
  if (!initialized_) {
    return;
  }

  engine::core::gfx::gl::GlContext& g = engine::core::gfx::gl::gl();
  g.viewport(viewportX, viewportY, viewportW, viewportH);
  const engine::core::gfx::Mat4 mvp = viewProjMatrix(camera, viewportW, viewportH);

  g.enable(engine::core::gfx::gl::GlEnum::kDepthTest);
  g.enable(engine::core::gfx::gl::GlEnum::kBlend);
  g.blendFunc(engine::core::gfx::gl::GlEnum::kSrcAlpha, engine::core::gfx::gl::GlEnum::kOneMinusSrcAlpha);

  const float waterVerts[] = {
      mesh.minX, waterLevelScaled, mesh.minZ, mesh.maxX, waterLevelScaled, mesh.minZ,
      mesh.maxX, waterLevelScaled, mesh.maxZ, mesh.minX, waterLevelScaled, mesh.maxZ,
  };

  g.bindVertexArray(waterVao_);
  g.bindBuffer(engine::core::gfx::gl::GlEnum::kArrayBuffer, waterVbo_);
  g.bufferData(engine::core::gfx::gl::GlEnum::kArrayBuffer, sizeof(waterVerts), waterVerts, engine::core::gfx::gl::GlEnum::kDynamicDraw);
  g.enableVertexAttribArray(0);
  g.vertexAttribPointer(0, 3, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse, 3 * sizeof(float),
                        reinterpret_cast<void*>(0));

  waterProgram_.use();
  waterProgram_.setMat4("uMvp", mvp);
  g.drawArrays(engine::core::gfx::gl::GlEnum::kTriangleFan, 0, 4);
  g.bindVertexArray(0);
}

void GameRenderer::drawEnergon(const std::vector<EnergonBlob>& blobs,
                                 const engine::core::gfx::OrbitCamera& camera, int viewportW, int viewportH,
                                 int viewportX, int viewportY, int maxBlobs,
                                 const EnergonField* field) {
  if (!initialized_ || blobs.empty()) {
    return;
  }

  const std::size_t drawCount =
      maxBlobs > 0 ? std::min(blobs.size(), static_cast<std::size_t>(maxBlobs)) : blobs.size();

  std::vector<EnergonVertex> verts;
  verts.reserve(std::min(drawCount, static_cast<std::size_t>(8192)) * 4);
  std::vector<CellVertex> discs;  // poem objects (long objects): filled discs
  for (std::size_t i = 0; i < drawCount; ++i) {
    if (blobs[i].longBytes) {
      if (field != nullptr && blobs[i].grounded) {
        appendPoemDisc(discs, blobs[i], field->objectValue(blobs[i]));
      }
      continue;
    }
    appendEnergonString(verts, blobs[i]);
  }

  engine::core::gfx::gl::GlContext& g = engine::core::gfx::gl::gl();
  if (!discs.empty()) {
    g.viewport(viewportX, viewportY, viewportW, viewportH);
    const engine::core::gfx::Mat4 discMvp = viewProjMatrix(camera, viewportW, viewportH);
    g.bindVertexArray(poemVao_);
    g.bindBuffer(engine::core::gfx::gl::GlEnum::kArrayBuffer, poemVbo_);
    g.bufferData(engine::core::gfx::gl::GlEnum::kArrayBuffer,
                 static_cast<engine::core::gfx::gl::GLsizeiptr>(discs.size() * sizeof(CellVertex)),
                 discs.data(), engine::core::gfx::gl::GlEnum::kDynamicDraw);
    g.enableVertexAttribArray(0);
    g.vertexAttribPointer(0, 3, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse,
                          sizeof(CellVertex), reinterpret_cast<void*>(0));
    g.enableVertexAttribArray(1);
    g.vertexAttribPointer(1, 4, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse,
                          sizeof(CellVertex), reinterpret_cast<void*>(3 * sizeof(float)));
    g.enableVertexAttribArray(2);
    g.vertexAttribPointer(2, 2, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse,
                          sizeof(CellVertex), reinterpret_cast<void*>(7 * sizeof(float)));
    cellProgram_.use();
    cellProgram_.setMat4("uMvp", discMvp);
    g.drawArrays(engine::core::gfx::gl::GlEnum::kTriangles, 0, static_cast<int>(discs.size()));
    g.bindVertexArray(0);
  }
  if (verts.empty()) {
    return;
  }
  energonVertexCount_ = static_cast<int>(verts.size());

  g.viewport(viewportX, viewportY, viewportW, viewportH);
  const engine::core::gfx::Mat4 mvp = viewProjMatrix(camera, viewportW, viewportH);

  g.bindVertexArray(energonVao_);
  g.bindBuffer(engine::core::gfx::gl::GlEnum::kArrayBuffer, energonVbo_);
  g.bufferData(engine::core::gfx::gl::GlEnum::kArrayBuffer,
               static_cast<engine::core::gfx::gl::GLsizeiptr>(verts.size() * sizeof(EnergonVertex)), verts.data(),
               engine::core::gfx::gl::GlEnum::kDynamicDraw);
  g.enableVertexAttribArray(0);
  g.vertexAttribPointer(0, 3, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse, sizeof(EnergonVertex),
                        reinterpret_cast<void*>(0));
  g.enableVertexAttribArray(1);
  g.vertexAttribPointer(1, 4, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse, sizeof(EnergonVertex),
                        reinterpret_cast<void*>(3 * sizeof(float)));

  energonProgram_.use();
  energonProgram_.setMat4("uMvp", mvp);
  g.drawArrays(engine::core::gfx::gl::GlEnum::kLines, 0, energonVertexCount_);
  g.bindVertexArray(0);
}

void GameRenderer::drawVents(const std::vector<EnergonVent>& vents, const BarrenWorld& world,
                             float cellSize, const engine::core::gfx::OrbitCamera& camera,
                             int viewportW, int viewportH, int viewportX, int viewportY) {
  if (!initialized_ || vents.empty()) {
    return;
  }
  engine::core::gfx::gl::GlContext& g = engine::core::gfx::gl::gl();
  // Rebuild only when the set changes (a new terrain); otherwise the uploaded buffer is drawn.
  std::vector<int> key;
  key.reserve(1 + 2 * vents.size());
  key.push_back(static_cast<int>(world.seed()));
  for (const EnergonVent& v : vents) {
    key.push_back(v.cellX);
    key.push_back(v.cellZ);
  }
  if (key != ventKey_) {
    std::vector<CellVertex> verts;
    verts.reserve(vents.size() * 12);
    const int res = world.heightmap().resolution;
    const float half = static_cast<float>(res - 1) * cellSize * 0.5f;
    // The terrain as drawn (TerrainMesh: a vertex per height sample, height x
    // kTerrainHeightScale), bilinear between the four samples around a point.
    const auto surfaceY = [&](float wx, float wz) {
      const float fx = std::clamp((wx + half) / cellSize, 0.0f, static_cast<float>(res - 1));
      const float fz = std::clamp((wz + half) / cellSize, 0.0f, static_cast<float>(res - 1));
      const int x0 = std::min(static_cast<int>(fx), res - 2);
      const int z0 = std::min(static_cast<int>(fz), res - 2);
      const float tx = fx - static_cast<float>(x0);
      const float tz = fz - static_cast<float>(z0);
      const float h0 = world.heightAt(x0, z0) * (1.0f - tx) + world.heightAt(x0 + 1, z0) * tx;
      const float h1 = world.heightAt(x0, z0 + 1) * (1.0f - tx) + world.heightAt(x0 + 1, z0 + 1) * tx;
      return (h0 * (1.0f - tz) + h1 * tz) * kTerrainHeightScale;
    };
    if (res >= 2) {
      for (const EnergonVent& v : vents) {
        appendVentIcon(verts, v.x, surfaceY(v.x, v.z), v.z);
      }
    }
    g.bindVertexArray(ventVao_);
    g.bindBuffer(engine::core::gfx::gl::GlEnum::kArrayBuffer, ventVbo_);
    g.bufferData(engine::core::gfx::gl::GlEnum::kArrayBuffer,
                 static_cast<engine::core::gfx::gl::GLsizeiptr>(verts.size() * sizeof(CellVertex)),
                 verts.data(), engine::core::gfx::gl::GlEnum::kStaticDraw);
    g.enableVertexAttribArray(0);
    g.vertexAttribPointer(0, 3, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse,
                          sizeof(CellVertex), reinterpret_cast<void*>(0));
    g.enableVertexAttribArray(1);
    g.vertexAttribPointer(1, 4, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse,
                          sizeof(CellVertex), reinterpret_cast<void*>(3 * sizeof(float)));
    g.enableVertexAttribArray(2);
    g.vertexAttribPointer(2, 2, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse,
                          sizeof(CellVertex), reinterpret_cast<void*>(7 * sizeof(float)));
    g.bindVertexArray(0);
    ventVertexCount_ = static_cast<int>(verts.size());
    ventKey_ = std::move(key);
  }
  if (ventVertexCount_ == 0) {
    return;
  }
  g.viewport(viewportX, viewportY, viewportW, viewportH);
  const engine::core::gfx::Mat4 mvp = viewProjMatrix(camera, viewportW, viewportH);
  g.enable(engine::core::gfx::gl::GlEnum::kDepthTest);
  g.bindVertexArray(ventVao_);
  cellProgram_.use();
  cellProgram_.setMat4("uMvp", mvp);
  g.drawArrays(engine::core::gfx::gl::GlEnum::kTriangles, 0, ventVertexCount_);
  g.bindVertexArray(0);
}

void GameRenderer::drawOrganisms(const std::vector<Organism>& organisms,
                                 const engine::core::gfx::OrbitCamera& camera, int viewportW, int viewportH,
                                 std::uint64_t simTick, float fixedSimHz, const BarrenWorld* world,
                                 int viewportX, int viewportY) {
  if (!initialized_ || organisms.empty()) {
    return;
  }

  float eyeX = 0.0f;
  float eyeY = 0.0f;
  float eyeZ = 0.0f;
  camera.eyePosition(eyeX, eyeY, eyeZ);

  const engine::core::gfx::Mat4 mvp = viewProjMatrix(camera, viewportW, viewportH);
  const OrganismDrawSpriteSupport spriteSupport = organismSpriteSupport();
  OrganismDrawOptions drawOptions;
  drawOptions.world = world;
  drawOptions.billboardsOnly = renderDebug_;
  const OrganismDrawBatch batch = buildOrganismDrawBatch(
      organisms, eyeX, eyeY, eyeZ, mvp, viewportW, viewportH, simTick, fixedSimHz, kWorldCellSize,
      showNeuronDiagnostics_, spriteSupport, drawOptions);

  engine::core::gfx::gl::GlContext& g = engine::core::gfx::gl::gl();
  g.viewport(viewportX, viewportY, viewportW, viewportH);

  auto drawLineVerts = [&](const std::vector<OrganismLineVertex>& verts) {
    if (verts.empty()) {
      return;
    }
    energonVertexCount_ = static_cast<int>(verts.size());
    g.bindVertexArray(energonVao_);
    g.bindBuffer(engine::core::gfx::gl::GlEnum::kArrayBuffer, energonVbo_);
    g.bufferData(engine::core::gfx::gl::GlEnum::kArrayBuffer,
                 static_cast<engine::core::gfx::gl::GLsizeiptr>(verts.size() * sizeof(OrganismLineVertex)),
                 verts.data(), engine::core::gfx::gl::GlEnum::kDynamicDraw);
    g.enableVertexAttribArray(0);
    g.vertexAttribPointer(0, 3, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse,
                          sizeof(OrganismLineVertex), reinterpret_cast<void*>(0));
    g.enableVertexAttribArray(1);
    g.vertexAttribPointer(1, 4, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse,
                          sizeof(OrganismLineVertex), reinterpret_cast<void*>(3 * sizeof(float)));
    energonProgram_.use();
    energonProgram_.setMat4("uMvp", mvp);
    g.drawArrays(engine::core::gfx::gl::GlEnum::kLines, 0, energonVertexCount_);
  };

  g.enable(engine::core::gfx::gl::GlEnum::kBlend);
  g.blendFunc(engine::core::gfx::gl::GlEnum::kSrcAlpha, engine::core::gfx::gl::GlEnum::kOneMinusSrcAlpha);
  g.disable(engine::core::gfx::gl::GlEnum::kDepthTest);
  drawLineVerts(batch.boneLineVerts);
  drawLineVerts(batch.neuralLineVerts);

  if (!batch.cellVerts.empty()) {
    cellVertexCount_ = static_cast<int>(batch.cellVerts.size());
    g.bindVertexArray(cellVao_);
    g.bindBuffer(engine::core::gfx::gl::GlEnum::kArrayBuffer, cellVbo_);
    g.bufferData(engine::core::gfx::gl::GlEnum::kArrayBuffer,
                 static_cast<engine::core::gfx::gl::GLsizeiptr>(batch.cellVerts.size() * sizeof(CellVertex)),
                 batch.cellVerts.data(), engine::core::gfx::gl::GlEnum::kDynamicDraw);
    g.enableVertexAttribArray(0);
    g.vertexAttribPointer(0, 3, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse,
                          sizeof(CellVertex), reinterpret_cast<void*>(0));
    g.enableVertexAttribArray(1);
    g.vertexAttribPointer(1, 4, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse,
                          sizeof(CellVertex), reinterpret_cast<void*>(3 * sizeof(float)));
    g.enableVertexAttribArray(2);
    g.vertexAttribPointer(2, 2, engine::core::gfx::gl::GlEnum::kFloat, engine::core::gfx::gl::GlEnum::kFalse,
                          sizeof(CellVertex), reinterpret_cast<void*>(7 * sizeof(float)));
    cellProgram_.use();
    cellProgram_.setMat4("uMvp", mvp);
    g.drawArrays(engine::core::gfx::gl::GlEnum::kTriangles, 0, cellVertexCount_);
  }

  drawOrganismSprites(batch.spriteInstances, mvp, eyeX, eyeY, eyeZ);

  g.enable(engine::core::gfx::gl::GlEnum::kDepthTest);
  g.bindVertexArray(0);
}

OrganismDrawSpriteSupport GameRenderer::organismSpriteSupport() const {
  OrganismDrawSpriteSupport support;
  support.rendererReady = spriteRenderer_.isInitialized();
  support.mouthAtlas = mouthAtlasLoaded_;
  support.perceptorAtlas = perceptorAtlasLoaded_;
  support.actuatorAtlas = actuatorAtlasLoaded_;
  support.billboardsOnly = renderDebug_;
  return support;
}

void GameRenderer::drawOrganismSprites(const std::vector<OrganismSpriteInstance>& sprites,
                                       const engine::core::gfx::Mat4& mvp, float eyeX, float eyeY,
                                       float eyeZ) {
  if (!initialized_ || !spriteRenderer_.isInitialized() || sprites.empty()) {
    return;
  }
  std::vector<engine::core::gfx::sprites::SpriteRenderRequest> spriteRequests;
  spriteRequests.reserve(sprites.size());
  for (const OrganismSpriteInstance& instance : sprites) {
    engine::core::gfx::sprites::SpriteRenderRequest req;
    req.atlasId = instance.atlasId != nullptr ? instance.atlasId : "";
    req.clipName = instance.clipName != nullptr ? instance.clipName : "";
    req.draw = instance.draw;
    spriteRequests.push_back(std::move(req));
  }
  spriteRenderer_.draw(spriteLibrary_, spriteRequests, mvp, eyeX, eyeY, eyeZ);
}

}  // namespace evolab::game
