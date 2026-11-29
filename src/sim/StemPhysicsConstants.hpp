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

// --- Signal register and push rule v2 (D57, 2026-11-26, approved by Paul) ------------------
// Replaces the register v1 gates and the cord pump (pumpGain). Templates are written on the
// state-byte scale itself (0..kNeuronConfidenceMax), so no template scale is needed.
// Upkeep of the register: storage units per template per wired socket (a socket holding at least
// one outbound axon to a live cell) per tick, at the world entropy rate. For the gen-0 torpedo it
// is the old per-slot upkeep (a slot was one outbound neighbour per template).
inline constexpr float kRegisterSlotUpkeepPerTick = kEntropyRate;
// Gen-0 seeds (genome starting values; inherited and jittered thereafter, D57). A later seed
// optimisation is expected to replace them.
// One-template cells (mouth, perceptor, actuator; the placenta): "any pattern". A lone template
// always wins, so its pattern only matters once a copy error gives it a rival.
inline constexpr float kPushAnyPatternExpectedSeed = 3.5f;  // mid-scale, every input slot
inline constexpr float kPushAnyPatternWidthSeed = 7.0f;     // the whole byte range
// Mouth routing (Paul's example): to the computer's socket 0.67, to the perceptor's 0.17, to the
// actuator's 0.17.
inline constexpr float kPushMouthDriveToComputerSeed = 0.67f;
inline constexpr float kPushMouthDriveToPerceptorSeed = 0.17f;
inline constexpr float kPushMouthDriveToActuatorSeed = 0.17f;
// Perceptor and actuator: push any excess to the computer (its socket 1.0, every other 0).
inline constexpr float kPushPeripheralDriveToComputerSeed = 1.0f;
// Computer: two templates, the feed/starve mirror pair of v1 in spirit. Both expect the same own
// byte with the same width, so the own byte cancels and the winner is decided by the neighbours'
// bytes alone: "hungry" wins while the mean received byte is below the midpoint of the two
// neighbour values, (hungry + full) / 2.
inline constexpr float kPushComputerOwnExpectedSeed = 3.5f;     // mid-scale (cancels)
inline constexpr float kPushComputerHungryExpectedSeed = 1.0f;  // a neighbour sending low bytes
inline constexpr float kPushComputerFullExpectedSeed = 3.5f;    // a full neighbour after depression
inline constexpr float kPushComputerWidthSeed = 2.0f;
inline constexpr float kPushComputerHungryDriveSeed = 1.0f;  // to every neighbour socket
inline constexpr float kPushComputerFullDriveSeed = 0.0f;
// Placenta (not in the D57 seed list; a cell without a drive pushes nothing): seeded as a mini
// computer with the same pair (the computer's seeds above, on every socket), reading its bud cells
// through their return axons. No constant of its own.
// Every drive on a socket the gen-0 body leaves empty: 0, so gen-0 does not fruit.
inline constexpr float kPushEmptySocketDriveSeed = 0.0f;
// Socket types (D71, 2026-11-27, Paul), gen-0 seed: the computer's bud site is its socket 2, the
// perpendicular one, where the gen-0 cord leaves under the growth-room rule (2026-11-27 (a)).
// Every socket holding a bond is a junction and every other socket a vent. Seed only.
inline constexpr std::uint8_t kComputerBudSiteSocketSeed = 2;
// The placenta's gen-0 seed (Question 12 revisited, 2026-11-27 (e)): its "hungry" template drives
// every junction toward a cell it will build at the computer's hungry drive
// (kPushComputerHungryDriveSeed, 1.0); every other drive is kPushEmptySocketDriveSeed (0). No
// constant of its own.
// The flagellum (D74, gen-0 seed under D68, made up, for the seed search to replace): the gen-0
// actuator's templates drive its flagellum socket at this (authored in gen0KiteGenome's
// body-frame table). Chosen so the thrust matches the retired hand-built stroke: that stroke spent
// activation x kActuatorStrokeCostPerTick units (the actuator's bias seed 0.35: 0.7 a tick) at
// kActuatorTranslationEta (0.12) into thrust; the flagellum turns kFlagellumThrustEfficiency (0.02)
// of what it is driven into thrust, so the same push needs 0.7 x 0.12 / 0.02 = 4.2 units a tick,
// drive x kAxonChannelCapacity (64): 4.2 / 64 = 0.066. The gen-0 kite's two waste vents beside it
// (D107) take the same seed (no number of their own).
inline constexpr float kPushFlagellumDriveSeed = 0.066f;
// Per-cell state-byte fuel weight: the perceptor's is tilted towards its own fill (other cells
// keep kStemStateFuelWeightSeed).
inline constexpr float kStemStateFuelWeightSeedPerceptor = 0.8f;  // gen-0 seed, approved by Paul 2026-11-25

}  // namespace evolab
