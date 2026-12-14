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
// The most field bytes one bite takes (the bite gene's ceiling), equal to one axon channel
// (kAxonChannelCapacity), approved by Paul 2026-11-29 (D110; was 32, the mouth's chomp width,
// which stays kChompFieldBytes). Also the cornucopia's length and the D239 recoil's per-byte drag
// (a cell's drag over a byte pitch of this many bytes). (Until 2026-12-14 also the length of a
// field string; there are no strings since: one energon model.)
inline constexpr int kEnergonMaxBytesPerBlob = 64;
// The byte pitch, in cells: the side of one byte's cube in a blob's ball (energonBallRadius), and
// a byte's extrusion distance (D239).
inline constexpr float kEnergonSegmentUnitFactor = 0.22f;

// Mouth: each field byte in a wet energon blob yields this many energon units before bite tax.
// Feedbag equilibrium: 9 gross − 1 mastication tax = 8 net B/field-byte (matches crawl ceiling).
inline constexpr std::uint32_t kEnergonUnitsPerByte = 9u;
// Mastication tax — paid per field byte when food is present.
inline constexpr std::uint32_t kBiteCost = 1u;
// Empty-blob contact: same tax, paid from organism body storage.
inline constexpr std::uint32_t kMouthLocalStoreMaxBytes = 32u;
inline constexpr std::uint32_t kNeuronStoreMaxBytes = kMouthLocalStoreMaxBytes;
// Bigmouth: one chomp reads up to 32 field bytes (256-bit consumer).
inline constexpr std::uint32_t kChompFieldBytes = kMouthLocalStoreMaxBytes;
// Empty-blob contact: one mastication tax (no field bytes consumed — not a full chomp).
inline constexpr std::uint32_t kEmptyStringMasticationCost = kBiteCost;
// Mouth wallet kept local for basal + chew; remainder conveyed downstream each tick.
inline constexpr std::uint32_t kMouthConveyReserveBytes = kChompFieldBytes;
// Universal axon analog byte (all neuron types): 0–7 on the believe channel.
// Semantics depend on source neuron — see NeuronSignal.hpp.
inline constexpr std::uint8_t kNeuronConfidenceMax = 7u;
inline constexpr std::uint8_t kNeuronConfidenceNeutral = 4u;
// CAMP camper skeleton: legacy Y-star hub arms (dual-computer tests); gen-0 uses torpedo chain.
inline constexpr float kCamperArmSeparationRad = 2.094395102f;
inline constexpr float kCampTorpedoForwardSegmentOffset = 0.0f;
inline constexpr float kCampPerceptorBindAngle = 0.0f;
inline constexpr float kCampActuatorBindAngle = -kCamperArmSeparationRad;
inline constexpr float kCampMouthBindAngle = kCamperArmSeparationRad;
// Water drag of one cell (D159, body physics v1; directed by Paul 2026-12-01, PENDING his
// explicit approval of the value): force per unit speed, in thrust units (units spent x
// kActuatorThrustPerStrokeByte x kFlagellumThrustEfficiency) per world unit a tick. Small
// swimmers are overdamped (Purcell 1977): no momentum, a body moves by net force / (cells x
// this) and turns by torque / (this x sum of r^2 over its cells); a dry cell drags
// kCellLandDragFactor times as much and feels no current (D97 (2), (4); D159, D161).
// Calibration: Paramecium caudatum at 1 mm/s spends 70.7% of its total energy on swimming
// (2.84e-6 of 4.02e-6 J/h; the rest, 1.18e-6, is its standard metabolic rate; Katsu-Kimura et
// al. 2009, J Exp Biol 212:1819), so a believable cruise spends 2.84 / 1.18 = 2.41 x the
// standard rate. A kite's standard rate is its four cells' basal, 4 x kStemCellBasalCostPerTick
// = 4 units a tick, so a cruise spends 9.63 units a tick (the gen-0 flagellum's top drive spends
// about 10.7). Thrust 9.63 x 0.055 x 0.02 = 0.01059; at Paul's target, 0.16 body lengths a tick
// (D142, 48 s; a kite is about 3 units long, 0.48 units a tick) with 4 cells:
// 0.01059 / (4 x 0.48) = 0.0055. Replaces (D140, deleted unread): kBodyLinearDrag 0.12,
// kBodyNodeLinearDrag 0.11, kBodyNodeDragDepthGain 0.52, kBodyYawDamping 0.15, kBodyInvMass 1.0,
// kBodyInvInertia 0.35.
inline constexpr float kCellWaterDrag = 0.0055f;
// Ground friction (D161, approved by Paul 2026-12-01): a dry cell's drag is this many times a
// wet cell's, 12 x kCellWaterDrag = 0.066 (derived in code from kCellWaterDrag, never written
// out). C. elegans crawling on wet agar meets a tangential drag coefficient of about 22 (Shen et
// al. 2011, arXiv 1112.1118); swimming in water, by resistive-force theory (length 1 mm, radius
// 40 um), about 1.84: a ratio of about 12 (tangential; taken because a disc slides and has no long
// axis; the normal ratio is about 78). A dry cell feels no current and gives no thrust (D97 (2),
// (3)). A partly beached body is anchored by its dry cells and must work to get free.
inline constexpr float kCellLandDragFactor = 12.0f;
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
// Bone yield strain (D234, approved by Paul 2026-12-10; stem::shearBones). A bundle (the bones
// between one pair of cells) stretched up to this strain flexes and never shears; past it, it
// breaks with chance kEntropyRate x (strain - kBoneYieldStrain) / its seated fibres a tick (D124,
// D204, D234). 0.09 is the tensile yield strain of fibrocartilage (meniscus 0.09 +- 0.01;
// PMC4844065); skeletal muscle's eccentric-injury threshold is 12-20% (Tsuang et al. 2007,
// PMC2014739). Strain is dimensionless, so the number transfers. World physics, not genes.
inline constexpr float kBoneYieldStrain = 0.09f;
// Retraction speed (D236, approved by Paul 2026-12-11; stem::pruneAxons, the placenta's
// withdrawal): a withering axon (its rent unpaid past grace) refunds to its maker up to this x its
// own bandwidth (axonFeedBandwidth, as the push uses it) bytes a tick, and a withdrawn placenta's
// mass rides back to its hub at this x its cord's bandwidth: "3x the fastest an axon can grow"
// (growth a tick is at most the axon's bandwidth, D206/D207). World physics, not genes.
inline constexpr float kAxonRetractSpeedup = 3.0f;
inline constexpr std::uint32_t kComputerHubStoreMaxBytes = kStemCellStorageMaxBytes;
inline constexpr std::uint8_t kSignalTagReservedMin = 0xA0u;
// Perceptor focus cone (radians): total width ≈ 90°.
inline constexpr float kPerceptorFocusHalfAngle = 0.7853982f;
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
// (kHgtInsertionCostBytes 4, kBiteNetYieldBytes 8, kPerceptorScanCostPerTick 1 and
// kPerceptorTransductionCostPerTick 1 were deleted unread on 2026-11-30, D140.)

// Reproduction (budding v1, see docs/PARTHENOGENESIS.md for the retired pipeline).
// Construction is priced by Dynamic Energy Budget theory (D143, Paul 2026-11-30): building
// structure costs a fixed number of days of its own maintenance, volume for volume. The ratio is
// Daphnia magna's [E_G] / [p_M] = 4,400 J/cm3 / 1,200 J/d/cm3 = 3.67 days at 20 C (Add-my-Pet;
// Kooijman 2010). The one value the sensitivity sweep moves (3.7 to 22 days, D143).
inline constexpr float kDebStructureBuildDays = 4400.0f / 1200.0f;
// A cell's build price, paid by the placenta: kDebStructureBuildDays of its basal (D142: a day
// is kTicksPerDay ticks), 6,600 (was 8, D143). The unit of every build price: a bone or axon by
// its capsule's area against a cell's disc (stem::lengthBuildCost), a specialty x its size S
// (capacity::specialtyBuildCost, D125).
inline constexpr std::uint32_t kParthenogenesisStepBasalCost = static_cast<std::uint32_t>(
    kDebStructureBuildDays * static_cast<float>(kTicksPerDay) *
        static_cast<float>(kStemCellBasalCostPerTick) +
    0.5f);
// A child's birth endowment, water-filled across its cells by capacity: gives each cell's
// starting share (the placenta moves it into the cell when it builds that cell).
inline constexpr std::uint32_t kParthenogenesisChildEndowmentBytes = kStemCellReserveUnitBytes * 2u;
// Abscission is passive (it costs nothing, so there is no cost constant) and fails with the
// world entropy rate: the placenta dies attached, passes what it can back up the cord to the hub
// (D35) and is reabsorbed (no dead placenta, open end or held socket is left on the parent).
// Approved by Paul 2026-11-25.
inline constexpr float abscissionFailRate(float entropyRate) { return entropyRate; }
// Engineering ceilings, not biology (2026-11-25, approved by Paul): body size and wiring are
// limited by physics (every cell pays basal, every axon pays upkeep, every cell adds drag). These
// only stop a runaway body from stalling the simulation. They replace an unexplained 8-cell cap
// and the reuse of kAxonChannelCapacity (64) as an organism-wide axon count.
inline constexpr std::size_t kOrganismCellCeiling = 256u;
inline constexpr std::size_t kOrganismAxonCeiling = kOrganismCellCeiling * (kOrganismCellCeiling - 1u);
// Viewer only (birth celebration in OrganismDrawer).
inline constexpr float kParthenogenesisSpawnOffsetFactor = 0.8f;
inline constexpr std::uint32_t kParthenogenesisCelebrationTicks = 180u;
// Deleted with the short-term plasticity removal (2026-12-02, Paul): kAxonStpRecoveryTicksSeed 32,
// kAxonStpUseSeed 1/32, kAxonStpFacilitationTicksSeed 0.25 (Tsodyks-Markram axon genes).
// Deleted unread with D165 (2026-12-02, as D140 did): kStemStateFuelWeightSeed 0.5 (the state
// byte's weight of own fuel vs sense drive; the signal is one bit per sense now).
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
// (The field's old decay constants, kEnergonDryDecayMultiplier among them, and the legacy cloaca
// bands were deleted 2026-11-30, D139: energon rots at the world's entropy rate, wet or dry.)

// The retired hand-built stroke's gross conversion (its stroke cost, 2 units a tick, and its
// translation eta, 0.12, were deleted unused on 2026-11-30; the flagellum's seed records them).
inline constexpr float kActuatorThrustPerStrokeByte = 0.055f;
// The flagellum (D74, D103, D107; approved by Paul): of the units driven into a flagellum socket,
// this fraction is thrust (pushing the cell away from the socket's direction, only while its cell
// is wet). The impulse is the units x kActuatorThrustPerStrokeByte (the retired stroke's gross
// conversion) x this. All the units are work and leave the ledger as entropy (D107). Since the
// flagellum replaced the hand-built stroke, its stroke cost and translation eta were unused and
// were deleted (2026-11-30; their values are in the flagellum's gen-0 seed, StemPhysicsConstants).
inline constexpr float kFlagellumThrustEfficiency = 0.02f;
inline constexpr float kDefaultTumbleRateFactor = 1.0f;
inline constexpr float kDefaultTumbleTurnFactor = 1.0f;
inline constexpr float kDefaultTumbleChiralityBias = 0.0f;
inline constexpr float kTumbleChiralityBiasMax = 0.85f;

}  // namespace evolab
