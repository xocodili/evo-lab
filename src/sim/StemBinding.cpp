#include "sim/StemBinding.hpp"

#include "sim/AxonBones.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/AxonGrowth.hpp"
#include "sim/BuildProgram.hpp"

#include "sim/CampLocomotionBody.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/Chaos.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/StemPhysics.hpp"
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
  // The gen-0 emission sockets' seed drives (D74, D107), in the same body-frame count, as valve
  // levels (D116: a valve is a level 0..63, drive = level / 63): the actuator drives its
  // flagellum (6 o'clock, socket 4) and its two waste vents beside it (4:30 and 7:30, sockets 3 and
  // 5: bilateral symmetry) at level 4; every other vent of every cell is sealed (0). Genome data,
  // not world physics (D68: a made-up seed for the seed search to replace). Written as the cell's
  // one authored template, so the frame change below carries it into the cell's own count;
  // seedGen0CellGenes puts these drives on the sockets the gen-0 routing leaves empty.
  // Derivation (D74): chosen so the thrust matches the retired hand-built stroke, which spent
  // activation x its stroke cost, 2 units (the actuator's bias seed 0.35: 0.7 a tick) at its
  // translation eta (0.12) into thrust; the flagellum turns kFlagellumThrustEfficiency (0.02) of
  // what it is driven into thrust, so the same push needs 0.7 x 0.12 / 0.02 = 4.2 units a tick,
  // drive x kAxonChannelCapacity (64): 4.2 / 64 = 0.066, rounded once to the nearest level, 4
  // (4 / 63 = 0.0635). The two waste vents take the same seed (no number of their own).
  constexpr std::uint8_t f = 4;
  const std::uint8_t emissionDrives[][kRegisterSocketCount] = {
      {0, 0, 0, 0, 0, 0, 0, 0},  // M
      {0, 0, 0, f, f, f, 0, 0},  // A: waste vent 3, flagellum 4, waste vent 5
      {0, 0, 0, 0, 0, 0, 0, 0},  // P
      {0, 0, 0, 0, 0, 0, 0, 0},  // C
  };
  for (std::size_t i = 0; i < genome.morphology.loci.size(); ++i) {
    LocusGenes genes;
    genes.locusId = genome.morphology.loci[i].nodeId;
    genes.socketTypes = types[i];
    const bool emits = std::any_of(std::begin(emissionDrives[i]), std::end(emissionDrives[i]),
                                   [](std::uint8_t d) { return d > 0; });
    if (emits) {
      RegisterTemplate authored;
      authored.drive.assign(std::begin(emissionDrives[i]), std::end(emissionDrives[i]));
      genes.energyRegister.templates.push_back(authored);
    }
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
      // The bone runs along its source socket's direction (D185: no direction gene).
      genes.boneRestLength = diagonal ? diagonalLength : sideLength;
      genes.boneMuscle = true;  // every bone a muscle, diagonals included (D90, Paul 2026-11-27)
      genome.axons.push_back(genes);
    }
  }
  genome.organism.handedness = Handedness::Right;
  genome.fruiting.buildOrder = {m, a, p, c};
  // Local frames (D98): the table above is authored in the body frame's count (every cell's
  // socket k at the body's forward + k x 45 degrees, hubSocketAngleRad: a positive-turn count
  // from north, north -> east). The genome holds every cell in its own frame: socket 0 toward the
  // cell it grows from (M, the first cell, toward where its placenta would be: north; A, P and C
  // toward M), counted in the genome's hand (right: clockwise, north -> east). reanchorGenome
  // rewrites the table in those frames, keeping the geometry: the same kite, every socket type
  // and bond in the same physical direction. The authoring count is the hand that counts by
  // positive turns (derived from countSign, so the table never encodes the sign convention).
  const Handedness authoringHand =
      countSign(Handedness::Right) > 0.0f ? Handedness::Right : Handedness::Left;
  GenomeFrames authored;
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    authored.push_back({locus.nodeId, 0u, SocketFrame{0.0f, authoringHand}});
  }
  reanchorGenome(genome, authored);
  // D121: the seed's real genes held to 6 decimals (its bone lengths and turns are computed).
  holdGeneDecimals(genome);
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

namespace {

// The program's gen-0 path (D59, D117, D177, D187; Paul 2026-12-04): the body built by the genome's
// program as if born, by exactly the child's path (build::buildAsIfBorn: a stand-in placenta runs
// the whole program, its setters lay in the adult values (D181), BIRTH releases the child without a
// parent). `endow`: the structure booked as it is built (BuildMachine::endowAsIfBorn); otherwise
// the caller books it.
// False if the program does not give birth to a viable child (the body is then not built here).
bool assembleByProgram(const Genome& genome, std::uint32_t id, float wx, float wz, float wy,
                       std::size_t storageBytes, std::uint64_t createdAtTick, float heading,
                       bool endow, float entropyRate, Organism& organism) {
  organism = Organism{};
  organism.id = id;
  organism.createdAtTick = createdAtTick;
  seedCampLocomotionBodyYaw(organism, heading);
  organism.linkFrameYaw = normalizeAngle(heading);
  organism.handedness = genome.organism.handedness;
  organism.fruiting = genome.fruiting;
  const build::AsIfBornBuild run =
      build::buildAsIfBorn(organism, genome, wx, wz, wy, endow, entropyRate);
  if (!run.built) {
    organism = Organism{};
    return false;
  }
  for (const SkeletonNode& node : organism.nodes) {
    if (node.neuron == NeuronType::Computer && organism.computerNodeId == 0) {
      organism.computerNodeId = node.id;
    }
  }
  // The assembly records (the gen-0 spawn jitter draws on them, finalizeSpawn): the build tree,
  // which since D177 is the program's.
  organism.stemAssembly = assemblyPlanFromGenome(genome);
  organism.rootNodeId = organism.computerNodeId;
  if (const SkeletonNode* mouth = findPrimaryMouthNode(organism)) {
    organism.rootNodeId = mouth->id;
  }
  if (organism.rootNodeId == 0 && !organism.nodes.empty()) {
    organism.rootNodeId = organism.nodes.front().id;
  }
  endowCampNodes(organism, storageBytes);
  return true;
}

}  // namespace

Organism assembleOrganismFromGenome(const Genome& genome, std::uint32_t id, float wx, float wz,
                                    float wy, std::size_t storageBytes,
                                    std::uint64_t createdAtTick, float heading) {
  // D177, D187: a genome with a program is built by it, as if born (its structure booked by the
  // caller: the gen-0 spawn's finalizeSpawn, after its jitter, endowGen0Structure). A program that
  // does not give birth to a viable child gives no body (no cells), as its bud would have died. A
  // genome with none (a test genome, a legacy morphology the converter cannot express) keeps the
  // old factory below.
  if (!genome.program.empty()) {
    Organism built;
    assembleByProgram(genome, id, wx, wz, wy, storageBytes, createdAtTick, heading, false, 0.0f,
                      built);
    return built;
  }
  Organism organism;
  organism.id = id;
  organism.createdAtTick = createdAtTick;
  seedCampLocomotionBodyYaw(organism, heading);
  organism.linkFrameYaw = normalizeAngle(heading);
  organism.handedness = genome.organism.handedness;
  organism.fruiting = genome.fruiting;
  const GenomeFrames frames = genomeFrames(genome);  // every cell's local frame (D98)
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    SkeletonNode node = buildCell(genome, locus, locus.nodeId);
    setCellSocketFrame(node, locusSocketFrame(genome, frames, locus.nodeId));
    node.worldX = wx;
    node.worldZ = wz;
    node.worldY = wy;
    organism.nodes.push_back(std::move(node));
    if (locus.type == NeuronType::Computer && organism.computerNodeId == 0) {
      organism.computerNodeId = locus.nodeId;
    }
  }
  // Every axon grows by ray cast at placement (D99, AxonGrowth.hpp), here at the planned
  // geometry in build order (growGenomeAtPlan): a bond as planned is built from its genes as
  // before (the gen-0 kite's every axon reaches its target unobstructed); a bond to another cell
  // takes that cell and its facing junction (its bone from the plan's rest geometry below); a
  // loose axon is open at a fresh id, its stick the length it grew.
  std::vector<AxonGrowthResult> growth;
  growGenomeAtPlan(genome, &growth);
  for (std::size_t i = 0; i < genome.axons.size(); ++i) {
    const AxonGenes& genes = genome.axons[i];
    const SkeletonNode* srcCell = organism.findNode(genes.srcLocusId);
    NeuralAxon axon = buildAxon(genes, genes.srcLocusId, genes.dstLocusId,
                                srcCell != nullptr ? socketCount(*srcCell) : 0);
    AxonGrowthResult r = i < growth.size() ? growth[i] : AxonGrowthResult{};
    if (!r.grown) {
      // Not laid out (no bone path to the first cell): an unended gene stays open at its reach,
      // any other axon is built from its genes as before.
      r.outcome = genes.dstLocusId == 0 ? AxonGrowthOutcome::Nothing : AxonGrowthOutcome::Target;
      r.grownLength = genes.boneRestLength;
    }
    if (r.outcome == AxonGrowthOutcome::OtherCell) {
      axon.dstNodeId = r.hitNodeId;
      axon.dstSocket = r.hitSocket;
      axon.boneRestLength = -1.0f;
    } else if (r.loose()) {
      axon.dstNodeId = organism.freshNodeId();
      axon.uncappedNodeId = axon.dstNodeId;
      axon.dstSocket = kNoSocket;
      axon.boneRestLength = r.grownLength;
    }
    organism.addNeuralAxon(std::move(axon));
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

Organism spawnOrganismFromGenome(const Genome& genome, std::uint32_t id, float wx, float wz,
                                 float wy, std::size_t storageBytes, std::uint64_t createdAtTick,
                                 float heading, float entropyRate) {
  // D177, D187 (2026-12-04): a genome with a program is built by it, as if born by the child's path
  // (D117: its structure booked as endowment as it is built, BuildMachine::endowAsIfBorn), from its
  // genes held to 6 decimals (D121). A genome with none keeps the old factory below.
  // A program that does not give birth gives no body (no cells; D187).
  if (!genome.program.empty()) {
    Genome held = genome;
    holdGeneDecimals(held);
    Organism organism;
    if (!assembleByProgram(held, id, wx, wz, wy, 0, createdAtTick, heading, true, entropyRate,
                           organism)) {
      return organism;
    }
    {
      applyOrganismGenes(organism, held.organism);
      holdBodyGeneDecimals(organism);
      held.lineage.parentPlanId = genome.lineage.planId;
      held.lineage.planId = 0;
      const auto plan = std::make_shared<const Genome>(std::move(held));  // D53, D123, D129
      for (SkeletonNode& node : organism.nodes) {
        node.plan = plan;
      }
      endowCampNodes(organism, storageBytes);
      stem::switchOnAtSpawn(organism);  // spawned, not built (D120)
      return organism;
    }
  }
  Organism organism =
      assembleOrganismFromGenome(genome, id, wx, wz, wy, 0, createdAtTick, heading);
  // The factory re-derives every bone from its build-plan records (one mean bone per recorded
  // pair, the other bones composed along them): for gen-0 that seats the spawn jitter, for a
  // loaded genome it would replace each axon's own bone genes (and its seated sockets) with
  // pair means and float re-compositions. Here the bones are genes, as on a born child (buildAxon):
  // every axon that grew to its planned target carries its gene's length and sockets again, and
  // runs along its source socket (D185). A loose
  // axon or a bond to another cell keeps what it grew (D99).
  if (organism.neuralAxons.size() == genome.axons.size()) {
    for (std::size_t i = 0; i < genome.axons.size(); ++i) {
      const AxonGenes& genes = genome.axons[i];
      NeuralAxon& axon = organism.neuralAxons[i];
      if (axon.srcNodeId != genes.srcLocusId || axon.dstNodeId != genes.dstLocusId ||
          axon.uncappedNodeId != 0) {
        continue;
      }
      axon.boneRestLength = genes.boneRestLength;
      axon.boneMuscle = genes.boneMuscle;
      axon.srcSocket = genes.srcSocket;
      axon.dstSocket = genes.dstSocket;
      // D185: along its source socket (radialBoneTurn).
      const SkeletonNode* src = organism.findNode(axon.srcNodeId);
      axon.boneAngle =
          radialBoneTurn(axon.srcSocket, src != nullptr ? socketCount(*src) : 0);
    }
  }
  // D185 (2026-12-04): its cells where the genome places them (plannedLayout: its build tree, each
  // cell radially out of its parent's socket, as GROW places it), the root (its mouth, else its
  // computer) at (wx, wz), turned to `heading`; the spawn pose keeps that pose
  // (initializeArticulatedSpawnPose: it carries a plan and its cells are spread). Until D185 every
  // cell sat at (wx, wz) until the spawn pose laid the body out along its bones' spanning tree,
  // whose directions now are their sockets'.
  {
    std::uint32_t rootId = organism.computerNodeId;
    for (const StemLocusSpec& locus : genome.morphology.loci) {
      if (locus.type == NeuronType::Mouth) {
        rootId = locus.nodeId;
        break;
      }
    }
    Organism lay;
    if (rootId != 0 && plannedLayout(genome, rootId, lay)) {
      const float c = std::cos(organism.linkFrameYaw);
      const float sn = std::sin(organism.linkFrameYaw);
      for (SkeletonNode& node : organism.nodes) {
        const SkeletonNode* at = lay.findNode(node.id);
        if (at == nullptr) {
          continue;
        }
        node.worldX = wx + at->worldX * c + at->worldZ * sn;
        node.worldZ = wz + at->worldZ * c - at->worldX * sn;
      }
    }
  }
  applyOrganismGenes(organism, genome.organism);
  // D121: the genes as applied, held to 6 decimals (a genome read from a file already is).
  holdBodyGeneDecimals(organism);
  Genome held = genome;
  holdGeneDecimals(held);  // the carried plan held to the same decimals (D121)
  // D129: plan ids are world-unique. Every body spawned from a genome carries a new plan, stamped
  // with a fresh id at the end of the tick (stampIdentities), its parent the genome's own id (0 for
  // a genome that has none: gen-0); the generation is the genome's.
  held.lineage.parentPlanId = genome.lineage.planId;
  held.lineage.planId = 0;
  const auto plan = std::make_shared<const Genome>(std::move(held));  // the plan it was given (D53, D123)
  for (SkeletonNode& node : organism.nodes) {
    node.plan = plan;
  }
  // The store is water-filled by the capacities of the genome's own cap factors.
  endowCampNodes(organism, storageBytes);
  organism.endowGen0Structure(entropyRate);
  // Spawned, not built: the body starts switched on (D120; no draws).
  stem::switchOnAtSpawn(organism);
  return organism;
}

bool rejitterProgramBody(Organism& organism) {
  const Genome* carried = nullptr;
  for (const SkeletonNode& node : organism.nodes) {
    if (node.plan != nullptr && !node.plan->program.empty()) {
      carried = node.plan.get();
      break;
    }
  }
  if (carried == nullptr) {
    return false;
  }
  const std::vector<ProgramGrowth> growths = programGrowths(*carried);
  if (growths.empty()) {
    return false;
  }
  const SkeletonNode* first = organism.findNode(growths.front().locusId);
  if (first == nullptr) {
    return false;
  }
  const float x = first->worldX;
  const float z = first->worldZ;
  const float y = first->worldY;
  const auto onPair = [](const AxonGenes& a, std::uint32_t p, std::uint32_t q) {
    return (a.srcLocusId == p && a.dstLocusId == q) || (a.srcLocusId == q && a.dstLocusId == p);
  };
  Genome plan = *carried;
  std::vector<std::pair<std::uint32_t, std::uint32_t>> tree;
  for (const StemChainRecord& record : organism.stemAssembly.chains) {
    tree.emplace_back(record.parentNodeId, record.childNodeId);
    for (AxonGenes& a : plan.axons) {
      if (onPair(a, record.parentNodeId, record.childNodeId)) {
        a.boneRestLength = record.restLength;
      }
    }
  }
  holdGeneDecimals(plan);
  // Measured on the body built at the origin, facing north: the distances (genes) are then the
  // plan's alone, not the spawn site's or heading's (float rounding of world positions).
  Organism built = assembleOrganismFromGenome(plan, organism.id, 0.0f, 0.0f, 0.0f, 0,
                                              organism.createdAtTick, 0.0f);
  if (built.nodes.empty()) {
    return false;
  }
  // Every other bonded pair: the distance its cells are placed at.
  for (AxonGenes& a : plan.axons) {
    const bool onTree = std::any_of(tree.begin(), tree.end(), [&](const auto& e) {
      return onPair(a, e.first, e.second);
    });
    const SkeletonNode* s = built.findNode(a.srcLocusId);
    const SkeletonNode* d = built.findNode(a.dstLocusId);
    if (onTree || a.dstLocusId == 0 || a.srcLocusId == a.dstLocusId || s == nullptr ||
        d == nullptr) {
      continue;
    }
    a.boneRestLength = geneDecimal(std::hypot(d->worldX - s->worldX, d->worldZ - s->worldZ));
  }
  built = assembleOrganismFromGenome(plan, organism.id, x, z, y, 0, organism.createdAtTick,
                                     organism.linkFrameYaw);
  if (built.nodes.empty()) {
    return false;
  }
  for (SkeletonNode& node : organism.nodes) {
    const SkeletonNode* b = built.findNode(node.id);
    if (b == nullptr) {
      continue;
    }
    node.worldX = b->worldX;
    node.worldZ = b->worldZ;
    node.worldY = b->worldY;
    node.socketFrameTurn = b->socketFrameTurn;
    node.socketHand = b->socketHand;
  }
  organism.neuralAxons = built.neuralAxons;
  organism.ensureUniqueAxonIds();
  organism.kinematicsSkeletonScratchValid_ = false;
  return true;
}

bool endowProgramBodyAsIfBorn(Organism& organism, float entropyRate) {
  std::shared_ptr<const Genome> plan;
  for (const SkeletonNode& node : organism.nodes) {
    if (node.plan != nullptr && !node.plan->program.empty()) {
      plan = node.plan;
      break;
    }
  }
  if (plan == nullptr) {
    return false;
  }
  Organism scratch;
  scratch.id = organism.id;
  scratch.createdAtTick = organism.createdAtTick;
  scratch.heading = organism.linkFrameYaw;
  scratch.linkFrameYaw = organism.linkFrameYaw;
  scratch.handedness = plan->organism.handedness;
  scratch.fruiting = plan->fruiting;
  const build::AsIfBornBuild run =
      build::buildAsIfBorn(scratch, *plan, 0.0f, 0.0f, 0.0f, true, entropyRate);
  if (!run.built || scratch.nodes.size() != organism.nodes.size() ||
      scratch.neuralAxons.size() != organism.neuralAxons.size()) {
    return false;
  }
  for (const SkeletonNode& node : organism.nodes) {
    if (scratch.findNode(node.id) == nullptr) {
      return false;
    }
  }
  for (std::size_t i = 0; i < organism.neuralAxons.size(); ++i) {
    if (scratch.neuralAxons[i].srcNodeId != organism.neuralAxons[i].srcNodeId ||
        scratch.neuralAxons[i].dstNodeId != organism.neuralAxons[i].dstNodeId) {
      return false;
    }
  }
  for (SkeletonNode& node : organism.nodes) {
    stem::bookCellStructure(node, scratch.findNode(node.id)->structuralMass);
  }
  for (std::size_t i = 0; i < organism.neuralAxons.size(); ++i) {
    organism.neuralAxons[i].structuralMass += scratch.neuralAxons[i].structuralMass;
  }
  organism.ledgerEndowment += scratch.ledgerEndowment;
  return true;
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
