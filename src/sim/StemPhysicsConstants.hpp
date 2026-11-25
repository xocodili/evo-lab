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

// --- Budding (reproduction v1) -------------------------------------------------------------
// Gen-0 seed of the cord pump gain: pump effort = clamp01(pumpGain * hub fill fraction).
// Approved by Paul 2026-11-25.
inline constexpr float kPumpGainSeed = 1.0f;

// --- Signal register and energy gates v1 (2026-11-25) -------------------------------------
// Template scale: gate templates are written on a 0..255 byte scale; the received state byte
// (0..kNeuronConfidenceMax) is read on it as byte * kGateByteScale / kNeuronConfidenceMax.
// A unit, not a dial: it only lets the approved seeds below be stated on the byte scale.
inline constexpr float kGateByteScale = 255.0f;
// Upkeep of the register: storage units per slot per template per tick (world entropy rate).
inline constexpr float kGateSlotUpkeepPerTick = kEntropyRate;
// Gen-0 seeds (genome starting values; inherited and jittered thereafter).
// Mouth: one template, mostly open (it must keep draining to keep biting).
inline constexpr float kGateMouthPreferredSeed = 128.0f;  // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGateMouthWidthSeed = 64.0f;       // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGateMouthSignSeed = 1.0f;         // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGateMouthBiasSeed = 2.0f;         // gen-0 seed, approved by Paul 2026-11-25
// Computer: two templates. Feed (open for a low = hungry neighbour) and its mirror, starve
// (closed for a high = full neighbour); the widths overlap so mid-range is a graded blend.
inline constexpr float kGateComputerFeedPreferredSeed = 32.0f;     // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGateComputerFeedWidthSeed = 64.0f;         // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGateComputerFeedSignSeed = 1.0f;           // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGateComputerFeedBiasSeed = 0.0f;           // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGateComputerStarvePreferredSeed = 224.0f;  // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGateComputerStarveWidthSeed = 64.0f;       // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGateComputerStarveSignSeed = -1.0f;        // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGateComputerStarveBiasSeed = 0.0f;         // gen-0 seed, approved by Paul 2026-11-25
// Perceptor: one template, feeds hungry neighbours.
inline constexpr float kGatePerceptorPreferredSeed = 32.0f;  // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGatePerceptorWidthSeed = 64.0f;      // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGatePerceptorSignSeed = 1.0f;        // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGatePerceptorBiasSeed = 0.0f;        // gen-0 seed, approved by Paul 2026-11-25
// Actuator: one template, slower and more reluctant to pass energy on.
inline constexpr float kGateActuatorPreferredSeed = 32.0f;  // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGateActuatorWidthSeed = 96.0f;      // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGateActuatorSignSeed = 1.0f;        // gen-0 seed, approved by Paul 2026-11-25
inline constexpr float kGateActuatorBiasSeed = -0.5f;       // gen-0 seed, approved by Paul 2026-11-25
// Per-cell state-byte fuel weight: the perceptor's is tilted towards its own fill (other cells
// keep kStemStateFuelWeightSeed).
inline constexpr float kStemStateFuelWeightSeedPerceptor = 0.8f;  // gen-0 seed, approved by Paul 2026-11-25

}  // namespace evolab
