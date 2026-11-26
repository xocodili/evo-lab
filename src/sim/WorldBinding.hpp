#pragma once

#include "sim/CellConstants.hpp"

#include <cstddef>
#include <cstdint>

namespace evolab {

// World physics for stem-tile assembly (Wang-tile analogue). Same for every organism.
// Genetics supplies locus order + bind records; the world supplies socket geometry.

// Eight bind sockets per cell, evenly spaced (2026-11-26, approved by Paul): clock positions and
// corners, socket k at k x 45 degrees from the body frame. Six touching discs is the 2D packing
// limit; the extra two are there to see whether the world finds a use for them. A torpedo
// chain's front and back bones sit on sockets 0 and 4 (0 and 180 degrees). The legacy Y-star arms
// (120 degrees apart, kCamperArmSeparationRad) no longer land on sockets.
inline constexpr std::size_t kWorldHubSocketCount = 8u;
inline constexpr float kWorldHubSocketSeparationRad =
    kTwoPi / static_cast<float>(kWorldHubSocketCount);
inline constexpr int kStemBindCooperativeStrength = 2;
inline constexpr float kStemBindAssemblyEpsilonFactor = 0.01f;
inline constexpr std::uint8_t kStemGlueLabel = 1u;

inline constexpr float kStemBindRateDefault = kAxonDockRate;
inline constexpr std::uint32_t kStemBindCostBytesDefault = kHgtInsertionCostBytes;

float hubSocketAngleRad(float organismHeading, std::uint8_t slotIndex);

}  // namespace evolab
