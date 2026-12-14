#pragma once

#include "game/OrganismDrawer.hpp"
#include "sim/Energon.hpp"

#include <cstdint>
#include <vector>

namespace evolab::game {

// One coloured vertex of a line batch (the energon shader). The legend's chrome uses it; blobs
// are discs (appendEnergonDisc).
struct EnergonVertex {
  float x, y, z;
  float r, g, b, a;
};

// A blob as the world view draws it (Paul 2026-12-14, one energon model; display only): a filled
// disc at its centre of its current radius (at least one byte pitch, so a small blob stays
// visible), coloured by the palette at the mean byte it holds now (energonMeanByte: a rich blob
// glows hot, a bitten or rotted one cools); greyed and faded on dry land. Triangles for the cell
// shader. Used by the world renderer and by the HUD legend. An attached poop also gets its strand:
// a thin pale line from its socket point to its rim (when the rim is off the socket point).
inline constexpr int kEnergonDiscSegments = 24;
void appendEnergonDisc(std::vector<CellVertex>& verts, const EnergonBlob& blob);

// A sea vent's map marker (display only, Paul 2026-12-13): a small volcano, a four-sided cone of
// `radius` and `height` standing on (x, yBase, z), dark at its foot and red at its tip. Triangles
// for the cell shader. Used by the world renderer and by the HUD legend.
inline constexpr float kVentIconRadius = 0.45f;
inline constexpr float kVentIconHeight = 0.9f;
void appendVentIcon(std::vector<CellVertex>& verts, float x, float yBase, float z,
                    float radius = kVentIconRadius, float height = kVentIconHeight);

}  // namespace evolab::game
