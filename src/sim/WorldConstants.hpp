#pragma once

#include <cstdint>

namespace evolab {

inline constexpr float kWorldCellSize = 1.2f;
inline constexpr float kTerrainHeightScale = 0.15f;
// The one simulation clock. Every period in the tank (sun, tide, rain quota, logs) and every
// "days of fuel" budget derives from this; there is no second day length anywhere.
inline constexpr std::uint32_t kTicksPerDay = 1800u;
// Tide: one full cycle every two days.
inline constexpr std::uint32_t kTicksPerTideCycle = 2u * kTicksPerDay;

}  // namespace evolab
