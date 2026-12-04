#include "sim/Organism.hpp"
#include "sim/AxonBones.hpp"
#include "sim/Chaos.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/StemBinding.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <random>

namespace evolab {

namespace {

// Booked endowment for a single node (used by the single-node test morphologies). The store
// arrives with its tank built (D157, D117); the caller books the tank's structure
// (ledgerStructureIn) as endowment with the store.
void endowNode(SkeletonNode& node, std::size_t bytes) {
  node.store.assign(bytes, kNeuronConfidenceNeutral);
  node.ledgerBirthIn = bytes;
  stem::growTankTo(node, bytes);
}

}  // namespace


Organism makeUndifferentiatedOrganism(std::uint32_t id, float wx, float wz, float wy,
                                      std::size_t storageBytes, std::uint64_t createdAtTick) {
  Organism organism;
  organism.id = id;
  organism.createdAtTick = createdAtTick;
  organism.rootNodeId = 1;

  SkeletonNode root;
  root.id = 1;
  root.neuron = NeuronType::None;
  root.worldX = wx;
  root.worldZ = wz;
  root.worldY = wy;
  endowNode(root, std::min<std::size_t>(storageBytes, kStemCellStorageMaxBytes));
  organism.ledgerEndowment += root.ledgerBirthIn + root.ledgerStructureIn;  // world ledger (D55)
  organism.nodes.push_back(root);
  return organism;
}

Organism makeActuatorOrganism(std::uint32_t id, float wx, float wz, float wy,
                              std::size_t storageBytes, std::uint64_t createdAtTick) {
  Organism organism;
  organism.id = id;
  organism.createdAtTick = createdAtTick;
  organism.rootNodeId = 1;

  SkeletonNode root;
  root.id = 1;
  root.neuron = NeuronType::Actuator;
  root.worldX = wx;
  root.worldZ = wz;
  root.worldY = wy;
  endowNode(root, std::min<std::size_t>(storageBytes, kStemCellStorageMaxBytes));
  organism.ledgerEndowment += root.ledgerBirthIn + root.ledgerStructureIn;  // world ledger (D55)
  organism.nodes.push_back(root);
  return organism;
}

Organism makeCamperOrganism(std::uint32_t id, float wx, float wz, float wy,
                             std::size_t storageBytes, std::uint64_t createdAtTick,
                             float boneLength, float spawnWorldYaw) {
  // Gen-0 is the kite, built from its genome (D59, D79; StemBinding.hpp) by its program (D177,
  // 2026-12-04): the authored genome given its program as a file of the format before the program
  // is (convertToProgramGenome: the general rule, D183), built as if born by the child's path
  // (D187: a stand-in placenta runs the whole program; BIRTH releases it without a parent).
  // Its placenta's feed socket is seated at its gen-0 seed first (seatPlacentaFeed, D122: what
  // seedGen0FruitingGenes seeds), as the converter needs it.
  Genome kite = gen0KiteGenome(boneLength);
  seatPlacentaFeed(kite);
  convertToProgramGenome(kite);
  return assembleOrganismFromGenome(kite, id, wx, wz, wy, storageBytes, createdAtTick,
                                    spawnWorldYaw);
}

Organism makeDualComputerCampOrganism(std::uint32_t id, float wx, float wz, float wy,
                                      std::size_t storageBytes, std::uint64_t createdAtTick,
                                      float boneLength) {
  Organism organism;
  organism.id = id;
  organism.createdAtTick = createdAtTick;
  organism.rootNodeId = 3;
  organism.computerNodeId = 3;

  SkeletonNode perceptor;
  perceptor.id = 1;
  perceptor.neuron = NeuronType::Perceptor;
  perceptor.worldX = wx;
  perceptor.worldZ = wz;
  perceptor.worldY = wy;

  SkeletonNode mouth;
  mouth.id = 2;
  mouth.neuron = NeuronType::Mouth;
  mouth.worldX = wx;
  mouth.worldZ = wz;
  mouth.worldY = wy;

  SkeletonNode computerForage;
  computerForage.id = 3;
  computerForage.neuron = NeuronType::Computer;
  computerForage.worldX = wx;
  computerForage.worldZ = wz;
  computerForage.worldY = wy;

  SkeletonNode computerThreat;
  computerThreat.id = 4;
  computerThreat.neuron = NeuronType::Computer;
  computerThreat.worldX = wx;
  computerThreat.worldZ = wz;
  computerThreat.worldY = wy;

  SkeletonNode actuator;
  actuator.id = 5;
  actuator.neuron = NeuronType::Actuator;
  actuator.worldX = wx;
  actuator.worldZ = wz;
  actuator.worldY = wy;


  organism.nodes.push_back(perceptor);
  organism.nodes.push_back(mouth);
  organism.nodes.push_back(computerForage);
  organism.nodes.push_back(computerThreat);
  organism.nodes.push_back(actuator);

  // Bones are axons (2026-11-26): each arm is recorded and seated on the axons below.
  auto addArm = [&](std::uint32_t parentId, std::uint32_t childId, float bindAngle) {
    StemChainRecord record;
    record.parentNodeId = parentId;
    record.childNodeId = childId;
    record.restLength = boneLength;
    record.segmentAngleOffset = bindAngle;  // the link frame is 0 here
    record.muscleBundle = true;
    organism.stemAssembly.chains.push_back(record);
  };

  addArm(3, 1, kCampPerceptorBindAngle);
  addArm(3, 2, kCampMouthBindAngle);
  // The second computer on the third arm, its actuator beyond it on the same line. Until
  // 2026-11-27 it sat on the arm at 0, which since the torpedo seeds (perceptor bind 0) is the
  // perceptor's: the two cells were 0.03 apart, one inside the other. A placenta is placed only
  // where the body has room (GrowthPlacement.hpp), so the stacked computer could never fruit.
  addArm(3, 4, kCampActuatorBindAngle);
  addArm(4, 5, kCampActuatorBindAngle);

  static constexpr std::pair<std::uint32_t, std::uint32_t> kDualComputerAxons[] = {
      {1, 2}, {2, 1}, {1, 3}, {1, 4}, {2, 3}, {2, 4}, {5, 3}, {5, 4},
      {3, 1}, {3, 2}, {3, 4}, {3, 5}, {4, 1}, {4, 2}, {4, 3}, {4, 5},
  };
  for (const auto& edge : kDualComputerAxons) {
    organism.addNeuralAxon(makeDevelopmentalAxon(edge.first, edge.second));
  }
  seatAxonBonesFromAssembly(organism);

  endowCampNodes(organism, storageBytes);
  return organism;
}

Organism makeRandomCampMutant(std::uint32_t id, float wx, float wz, float wy,
                              std::size_t storageBytes, std::uint64_t createdAtTick,
                              float boneLength, std::uint64_t mutantSeed) {
  Rng rng(mutantSeed);
  const int neuronCount = 4 + static_cast<int>(rng() % 5);
  static constexpr NeuronType kPool[] = {NeuronType::Perceptor, NeuronType::Mouth,
                                         NeuronType::Computer, NeuronType::Actuator};

  Organism organism;
  organism.id = id;
  organism.createdAtTick = createdAtTick;
  organism.rootNodeId = 1;
  organism.computerNodeId = 0;

  for (int i = 0; i < neuronCount; ++i) {
    SkeletonNode node;
    node.id = static_cast<std::uint32_t>(i + 1);
    node.neuron = kPool[rng() % 4];
    node.worldX = wx;
    node.worldZ = wz;
    node.worldY = wy;
    organism.nodes.push_back(node);
    if (node.neuron == NeuronType::Computer && organism.computerNodeId == 0) {
      organism.computerNodeId = node.id;
      organism.rootNodeId = node.id;
    }
  }

  for (int i = 1; i < neuronCount; ++i) {
    StemChainRecord record;
    record.parentNodeId = static_cast<std::uint32_t>(i);
    record.childNodeId = static_cast<std::uint32_t>(i + 1);
    record.restLength = boneLength;
    record.segmentAngleOffset = static_cast<float>(i) * 0.4f;  // link frame 0
    record.muscleBundle = (rng() % 2) == 0;
    organism.stemAssembly.chains.push_back(record);

    organism.addNeuralAxon(
        makeDevelopmentalAxon(static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(i + 1)));
    organism.addNeuralAxon(
        makeDevelopmentalAxon(static_cast<std::uint32_t>(i + 1), static_cast<std::uint32_t>(i)));
  }

  seatAxonBonesFromAssembly(organism);  // bones are axons (2026-11-26)

  if (organism.computerNodeId != 0) {
    endowCampNodes(organism, storageBytes);
  } else {
    SkeletonNode* root = organism.findNode(organism.rootNodeId);
    if (root != nullptr) {
      endowNode(*root, std::min<std::size_t>(storageBytes, kStemCellStorageMaxBytes));
      organism.ledgerEndowment += root->ledgerBirthIn + root->ledgerStructureIn;  // world ledger (D55)
    }
  }

  return organism;
}

Organism makeStarMouthOrganism(std::uint32_t id, float wx, float wz, float wy,
                               std::size_t storageBytes, std::uint64_t createdAtTick,
                               int mouthCount, float boneLength) {
  Organism organism;
  organism.id = id;
  organism.createdAtTick = createdAtTick;

  SkeletonNode root;
  root.id = 1;
  root.neuron = NeuronType::Computer;
  root.worldX = wx;
  root.worldZ = wz;
  root.worldY = wy;
  organism.rootNodeId = root.id;
  organism.computerNodeId = root.id;
  organism.nodes.push_back(root);
  endowCampNodes(organism, storageBytes);

  const int spokes = std::max(1, mouthCount);
  for (int i = 0; i < spokes; ++i) {
    const float angle = static_cast<float>(i) * 6.2831853f / static_cast<float>(spokes);
    SkeletonNode mouth;
    mouth.id = static_cast<std::uint32_t>(2 + i);
    mouth.neuron = NeuronType::Mouth;

    StemChainRecord record;
    record.parentNodeId = root.id;
    record.childNodeId = mouth.id;
    record.restLength = boneLength;
    record.segmentAngleOffset = angle;  // link frame 0
    record.muscleBundle = false;

    organism.nodes.push_back(mouth);
    organism.stemAssembly.chains.push_back(record);
    // Bones are axons (2026-11-26): each spoke's bone needs a hub -> mouth axon (this legacy
    // morphology had bones and no axons).
    organism.addNeuralAxon(makeDevelopmentalAxon(root.id, mouth.id));
  }
  seatAxonBonesFromAssembly(organism);
  return organism;
}

bool organismLandAdjacent(const BarrenWorld& world, float wx, float wz, float cellSize) {
  const float terrainHeight = world.heightAtWorld(wx, wz, cellSize);
  const float waterLevel = world.effectiveWaterLevelAt(wx, wz, cellSize);
  if (terrainHeight >= waterLevel) {
    return true;
  }
  const float eps = 0.05f;
  return terrainHeight >= waterLevel - eps;
}

void ensureCampDevelopmentalAxons(Organism& organism) {
  if (!organismHasCampNeuronFloor(organism)) {
    return;
  }
  for (const auto& edge : kCampDevelopmentalAxons) {
    if (organism.findNeuralAxon(edge.first, edge.second) != nullptr) {
      continue;
    }
    if (organism.neuralAxons.size() >= kOrganismAxonCeiling) {
      break;
    }
    organism.addNeuralAxon(makeDevelopmentalAxon(edge.first, edge.second));
  }
}

}
