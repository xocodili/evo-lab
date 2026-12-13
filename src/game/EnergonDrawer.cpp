#include "game/EnergonDrawer.hpp"

#include "sim/CellConstants.hpp"
#include "sim/EnergonInformation.hpp"
#include "sim/EnergonString.hpp"

#include <algorithm>
#include <cmath>

namespace evolab::game {

namespace {

void pushEnergonVertex(std::vector<EnergonVertex>& out, float x, float y, float z, float r, float g,
                       float b, float a) {
  out.push_back({x, y, z, r, g, b, a});
}

void appendFoodGroundPatch(std::vector<EnergonVertex>& verts, float x, float y, float z,
                              float arm, float pillar, float r, float g, float b, float alpha) {
  pushEnergonVertex(verts, x - arm, y, z, r, g, b, alpha);
  pushEnergonVertex(verts, x + arm, y, z, r, g, b, alpha * 0.85f);
  pushEnergonVertex(verts, x, y, z - arm, r, g, b, alpha);
  pushEnergonVertex(verts, x, y, z + arm, r, g, b, alpha * 0.85f);
  pushEnergonVertex(verts, x, y, z, r, g, b, alpha);
  pushEnergonVertex(verts, x, y + pillar, z, r * 1.08f, g * 1.05f, b * 0.95f, alpha * 0.55f);
}

}  // namespace

std::uint8_t energonStringMeanByte(const EnergonBlob& blob) {
  if (blob.remaining == 0) {
    return blob.bytes[0];
  }
  std::uint32_t sum = 0;
  for (int i = 0; i < blob.remaining; ++i) {
    sum += evolab::energonByteAt(blob, i);
  }
  // Rounded to the nearest byte.
  return static_cast<std::uint8_t>((sum + blob.remaining / 2u) / blob.remaining);
}

void appendEnergonString(std::vector<EnergonVertex>& verts, const EnergonBlob& blob) {
  const float sizeScale =
      static_cast<float>(blob.initialBytes) * evolab::kEnergonRenderSizeScale;
  const float byteNorm = sizeScale / static_cast<float>(evolab::kEnergonMaxBytesPerBlob);
  // Source food (a vent's string, or food a harness laid) draws with a ground patch and a taller
  // pillar than what bodies put in the water (pellets, signals).
  const bool isSourceFood = blob.origin == evolab::EnergonOrigin::Vent ||
                            blob.origin == evolab::EnergonOrigin::Feed;

  // Colour is worth only (Paul, 2026-11-29: energon is energon): no tint by origin. The whole
  // string shows its mean byte's palette colour (both ends and the centre).
  float mr = 0.0f;
  float mg = 0.0f;
  float mb = 0.0f;
  evolab::energonPaletteRgb(energonStringMeanByte(blob), mr, mg, mb);

  float r = mr;
  float g = mg;
  float b = mb;

  float alpha = 1.0f;  // (faded by the retired time-to-live clock until 2026-11-30, D139)
  if (blob.grounded && !blob.onWet) {
    const float grey = 0.35f + 0.15f * byteNorm;
    r = grey * 0.6f + r * 0.4f;
    g = grey * 0.6f + g * 0.4f;
    b = grey * 0.6f + b * 0.4f;
    alpha *= 0.65f;
  } else if (blob.onWet) {
    r += 0.08f * byteNorm;
    g += 0.06f * byteNorm;
    alpha = std::min(1.0f, alpha + 0.15f);
    if (isSourceFood && blob.grounded) {
      alpha = std::max(0.45f, alpha);
    }
  }

  if (!blob.grounded) {
    const float streak = isSourceFood ? (2.0f + sizeScale * 3.0f) : (1.4f + sizeScale * 2.6f);
    pushEnergonVertex(verts, blob.x, blob.y, blob.z, r, g, b, alpha);
    pushEnergonVertex(verts, blob.x, blob.y - streak, blob.z, mr * 0.7f, mg * 0.7f, mb * 0.6f,
                      0.0f);
    const float w = 0.08f + byteNorm * 0.12f;
    pushEnergonVertex(verts, blob.x + w, blob.y, blob.z, mr, mg, mb, alpha * 0.85f);
    pushEnergonVertex(verts, blob.x + w, blob.y - streak, blob.z, mr * 0.7f, mg * 0.7f, mb * 0.6f,
                      0.0f);
  } else {
    const float pillar =
        isSourceFood ? (1.15f + sizeScale * 0.95f) : (0.35f + sizeScale * 0.55f);
    const bool hasSegment =
        blob.remaining > 1 &&
        (std::abs(blob.headX - blob.tailX) > 1.0e-3f || std::abs(blob.headZ - blob.tailZ) > 1.0e-3f);
    if (isSourceFood && blob.onWet && !hasSegment) {
      const float arm = 0.35f + byteNorm * 0.55f;
      appendFoodGroundPatch(verts, blob.x, blob.y, blob.z, arm, pillar, r, g, b, alpha);
    } else if (isSourceFood && blob.onWet && hasSegment) {
      pushEnergonVertex(verts, blob.tailX, blob.y, blob.tailZ, mr, mg, mb, alpha);
      pushEnergonVertex(verts, blob.headX, blob.y, blob.headZ, mr, mg, mb, alpha * 0.9f);
      const float arm = 0.28f + byteNorm * 0.4f;
      appendFoodGroundPatch(verts, blob.x, blob.y, blob.z, arm, pillar * 0.65f, r, g, b,
                               alpha * 0.85f);
    } else if (hasSegment) {
      pushEnergonVertex(verts, blob.tailX, blob.y, blob.tailZ, mr, mg, mb, alpha);
      pushEnergonVertex(verts, blob.headX, blob.y, blob.headZ, mr, mg, mb, alpha * 0.85f);
      pushEnergonVertex(verts, blob.x, blob.y, blob.z, r, g, b, alpha * 0.9f);
      pushEnergonVertex(verts, blob.x, blob.y + pillar * 0.5f, blob.z, r, g, b, alpha * 0.25f);
    } else {
      pushEnergonVertex(verts, blob.x, blob.y, blob.z, r, g, b, alpha);
      pushEnergonVertex(verts, blob.x, blob.y + pillar, blob.z, mr, mg, mb, alpha * 0.35f);
      const float w = 0.05f + byteNorm * 0.1f;
      pushEnergonVertex(verts, blob.x + w, blob.y, blob.z, r, g, b, alpha * 0.9f);
      pushEnergonVertex(verts, blob.x + w, blob.y + pillar * 0.7f, blob.z, r, g, b, alpha * 0.2f);
    }
  }
}

void appendVentIcon(std::vector<CellVertex>& verts, float x, float yBase, float z, float radius,
                    float height) {
  constexpr float kFootR = 0.22f, kFootG = 0.18f, kFootB = 0.16f;  // dark rock
  constexpr float kTipR = 0.95f, kTipG = 0.32f, kTipB = 0.10f;     // glowing tip
  const float cx[4] = {x - radius, x, x + radius, x};
  const float cz[4] = {z, z - radius, z, z + radius};
  for (int i = 0; i < 4; ++i) {
    const int j = (i + 1) % 4;
    verts.push_back({cx[i], yBase, cz[i], kFootR, kFootG, kFootB, 1.0f, 0.0f, 0.0f});
    verts.push_back({cx[j], yBase, cz[j], kFootR, kFootG, kFootB, 1.0f, 0.0f, 0.0f});
    verts.push_back({x, yBase + height, z, kTipR, kTipG, kTipB, 1.0f, 0.0f, 0.0f});
  }
}

}  // namespace evolab::game
