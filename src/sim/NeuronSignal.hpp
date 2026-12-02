#pragma once

#include "sim/CellConstants.hpp"
#include "sim/NeuralAxon.hpp"

#include <cstdint>

namespace evolab {

// Signal levels (D60/D69, 2026-11-28): every cell secretes its own state as one of 64 levels,
// 6 bits of a byte (0..63), below the 0xA0 tag space, on the same alphabet for every cell. (The
// 8-level scale before it, 0..kNeuronConfidenceMax = 7, survives only as the scale the gen-0
// register seeds in StemPhysicsConstants.hpp are written on; Genome.cpp carries them over.)
inline constexpr unsigned kSignalLevelBits = 6u;
inline constexpr std::uint8_t kSignalLevelMax = static_cast<std::uint8_t>((1u << kSignalLevelBits) - 1u);
static_assert(kSignalLevelMax < kSignalTagReservedMin, "signal levels sit below the tag space");

inline bool isNeuronConfidenceByte(std::uint8_t byte) {
  return byte <= kSignalLevelMax;
}

inline float confidenceToUnit(std::uint8_t confidence) {
  return static_cast<float>(confidence) / static_cast<float>(kSignalLevelMax);
}

// Bits a level change flips: popcount(old XOR new) over the 6 bits (D62/D69, the price of change).
int signalBitsFlipped(std::uint8_t before, std::uint8_t after);

// Signal entropy (D165 follow-up, Paul 2026-12-02; replaces D60's +-1 level loss on arrival):
// when a cell's signal changes from `before` to `intended`, each bit that flips has its own
// independent chance at the world's entropy rate of a fault, and a faulted bit fails to flip
// (keeps its old value). Bits that do not change never fault. One draw per flipping bit, in bit
// order. The cell still pays the flip's price (D69) for every bit it tried to flip.
std::uint8_t flipWithFaults(std::uint8_t before, std::uint8_t intended, float entropyRate,
                            Rng& rng);
// A level's +-1 jitter at a given event rate (D60's old signal loss, now only a valve's copy,
// D116): with probability `rate` the level moves one level, down or up with equal chance; a step
// past 0 or 63 reflects. One draw.
std::uint8_t jitterLevel(std::uint8_t level, float rate, Rng& rng);

// Photoreceptor ambient light: 0 = night, kSignalLevelMax = full sun.
std::uint8_t diurnalLightConfidence(float sunIntensity);

// Send one byte along an axon: it is delivered exactly (lastReceived.byte == the byte sent; the
// signal faults of D165 act on the cell's emitted byte, before this). The light going out of a
// dead cell (D66) and tests write through it.
void writeAxonConfidence(NeuralAxon& axon, std::uint8_t confidence, std::uint64_t simTick);

}  // namespace evolab
