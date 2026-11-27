#include "sim/StemBinding.hpp"

#include "sim/AxonBones.hpp"

#include "sim/CampLocomotionBody.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/WorldConstants.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>
#include <random>

namespace evolab {

namespace {

using engine::core::kinematics::normalizeAngle;

SkeletonNode makeLocusNode(std::uint32_t id, NeuronType type, float wx, float wz, float wy) {
  SkeletonNode node;
  node.id = id;
  node.neuron = type;
  node.worldX = wx;
  node.worldZ = wz;
  node.worldY = wy;
  return node;
}

const SkeletonNode* findComputerHub(const Organism& organism) {
  if (organism.computerNodeId != 0) {
    return organism.findNode(organism.computerNodeId);
  }
  return findNeuronNode(organism, NeuronType::Computer, false);
}

bool torpedoLinkJointMatchesHeading(float heading, float jointAngle, float headingToleranceRad) {
  const float expected = normalizeAngle(heading + kCampTorpedoForwardSegmentOffset);
  return std::fabs(normalizeAngle(jointAngle - expected)) <= headingToleranceRad;
}

}  // namespace

Genome gen0KiteGenome(float sideLength) {
  constexpr SocketType J = SocketType::Junction;
  constexpr SocketType V = SocketType::Vent;
  constexpr SocketType B = SocketType::BudSite;
  constexpr SocketType F = SocketType::Flagellum;
  const float diagonalLength = sideLength * std::sqrt(2.0f);

  Genome genome;
  const std::uint32_t m = kCampMouthId;
  const std::uint32_t a = kCampActuatorId;
  const std::uint32_t p = kCampPerceptorId;
  const std::uint32_t c = kCampComputerId;
  genome.morphology.loci = {
      {m, NeuronType::Mouth},
      {a, NeuronType::Actuator},
      {p, NeuronType::Perceptor},
      {c, NeuronType::Computer},
  };
  SocketTypes computerTypes = {V, V, V, V, V, J, J, J};
  computerTypes[kComputerBudSiteSocketSeed] = B;
  const SocketTypes types[] = {
      {V, V, V, J, J, J, V, V},  // M: C 3, A 4, P 5
      {J, J, V, V, F, V, V, J},  // A: M 0, C 1, flagellum 4, P 7
      {V, J, J, J, V, V, V, V},  // P: M 1, C 2, A 3
      computerTypes,             // C: bud site 2, A 5, P 6, M 7
  };
  for (std::size_t i = 0; i < genome.morphology.loci.size(); ++i) {
    LocusGenes genes;
    genes.locusId = genome.morphology.loci[i].nodeId;
    genes.socketTypes = types[i];
    genome.loci.push_back(genes);
  }

  // One bond per pair: the socket at each end, and whether it is a diagonal.
  struct Bond {
    std::uint32_t x = 0;
    std::uint8_t xSocket = 0;
    std::uint32_t y = 0;
    std::uint8_t ySocket = 0;
    bool diagonal = false;
  };
  const Bond bonds[] = {
      {m, 4, a, 0, true},   // M-A, diagonal
      {m, 5, p, 1, false},  // M-P
      {m, 3, c, 7, false},  // M-C
      {a, 7, p, 3, false},  // A-P
      {a, 1, c, 5, false},  // A-C
      {p, 2, c, 6, true},   // P-C, diagonal
  };
  const auto bondOf = [&](std::uint32_t src, std::uint32_t dst, std::uint8_t& srcSocket,
                          std::uint8_t& dstSocket, bool& diagonal) {
    for (const Bond& bond : bonds) {
      if (bond.x == src && bond.y == dst) {
        srcSocket = bond.xSocket;
        dstSocket = bond.ySocket;
      } else if (bond.y == src && bond.x == dst) {
        srcSocket = bond.ySocket;
        dstSocket = bond.xSocket;
      } else {
        continue;
      }
      diagonal = bond.diagonal;
      return true;
    }
    return false;
  };
  // One axon each way per pair (D81), source-major in locus order.
  for (const StemLocusSpec& src : genome.morphology.loci) {
    for (const StemLocusSpec& dst : genome.morphology.loci) {
      std::uint8_t srcSocket = kNoSocket;
      std::uint8_t dstSocket = kNoSocket;
      bool diagonal = false;
      if (src.nodeId == dst.nodeId || !bondOf(src.nodeId, dst.nodeId, srcSocket, dstSocket,
                                               diagonal)) {
        continue;
      }
      AxonGenes genes = axonGenesAtSeed();
      genes.srcLocusId = src.nodeId;
      genes.dstLocusId = dst.nodeId;
      genes.srcSocket = srcSocket;
      genes.dstSocket = dstSocket;
      // The bone runs along its source socket's direction.
      genes.boneAngle = normalizeAngle(hubSocketAngleRad(0.0f, srcSocket));
      genes.boneRestLength = diagonal ? diagonalLength : sideLength;
      genes.boneMuscle = true;  // every bone a muscle, diagonals included (D90, Paul 2026-11-27)
      genome.axons.push_back(genes);
    }
  }
  genome.organism.handedness = Handedness::Right;
  genome.fruiting.buildOrder = {m, a, p, c};
  return genome;
}

StemAssemblyPlan assemblyPlanFromGenome(const Genome& genome) {
  StemAssemblyPlan plan;
  plan.loci = genome.morphology.loci;
  std::vector<std::uint32_t> built;
  for (std::uint32_t id : genome.fruiting.buildOrder) {
    if (genomeLocus(genome, id) == nullptr) {
      continue;
    }
    if (!built.empty()) {
      const BuildAttach attach =
          planBuildAttach(genome, id, [&](std::uint32_t locusId) -> std::uint32_t {
            return std::find(built.begin(), built.end(), locusId) != built.end() ? locusId : 0u;
          });
      if (attach.found) {
        StemChainRecord record;
        record.parentNodeId = attach.attachNodeId;
        record.childNodeId = id;
        record.segmentAngleOffset = attach.turn;
        record.restLength = attach.restLength;
        record.muscleBundle = false;
        for (const AxonGenes& genes : genome.axons) {
          const bool onPair = (genes.srcLocusId == id && genes.dstLocusId == record.parentNodeId) ||
                              (genes.dstLocusId == id && genes.srcLocusId == record.parentNodeId);
          record.muscleBundle = record.muscleBundle || (onPair && genes.boneMuscle);
        }
        plan.chains.push_back(record);
      }
    }
    built.push_back(id);
  }
  return plan;
}

StemAssemblyPlan defaultCampStemAssemblyPlan() {
  return assemblyPlanFromGenome(gen0KiteGenome());
}

Organism assembleOrganismFromGenome(const Genome& genome, std::uint32_t id, float wx, float wz,
                                    float wy, std::size_t storageBytes,
                                    std::uint64_t createdAtTick, float heading) {
  Organism organism;
  organism.id = id;
  organism.createdAtTick = createdAtTick;
  seedCampLocomotionBodyYaw(organism, heading);
  organism.linkFrameYaw = normalizeAngle(heading);
  organism.handedness = genome.organism.handedness;
  organism.fruiting = genome.fruiting;
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    SkeletonNode node = buildCell(genome, locus, locus.nodeId);
    node.worldX = wx;
    node.worldZ = wz;
    node.worldY = wy;
    organism.nodes.push_back(std::move(node));
    if (locus.type == NeuronType::Computer && organism.computerNodeId == 0) {
      organism.computerNodeId = locus.nodeId;
    }
  }
  for (const AxonGenes& genes : genome.axons) {
    organism.addNeuralAxon(buildAxon(genes, genes.srcLocusId, genes.dstLocusId));
  }
  organism.stemAssembly = assemblyPlanFromGenome(genome);
  organism.rootNodeId = organism.computerNodeId;
  if (const SkeletonNode* mouth = findPrimaryMouthNode(organism)) {
    organism.rootNodeId = mouth->id;
  }
  endowCampNodes(organism, storageBytes);
  // Bones from the build plan's records: the records' bones on their pairs, every other bone the
  // straight rest geometry between its cells (for the kite that is the genome's own bone), sockets
  // by the gen-0 batch rule (for the kite, the genome's sockets; tested).
  seatAxonBonesFromAssembly(organism);
  return organism;
}

StemAssemblyPlan extractStemAssemblyPlan(const Organism& organism) {
  // The plan as bound (the body's assembly records), its angles read again in the body frame.
  StemAssemblyPlan plan;
  for (const SkeletonNode& node : organism.nodes) {
    if (!node.alive || node.neuron == NeuronType::None) {
      continue;
    }
    plan.loci.push_back({node.id, node.neuron});
  }
  const float refYaw =
      organism.kinematicsBirthApplied_ ? organism.bodyDynamics.rootWorldYaw : organism.heading;
  for (const StemChainRecord& bound : organism.stemAssembly.chains) {
    StemChainRecord record = bound;
    const float jointAngle = normalizeAngle(organism.heading + bound.segmentAngleOffset);
    record.segmentAngleOffset = normalizeAngle(jointAngle - refYaw);
    plan.chains.push_back(record);
  }
  for (const StemBindRecord& bound : organism.stemAssembly.binds) {
    StemBindRecord record = bound;
    record.hubSlot =
        inferStemHubSlotFromAngle(refYaw, hubSocketAngleRad(organism.heading, bound.hubSlot));
    record.peripheralFace = static_cast<std::uint8_t>(StemFace::North);
    plan.binds.push_back(record);
  }
  std::sort(plan.binds.begin(), plan.binds.end(),
            [](const StemBindRecord& a, const StemBindRecord& b) { return a.hubSlot < b.hubSlot; });
  return plan;
}

void assignStemAssemblyPlan(Organism& organism, StemAssemblyPlan plan) {
  organism.stemAssembly = std::move(plan);
}

void closeStemNeuralGraphAmongLoci(Organism& organism) {
  std::vector<std::uint32_t> locusIds;
  locusIds.reserve(organism.nodes.size());
  for (const SkeletonNode& node : organism.nodes) {
    if (!node.alive || node.neuron == NeuronType::None) {
      continue;
    }
    locusIds.push_back(node.id);
  }
  for (std::uint32_t src : locusIds) {
    for (std::uint32_t dst : locusIds) {
      if (src == dst) {
        continue;
      }
      if (organism.findNeuralAxon(src, dst) != nullptr) {
        continue;
      }
      if (organism.neuralAxons.size() >= kOrganismAxonCeiling) {
        return;
      }
      organism.addNeuralAxon(makeDevelopmentalAxon(src, dst));
    }
  }
}

Organism assembleOrganismFromStemPlan(std::uint32_t id, float wx, float wz, float wy,
                                      std::size_t storageBytes, std::uint64_t createdAtTick,
                                      float boneLength, const StemAssemblyPlan& plan,
                                      float heading) {
  Organism organism;
  organism.id = id;
  organism.createdAtTick = createdAtTick;
  seedCampLocomotionBodyYaw(organism, heading);
  organism.linkFrameYaw = normalizeAngle(heading);
  organism.stemAssembly = plan;

  Rng rng =
      chaosSpawnRng(createdAtTick, static_cast<std::uint64_t>(id) ^ kChaosSaltStemCell);

  StemBindAttempt assemblyAttempt;
  assemblyAttempt.requireEntropy = false;
  assemblyAttempt.requirePayment = false;

  std::uint32_t hubId = 0;
  for (const StemLocusSpec& spec : plan.loci) {
    organism.nodes.push_back(makeLocusNode(spec.nodeId, spec.type, wx, wz, wy));
    if (spec.type == NeuronType::Computer && hubId == 0) {
      hubId = spec.nodeId;
      organism.computerNodeId = hubId;
    }
  }

  if (hubId == 0) {
    return organism;
  }

  if (!plan.chains.empty()) {
    organism.rootNodeId = kCampMouthId;
    organism.stemAssembly.chains.clear();
    for (const StemChainRecord& record : plan.chains) {
      const float length = record.restLength > 0.0f ? record.restLength : boneLength;
      tryStemBindChainSegment(organism, record.parentNodeId, record.childNodeId,
                              record.segmentAngleOffset, length, heading, assemblyAttempt, rng);
    }
  } else if (!plan.binds.empty()) {
    organism.rootNodeId = hubId;
    organism.stemAssembly.binds.clear();
    for (const StemBindRecord& record : plan.binds) {
      const float length = record.restLength > 0.0f ? record.restLength : boneLength;
      tryStemBindPeripheralToHub(organism, record.hubNodeId, record.peripheralNodeId,
                                 record.hubSlot, length, heading, assemblyAttempt, rng);
    }
  } else {
    organism.rootNodeId = hubId;
    int slot = 0;
    for (const StemLocusSpec& spec : plan.loci) {
      if (spec.type == NeuronType::Computer || spec.type == NeuronType::None) {
        continue;
      }
      if (slot >= static_cast<int>(kWorldHubSocketCount)) {
        break;
      }
      tryStemBindPeripheralToHub(organism, hubId, spec.nodeId, static_cast<std::uint8_t>(slot),
                                 boneLength, heading, assemblyAttempt, rng);
      ++slot;
    }
  }

  closeStemNeuralGraphAmongLoci(organism);
  endowCampNodes(organism, storageBytes);
  organism.stemAssembly = extractStemAssemblyPlan(organism);
  // Bones live on the axons: every axon takes its bone from the records (AxonBones.hpp).
  seatAxonBonesFromAssembly(organism);
  return organism;
}

bool organismStemBindGeometryMatchesCamp(const Organism& organism, float headingToleranceRad) {
  if (organismHasCampTorpedoChain(organism)) {
    int matched = 0;
    for (const auto& edge : kCampTorpedoChainLinks) {
      for (const SkeletonLink& link : organism.skeletonLinks()) {
        if (link.parentNodeId != edge.first || link.childNodeId != edge.second) {
          continue;
        }
        if (torpedoLinkJointMatchesHeading(organism.heading, link.jointAngle,
                                           headingToleranceRad)) {
          ++matched;
        }
        break;
      }
    }
    return matched >= static_cast<int>(kCampTorpedoChainSegmentCount);
  }

  if (!organismHasCampHubArms(organism)) {
    return false;
  }
  const SkeletonNode* hub = findComputerHub(organism);
  if (hub == nullptr) {
    return false;
  }
  int matchedSlots = 0;
  for (const SkeletonLink& link : organism.skeletonLinks()) {
    if (link.parentNodeId != hub->id) {
      continue;
    }
    const std::uint8_t slot = inferStemHubSlotFromAngle(organism.heading, link.jointAngle);
    const float expected = hubSocketAngleRad(organism.heading, slot);
    if (std::fabs(normalizeAngle(link.jointAngle - expected)) <= headingToleranceRad) {
      ++matchedSlots;
    }
  }
  return matchedSlots >= 3;
}

bool organismUsesStemBindRecords(const Organism& organism) {
  return !organism.stemAssembly.binds.empty() || !organism.stemAssembly.chains.empty();
}

std::uint32_t stemBindStepCount(const Organism& organism) {
  return static_cast<std::uint32_t>(organism.stemAssembly.binds.size() +
                                    organism.stemAssembly.chains.size());
}

}  // namespace evolab
