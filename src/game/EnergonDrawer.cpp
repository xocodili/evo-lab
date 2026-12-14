#include "game/EnergonDrawer.hpp"

#include "sim/CellConstants.hpp"
#include "sim/EnergonInformation.hpp"
#include "sim/EnergonBlob.hpp"

#include <algorithm>
#include <cmath>

namespace evolab::game {

void appendEnergonDisc(std::vector<CellVertex>& verts, const EnergonBlob& blob) {
  if (blob.empty()) {
    return;
  }
  float r = 0.0f;
  float g = 0.0f;
  float b = 0.0f;
  evolab::energonPaletteRgb(evolab::energonMeanByte(blob), r, g, b);
  float alpha = 0.85f;
  if (blob.grounded && !blob.onWet) {  // dry: greyed and faded
    const float grey = 0.35f;
    r = grey * 0.6f + r * 0.4f;
    g = grey * 0.6f + g * 0.4f;
    b = grey * 0.6f + b * 0.4f;
    alpha = 0.65f;
  }
  // At least one byte pitch so a small blob still shows.
  const float pitch = evolab::kWorldCellSize * evolab::kEnergonSegmentUnitFactor;
  const float radius = std::max(blob.radius, pitch);
  const float y = blob.y;
  for (int i = 0; i < kEnergonDiscSegments; ++i) {
    const float a0 = 6.2831853f * static_cast<float>(i) / static_cast<float>(kEnergonDiscSegments);
    const float a1 =
        6.2831853f * static_cast<float>(i + 1) / static_cast<float>(kEnergonDiscSegments);
    verts.push_back({blob.x, y, blob.z, r, g, b, alpha, 0.0f, 0.0f});
    verts.push_back({blob.x + radius * std::cos(a0), y, blob.z + radius * std::sin(a0), r * 0.8f,
                     g * 0.8f, b * 0.8f, alpha, 0.0f, 0.0f});
    verts.push_back({blob.x + radius * std::cos(a1), y, blob.z + radius * std::sin(a1), r * 0.8f,
                     g * 0.8f, b * 0.8f, alpha, 0.0f, 0.0f});
  }
  // An attached poop (Paul 2026-12-14): its strand, a thin pale line from the socket point
  // (two triangles in the same batch; half-width an eighth of a byte pitch, display only). The
  // tether keeps the rim at the socket point after every tick, so a line to the rim would have no
  // length when drawn: it runs to the centre instead, marking the poop attached and its socket.
  if (blob.attached()) {
    const float dx = blob.x - blob.strandX;
    const float dz = blob.z - blob.strandZ;
    const float d = std::sqrt(dx * dx + dz * dz);
    if (d > 1.0e-6f) {
      const float ux = dx / d;
      const float uz = dz / d;
      const float ex = blob.x;
      const float ez = blob.z;
      const float w = 0.125f * pitch;  // half-width
      const float px = -uz * w;
      const float pz = ux * w;
      constexpr float kS = 0.85f;  // mucus: pale
      const CellVertex a0{blob.strandX + px, y, blob.strandZ + pz, kS, kS, kS * 0.8f, alpha, 0.0f, 0.0f};
      const CellVertex a1{blob.strandX - px, y, blob.strandZ - pz, kS, kS, kS * 0.8f, alpha, 0.0f, 0.0f};
      const CellVertex b0{ex + px, y, ez + pz, kS, kS, kS * 0.8f, alpha, 0.0f, 0.0f};
      const CellVertex b1{ex - px, y, ez - pz, kS, kS, kS * 0.8f, alpha, 0.0f, 0.0f};
      verts.push_back(a0);
      verts.push_back(a1);
      verts.push_back(b0);
      verts.push_back(a1);
      verts.push_back(b1);
      verts.push_back(b0);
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
