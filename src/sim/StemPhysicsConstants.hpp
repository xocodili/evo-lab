#pragma once

// Physics-first baseline (2026-11-23): seeds and physical constants introduced by the generic
// stem-cell core (StemPhysics). Every value here is NEW and awaits Paul's approval. Genes are
// seeds only: evolution moves them (jittered at spawn and at every birth).

#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"

#include <cstdint>

namespace evolab {

// --- Value is energy -------------------------------------------------------------------------
// Mean sunfall byte value (uniform 0..255). Ingestion converts a field byte of value v into
// v * kEnergonUnitsPerByte / kSunfallMeanByteValue storage units, so the mean sunfall byte still
// yields kEnergonUnitsPerByte gross units (unchanged food economy on average).
inline constexpr float kSunfallMeanByteValue = 127.5f;
// Field value carried by one storage unit (the inverse exchange rate, used on release).
inline constexpr float kStorageUnitFieldValue =
    kSunfallMeanByteValue / static_cast<float>(kEnergonUnitsPerByte);

// --- Generic activation (one rule for every cell) -------------------------------------------
// activation = clamp01(bias + sum_in(w * x)), x = delivered byte centred to [-1, 1].
// Per-cell bias gene seeds for the gen-0 seed (authored starting point, then evolved).
inline constexpr float kActivationBiasSeedPerceptor = 0.9f;  // scan probability ~ today's 0.94
inline constexpr float kActivationBiasSeedMouth = 1.0f;      // bite whenever food is in contact
inline constexpr float kActivationBiasSeedActuator = 0.35f;  // = old kActuatorBaselineCrawlDrive
inline constexpr float kActivationBiasSeedOther = 0.5f;
// Additive jitter applied to signed genes (multiplicative jitter cannot move a zero seed).
inline constexpr float kSignedGeneJitter = kEntropyRate;

// --- Believe weight: three-factor Hebbian (ABCD family) --------------------------------------
// dw = eta * m * e;  e = trace of (A*pre*post + B*pre + C*post + D);  m = tanh(dE / scale).
inline constexpr float kBelieveWeightSeed = 0.0f;  // gen-0 starts with no learned coupling
inline constexpr float kBelieveLearnRateSeed = 0.01f;
inline constexpr float kRuleASeed = 1.0f;  // pure three-factor Hebbian at gen 0
inline constexpr float kRuleBSeed = 0.0f;
inline constexpr float kRuleCSeed = 0.0f;
inline constexpr float kRuleDSeed = 0.0f;
// Eligibility window (ticks): trace decay and the window over which a cell compares its own
// energy against its recent mean (the modulator).
inline constexpr float kEligibilityTicksSeed = 32.0f;
// Forgetting: learned weights relax to their gene value with this time constant (ticks).
inline constexpr float kForgetTicksSeed = static_cast<float>(kTicksPerDay);
// Energy cost of plasticity: storage units per unit of |dw| (stochastically rounded).
inline constexpr float kLearnCostUnitsPerWeight = 16.0f;

// --- Feed weight: activity-dependent bandwidth ------------------------------------------------
// Fraction of kAxonChannelCapacity the axon can carry. Tracks its own utilisation (use it or
// lose it) and relaxes to the gene value with the forgetting time constant.
inline constexpr float kFeedWeightSeed = 0.33f;  // = old developmental trustFeed baseline
inline constexpr float kFeedLearnRateSeed = 0.05f;

}  // namespace evolab
