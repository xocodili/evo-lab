#pragma once

#include <cstdint>

namespace evolab {

inline constexpr float kWorldCellSize = 1.2f;
inline constexpr float kTerrainHeightScale = 0.15f;
// The one simulation clock. Every period in the tank (sun, tide, logs) and every
// "days of fuel" budget derives from this; there is no second day length anywhere.
inline constexpr std::uint32_t kTicksPerDay = 1800u;
// Tide: one full cycle every two days.
inline constexpr std::uint32_t kTicksPerTideCycle = 2u * kTicksPerDay;
// Food's half-life (food-economy-v1 step 1; Paul, 2026-12-12): every free, grounded energon
// string, whatever made it, decays first-order with this half-life at the default entropy rate.
// The rate stays on the entropy dial: food rot a tick = world.entropyRate() x kFoodRotShare
// (kFoodRotShare = ln 2 / (kFoodHalfLifeDays x kTicksPerDay x kEntropyRate), in
// EnergonInformation.hpp).
inline constexpr float kFoodHalfLifeDays = 1.0f;

// D242 (Paul, 2026-12-13; food-economy-v2): rot is byte deletion. Dry energon (grounded, not on
// water) loses its bytes faster: its byte count halves in this many hours at the default entropy
// rate (it stays on the dial, as kFoodHalfLifeDays does). Probe sweep 1 / 3 / 6 h, seed 42: 1 h cut
// dry-land food 96% (206k to 9k bytes) for 7% of the wet (dryrot agent, 2026-12-13).
inline constexpr float kFoodDryHalfLifeHours = 1.0f;

// The seed of the world's supply dial (D141, D243; one dial, Paul 2026-12-13): the sea vents' total
// flux, in field value units a tick (a byte's value is its energy), constant day and night and
// shared equally among the open vents (EnergonField::spawnVents). 408,000 / pi, about 129,870 a
// tick: about 10x the founders' measured spend (60 founders spend about 1,000-1,200 energy units a
// tick against 917 a tick at a tenth of this flux; the ~10% trophic-transfer rule of thumb, from
// memory, to verify). pi is written as the float the simulation uses for it (0.5f x kTwoPi,
// Chaos.hpp; Energon.cpp asserts the two agree). Per world: --supply sets it; the clean rooms run
// at 0 (D19).
inline constexpr float kSupplySeed = 408000.0f / 3.14159274f;

}  // namespace evolab
