#include "game/GameLegend.hpp"

#include "engine/core/gfx/Camera.hpp"
#include "engine/core/gfx/TextOverlay.hpp"
#include "engine/core/gfx/gl/GlContext.hpp"
#include "game/EnergonDrawer.hpp"
#include "game/GameRenderer.hpp"
#include "game/GameShaders.hpp"
#include "game/OrganismDrawer.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/EnergonInformation.hpp"
#include "sim/EnergonString.hpp"
#include "sim/Organism.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace evolab::game {

namespace {

namespace gl = engine::core::gfx::gl;
using engine::core::gfx::Mat4;

// --- Layout (screen pixels) ------------------------------------------------------------------
constexpr int kRowH = 28;
constexpr int kIconW = 60;
constexpr int kIconLabelGap = 2;
constexpr int kTableGap = 14;
constexpr int kPanelPadX = 10;
constexpr int kPanelPadY = 10;
// UiFont::renderTextBitmap pads its bitmap by this many pixels on every side.
constexpr int kFontBitmapPad = 8;

constexpr float kPi = 3.14159265f;
// Screen up in an icon (the icon camera sits on the +z side looking toward -z).
constexpr float kHeadingScreenUp = kPi;

// --- Icons -----------------------------------------------------------------------------------
enum class Icon {
  Header,
  Mouth,
  Perceptor,
  Actuator,
  Computer,
  Stem,
  Bone,
  OpenBone,
  Axon,
  Heading,
  FarMarker,
  Birth,
  Bite,
  Sticky,
  Flash,
  Taste,
  Cone,
  WorthStrip,
  WetString,
  WastePellet,
  DryString,
  Falling,
};

struct Row {
  Icon icon;
  const char* label;
};

// Two tables side by side; a Header row is a section title across its table.
const Row kTableBody[] = {
    {Icon::Header, "Cells"},
    {Icon::Mouth, "mouth"},
    {Icon::Perceptor, "perceptor"},
    {Icon::Actuator, "actuator (flagellum)"},
    {Icon::Computer, "computer"},
    {Icon::Stem, "stem cell / placenta"},
    {Icon::Header, "Body"},
    {Icon::Bone, "bone"},
    {Icon::OpenBone, "open bone (loose end)"},
    {Icon::Axon, "axon stubs on a bone"},
    {Icon::Heading, "heading; bright = stroke"},
    {Icon::FarMarker, "cell, zoomed out"},
    {Icon::Birth, "birth burst"},
};

const Row kTableOverlay[] = {
    {Icon::Header, "V overlay"},
    {Icon::Bite, "mouth bite reach"},
    {Icon::Sticky, "mouth sticky ring"},
    {Icon::Flash, "tasting flash"},
    {Icon::Taste, "taste disc"},
    {Icon::Cone, "perceptor cone; bright = food"},
    {Icon::Header, "Energon"},
    {Icon::WorthStrip, "average byte worth: poor -> rich"},
    {Icon::WetString, "string on water"},
    {Icon::WastePellet, "waste pellet"},
    {Icon::DryString, "on dry land"},
    {Icon::Falling, "falling"},
};

struct Table {
  const Row* rows;
  int count;
};

const Table kTables[] = {
    {kTableBody, static_cast<int>(sizeof(kTableBody) / sizeof(kTableBody[0]))},
    {kTableOverlay, static_cast<int>(sizeof(kTableOverlay) / sizeof(kTableOverlay[0]))},
};

int maxRowCount() {
  int n = 0;
  for (const Table& t : kTables) {
    n = std::max(n, t.count);
  }
  return n;
}

// How an icon is framed: at the body scale (the same pixels per world unit for every body row, so
// sizes compare) or fitted to the icon box (energon, whose pillars and streaks are many cells tall,
// the birth burst, the cone).
enum class Framing { BodyScale, Fit };

constexpr float kBodyPxPerWorld = 14.0f;
constexpr float kFarPxPerWorld = 3.5f;  // zoomed out: the cell is smaller than its marker
constexpr float kBodyPitch = 1.15f;     // looking mostly down, as when zoomed in
constexpr float kEnergonPitch = 0.6f;   // lower, so vertical pillars and streaks show

struct IconScene {
  std::vector<CellVertex> cells;
  std::vector<EnergonVertex> lines;
  std::vector<OrganismSpriteInstance> sprites;
};

struct IconSetup {
  Framing framing = Framing::BodyScale;
  float pxPerWorld = kBodyPxPerWorld;
  float pitch = kBodyPitch;
};

IconSetup iconSetup(Icon icon) {
  IconSetup s;
  switch (icon) {
    case Icon::FarMarker:
      s.pxPerWorld = kFarPxPerWorld;
      break;
    case Icon::Birth:
    case Icon::Cone:
      s.framing = Framing::Fit;
      break;
    case Icon::WetString:
    case Icon::WastePellet:
    case Icon::DryString:
    case Icon::Falling:
      s.framing = Framing::Fit;
      s.pitch = kEnergonPitch;
      break;
    default:
      break;
  }
  return s;
}

engine::core::gfx::OrbitCamera iconCamera(float pitch) {
  engine::core::gfx::OrbitCamera cam;
  cam.yaw = 0.0f;
  cam.pitch = pitch;
  cam.distance = 40.0f;
  cam.targetX = 0.0f;
  cam.targetY = 0.0f;
  cam.targetZ = 0.0f;
  return cam;
}

// A palette strip on the ground along x, from byte 0 (left) to 255 (right): the colours come from
// energonPaletteRgb, nothing else.
void appendWorthStrip(std::vector<CellVertex>& verts, float halfLength, float halfWidth) {
  constexpr int kSteps = 32;
  for (int i = 0; i < kSteps; ++i) {
    const float t0 = static_cast<float>(i) / kSteps;
    const float t1 = static_cast<float>(i + 1) / kSteps;
    const float x0 = -halfLength + 2.0f * halfLength * t0;
    const float x1 = -halfLength + 2.0f * halfLength * t1;
    const auto byte = static_cast<std::uint8_t>(std::lround(255.0f * (t0 + t1) * 0.5f));
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    energonPaletteRgb(byte, r, g, b);
    const CellVertex quad[] = {
        {x0, 0.0f, -halfWidth, r, g, b, 1.0f, 0.0f, 0.0f},
        {x1, 0.0f, -halfWidth, r, g, b, 1.0f, 0.0f, 0.0f},
        {x1, 0.0f, halfWidth, r, g, b, 1.0f, 0.0f, 0.0f},
        {x0, 0.0f, -halfWidth, r, g, b, 1.0f, 0.0f, 0.0f},
        {x1, 0.0f, halfWidth, r, g, b, 1.0f, 0.0f, 0.0f},
        {x0, 0.0f, halfWidth, r, g, b, 1.0f, 0.0f, 0.0f},
    };
    verts.insert(verts.end(), std::begin(quad), std::end(quad));
  }
}

// A sunfall-sized string of mixed worth, laid along x.
EnergonBlob legendString(bool onWet, bool grounded) {
  const int count = static_cast<int>(kChompFieldBytes);  // a sunfall string's byte count
  std::uint8_t bytes[kEnergonMaxBytesPerBlob]{};
  for (int i = 0; i < count; ++i) {
    bytes[i] = static_cast<std::uint8_t>(60 + (i * 53) % 160);
  }
  EnergonBlob blob;
  energonBlobAssignBytes(blob, bytes, count);
  blob.initialBytes = static_cast<std::uint8_t>(count);
  blob.origin = EnergonOrigin::Sunfall;
  blob.grounded = grounded;
  blob.onWet = onWet;
  blob.x = 0.0f;
  blob.y = 0.0f;
  blob.z = 0.0f;
  energonBlobLayoutSegment(blob, kWorldCellSize, 0.0f);
  return blob;
}

// A vent's waste pellet: gen-0's tape bytes (1s, about 14 per unit), one byte pitch long.
EnergonBlob legendWastePellet() {
  constexpr int kCount = 14;
  std::uint8_t bytes[kCount];
  std::fill(std::begin(bytes), std::end(bytes), std::uint8_t{1});
  EnergonBlob blob;
  energonBlobAssignBytes(blob, bytes, kCount);
  blob.initialBytes = static_cast<std::uint8_t>(kCount);
  blob.origin = EnergonOrigin::Fragment;
  blob.grounded = true;
  blob.onWet = true;
  const float pitch = kWorldCellSize * kEnergonSegmentUnitFactor;
  blob.tailX = -pitch * 0.5f;
  blob.headX = pitch * 0.5f;
  blob.tailZ = 0.0f;
  blob.headZ = 0.0f;
  energonBlobSyncCenter(blob);
  return blob;
}

void buildIcon(Icon icon, IconScene& scene, float eyeX, float eyeY, float eyeZ, float worldPerPx,
               const OrganismDrawSpriteSupport& sprites) {
  const float cellSize = kWorldCellSize;
  const float halfSize = cellColliderRadius(cellSize);
  const float alpha = 1.0f;  // a full store (the world fades emptier bodies)
  const float lineWidth = std::max(worldPerPx * 1.8f, 0.015f);  // the overlay's ring width
  const SkeletonNode seedNode;  // seed genes: taste radius, cone angle
  // A cell as the world shows it (kite rule: no CAMP skeleton visual, so sprites when loaded).
  auto cell = [&](NeuronType neuron, float x, float z) {
    appendCellVisual(scene.cells, scene.sprites, neuron, false, sprites, x, 0.0f, z, eyeX, eyeY,
                     eyeZ, alpha, halfSize, 0.0f);
  };
  const float boneHalf = 1.4f;

  switch (icon) {
    case Icon::Header:
      break;
    case Icon::Mouth:
      cell(NeuronType::Mouth, 0.0f, 0.0f);
      break;
    case Icon::Perceptor:
      cell(NeuronType::Perceptor, 0.0f, 0.0f);
      break;
    case Icon::Actuator:
      cell(NeuronType::Actuator, 0.0f, 0.0f);
      break;
    case Icon::Computer:
      cell(NeuronType::Computer, 0.0f, 0.0f);
      break;
    case Icon::Stem:
      cell(NeuronType::None, 0.0f, 0.0f);
      break;
    case Icon::Bone:
      appendBoneStrip(scene.cells, -boneHalf, 0.0f, boneHalf, 0.0f, 0.0f, false, alpha);
      cell(NeuronType::None, -boneHalf, 0.0f);
      cell(NeuronType::None, boneHalf, 0.0f);
      break;
    case Icon::OpenBone:
      appendBoneStrip(scene.cells, -boneHalf, 0.0f, boneHalf, 0.0f, 0.0f, true, alpha);
      cell(NeuronType::None, -boneHalf, 0.0f);
      break;
    case Icon::Axon: {
      appendBoneStrip(scene.cells, -boneHalf, 0.0f, boneHalf, 0.0f, 0.0f, false, alpha);
      const float stub = kNeuralAxonMaxLengthPx * worldPerPx;
      const float stubHalfWidth = kNeuralAxonWidthPx * 0.5f * worldPerPx;
      appendAxonStub(scene.cells, -boneHalf, 0.0f, -boneHalf + stub, 0.0f, 0.0f, stubHalfWidth,
                     alpha);
      appendAxonStub(scene.cells, boneHalf, 0.0f, boneHalf - stub, 0.0f, 0.0f, stubHalfWidth,
                     alpha);
      cell(NeuronType::None, -boneHalf, 0.0f);
      cell(NeuronType::None, boneHalf, 0.0f);
      break;
    }
    case Icon::Heading: {
      const float length = kNeuralAxonMaxLengthPx * worldPerPx;
      appendHeadingMark(scene.cells, -1.1f, 0.0f, 0.4f, kHeadingScreenUp, length, false, alpha);
      appendHeadingMark(scene.cells, 1.1f, 0.0f, 0.4f, kHeadingScreenUp, length, true, alpha);
      break;
    }
    case Icon::FarMarker: {
      const float markerRadius = kCellMarkerMinDiameterPx * 0.5f * worldPerPx;
      appendCellMarkerRing(scene.cells, 0.0f, 0.0f, 0.0f, markerRadius, worldPerPx, alpha);
      cell(NeuronType::Computer, 0.0f, 0.0f);
      break;
    }
    case Icon::Birth: {
      // Under half way through the celebration, as it looks in a 240 px view (its size is a third
      // of the view; the fit then shrinks the whole burst into the icon).
      constexpr std::uint64_t kStart = 1000;
      constexpr int kBurstViewPx = 240;
      const auto tick =
          kStart + static_cast<std::uint64_t>(kParthenogenesisCelebrationTicks * 0.45f);
      appendBirthFirework(scene.cells, eyeX, eyeY, eyeZ, 0.0f, 0.0f, 0.0f, kHeadingScreenUp,
                          worldPerPx, alpha, tick, kStart, kBurstViewPx, kBurstViewPx);
      break;
    }
    case Icon::Bite:
      appendBiteRing(scene.cells, 0.0f, 0.0f, 0.03f, cellSize * kMouthContactRadiusFactor,
                     lineWidth);
      cell(NeuronType::Mouth, 0.0f, 0.0f);
      break;
    case Icon::Sticky:
      appendStickyRing(scene.cells, 0.0f, 0.0f, 0.03f, cellSize * kMouthStickyRadiusFactor,
                       lineWidth);
      cell(NeuronType::Mouth, 0.0f, 0.0f);
      break;
    case Icon::Flash:
      appendTasteFlash(scene.cells, 0.0f, 0.0f, 0.03f, cellSize * kMouthContactRadiusFactor,
                       lineWidth);
      cell(NeuronType::Mouth, 0.0f, 0.0f);
      break;
    case Icon::Taste:
      appendTasteRing(scene.cells, 0.0f, 0.0f, 0.03f, capacity::tasteRadius(seedNode, cellSize),
                      lineWidth);
      cell(NeuronType::Computer, 0.0f, 0.0f);
      break;
    case Icon::Cone: {
      // Empty cone (left) and a cone full of energon (right), about a kite's span long (the world
      // caps the drawn cone near the body's span).
      const float radius = 1.6f;
      appendPerceptorCone(scene.cells, -1.3f, 0.0f, 0.03f, kHeadingScreenUp,
                          seedNode.senseConeHalfAngle, radius, lineWidth, 0.0f);
      appendPerceptorCone(scene.cells, 1.3f, 0.0f, 0.03f, kHeadingScreenUp,
                          seedNode.senseConeHalfAngle, radius, lineWidth, 1.0f);
      cell(NeuronType::Perceptor, -1.3f, 0.0f);
      cell(NeuronType::Perceptor, 1.3f, 0.0f);
      break;
    }
    case Icon::WorthStrip:
      appendWorthStrip(scene.cells, 2.0f, 0.45f);
      break;
    case Icon::WetString:
      appendEnergonString(scene.lines, legendString(true, true));
      break;
    case Icon::WastePellet:
      appendEnergonString(scene.lines, legendWastePellet());
      break;
    case Icon::DryString:
      appendEnergonString(scene.lines, legendString(false, true));
      break;
    case Icon::Falling:
      appendEnergonString(scene.lines, legendString(true, false));
      break;
  }
}

// View-space (camera x right, y up) of a world point.
void viewXY(const Mat4& v, float x, float y, float z, float& outX, float& outY) {
  outX = v.m[0] * x + v.m[4] * y + v.m[8] * z + v.m[12];
  outY = v.m[1] * x + v.m[5] * y + v.m[9] * z + v.m[13];
}

// Maps view space to the screen: (cx, cy) the icon centre in pixels (y down), k pixels per world
// unit, (ccx, ccy) the view-space point placed at the centre. z is flattened (no depth test).
Mat4 iconScreenMatrix(float cx, float cy, float k, float ccx, float ccy, int viewportW,
                      int viewportH) {
  const float w = static_cast<float>(viewportW);
  const float h = static_cast<float>(viewportH);
  Mat4 s;
  s.m[0] = 2.0f * k / w;
  s.m[5] = 2.0f * k / h;
  s.m[10] = 1.0e-3f;
  s.m[12] = 2.0f * (cx - k * ccx) / w - 1.0f;
  s.m[13] = 1.0f - 2.0f * (cy + k * ccy) / h;
  s.m[15] = 1.0f;
  return s;
}

// Pixels (x right, y down) to clip space.
Mat4 pixelMatrix(int viewportW, int viewportH) {
  Mat4 s;
  s.m[0] = 2.0f / static_cast<float>(viewportW);
  s.m[5] = -2.0f / static_cast<float>(viewportH);
  s.m[10] = 1.0f;
  s.m[12] = -1.0f;
  s.m[13] = 1.0f;
  s.m[15] = 1.0f;
  return s;
}

struct LabelVertex {
  float x, y, z;
  float u, v;
};

void pushRect(std::vector<EnergonVertex>& out, float x, float y, float w, float h, float r, float g,
              float b, float a) {
  const EnergonVertex quad[] = {
      {x, y, 0.0f, r, g, b, a},     {x + w, y, 0.0f, r, g, b, a}, {x + w, y + h, 0.0f, r, g, b, a},
      {x, y, 0.0f, r, g, b, a},     {x + w, y + h, 0.0f, r, g, b, a}, {x, y + h, 0.0f, r, g, b, a},
  };
  out.insert(out.end(), std::begin(quad), std::end(quad));
}

}  // namespace

GameLegend::GameLegend() = default;

GameLegend::~GameLegend() { shutdown(); }

bool GameLegend::init(const engine::core::gfx::UiFont& font) {
  if (initialized_) {
    return true;
  }
  if (!font.loaded()) {
    return false;
  }

  // Render every label, measure the columns, then compose one label bitmap for the whole panel.
  struct RenderedLabel {
    std::vector<unsigned char> rgba;
    int w = 0;
    int h = 0;
  };
  const int tableCount = static_cast<int>(sizeof(kTables) / sizeof(kTables[0]));
  std::vector<std::vector<RenderedLabel>> rendered(static_cast<std::size_t>(tableCount));
  std::vector<int> labelColW(static_cast<std::size_t>(tableCount), 0);
  std::vector<int> headerW(static_cast<std::size_t>(tableCount), 0);
  for (int t = 0; t < tableCount; ++t) {
    for (int i = 0; i < kTables[t].count; ++i) {
      RenderedLabel label;
      if (!font.renderTextBitmap(kTables[t].rows[i].label, label.rgba, label.w, label.h)) {
        return false;
      }
      const int textW = label.w - 2 * kFontBitmapPad;
      if (kTables[t].rows[i].icon == Icon::Header) {
        headerW[t] = std::max(headerW[t], textW);
      } else {
        labelColW[t] = std::max(labelColW[t], textW);
      }
      rendered[t].push_back(std::move(label));
    }
  }

  tableX_.clear();
  labelColX_.clear();
  int x = 0;
  for (int t = 0; t < tableCount; ++t) {
    tableX_.push_back(static_cast<float>(x));
    labelColX_.push_back(static_cast<float>(x + kIconW + kIconLabelGap));
    const int tableW = std::max(kIconW + kIconLabelGap + labelColW[t], headerW[t]);
    x += tableW + (t + 1 < tableCount ? kTableGap : 0);
  }
  labelW_ = x;
  labelH_ = maxRowCount() * kRowH;

  std::vector<unsigned char> atlas(static_cast<std::size_t>(labelW_ * labelH_ * 4), 0);
  const engine::core::gfx::HudPanelStyle& style = engine::core::gfx::kHudPanelStyle;
  for (int t = 0; t < tableCount; ++t) {
    for (int i = 0; i < kTables[t].count; ++i) {
      const RenderedLabel& label = rendered[t][static_cast<std::size_t>(i)];
      const bool header = kTables[t].rows[i].icon == Icon::Header;
      const int textH = label.h - 2 * kFontBitmapPad;
      const int dstX =
          static_cast<int>(header ? tableX_[t] : labelColX_[t]) - kFontBitmapPad;
      const int dstY = i * kRowH + (kRowH - textH) / 2 - kFontBitmapPad;
      for (int y = 0; y < label.h; ++y) {
        for (int px = 0; px < label.w; ++px) {
          const unsigned char* src =
              label.rgba.data() + static_cast<std::size_t>((y * label.w + px) * 4);
          if (src[3] == 0) {
            continue;
          }
          const int ax = dstX + px;
          const int ay = dstY + y;
          if (ax < 0 || ay < 0 || ax >= labelW_ || ay >= labelH_) {
            continue;
          }
          unsigned char* dst = atlas.data() + static_cast<std::size_t>((ay * labelW_ + ax) * 4);
          if (header) {
            // Section titles in the panel's accent colour.
            dst[0] = static_cast<unsigned char>(std::lround(style.accentR * 255.0f));
            dst[1] = static_cast<unsigned char>(std::lround(style.accentG * 255.0f));
            dst[2] = static_cast<unsigned char>(std::lround(style.accentB * 255.0f));
          } else {
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
          }
          dst[3] = src[3];
        }
      }
    }
  }

  panelW_ = static_cast<float>(labelW_ + 2 * kPanelPadX);
  panelH_ = static_cast<float>(labelH_ + 2 * kPanelPadY) + style.accentHeight;

  cellProgram_ = engine::core::gfx::ShaderProgram::create(kCellVert, kCellFrag);
  lineProgram_ = engine::core::gfx::ShaderProgram::create(kEnergonVert, kEnergonFrag);
  textProgram_ = engine::core::gfx::ShaderProgram::create(kLegendTextVert, kLegendTextFrag);

  gl::GlContext& g = gl::gl();
  g.genVertexArrays(1, &vao_);
  g.genBuffers(1, &vbo_);
  g.genTextures(1, &labelTexture_);
  g.bindTexture(gl::GlEnum::kTexture2D, labelTexture_);
  g.texParameteri(gl::GlEnum::kTexture2D, gl::GlEnum::kTextureMinFilter, gl::GlEnum::kLinear);
  g.texParameteri(gl::GlEnum::kTexture2D, gl::GlEnum::kTextureMagFilter, gl::GlEnum::kLinear);
  g.texImage2D(gl::GlEnum::kTexture2D, 0, static_cast<int>(gl::GlEnum::kRgba), labelW_, labelH_, 0,
               gl::GlEnum::kRgba, gl::GlEnum::kUnsignedByte, atlas.data());
  g.bindTexture(gl::GlEnum::kTexture2D, 0);

  initialized_ = true;
  return true;
}

void GameLegend::shutdown() {
  if (!initialized_) {
    return;
  }
  gl::GlContext& g = gl::gl();
  if (labelTexture_) {
    g.deleteTextures(1, &labelTexture_);
    labelTexture_ = 0;
  }
  if (vbo_) {
    g.deleteBuffers(1, &vbo_);
    vbo_ = 0;
  }
  if (vao_) {
    g.deleteVertexArrays(1, &vao_);
    vao_ = 0;
  }
  cellProgram_ = engine::core::gfx::ShaderProgram{};
  lineProgram_ = engine::core::gfx::ShaderProgram{};
  textProgram_ = engine::core::gfx::ShaderProgram{};
  initialized_ = false;
}

void GameLegend::draw(GameRenderer& renderer, int viewportW, int viewportH) {
  if (!initialized_ || viewportW <= 0 || viewportH <= 0) {
    return;
  }

  gl::GlContext& g = gl::gl();
  g.viewport(0, 0, viewportW, viewportH);
  g.disable(gl::GlEnum::kDepthTest);
  g.enable(gl::GlEnum::kBlend);
  g.blendFunc(gl::GlEnum::kSrcAlpha, gl::GlEnum::kOneMinusSrcAlpha);
  g.bindVertexArray(vao_);
  g.bindBuffer(gl::GlEnum::kArrayBuffer, vbo_);

  auto drawColoured = [&](const std::vector<EnergonVertex>& verts, unsigned mode, const Mat4& mvp) {
    if (verts.empty()) {
      return;
    }
    g.bufferData(gl::GlEnum::kArrayBuffer,
                 static_cast<gl::GLsizeiptr>(verts.size() * sizeof(EnergonVertex)), verts.data(),
                 gl::GlEnum::kDynamicDraw);
    g.enableVertexAttribArray(0);
    g.vertexAttribPointer(0, 3, gl::GlEnum::kFloat, gl::GlEnum::kFalse, sizeof(EnergonVertex),
                          reinterpret_cast<void*>(0));
    g.enableVertexAttribArray(1);
    g.vertexAttribPointer(1, 4, gl::GlEnum::kFloat, gl::GlEnum::kFalse, sizeof(EnergonVertex),
                          reinterpret_cast<void*>(3 * sizeof(float)));
    lineProgram_.use();
    lineProgram_.setMat4("uMvp", mvp);
    g.drawArrays(mode, 0, static_cast<int>(verts.size()));
  };
  auto drawCells = [&](const std::vector<CellVertex>& verts, const Mat4& mvp) {
    if (verts.empty()) {
      return;
    }
    g.bufferData(gl::GlEnum::kArrayBuffer,
                 static_cast<gl::GLsizeiptr>(verts.size() * sizeof(CellVertex)), verts.data(),
                 gl::GlEnum::kDynamicDraw);
    g.enableVertexAttribArray(0);
    g.vertexAttribPointer(0, 3, gl::GlEnum::kFloat, gl::GlEnum::kFalse, sizeof(CellVertex),
                          reinterpret_cast<void*>(0));
    g.enableVertexAttribArray(1);
    g.vertexAttribPointer(1, 4, gl::GlEnum::kFloat, gl::GlEnum::kFalse, sizeof(CellVertex),
                          reinterpret_cast<void*>(3 * sizeof(float)));
    g.enableVertexAttribArray(2);
    g.vertexAttribPointer(2, 2, gl::GlEnum::kFloat, gl::GlEnum::kFalse, sizeof(CellVertex),
                          reinterpret_cast<void*>(7 * sizeof(float)));
    cellProgram_.use();
    cellProgram_.setMat4("uMvp", mvp);
    g.drawArrays(gl::GlEnum::kTriangles, 0, static_cast<int>(verts.size()));
  };

  // Panel: background and accent bar, as every HUD panel.
  const engine::core::gfx::HudPanelStyle& style = engine::core::gfx::kHudPanelStyle;
  const float panelX = style.margin;
  const float panelY = style.margin;
  const Mat4 pixels = pixelMatrix(viewportW, viewportH);
  {
    std::vector<EnergonVertex> chrome;
    pushRect(chrome, panelX, panelY, panelW_, panelH_, style.bgR, style.bgG, style.bgB, style.bgA);
    pushRect(chrome, panelX, panelY, panelW_, style.accentHeight, style.accentR, style.accentG,
             style.accentB, style.accentA);
    drawColoured(chrome, gl::GlEnum::kTriangles, pixels);
  }

  const float contentX = panelX + static_cast<float>(kPanelPadX);
  const float contentY = panelY + style.accentHeight + static_cast<float>(kPanelPadY);

  // Labels: one textured quad.
  {
    const float x0 = contentX;
    const float y0 = contentY;
    const float x1 = x0 + static_cast<float>(labelW_);
    const float y1 = y0 + static_cast<float>(labelH_);
    const LabelVertex quad[] = {
        {x0, y0, 0.0f, 0.0f, 0.0f}, {x1, y0, 0.0f, 1.0f, 0.0f}, {x1, y1, 0.0f, 1.0f, 1.0f},
        {x0, y0, 0.0f, 0.0f, 0.0f}, {x1, y1, 0.0f, 1.0f, 1.0f}, {x0, y1, 0.0f, 0.0f, 1.0f},
    };
    g.bufferData(gl::GlEnum::kArrayBuffer, sizeof(quad), quad, gl::GlEnum::kDynamicDraw);
    g.enableVertexAttribArray(0);
    g.vertexAttribPointer(0, 3, gl::GlEnum::kFloat, gl::GlEnum::kFalse, sizeof(LabelVertex),
                          reinterpret_cast<void*>(0));
    g.enableVertexAttribArray(1);
    g.vertexAttribPointer(1, 2, gl::GlEnum::kFloat, gl::GlEnum::kFalse, sizeof(LabelVertex),
                          reinterpret_cast<void*>(3 * sizeof(float)));
    textProgram_.use();
    textProgram_.setMat4("uMvp", pixels);
    textProgram_.setInt("uTex", 0);
    g.activeTexture(gl::GlEnum::kTexture0);
    g.bindTexture(gl::GlEnum::kTexture2D, labelTexture_);
    g.drawArrays(gl::GlEnum::kTriangles, 0, 6);
    g.bindTexture(gl::GlEnum::kTexture2D, 0);
  }

  // Icons: each drawn by the world's own code in a small view of its own.
  const OrganismDrawSpriteSupport sprites = renderer.organismSpriteSupport();
  const int tableCount = static_cast<int>(sizeof(kTables) / sizeof(kTables[0]));
  for (int t = 0; t < tableCount; ++t) {
    for (int i = 0; i < kTables[t].count; ++i) {
      const Icon icon = kTables[t].rows[i].icon;
      if (icon == Icon::Header) {
        continue;
      }
      const IconSetup setup = iconSetup(icon);
      const engine::core::gfx::OrbitCamera cam = iconCamera(setup.pitch);
      const Mat4 view = cam.viewMatrix();
      float eyeX = 0.0f;
      float eyeY = 0.0f;
      float eyeZ = 0.0f;
      cam.eyePosition(eyeX, eyeY, eyeZ);

      IconScene scene;
      buildIcon(icon, scene, eyeX, eyeY, eyeZ, 1.0f / setup.pxPerWorld, sprites);

      float k = setup.pxPerWorld;
      float ccx = 0.0f;
      float ccy = 0.0f;
      if (setup.framing == Framing::Fit) {
        float minX = std::numeric_limits<float>::max();
        float minY = std::numeric_limits<float>::max();
        float maxX = -std::numeric_limits<float>::max();
        float maxY = -std::numeric_limits<float>::max();
        auto grow = [&](float x, float y, float z, float pad) {
          float vx = 0.0f;
          float vy = 0.0f;
          viewXY(view, x, y, z, vx, vy);
          minX = std::min(minX, vx - pad);
          maxX = std::max(maxX, vx + pad);
          minY = std::min(minY, vy - pad);
          maxY = std::max(maxY, vy + pad);
        };
        for (const CellVertex& v : scene.cells) {
          grow(v.x, v.y, v.z, 0.0f);
        }
        for (const EnergonVertex& v : scene.lines) {
          grow(v.x, v.y, v.z, 0.0f);
        }
        for (const OrganismSpriteInstance& s : scene.sprites) {
          grow(s.draw.worldX, s.draw.worldY, s.draw.worldZ, s.draw.halfSizeWorld);
        }
        if (minX <= maxX) {
          const float spanX = std::max(maxX - minX, 1.0e-3f);
          const float spanY = std::max(maxY - minY, 1.0e-3f);
          // The geometry was built at pxPerWorld; the fit scales all of it uniformly (pixel-sized
          // parts such as sparks and stub widths with it), a faithful miniature.
          k = std::min(static_cast<float>(kIconW - 4) / spanX, static_cast<float>(kRowH - 4) / spanY);
          ccx = (minX + maxX) * 0.5f;
          ccy = (minY + maxY) * 0.5f;
        }
      }

      const float iconCx = contentX + tableX_[t] + static_cast<float>(kIconW) * 0.5f;
      const float iconCy = contentY + static_cast<float>(i * kRowH) + static_cast<float>(kRowH) * 0.5f;
      const Mat4 mvp = engine::core::gfx::mat4Multiply(
          iconScreenMatrix(iconCx, iconCy, k, ccx, ccy, viewportW, viewportH), view);

      // The world's order: energon lines, then cell geometry, then sprites.
      g.bindVertexArray(vao_);
      g.bindBuffer(gl::GlEnum::kArrayBuffer, vbo_);
      drawColoured(scene.lines, gl::GlEnum::kLines, mvp);
      drawCells(scene.cells, mvp);
      if (!scene.sprites.empty()) {
        renderer.drawOrganismSprites(scene.sprites, mvp, eyeX, eyeY, eyeZ);
      }
    }
  }

  g.bindVertexArray(0);
  g.enable(gl::GlEnum::kDepthTest);
}

}  // namespace evolab::game
