#pragma once



#include "sim/Energon.hpp"
#include "sim/Chaos.hpp"

#include "engine/core/kinematics/ArticulatedBodyState.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"
#include "sim/CellConstants.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronSignal.hpp"



#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>



namespace evolab {



class BarrenWorld;

class EnergonField;



enum class NeuronType : std::uint8_t { None = 0, Mouth, Perceptor, Computer, Actuator };

// Heritable stem assembly (stem BIND replay — docs/WORLD-BINDING-GRAMMAR.md).
enum class StemFace : std::uint8_t { North = 0, East = 1, South = 2, West = 3 };

struct StemBindRecord {
  std::uint32_t hubNodeId = 0;
  std::uint32_t peripheralNodeId = 0;
  std::uint8_t hubSlot = 0;
  std::uint8_t peripheralFace = static_cast<std::uint8_t>(StemFace::North);
  float restLength = 0.0f;
  bool muscleBundle = true;
};

// Colinear chain segment (torpedo): parent → child along heading + segmentAngleOffset.
struct StemChainRecord {
  std::uint32_t parentNodeId = 0;
  std::uint32_t childNodeId = 0;
  float segmentAngleOffset = 0.0f;
  float restLength = 0.0f;
  bool muscleBundle = true;
};

struct StemLocusSpec {
  std::uint32_t nodeId = 0;
  NeuronType type = NeuronType::None;
};

struct StemAssemblyPlan {
  std::vector<StemLocusSpec> loci;
  std::vector<StemBindRecord> binds;
  std::vector<StemChainRecord> chains;
};



// Joint / attachment site. World pose is filled each tick by engine forward kinematics
// (KinematicSkeleton + KinematicLocalPose — see docs/KINEMATICS.md) via Organism::updateKinematics.

struct SkeletonNode {

  std::uint32_t id = 0;

  NeuronType neuron = NeuronType::None;

  bool alive = true;

  float worldX = 0.0f;

  float worldY = 0.0f;

  float worldZ = 0.0f;

  std::vector<std::uint8_t> store;


  bool ateThisTick = false;


  // Extra-oral taste receptor (M): omnidirectional energon intensity around the mouth (0-1).
  // No peak, no bearing; change over time is carried by the outbound axons.
  float mouthTasteSalience = 0.0f;

  std::uint8_t lastEmittedByte = 0;

  // Perceptor (P) receptor: one shaded cone along the gaze. Valid when neuron == Perceptor.
  float gazeHeading = 0.0f;
  // Energon intensity inside the cone (0-1). No target, bearing, range or lock.
  float perceptIntensity = 0.0f;
  // Last emitted stem-state byte (telemetry / musculature).
  std::uint8_t perceptConfidence = 0;
  // Ambient light sample (0-7).
  std::uint8_t perceptDiurnalConfidence = 0;
  float perceptSunIntensity = 0.0f;
  // Actuator (A) receptor: resistance, r/(1+r) with r = actual / intended stroke displacement.
  // 0.5 = moved as intended, > 0.5 = carried (with the tide), < 0.5 = held back.
  float actuatorResistance = 0.5f;

  // Consecutive ticks basal cost could not be paid from this neuron's fuel pool.
  std::uint16_t basalArrearsTicks = 0;

  // --- Generic stem-cell core (StemPhysics) ---
  // Heritable: resting activation (the cell's drive with no inbound signal).
  float activationBias = 0.5f;
  // Runtime: this tick's activation (0-1); drives the cell's capacity (scan, bite, stroke).
  float activation = 0.0f;
  // Runtime: unpaid cost carried forward (repaid first from any income).
  std::uint32_t debtBytes = 0;
  // Runtime: recent mean of this cell's own per-tick energy change (modulator baseline).
  float energyMean = 0.0f;
  bool energyMeanPrimed = false;
  // Runtime: stroke bytes requested this tick (capacity: actuator).
  std::uint32_t pendingStrokeBytes = 0;
  // Energy ledger (storage units, cumulative). Every change to store is booked here.
  std::uint64_t ledgerIngested = 0;
  std::uint64_t ledgerAxonIn = 0;
  std::uint64_t ledgerAxonOut = 0;
  std::uint64_t ledgerSpent = 0;     // costs: basal, upkeep, capacity use, plasticity, debt repaid
  std::uint64_t ledgerReleased = 0;  // to the field (death)
  std::uint64_t ledgerBirthIn = 0;
  std::uint64_t ledgerBirthOut = 0;
  std::uint64_t ledgerDiscarded = 0;  // over-cap pushes that found no room (heat)

  // Prior-tick store bytes for Black Queen equilibrium (stop sharing while draining).
  std::size_t storeBytesPriorTick = 0;
  // Telemetry: cumulative energon bytes delivered into this node by axon conveyance.
  std::uint64_t conveyInBytesTotal = 0;


};



// Coupled mechanical bone (kinematic). Energy on this edge is optional (eta may be 0).
// Kinematic fields mirror engine::core::kinematics::KinematicBone for FK solvers.

struct SkeletonLink {

  std::uint32_t parentNodeId = 0;

  std::uint32_t childNodeId = 0;

  float restLength = 0.0f;

  // Bind local yaw (radians) relative to parent; used as KinematicBone::jointAngle at FK build.
  float jointAngle = 0.0f;

  float energyEta = 0.88f;

  // When true, joint flex follows the bidirectional believe axon bundle on this bone (evo-lab).
  bool muscleBundle = false;

};



struct ColonyAxon {

  std::uint32_t targetOrganismId = 0;

  float trust = 1.0f;

};



class Organism {

public:

  std::uint32_t id = 0;

  std::uint64_t createdAtTick = 0;

  std::uint32_t rootNodeId = 0;

  std::vector<SkeletonNode> nodes;

  std::vector<SkeletonLink> links;

  std::vector<NeuralAxon> neuralAxons;

  std::vector<ColonyAxon> colonyAxons;

  bool landAdjacent = false;

  bool alive = true;

  float heading = 0.0f;

  // Heritable sensory phenotype (jittered once at spawn).
  float senseRadiusFactor = kPerceptorSenseRadiusFactor;
  // Heritable run-and-tumble phenotype (Berg analogue; jittered at spawn / reproduction).
  float tumbleRateFactor = kDefaultTumbleRateFactor;
  float tumbleTurnFactor = kDefaultTumbleTurnFactor;
  // Signed bias: -1 prefers left tumbles, +1 prefers right (0 = fair coin).
  float tumbleChiralityBias = kDefaultTumbleChiralityBias;
  // Heritable mitochondrial wallet nominal caps (± jitter at spawn / reproduction).
  float peripheralStoreCapFactor = kDefaultPeripheralStoreCapFactor;
  float hubStoreCapFactor = kDefaultHubStoreCapFactor;
  // Heritable stem-state weights (fuel vs sense in the stem byte; light vs cone energon in P's sense).
  float stemStateFuelWeight = kStemStateFuelWeightSeed;
  float perceptorLightWeight = kPerceptorLightWeightSeed;


  // Proprioception (A neuron / pre-P): did the last stroke move us?
  float lastDisplacement = 0.0f;
  float lastIntendedThrust = 0.0f;
  float lastMechanicalThrust = 0.0f;
  float lastTranslationEntropyLoss = 0.0f;
  std::uint32_t lastStrokeBytesPaid = 0;
  float lastMouthBiteDrive = 0.0f;
  bool lastMouthFeedSuppressed = false;
  bool lastMouthHadFoodContact = false;
  float lastMouthTasteSalience = 0.0f;
  bool lastInWater = false;
  float lastTideDelta = 0.0f;
  bool lastStrokePaid = false;
  bool lastTumbled = false;

  // R1 parthenogenesis telemetry (inspector / research).
  std::uint32_t lastParthenogenesisBytesSpent = 0;
  bool lastParthenogenesisSpawned = false;
  std::uint32_t offspringSpawnedCount = 0;
  std::uint64_t parthenogenesisCelebrationStartTick = 0;
  float parthenogenesisBirthHeading = 0.0f;
  bool disableTideAdvection = false;
  // Nursery harness: freeze stroke/tumble so babies graze in place (no drift, no crawl).
  bool disableNurseryLocomotion = false;
  // Nursery / chemotaxis harness: skip terrain boundary dry threat scans (scanBlocks).
  bool disableTerrainThreatScan = false;
  std::uint64_t lastParthenogenesisSuccessTick = 0;

  // Heritable stem assembly: locus inventory + hub bind records (see docs/WORLD-BINDING-GRAMMAR.md).
  StemAssemblyPlan stemAssembly;

  // Mirror of the primary perceptor's receptor (inspector / debug).
  std::uint8_t lastPerceptConfidence = 0;
  std::uint8_t lastPerceptDiurnalConfidence = 0;
  float lastPerceptSunIntensity = 0.0f;
  float lastPerceptIntensity = 0.0f;
  bool lastPerceptScanPaid = false;
  std::uint32_t lastPerceptBytesPaid = 0;

  std::uint32_t computerNodeId = 0;

  // --- Generic stem-cell core genes (heritable, per organism) ---
  float eligibilityTicks = 32.0f;
  float forgetTicks = 1800.0f;
  // Cumulative heat (storage units) dissipated by this organism: hop loss, mastication, costs.
  std::uint64_t ledgerHeat = 0;

  // Articulated-body dynamics (engine E1/E2 — impulse at A, muscle PD flex).
  engine::core::kinematics::ArticulatedBodyState bodyDynamics;
  float pendingImpulseX = 0.0f;
  float pendingImpulseZ = 0.0f;
  std::uint32_t pendingImpulseNodeId = 0;
  float lastTideVelX = 0.0f;
  float lastTideVelZ = 0.0f;

  // Reused by syncKinematicsPose when it immediately follows updateKinematics (one build/tick).
  engine::core::kinematics::KinematicSkeleton kinematicsSkeletonScratch_;
  bool kinematicsSkeletonScratchValid_ = false;
  bool kinematicsBirthApplied_ = false;

  SkeletonNode* findNode(std::uint32_t nodeId);

  const SkeletonNode* findNode(std::uint32_t nodeId) const;

  NeuralAxon* findNeuralAxon(std::uint32_t srcNodeId, std::uint32_t dstNodeId);

  const NeuralAxon* findNeuralAxon(std::uint32_t srcNodeId, std::uint32_t dstNodeId) const;



  float rootWorldX() const;

  float rootWorldY() const;

  float rootWorldZ() const;



  void updateKinematics(const BarrenWorld& world, float cellSize, float heightScale);

  // FK-only pass from current bodyDynamics joint state (after clamp / pose edits).
  void syncKinematicsPose(const BarrenWorld& world, float cellSize, float heightScale);

  // Render-only: FK from bodyDynamics without mutating sim node positions.
  using RenderNodePoseMap = std::unordered_map<std::uint32_t, std::array<float, 3>>;
  bool sampleArticulatedRenderPoses(const BarrenWorld& world, float cellSize, float heightScale,
                                    RenderNodePoseMap& outPoses) const;

  // True when updateKinematics runs articulated dynamics (not static FK-only).
  bool usesArticulatedLocomotion() const;

  // Clamp root to world bounds; articulated bodies propagate delta without FK reset.
  void finalizeKinematicsBoundary(const BarrenWorld& world, float cellSize, float heightScale,
                                  float halfExtent);




  int mouthCount() const;
  int perceptorCount() const;
  int actuatorCount() const;

  bool hasMouthNeurons() const;
  bool hasPerceptorNeurons() const;
  bool hasActuatorNeurons() const;
  bool hasLiveActuatorNeurons() const;
  bool hasLiveFunctionalNeurons() const;
  bool isCamper() const;

  bool hasNeuralAxons() const;

  // Single spawn hook: developmental axon trust + skeleton jitter (once per parameter).
  void finalizeSpawn(Rng& rng);

  // Remove neural edges whose trust has degraded fully to zero (structural pruning).
  void pruneNeuralAxons();

  bool allLocalStoresEmpty() const;

  std::size_t totalFuelBytes() const;

};



Organism makeUndifferentiatedOrganism(std::uint32_t id, float wx, float wz, float wy,

                                      std::size_t storageBytes, std::uint64_t createdAtTick);

Organism makeActuatorOrganism(std::uint32_t id, float wx, float wz, float wy,
                              std::size_t storageBytes, std::uint64_t createdAtTick);

Organism makeCamperOrganism(std::uint32_t id, float wx, float wz, float wy, std::size_t storageBytes,
                             std::uint64_t createdAtTick, float boneLength,
                             float spawnWorldYaw = 0.0f);

void ensureCampDevelopmentalAxons(Organism& organism);

// PMCCAM chain: two computers sharing one hub, for multi-C pattern/dispatch tests.
Organism makeDualComputerCampOrganism(std::uint32_t id, float wx, float wz, float wy,
                                      std::size_t storageBytes, std::uint64_t createdAtTick,
                                      float boneLength);

// Random chain mutant: 4–8 CAMP-class neurons, neighbour wiring, non-canonical topology.
Organism makeRandomCampMutant(std::uint32_t id, float wx, float wz, float wy,
                              std::size_t storageBytes, std::uint64_t createdAtTick,
                              float boneLength, std::uint64_t mutantSeed);

Organism makeStarMouthOrganism(std::uint32_t id, float wx, float wz, float wy,
                               std::size_t storageBytes, std::uint64_t createdAtTick,
                               int mouthCount, float boneLength);

bool organismLandAdjacent(const BarrenWorld& world, float wx, float wz, float cellSize);



}  // namespace evolab

