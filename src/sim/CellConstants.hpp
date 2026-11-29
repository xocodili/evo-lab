#pragma once

#include "sim/Chaos.hpp"
#include "sim/WorldConstants.hpp"

#include <cstdint>

namespace evolab {

// Basal metabolism burns 1 storage byte per sim tick.
inline constexpr std::uint32_t kStemCellBasalCostPerTick = 1;
// One stem cell's basal for one day (kTicksPerDay ticks).
inline constexpr std::uint32_t kStemCellBasalBytesPerDay = kTicksPerDay * kStemCellBasalCostPerTick;
// Fuel reserve unit: 48 stem-cell days = 86,400 B, about 3 days of a gen-0 camper's fixed upkeep
// (4 cells + 12 axons at 1 B/tick each = 16 B/tick).
inline constexpr std::uint32_t kStemCellReserveUnitBytes = 48u * kStemCellBasalBytesPerDay;
// Four reserve units (~12 camper days): the hub's (and an undifferentiated stem cell's) store.
inline constexpr std::uint32_t kStemCellStorageMaxBytes = kStemCellReserveUnitBytes * 4u;
// Ticks a neuron may run basal-arrears before death (conveyance/refill happens same frame after viability).
inline constexpr std::uint32_t kNeuronBasalGraceTicks = 8u;
// Field energon string capacity: the world's string cap equals one axon channel
// (kAxonChannelCapacity), approved by Paul 2026-11-29 (was 32, the sunfall quantum and the mouth's
// chomp width, which stay kChompFieldBytes).
inline constexpr int kEnergonMaxBytesPerBlob = 64;
inline constexpr float kEnergonSegmentUnitFactor = 0.22f;
// Visual-only scale for blob pillars/streaks (field quanta are 32 B; render stays readable).
inline constexpr float kEnergonRenderSizeScale = 0.5f;

// Mouth: each field byte in a wet energon string yields this many energon units before bite tax.
// Feedbag equilibrium: 9 gross − 1 mastication tax = 8 net B/field-byte (matches crawl ceiling).
inline constexpr std::uint32_t kEnergonUnitsPerByte = 9u;
// Mastication tax — paid per field byte when food is present.
inline constexpr std::uint32_t kBiteCost = 1u;
inline constexpr std::uint32_t kBiteNetYieldBytes = kEnergonUnitsPerByte - kBiteCost;
// Empty-string contact: same tax, paid from organism body storage.
inline constexpr std::uint32_t kMouthLocalStoreMaxBytes = 32u;
inline constexpr std::uint32_t kNeuronStoreMaxBytes = kMouthLocalStoreMaxBytes;
// Bigmouth: one chomp reads up to 32 field bytes (256-bit consumer).
inline constexpr std::uint32_t kChompFieldBytes = kMouthLocalStoreMaxBytes;
inline constexpr std::uint32_t kChompMasticationCost = kBiteCost * kChompFieldBytes;
inline constexpr std::uint32_t kChompGrossYieldBytes = kChompFieldBytes * kEnergonUnitsPerByte;
// Empty-string contact: one mastication tax (no field bytes consumed — not a full chomp).
inline constexpr std::uint32_t kEmptyStringMasticationCost = kBiteCost;
// Mouth wallet kept local for basal + chew; remainder conveyed downstream each tick.
inline constexpr std::uint32_t kMouthConveyReserveBytes = kChompFieldBytes;
// Universal axon analog byte (all neuron types): 0–7 on the believe channel.
// Semantics depend on source neuron — see NeuronSignal.hpp.
inline constexpr std::uint8_t kNeuronConfidenceMax = 7u;
inline constexpr std::uint8_t kNeuronConfidenceNeutral = 4u;
// CAMP horror-crawl baseline when hungry and mouth is not signaling satiation.
inline constexpr float kActuatorBaselineCrawlDrive = 0.35f;
// CAMP camper skeleton: legacy Y-star hub arms (dual-computer tests); gen-0 uses torpedo chain.
inline constexpr float kCamperArmSeparationRad = 2.094395102f;
inline constexpr float kCampTorpedoForwardSegmentOffset = 0.0f;
inline constexpr float kCampPerceptorBindAngle = 0.0f;
inline constexpr float kCampActuatorBindAngle = -kCamperArmSeparationRad;
inline constexpr float kCampMouthBindAngle = kCamperArmSeparationRad;
// Axon-bundle musculature: believe-traffic tension → local yaw delta on each bone.
inline constexpr float kAxonBundleMaxFlexRad = 0.38f;
inline constexpr float kAxonBundleFlexGain = 0.34f;
inline constexpr float kAxonBundleFlexStiffness = 0.82f;

inline constexpr float kBodyLinearDrag = 0.12f;
// Distal chain nodes feel tide/current; higher depth gain lets the ram lead while the tail trails.
inline constexpr float kBodyNodeLinearDrag = 0.11f;
inline constexpr float kBodyNodeDragDepthGain = 0.52f;
// Outboard stroke: thrust primarily along spine (mouth direction); lateral carve from intent vs axis.
inline constexpr float kCampThrustCarveGain = 0.38f;
inline constexpr float kCampThrustCarveMax = 0.28f;
inline constexpr float kBodyYawDamping = 0.15f;
inline constexpr float kBodyInvMass = 1.0f;
inline constexpr float kBodyInvInertia = 0.35f;
inline constexpr float kMusclePdDamping = 0.28f;
inline constexpr int kBoneDistanceConstraintIterations = 16;
// Bone (axon-bundle) thickness: a bone's collider is a capsule of this radius, in world units,
// around the segment between its two cells (sim/CollisionRules.hpp). Approved by Paul
// 2026-11-26 (collision-and-axon-bones-v1). Not used until bones collide (step 2 of that plan).
inline constexpr float kBoneColliderRadius = 0.06f;
// Contraction (D77, D60; approved by Paul 2026-11-28; sim/Contraction.hpp). Every axon is a
// fibre: its drive is the bytes it carried in the push as a fraction of its bandwidth, and it
// shortens its bone by kContractionMax x the sigmoid of that drive (centre, steepness),
// normalised so zero flow gives zero and full bandwidth the maximum. World physics, not genes.
inline constexpr float kContractionMax = 1.0f / 3.0f;
inline constexpr float kContractionSigmoidCentre = 0.5f;
inline constexpr float kContractionSigmoidSteepness = 10.0f;
inline constexpr std::uint32_t kComputerHubStoreMaxBytes = kStemCellStorageMaxBytes;
inline constexpr std::uint8_t kComputerSatiationConfidence = 6u;
inline constexpr std::uint8_t kSignalTagReservedMin = 0xA0u;
// Perceptor focus cone (radians): total width ≈ 90°.
inline constexpr float kPerceptorFocusHalfAngle = 0.7853982f;
// Photoreceptor-inspired scan + transduction costs (bytes per tick, see DESIGN-NOTES).
inline constexpr std::uint32_t kPerceptorScanCostPerTick = 1u;
inline constexpr std::uint32_t kPerceptorTransductionCostPerTick = 1u;
// Diurnal transduction: night shrinks the receptor's effective radius.
inline constexpr float kPerceptDiurnalRadiusFloor = 0.35f;
inline constexpr float kOrganismCampReflexMinValence = 0.12f;
// Bytes one axon can carry per tick at full feed weight (bandwidth). Per-axon only: it no longer
// also limits how many axons an organism may have (split 2026-11-25, approved by Paul).
inline constexpr std::uint32_t kAxonChannelCapacity = 64u;
// R0 HGT: idle/dangling axon line maintenance debited from downstream dst (or live cap if dst dead).
inline constexpr std::uint32_t kAxonTransitBasalCostPerTick = 1u;
// Dock on contact (2026-11-26, axon bones; OrganismHgt.hpp): a dock or graft candidate touches
// the last kAxonDockTipFraction of the segment an open axon end is on, measured from its far end.
// Approved by Paul 2026-11-27: the outer third of a loose axon is its tip.
inline constexpr float kAxonDockTipFraction = 1.0f / 3.0f;
inline constexpr std::uint32_t kHgtInsertionCostBytes = 4u;

// Reproduction (budding v1, see docs/PARTHENOGENESIS.md for the retired pipeline).
// Cost of one build step per thing placed (a cell, a bone, an axon), paid by the placenta.
inline constexpr std::uint32_t kParthenogenesisStepBasalCost = 8u;
// A child's birth endowment, water-filled across its cells by capacity: gives each cell's
// starting share (the placenta moves it into the cell when it builds that cell).
inline constexpr std::uint32_t kParthenogenesisChildEndowmentBytes = kStemCellReserveUnitBytes * 2u;
// Abscission is passive (it costs nothing, so there is no cost constant) and fails with the
// world entropy rate: the placenta dies attached, passes what it can back up the cord to the hub
// (D35) and is reabsorbed (no dead placenta, open end or held socket is left on the parent).
// Approved by Paul 2026-11-25.
inline constexpr float kAbscissionFailRate = kEntropyRate;
// Engineering ceilings, not biology (2026-11-25, approved by Paul): body size and wiring are
// limited by physics (every cell pays basal, every axon pays upkeep, every cell adds drag). These
// only stop a runaway body from stalling the simulation. They replace an unexplained 8-cell cap
// and the reuse of kAxonChannelCapacity (64) as an organism-wide axon count.
inline constexpr std::size_t kOrganismCellCeiling = 256u;
inline constexpr std::size_t kOrganismAxonCeiling = kOrganismCellCeiling * (kOrganismCellCeiling - 1u);
// Viewer only (birth celebration in OrganismDrawer).
inline constexpr float kParthenogenesisSpawnOffsetFactor = 0.8f;
inline constexpr std::uint32_t kParthenogenesisCelebrationTicks = 180u;
// Axon short-term plasticity seeds (Tsodyks-Markram; heritable per axon, jittered at birth).
// Recovery ~ one world cell of travel at gen-0 speed (~0.034 units/tick measured 2026-11-22).
inline constexpr float kAxonStpRecoveryTicksSeed = 32.0f;
// Use fraction balanced against recovery: a full-on sender settles near half efficacy.
inline constexpr float kAxonStpUseSeed = 1.0f / kAxonStpRecoveryTicksSeed;
// Vestigial facilitation: ~2% carry-over per tick, so the seed behaves as pure depression.
inline constexpr float kAxonStpFacilitationTicksSeed = 0.25f;
// Stem state byte: heritable weight of own fuel vs sense drive (rest = sense).
inline constexpr float kStemStateFuelWeightSeed = 0.5f;
// Perceptor sense drive: heritable weight of perceived light vs focus salience.
inline constexpr float kPerceptorLightWeightSeed = 0.5f;
// XZ overlap radius as a fraction of world cell size (strict bite / chew contact).
inline constexpr float kMouthContactRadiusFactor = 0.65f;
// Short-range adhesion analogue (van der Waals, mucus, pili): discovery, prune, and chew
// co-advect all use this radius. Match neuron billboard diameter on screen (~8px); was 3.5×
// cellSize and hoovered patches. Slightly wider than bite contact so near-misses latch.
inline constexpr float kMouthStickyRadiusFactor = 0.75f;
// Passive stem taste (2026-11-25, D39/D41/D42, approved by Paul): every live cell except the
// perceptor and the actuator (whose specialised receptors supersede it) samples dissolved energon
// omnidirectionally around its own position (barbel / olfaction analogue). The radius is a
// heritable per-cell gene (SkeletonNode / LocusGenes::tasteRadiusFactor, in cell sizes); this is
// its gen-0 seed: 2/3 of a nominal bone, so neighbouring discs overlap by about 1/3 of a bone.
// Replaces the fixed kStemTasteRadiusFactor (4 x 1.33 = 5.32 cell sizes, retired 2026-11-25).
inline constexpr float kStemTasteRadiusSeedFactor = (2.0f / 3.0f) * kNominalBoneLengthFactor;
// Sensing is paid (2026-11-25, D42, approved by Paul): storage units per tick a tasting cell pays
// at the seed radius, charged with its upkeep (fractions by stochastic rounding, as the register).
inline constexpr float kTasteBaseCostPerTick = 1.0f;
// Cost scales as (radius / seed radius)^exponent: 2 = by disc area (confirmed by Paul 2026-11-25;
// linear would let range grow greedily). capacity::tasteCostPerTick is the one place it applies.
inline constexpr float kTasteCostRadiusExponent = 2.0f;
inline constexpr int kSunfallEntropyPeriodTicks = 3;
// Dry-land energon clears faster than wet (TTL + byte entropy); un edible on dry anyway.
inline constexpr float kEnergonDryDecayMultiplier = 18.0f;

// Ordinal classification for jittered cloaca palette bytes on the field.
inline constexpr std::uint8_t kCloacaPaletteDistressCeiling = 96u;
inline constexpr std::uint8_t kCloacaPaletteMateFloor = 192u;

// Actuator (flagellar) stroke — active IMF work on top of basal (1 B/tick).
// Stroke batch (2 B) is the locomotion slice; gross chew (9 B) is the feedbag slice — net 8 ≈ crawl duty.
// Only kActuatorTranslationEta becomes directed motion; the rest is translation entropy (viscous/thermal loss).
inline constexpr std::uint32_t kActuatorStrokeCostPerTick = 2u;
inline constexpr float kActuatorThrustPerStrokeByte = 0.055f;
inline constexpr float kActuatorTranslationEta = 0.12f;
// The flagellum (D74, D103, D107; approved by Paul): of the units driven into a flagellum socket,
// this fraction is thrust (pushing the cell away from the socket's direction, only while its cell
// is wet). The impulse is the units x kActuatorThrustPerStrokeByte (the retired stroke's gross
// conversion) x this. All the units are work and leave the ledger as entropy (D107). Since the
// flagellum replaced the hand-built stroke, kActuatorStrokeCostPerTick and kActuatorTranslationEta
// are unused by the simulation (they only explain the flagellum's gen-0 seed).
inline constexpr float kFlagellumThrustEfficiency = 0.02f;
inline constexpr float kActuatorTumbleRate = 0.07f;
inline constexpr float kActuatorTumbleTurn = 0.85f;
inline constexpr float kDefaultTumbleRateFactor = 1.0f;
inline constexpr float kDefaultTumbleTurnFactor = 1.0f;
inline constexpr float kDefaultTumbleChiralityBias = 0.0f;
inline constexpr float kTumbleChiralityBiasMax = 0.85f;

inline constexpr std::uint16_t kTrustMin = 85;
inline constexpr std::uint16_t kTrustMax = 426;

}  // namespace evolab
