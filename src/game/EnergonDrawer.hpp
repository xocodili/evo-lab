#pragma once

#include "game/OrganismDrawer.hpp"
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

// Append one string as the world view draws it: on water, on dry land (greyed) or not yet
// grounded (a vertical streak). Used by the world renderer and by the HUD legend.
void appendEnergonString(std::vector<EnergonVertex>& verts, const EnergonBlob& blob);
// A poem object (a long object: its bytes in the field's store, EnergonBlob::longBytes) as a filled
// disc at its centre (Paul 2026-12-14, display only): its current radius (diskRadius, at least one
// byte pitch so it stays visible), coloured by the palette at the mean value of the bytes it holds
// now (summed value / remaining: a whole poem glows hot, a bitten or rotted one cools); greyed on
// dry land as a string is. Triangles for the cell shader.
inline constexpr int kPoemDiscSegments = 24;
void appendPoemDisc(std::vector<CellVertex>& verts, const EnergonBlob& blob, std::uint64_t value);

// A sea vent's map marker (display only, Paul 2026-12-13): a small volcano, a four-sided cone of
// `radius` and `height` standing on (x, yBase, z), dark at its foot and red at its tip. Triangles
// for the cell shader. Used by the world renderer and by the HUD legend.
inline constexpr float kVentIconRadius = 0.45f;
inline constexpr float kVentIconHeight = 0.9f;
void appendVentIcon(std::vector<CellVertex>& verts, float x, float yBase, float z,
                    float radius = kVentIconRadius, float height = kVentIconHeight);

}  // namespace evolab::game
