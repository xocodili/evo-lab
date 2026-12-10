#pragma once

#include "sim/Energon.hpp"

#include <cstdint>
#include <vector>

namespace evolab::game {

// One vertex of the energon line batch (drawn as GL lines with the energon shader).
struct EnergonVertex {
  float x, y, z;
  float r, g, b, a;
};

// The byte whose palette colour a string shows: the mean of its remaining bytes (Paul,
// 2026-12-10: display only). A split under the string-break rot rule exposes new end bytes but
// moves no byte's value, so a string's colour must not jump when it breaks. A string with no
// bytes left shows its first stored byte.
std::uint8_t energonStringMeanByte(const EnergonBlob& blob);

// Append one string as the world view draws it: on water, on dry land (greyed) or falling (a
// vertical streak). Used by the world renderer and by the HUD legend.
void appendEnergonString(std::vector<EnergonVertex>& verts, const EnergonBlob& blob);

}  // namespace evolab::game
