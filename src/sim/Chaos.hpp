#pragma once

#include "engine/core/random/Random.hpp"

#include <cstddef>
#include <cstdint>

namespace evolab {

// The world's entropy and chaos dial (Paul, 2026-11-23; D138, 2026-11-30: a per-world setting).
// One physics value per world, never a gene and never tuned: it sets both how much energy every
// passive conversion loses and how much chaos (jitter, misalignment, random variation) the world
// injects. It is the world's (BarrenWorld::entropyRate, set from SimConfig::entropyRate or the
// --entropy-rate flag), swept between worlds to see what entropy does to evolution; within one
// world it is one value. This is its default; every use reads the world's value.
inline constexpr float kEntropyRate = 0.03f;

// Energy: fraction of energy lost as entropy in each passive conversion (an axon hop).
inline constexpr float conversionLossRate(float entropyRate) { return entropyRate; }

// Chaos (DESIGN-NOTES §4.4). Jitter is ±chaosJitterRate multiplicative.
inline constexpr float chaosJitterRate(float entropyRate) { return entropyRate; }
// Heritable wallet-cap multipliers (± jitter at spawn / reproduction).
inline constexpr float kWalletCapFactorMin = 0.5f;
inline constexpr float kWalletCapFactorMax = 2.0f;
inline constexpr float kDefaultPeripheralStoreCapFactor = 1.0f;
inline constexpr float kDefaultHubStoreCapFactor = 1.0f;
inline constexpr float misalignmentRate(float entropyRate) { return entropyRate; }

inline constexpr float kTwoPi = 6.2831853f;
inline constexpr float kSpawnSurfaceYOffset = 0.12f;
inline constexpr float kNominalBoneLengthFactor = 1.05f;

inline constexpr std::uint64_t kChaosSaltStemCell = 0xC011C011ULL;
inline constexpr std::uint64_t kChaosSaltStarMouth = 0x0B17E011ULL;
inline constexpr std::uint64_t kChaosSaltActuator = 0xAC7A4710ULL;
inline constexpr std::uint64_t kChaosSaltCamper = 0x0BAA0701ULL;
inline constexpr std::uint64_t kChaosSaltHgtDock = 0x0670D00CULL;
inline constexpr std::uint64_t kChaosSaltParthenogenesis = 0x0A871E00ULL;
// Stream keys, not tunables (D11): the emission phase's own stream per organism; the shear pass's
// own stream per organism (D124), forked per axon by its id; the bite gene's own stream for one
// cell (forked by the cell's id).
inline constexpr std::uint64_t kChaosSaltEmission = 0xE3155105ULL;
inline constexpr std::uint64_t kChaosSaltShear = 0x5E4A2B0EULL;
inline constexpr std::uint64_t kChaosSaltBiteBytes = 0xB17EB17EULL;
// The strand pass's own stream per organism (poop, Paul 2026-12-14), forked per socket.
inline constexpr std::uint64_t kChaosSaltStrand = 0x57A4D000ULL;
inline constexpr float axonDockRate(float entropyRate) { return misalignmentRate(entropyRate); }

// The simulation's random generator is the engine's (engine::core::random).
using Rng = engine::core::random::Rng;

// A stream that depends only on (seed, salt): world construction and spawning. Per-tick
// randomness comes from BarrenWorld::random() instead.
Rng chaosSpawnRng(std::uint64_t seed, std::uint64_t salt);

// Multiplicative jitter in [1 - rate, 1 + rate], rate = chaosJitterRate(entropyRate).
float chaosJitterMultiplier(float entropyRate, Rng& rng);
float chaosJitterFloat(float baseline, float entropyRate, Rng& rng);
bool chaosBernoulli(float rate, Rng& rng);
// Uniform heading in [0, 2pi).
float chaosSpawnHeading(Rng& rng);
float chaosJitterHeading(float headingRadians, float entropyRate, Rng& rng);

std::uint32_t chaosInitialStorage(float entropyRate, Rng& rng);

float clampWalletCapFactor(float factor);

float nominalBoneLength(float cellSize);

}  // namespace evolab
