#pragma once

#include "sim/Energon.hpp"
#include "sim/Chaos.hpp"

#include <cstdint>
#include <random>

namespace evolab {

// 256-slot palette: cool (low ordinal) → warm (high ordinal) = low → high information value.
inline constexpr int kEnergonEntropyDecayStep = 1;
// Max palette steps cooled per axon hop when eta → 0 (thermal dissipation along the wire).
inline constexpr int kEnergonHopCoolSpan = 32;

// Information-as-energy mass for one palette byte in [0, 1].
float energonInformationValue(std::uint8_t byte);
float energonBlobInformationMass(const EnergonBlob& blob);

// Cool→warm rainbow RGB in [0, 1] (violet/blue at 0, red/orange at 255).
void energonPaletteRgb(std::uint8_t byte, float& r, float& g, float& b);

// Entropy: step byte down the palette (toward cool / disorder).
std::uint8_t energonDecayByte(std::uint8_t byte, int steps = kEnergonEntropyDecayStep);

// Axon hop basal cost: transmitted bytes cool by (1 − η) of kEnergonHopCoolSpan.
std::uint8_t energonHopCoolByte(std::uint8_t byte, float eta);

// The cornucopia's default byte (makeCornucopiaBlob). (The legacy cloaca's Distress and Baseline
// tiers were removed with the origin-based decay rates, D108, 2026-11-29.)
inline constexpr std::uint8_t kEnergonPaletteMate = 240u;

std::uint8_t energonRandomSunfallByte(Rng& rng);

void energonSetByteAt(EnergonBlob& blob, int index, std::uint8_t value);
// Cool every byte of the string by `steps` (a byte stops at 0). A byte that reaches 0 no longer
// exists (D108): the string is not compacted here; the field splits it there
// (EnergonField::splitAtDeadBytes).
void energonEntropyDecayBlob(EnergonBlob& blob, int steps);

}  // namespace evolab
