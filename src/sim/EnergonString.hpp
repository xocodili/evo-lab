#pragma once

#include "sim/Energon.hpp"

namespace evolab {

// Byte 0 sits at the tail end; byte (remaining-1) at the head end of the segment.

// (The time-to-live clock, its origin-based scales and its wet/dry split were removed 2026-11-29
// and 2026-11-30, D108, D139: the rot is the only decay, the same for every free string.)

void energonBlobInitPoint(EnergonBlob& blob);
void energonBlobLayoutSegment(EnergonBlob& blob, float cellSize, float headingRadians);
void energonBlobSyncCenter(EnergonBlob& blob);

void energonTranslateBlob(EnergonBlob& blob, float dx, float dz);

float energonAnchorWorldX(const EnergonBlob& blob, float anchorT);

float energonAnchorWorldZ(const EnergonBlob& blob, float anchorT);

std::uint8_t energonByteAt(const EnergonBlob& blob, int index);
std::uint64_t energonPackBytes(const EnergonBlob& blob, int startIndex, int count);
std::uint64_t energonPackRawBytes(const std::uint8_t* bytes, int count);

EnergonBlob makeCornucopiaBlob(float x, float z, std::uint8_t byte = 0x42);

// A wet feed string (origin Feed: food a harness places) at (x,z); default fill is one chomp
// quantum (32 B).
EnergonBlob makeWetFeedBlob(float x, float z, int byteCount = kChompFieldBytes,
                            std::uint8_t fillByte = 0);

// Squared distance from point to segment; tOut is projection in [0, 1] tail→head.
float energonPointSegmentDistanceSq(float px, float pz, const EnergonBlob& blob, float& tOut);

int energonByteIndexAtProjection(const EnergonBlob& blob, float t);

void energonCopyBytesFromBlob(const EnergonBlob& blob, int startIndex, std::uint8_t* dest,
                              int count);
void energonCopyBytesToBlob(EnergonBlob& blob, int startIndex, const std::uint8_t* src, int count);
void energonBlobAssignBytes(EnergonBlob& blob, const std::uint8_t* src, int count);
void energonBlobAssignLegacyPack(EnergonBlob& blob, std::uint64_t packed, int count);

void energonShrinkTailGeometry(EnergonBlob& blob);
void energonShrinkHeadGeometry(EnergonBlob& blob);
// PROBE (no splits): an interior byte removed (remaining already decremented): both ends move in.
void energonShrinkAboutCentre(EnergonBlob& blob);

}  // namespace evolab
