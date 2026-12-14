#pragma once

#include "sim/Energon.hpp"

#include <cstdint>

namespace evolab {

// A blob is a ball of its bytes, touched as the disk of its radius about its centre (Energon.hpp).

// Squared distance from a point to the blob's rim (0 inside the disk).
float energonRimDistanceSq(float px, float pz, const EnergonBlob& blob);

// The blob's point nearest (px, pz): on the rim, or the point itself inside the disk.
void energonNearestPoint(float px, float pz, const EnergonBlob& blob, float& nx, float& nz);

// The mean of a blob's bytes, rounded (its colour in the viewer; 0 for an empty blob).
std::uint8_t energonMeanByte(const EnergonBlob& blob);

// The benchmark / oracle cornucopia (infinite bytes, no rot): kEnergonMaxBytesPerBlob bytes of
// `byte` (kEnergonPaletteMate for 0) at (x, z).
EnergonBlob makeCornucopiaBlob(float x, float z, std::uint8_t byte = 0x42);

// A wet feed blob (origin Feed: food a harness places) at (x, z); default fill is one chomp
// quantum (32 B).
EnergonBlob makeWetFeedBlob(float x, float z, int byteCount = kChompFieldBytes,
                            std::uint8_t fillByte = 0);

}  // namespace evolab
