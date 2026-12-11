// Budding reproduction v1 (2026-11-25).
//
// Clean room as in test_single_camper_plumbing.cpp: one gen-0 camper at the open-water site with
// the most clearance, still water (no tide, no tide drift), constant sun, no sunfall; the
// feedbag harness is the only food. Gates are physics: every ledger balances every tick, the
// reproduction pass creates no energy, the cut fails at the world rate, one bud per computer
// at a time (the sac is the clock). How fast a camper reproduces is measured and printed, not tuned.

#include "support/BudProgram.hpp"
#include "harness/FeedbagHarness.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"
#include "support/GenomeDerived.hpp"

#include "engine/core/kinematics/Math.hpp"
#include "support/BuildProvision.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

namespace {

using evolab::NeuronType;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;

float clearanceRadius(const evolab::BarrenWorld& world, float x, float z) {
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * kCell * 0.5f;
  float minHit = 1.0e9f;
  for (int i = 0; i < 32; ++i) {
    const float angle = static_cast<float>(i) * 6.2831853f / 32.0f;
    for (float r = kCell * 0.5f; r < 40.0f; r += kCell * 0.5f) {
      const float px = x + std::sin(angle) * r;
      const float pz = z + std::cos(angle) * r;
      if (std::abs(px) > half || std::abs(pz) > half || !world.isWetWorld(px, pz, kCell)) {
        minHit = std::min(minHit, r);
        break;
      }
    }
  }
  return minHit;
}

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

evolab::EnergonConfig noSunfall() {
  evolab::EnergonConfig config;
  config.supply = 0.0f;  // the harness is the only food source
  return config;
}

// Stores + structural mass (D55: build costs are held, not heat) + heat + releases.
std::int64_t organismEnergy(const evolab::Organism& organism) {
  return evolab::stem::organismEnergy(organism);
}

struct CleanRoom {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
  evolab::harness::FeedbagHarness feedbag;
  std::uint32_t camperId = 0;

  // Per-tick physics gates, accumulated.
  int ledgerBad = 0;
  int nonFinitePoses = 0;
  std::int64_t passDriftAbs = 0;
  int conservationTicksChecked = 0;
  std::int64_t conservationDriftAbs = 0;
  std::int64_t energyTotal = 0;

  CleanRoom()
      : world(config.seed, config.resolution, evolab::Tide(stillWater())),
        energon(42, noSunfall()) {
    const int res = world.heightmap().resolution;
    const float half = static_cast<float>(res - 1) * kCell * 0.5f;
    float bestClear = 0.0f;
    float bestX = 0.0f;
    float bestZ = 0.0f;
    for (float x = -half; x <= half; x += kCell) {
      for (float z = -half; z <= half; z += kCell) {
        if (!world.isWetWorld(x, z, kCell)) {
          continue;
        }
        const float clear = clearanceRadius(world, x, z);
        if (clear > bestClear) {
          bestClear = clear;
          bestX = x;
          bestZ = z;
        }
      }
    }
    REQUIRE(population.seedCamperAt(world, kCell, kHeight, bestX, bestZ, 42));
    camperId = population.organisms().front().id;
    population.findById(camperId)->disableTideAdvection = true;
    feedbag.attach(camperId);
    energyTotal = recomputeEnergy();
  }

  // Stores, structure, sacs and emissions held, plus heat and releases to the field, over every
  // organism that ever lived: the world ledger's (CellPopulation::energyAudit; the dead and the
  // organisms a split ended are in its retired books). Was the last seen organismEnergy per
  // organism id, which counted a split body twice, once under the id the split ended and again in
  // its pieces (fx 2026-11-30).
  std::int64_t recomputeEnergy() const {
    const evolab::PopulationEnergyAudit audit = population.energyAudit();
    return audit.held + static_cast<std::int64_t>(audit.entropy) +
           static_cast<std::int64_t>(audit.toField);
  }

  const evolab::Organism* camper() const { return population.findByLineage(camperId); }

  void step() {
    world.tick();
    energon.tick(world, 1.0f, kCell, kHeight);
    feedbag.supply(population, energon, kCell, world.tickCount());
    population.tick(world, energon, kCell, kHeight, 1.0f);
    bool ate = false;
    for (const evolab::Organism& organism : population.organisms()) {
      ledgerBad += evolab::stem::ledgerImbalancedNodes(organism);
      for (const evolab::SkeletonNode& node : organism.nodes) {
        ate = ate || node.ateThisTick;
        if (node.alive && !(std::isfinite(node.worldX) && std::isfinite(node.worldZ))) {
          ++nonFinitePoses;
        }
      }
    }
    passDriftAbs += std::abs(population.lastReproductionReport().energyDrift);
    // Whole-world conservation (stores + heat + released to the field, over every organism that
    // ever lived) on every tick without a bite (a bite brings energy in from the field).
    const std::int64_t total = recomputeEnergy();
    if (!ate) {
      ++conservationTicksChecked;
      conservationDriftAbs += std::abs(total - energyTotal);
    }
    energyTotal = total;
  }
};

std::uint64_t tick(const CleanRoom& room) { return room.world.tickCount(); }

// --- genome comparison ---------------------------------------------------------------------

using AxonKey = std::tuple<std::uint32_t, std::uint32_t>;

std::map<AxonKey, evolab::AxonGenes> axonsByEdge(const evolab::Genome& g) {
  std::map<AxonKey, evolab::AxonGenes> out;
  for (const evolab::AxonGenes& a : g.axons) {
    out[{a.srcLocusId, a.dstLocusId}] = a;
  }
  return out;
}

bool axonGenesEqual(const evolab::AxonGenes& a, const evolab::AxonGenes& b) {
  return a.believeWeightGene == b.believeWeightGene && a.believeLearnRate == b.believeLearnRate &&
         a.ruleA == b.ruleA && a.ruleB == b.ruleB && a.ruleC == b.ruleC && a.ruleD == b.ruleD &&
         a.feedWeightGene == b.feedWeightGene && a.feedLearnRate == b.feedLearnRate &&
         // Bone genes (2026-11-26: every axon is a bone; D185: no angle gene, a bone runs along
         // its source socket, compared with the sockets in requireGenomesEqual).
         a.boneRestLength == b.boneRestLength && a.boneMuscle == b.boneMuscle;
}

void requireOrganismGenesEqual(const evolab::OrganismGenes& a, const evolab::OrganismGenes& b) {
  CHECK(a.peripheralStoreCapFactor == b.peripheralStoreCapFactor);
  CHECK(a.hubStoreCapFactor == b.hubStoreCapFactor);
  CHECK(a.tumbleRateFactor == b.tumbleRateFactor);
  CHECK(a.tumbleTurnFactor == b.tumbleTurnFactor);
  CHECK(a.tumbleChiralityBias == b.tumbleChiralityBias);
  CHECK(a.handedness == b.handedness);
  CHECK(a.perceptorLightWeight == b.perceptorLightWeight);
  CHECK(a.eligibilityTicks == b.eligibilityTicks);
  CHECK(a.forgetTicks == b.forgetTicks);
}

bool locusGenesEqual(const evolab::LocusGenes& a, const evolab::LocusGenes& b) {
  return a.activationBias == b.activationBias && a.senseThresholds == b.senseThresholds &&
         a.tasteRadiusFactor == b.tasteRadiusFactor &&
         a.senseConeDirection == b.senseConeDirection &&
         a.senseConeHalfAngle == b.senseConeHalfAngle &&
         a.senseConeRangeFactor == b.senseConeRangeFactor &&
         a.energyRegister.templates.size() == b.energyRegister.templates.size();
}

// The fruiting factory genes (D33), exactly.
void requireFruitingGenesEqual(const evolab::FruitingGenes& a, const evolab::FruitingGenes& b) {
  CHECK(a.cord.restLength == b.cord.restLength);
  CHECK(a.cord.exitSocket == b.cord.exitSocket);
  CHECK(axonGenesEqual(a.cord.axon, b.cord.axon));
  CHECK(a.placenta.storeCapacity == b.placenta.storeCapacity);
  CHECK(locusGenesEqual(a.placenta.cell, b.placenta.cell));
  CHECK(axonGenesEqual(a.placenta.feedAxon, b.placenta.feedAxon));
  CHECK(a.buildOrder == b.buildOrder);
}

// Exact equality of every gene; bone angles to float rounding of the frame change (the angle is
// stored relative to the body frame and the child's frame differs from the parent's).
void requireGenomesEqual(const evolab::Genome& a, const evolab::Genome& b, float angleTol) {
  REQUIRE(a.morphology.loci.size() == b.morphology.loci.size());
  for (std::size_t i = 0; i < a.morphology.loci.size(); ++i) {
    CHECK(a.morphology.loci[i].nodeId == b.morphology.loci[i].nodeId);
    CHECK(a.morphology.loci[i].type == b.morphology.loci[i].type);
    const evolab::LocusGenes* ga = evolab::genomeLocusGenes(a, a.morphology.loci[i].nodeId);
    const evolab::LocusGenes* gb = evolab::genomeLocusGenes(b, a.morphology.loci[i].nodeId);
    REQUIRE(ga != nullptr);
    REQUIRE(gb != nullptr);
    CHECK(ga->activationBias == gb->activationBias);
    CHECK(ga->senseThresholds == gb->senseThresholds);  // D165 (was the fill weight)
    CHECK(ga->tasteRadiusFactor == gb->tasteRadiusFactor);
    CHECK(ga->senseConeDirection == gb->senseConeDirection);  // D94 sense cone
    CHECK(ga->senseConeHalfAngle == gb->senseConeHalfAngle);
    CHECK(ga->senseConeRangeFactor == gb->senseConeRangeFactor);
    CHECK(ga->startingStore == gb->startingStore);
  }
  requireFruitingGenesEqual(a.fruiting, b.fruiting);
  const auto ea = axonsByEdge(a);
  const auto eb = axonsByEdge(b);
  REQUIRE(a.axons.size() == b.axons.size());
  REQUIRE(ea.size() == eb.size());
  for (const auto& [key, genes] : ea) {
    const auto it = eb.find(key);
    REQUIRE(it != eb.end());
    // Which axon differs, and its bone (a diagnostic only; the check is unchanged).
    INFO(std::setprecision(9) << "axon " << std::get<0>(key) << "->" << std::get<1>(key)
                              << ": bone length " << genes.boneRestLength << " vs "
                              << it->second.boneRestLength << ", sockets "
                              << int(genes.srcSocket) << "/" << int(genes.dstSocket) << " vs "
                              << int(it->second.srcSocket) << "/" << int(it->second.dstSocket));
    CHECK(axonGenesEqual(genes, it->second));
    // D185: its direction is its source socket's, so the sockets carry the bone's geometry.
    CHECK(genes.srcSocket == it->second.srcSocket);
    CHECK(genes.dstSocket == it->second.dstSocket);
  }
  // Bones are axon genes since 2026-11-26 (compared with the axons above); a genome carries no
  // bind or chain records.
  CHECK(a.morphology.chains.empty());
  CHECK(a.morphology.binds.empty());
  CHECK(b.morphology.chains.empty());
  CHECK(b.morphology.binds.empty());
  (void)angleTol;
  requireOrganismGenesEqual(a.organism, b.organism);
}

bool within(float child, float parent, float rate, bool additive) {
  const float eps = 1.0e-5f;
  if (additive) {
    return std::abs(child - parent) <= rate + eps;
  }
  return child >= parent * (1.0f - rate) - eps && child <= parent * (1.0f + rate) + eps;
}

// --- fruiting factory (D33) ----------------------------------------------------------------

// The cord bone (hub -> placenta) of the organism's first bud.
// Socket types (D71, 2026-11-27): only a bud site holds a sac or a cord. A mutant gene value for
// fixtures whose test is not about which socket is a bud site: the first socket of `cellId` from
// socket 0 upward that is available for growth (empty, with room for a placenta) becomes a bud
// site, or with `every` each such socket (the rule before socket types: any empty socket with
// room could hold a sac or a cord). Returns the first, or -1.
// The dual-computer fixture's arms only (C3-P1, C3-M2, C3-C4, C4-A5, both ways). Since every
// bone is held (D79, 2026-11-27) the factory's long-range wires (P-M, P-C4, M-A5, ...) are held
// straight across its hub, and a placenta has room at no socket of either computer. The tests that
// use it are about the per-computer gate, not the wiring.
void keepDualArmsOnly(evolab::Organism& o) {
  static constexpr std::pair<std::uint32_t, std::uint32_t> kArms[] = {{3, 1}, {3, 2}, {3, 4}, {4, 5}};
  o.neuralAxons.erase(
      std::remove_if(o.neuralAxons.begin(), o.neuralAxons.end(),
                     [](const evolab::NeuralAxon& a) {
                       for (const auto& arm : kArms) {
                         if ((a.srcNodeId == arm.first && a.dstNodeId == arm.second) ||
                             (a.srcNodeId == arm.second && a.dstNodeId == arm.first)) {
                           return false;
                         }
                       }
                       return true;
                     }),
      o.neuralAxons.end());
}

int giveBudSite(evolab::Organism& o, std::uint32_t cellId, bool every = false) {
  int first = -1;
  for (std::uint8_t s = 0; s < evolab::kWorldHubSocketCount; ++s) {
    if (evolab::socketAvailableForGrowth(o, cellId, s, evolab::placentaBoneLength(o), kCell)) {
      o.findNode(cellId)->socketTypes[s] = evolab::SocketType::BudSite;
      first = first < 0 ? s : first;
      if (!every) {
        break;
      }
    }
  }
  return first;
}

const evolab::SkeletonLink* cordBone(const evolab::Organism& o) {
  if (o.buds.empty()) {
    return nullptr;
  }
  for (const evolab::SkeletonLink& link : o.skeletonLinks()) {
    if (link.parentNodeId == o.buds.front().hubNodeId &&
        link.childNodeId == o.buds.front().placentaNodeId) {
      return &link;
    }
  }
  return nullptr;
}

// The socket a bone leaves the hub by, in the body frame.
int socketOf(const evolab::Organism& o, const evolab::SkeletonLink& bone) {
  return evolab::inferStemHubSlotFromAngle(o.linkFrameYaw, bone.jointAngle);
}

std::vector<std::uint32_t> nodeOrder(const evolab::Organism& o) {
  std::vector<std::uint32_t> ids;
  for (const evolab::SkeletonNode& node : o.nodes) {
    if (node.alive && node.neuron != NeuronType::None) {
      ids.push_back(node.id);
    }
  }
  return ids;
}

// --- bud observation ------------------------------------------------------------------------

struct BirthTimeline {
  std::optional<std::uint64_t> budStart;
  std::vector<std::uint64_t> buildSteps;
  std::optional<std::uint64_t> birth;
  std::uint32_t childId = 0;
  std::size_t childStoreAtBirth = 0;
  std::size_t parentStoreAtBirth = 0;
  std::size_t parentHubAtBirth = 0;
};

std::size_t organismStore(const evolab::Organism& organism) {
  std::size_t total = 0;
  for (const evolab::SkeletonNode& node : organism.nodes) {
    total += node.store.size();
  }
  return total;
}

const evolab::SkeletonNode* hubOf(const evolab::Organism& organism) {
  return organism.findNode(organism.computerNodeId);
}

float hubFill(const evolab::Organism& organism) {
  const evolab::SkeletonNode* hub = hubOf(organism);
  if (hub == nullptr) {
    return 0.0f;
  }
  return static_cast<float>(hub->store.size()) /
         static_cast<float>(evolab::capacity::storeCapacity(organism, *hub));
}

// Test fixture: start a bud on the camper's computer, put the whole provisioning into the
// placenta (booked as a birth credit, so its ledger balances) and build every step of the plan.
// This skips gestation physics (tests 1 and 2 cover that) to reach abscission directly.
void startProvisionAndBuild(evolab::Organism& parent, std::uint64_t simTick, evolab::Rng& rng,
                            const evolab::ParthenogenesisPassOptions& options = {}) {
  REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, simTick, evolab::kEntropyRate,
                              rng, options));
  REQUIRE(parent.buds.size() == 1);
  evolab::SkeletonNode* placenta = parent.findNode(parent.buds.front().placentaNodeId);
  REQUIRE(placenta != nullptr);
  placenta->store.assign(evolab::kParthenogenesisChildEndowmentBytes +
      evolab::testsupport::provisionForBuild(parent),
      evolab::kNeuronConfidenceNeutral);
  placenta->ledgerBirthIn += placenta->store.size();
  // The bud's program to its launch (D177: the program builds it; the old builder is gone).
  REQUIRE(evolab::testsupport::buildBudToLaunch(parent, 0, evolab::kEntropyRate, rng));
  REQUIRE(evolab::budPlanComplete(parent.buds.front()));
  REQUIRE(evolab::stem::ledgerImbalancedNodes(parent) == 0);
}

void printBudState(const char* label, const CleanRoom& room) {
  const evolab::Organism* camper = room.camper();
  if (camper == nullptr) {
    std::cout << "[" << label << "] tick=" << tick(room) << " camper gone\n";
    return;
  }
  std::cout << "[" << label << "] tick=" << tick(room) << " hubFill=" << hubFill(*camper)
            << " hubStore=" << (hubOf(*camper) != nullptr ? hubOf(*camper)->store.size() : 0)
            << " buds=" << camper->buds.size()
            << " cordBytes=" << room.population.lastReproductionReport().cordBytes;
  for (const evolab::BudState& bud : camper->buds) {
    const evolab::SkeletonNode* placenta = camper->findNode(bud.placentaNodeId);
    std::cout << " | placentaStore=" << (placenta != nullptr ? placenta->store.size() : 0)
              << " step=" << bud.nextStep << "/" << bud.genome.morphology.loci.size()
              << " need="
              << evolab::build::budNextNeed(
                     *camper, static_cast<std::size_t>(&bud - camper->buds.data()),
                     evolab::kEntropyRate)
              << " cells=";
    for (std::uint32_t id : bud.builtNodeIds) {
      const evolab::SkeletonNode* cell = id != 0 ? camper->findNode(id) : nullptr;
      std::cout << (cell == nullptr ? '-' : (cell->alive ? 'L' : 'x'));
      if (cell != nullptr && cell->alive) {
        std::cout << cell->store.size();
      }
      std::cout << ' ';
    }
  }
  std::cout << '\n';
}

// A mutant gene value (not a tuned constant): the organism's computer drives `socket` at
// `drive` in every template (push v2: the cord carries the hub's drive on its socket, and a drive
// on an empty socket fills a sac there). The gen-0 seed of every empty-socket drive is 0.
void driveHubSocket(evolab::Organism& organism, std::uint8_t socket, float drive) {
  evolab::SkeletonNode* hub = organism.findNode(organism.computerNodeId);
  REQUIRE(hub != nullptr);
  for (evolab::RegisterTemplate& t : hub->energyRegister.templates) {
    t.drive[socket] = evolab::valveLevel(drive);  // its level (D116)
  }
}

// Run until the camper's first bud is born or released, or the horizon. Records the timeline.
void runGestation(CleanRoom& room, int horizon, BirthTimeline& timeline, int logEvery,
                  int cutFoodAfterSteps = -1, bool* released = nullptr) {
  std::size_t lastStep = 0;
  for (int t = 0; t < horizon; ++t) {
    room.step();
    const evolab::Organism* camper = room.camper();
    if (camper == nullptr || !camper->alive) {
      break;
    }
    const evolab::ReproductionPassReport& report = room.population.lastReproductionReport();
    if (!timeline.budStart && !camper->buds.empty()) {
      timeline.budStart = tick(room);
      printBudState("bud started", room);
      // A bud forced past the capacity gate is the only one: later buds face the real gate.
      room.population.setReproductionOptions({});
    }
    if (timeline.budStart && !camper->buds.empty() && camper->buds.front().nextStep > lastStep) {
      lastStep = camper->buds.front().nextStep;
      timeline.buildSteps.push_back(tick(room));
      printBudState("build step", room);
      if (cutFoodAfterSteps >= 0 && static_cast<int>(lastStep) >= cutFoodAfterSteps) {
        room.feedbag.clear();
        std::cout << "[food cut] tick=" << tick(room) << '\n';
        cutFoodAfterSteps = -1;
      }
    }
    if (report.births > 0) {
      timeline.birth = tick(room);
      for (const evolab::Organism& organism : room.population.organisms()) {
        if (organism.id != room.camperId && organism.createdAtTick == tick(room)) {
          timeline.childId = organism.id;
          timeline.childStoreAtBirth = organismStore(organism);
        }
      }
      timeline.parentStoreAtBirth = organismStore(*camper);
      timeline.parentHubAtBirth = hubOf(*camper) != nullptr ? hubOf(*camper)->store.size() : 0;
      printBudState("birth", room);
      return;
    }
    if (report.budsReleased > 0 && timeline.budStart) {
      if (released != nullptr) {
        *released = true;
      }
      printBudState("bud released", room);
      return;
    }
    if (logEvery > 0 && t % logEvery == 0) {
      printBudState(timeline.budStart ? "gestation" : "waiting", room);
    }
  }
}

}  // namespace

// ---------------------------------------------------------------------------------------------

TEST_CASE("budding 0: genome round trip, with and without entropy", "[budding][part][gate1]") {
  CleanRoom room;
  const evolab::Organism& parent = *room.camper();
  const evolab::Genome germline = evolab::extractGenome(parent);
  REQUIRE(germline.morphology.loci.size() == 4);
  REQUIRE(germline.axons.size() == evolab::kCampDevelopmentalAxonCount);
  // Bones are on the axons (2026-11-26): no chain records; the three chain pairs carry them.
  CHECK(germline.morphology.chains.empty());
  int muscleBones = 0;
  for (const evolab::AxonGenes& a : germline.axons) {
    muscleBones += a.boneMuscle ? 1 : 0;  // every gen-0 kite bone is a muscle (D90)
  }
  // Since 2026-11-27 gen-0 is the kite (D79) and all six of its bones are muscles, both ways (D90;
  // was four sides: 8; the torpedo's three chain bones: 6).
  REQUIRE(muscleBones == 12);
  // The genes that used to be lost at birth are in the genome.
  CHECK(germline.organism.eligibilityTicks == parent.eligibilityTicks);
  CHECK(germline.organism.forgetTicks == parent.forgetTicks);

  SECTION("entropy off: the copy, the built body and a born child carry the parent's genes") {
    evolab::Rng rng(1);
    const evolab::GenomeCopyRates off{0.0f, 0.0f};
    const evolab::Genome copy = evolab::copyGenomeWithEntropy(germline, rng, off);
    requireGenomesEqual(germline, copy, 0.0f);
    const evolab::Organism body = evolab::buildBodyFromGenome(copy);
    requireGenomesEqual(germline, evolab::extractGenome(body), 1.0e-5f);

    // Through the real build and abscission code, with the copy's entropy off.
    evolab::ParthenogenesisPassOptions options;
    options.copyRates = off;
    evolab::Organism mother = parent;
    evolab::Rng buildRng(3);
    startProvisionAndBuild(mother, tick(room), buildRng, options);
    // While attached, the bud is not part of the parent's genome.
    requireGenomesEqual(germline, evolab::extractGenome(mother, evolab::budNodeIds(mother)), 0.0f);
    std::vector<evolab::Organism> newborns;
    std::uint32_t nextId = 500;
    const evolab::BudReleaseResult result =
        evolab::releaseBud(mother, 0, newborns, room.energon, room.world, kCell, kHeight,
                           tick(room), nextId, buildRng);
    REQUIRE(result.born);
    REQUIRE(newborns.size() == 1);
    const evolab::Organism& child = newborns.front();
    requireGenomesEqual(germline, evolab::extractGenome(child), 1.0e-5f);
    requireGenomesEqual(germline, evolab::extractGenome(mother), 0.0f);
    CHECK(child.eligibilityTicks == parent.eligibilityTicks);
    CHECK(child.forgetTicks == parent.forgetTicks);
    // Nothing learned or stored passes on: learned weights start at the gene, and the child's
    // stores are what the placenta moved in, not copies of the parent's.
    for (const evolab::NeuralAxon& axon : child.neuralAxons) {
      CHECK(axon.believeWeight == axon.believeWeightGene);
    }
    CHECK(child.createdAtTick == tick(room));
    CHECK(child.buds.empty());
    CHECK(evolab::stem::ledgerImbalancedNodes(child) == 0);
    CHECK(evolab::stem::ledgerImbalancedNodes(mother) == 0);
    CHECK(evolab::countDanglingAxons(child) == 0);
    CHECK(child.isCamper());
    // The child's body is laid out from its own genome and moves under its own kinematics.
    evolab::Organism moving = child;
    for (int t = 0; t < 5; ++t) {
      moving.updateKinematics(room.world, kCell, kHeight);
    }
    for (const evolab::SkeletonLink& bone : moving.skeletonLinks()) {
      const evolab::SkeletonNode* a = moving.findNode(bone.parentNodeId);
      const evolab::SkeletonNode* b = moving.findNode(bone.childNodeId);
      REQUIRE(a != nullptr);
      REQUIRE(b != nullptr);
      CHECK(std::isfinite(a->worldX));
      CHECK(std::isfinite(b->worldZ));
      CHECK(std::hypot(a->worldX - b->worldX, a->worldZ - b->worldZ) <=
            bone.restLength * 1.5f + 1.0e-3f);
    }
  }

  SECTION("entropy on: genes vary, and only within the jitter bounds") {
    const float r = evolab::chaosJitterRate(evolab::kEntropyRate);
    const evolab::GenomeCopyRates jitterOnly{r, 0.0f};
    int varied = 0;
    int outOfBounds = 0;
    for (int i = 0; i < 200; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 7);
      // Read in the germline's frames (D98: a copy whose rest-length jitter re-hangs P or C off
      // A re-counts it; the change of coordinates is lossless).
      const evolab::Genome c = evolab::testsupport::inSourceFrames(
          evolab::copyGenomeWithEntropy(germline, rng, jitterOnly), germline);
      const evolab::OrganismGenes& p = germline.organism;
      const evolab::OrganismGenes& q = c.organism;
      const std::vector<std::pair<float, float>> scaled = {
          {q.tumbleRateFactor, p.tumbleRateFactor},
          {q.tumbleTurnFactor, p.tumbleTurnFactor},     {q.eligibilityTicks, p.eligibilityTicks},
          {q.forgetTicks, p.forgetTicks},
          {q.hubStoreCapFactor, p.hubStoreCapFactor}};
      for (const auto& [child, par] : scaled) {
        outOfBounds += within(child, par, r, false) ? 0 : 1;
        varied += child != par ? 1 : 0;
      }
      for (std::size_t k = 0; k < c.loci.size(); ++k) {
        outOfBounds += within(c.loci[k].activationBias, germline.loci[k].activationBias, r, true)
                           ? 0
                           : 1;
        outOfBounds +=
            within(c.loci[k].tasteRadiusFactor, germline.loci[k].tasteRadiusFactor, r, false) ? 0
                                                                                              : 1;
        varied += c.loci[k].tasteRadiusFactor != germline.loci[k].tasteRadiusFactor ? 1 : 0;
        // Sense cone (D94): the direction additive, the half-angle and the range multiplicative.
        outOfBounds += within(c.loci[k].senseConeDirection, germline.loci[k].senseConeDirection, r,
                              true)
                           ? 0
                           : 1;
        outOfBounds += within(c.loci[k].senseConeHalfAngle, germline.loci[k].senseConeHalfAngle, r,
                              false)
                           ? 0
                           : 1;
        outOfBounds += within(c.loci[k].senseConeRangeFactor,
                              germline.loci[k].senseConeRangeFactor, r, false)
                           ? 0
                           : 1;
      }
      for (std::size_t k = 0; k < c.axons.size(); ++k) {
        const evolab::AxonGenes& a = c.axons[k];
        const evolab::AxonGenes& b = germline.axons[k];
        outOfBounds += within(a.feedWeightGene, b.feedWeightGene, r, false) ? 0 : 1;
        outOfBounds += within(a.believeWeightGene, b.believeWeightGene, r, true) ? 0 : 1;
        outOfBounds += within(a.ruleA, b.ruleA, r, true) ? 0 : 1;
        varied += a.believeWeightGene != b.believeWeightGene ? 1 : 0;
      }
      for (std::size_t k = 0; k < c.axons.size(); ++k) {
        // Bone genes (since 2026-11-26 on every axon).
        outOfBounds += within(c.axons[k].boneRestLength, germline.axons[k].boneRestLength, r,
                              false)
                           ? 0
                           : 1;
        // D185: no bone-angle gene; a bone runs along its socket, which jitter never moves.
        outOfBounds += c.axons[k].srcSocket == germline.axons[k].srcSocket &&
                               c.axons[k].dstSocket == germline.axons[k].dstSocket
                           ? 0
                           : 1;
      }
    }
    INFO("varied=" << varied);
    CHECK(outOfBounds == 0);
    CHECK(varied > 1000);

    // Structural copy errors (D180, Paul 2026-12-04): structural change comes only from the
    // program mutating. The copy changes no locus or axon record and moves no bond (until then:
    // each record at the dial, a changed record set in 60..220 of 400 copies, bonds re-seated);
    // the program changes at the dial per instruction, so most copies' programs differ.
    int structural = 0;
    int bondsFailed = 0;
    int bondsReseated = 0;
    int programChanged = 0;
    int programBreached = 0;
    for (int i = 0; i < 400; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 9000);
      evolab::GenomeCopyReport report;
      const evolab::Genome c = evolab::copyGenomeWithEntropy(
          germline, rng,
          evolab::GenomeCopyRates{0.0f, evolab::misalignmentRate(evolab::kEntropyRate)}, {},
          &report);
      structural += (c.morphology.loci.size() != germline.morphology.loci.size() ||
                     c.axons.size() + static_cast<std::size_t>(report.axonsRemoved) !=
                         germline.axons.size())
                        ? 1
                        : 0;
      bondsFailed += report.bondsFailed;
      bondsReseated += report.bondsReseated;
      programChanged += evolab::build::sameProgram(c.program, germline.program) ? 0 : 1;
      programBreached += report.programSegmentsBreached > 0 ? 1 : 0;
    }
    INFO("bondsFailed=" << bondsFailed << " bondsReseated=" << bondsReseated);
    CHECK(bondsReseated == 0);
    CHECK(bondsFailed == 0);
    INFO("structural=" << structural << "/400 programChanged=" << programChanged << "/400");
    CHECK(structural == 0);
    REQUIRE_FALSE(germline.program.empty());
    // D184 (2026-12-04): one copy-error trial per copy bin at the structural rate; only a breached
    // bin's instructions are checked, so a program changes only in a breached copy. D238
    // (2026-12-11): the bins are the program's segments (the runs between SEPs), no longer
    // 64-instruction blocks; the founder holds no SEP, so it is one segment: about 3% of copies
    // are breached (binomial, within 5 sd). Was: blocks = ceil(size / 64). (Until D184:
    // per-instruction trials, P(changed) = 1 - (1 - rate)^(2 x instructions), more than 300 of
    // 400.)
    const double blocks = static_cast<double>(evolab::programSegmentStarts(germline.program).size());
    CHECK(blocks == 1.0);
    const double pBreach =
        1.0 - std::pow(1.0 - static_cast<double>(evolab::misalignmentRate(evolab::kEntropyRate)),
                       blocks);
    INFO("breached=" << programBreached << "/400 expected " << 400.0 * pBreach);
    CHECK(std::fabs(programBreached - 400.0 * pBreach) <=
          5.0 * std::sqrt(400.0 * pBreach * (1.0 - pBreach)));
    CHECK(programChanged <= programBreached);
    CHECK(programChanged > 0);
  }

  // --- Fruiting factory genes (D33, 2026-11-26) ---------------------------------------------

  SECTION("factory genes: gen-0 seeds are the values the factory used before they were genes") {
    const evolab::FruitingGenes& f = germline.fruiting;
    CHECK(f.cord.restLength == evolab::nominalBoneLength(kCell));
    CHECK(f.cord.exitSocket == 0);
    CHECK(axonGenesEqual(f.cord.axon, evolab::axonGenesAtSeed()));
    CHECK(f.placenta.storeCapacity == static_cast<float>(evolab::kStemCellStorageMaxBytes));
    CHECK(f.placenta.storeCapacity == 345600.0f);  // 4 x 48 stem-cell days x 1,800 ticks x 1 B
    const evolab::SkeletonNode stemCell;  // what the placenta was before: a default stem cell
    CHECK(f.placenta.cell.activationBias == stemCell.activationBias);
    CHECK(f.placenta.cell.senseThresholds == stemCell.senseThresholds);  // D165
    CHECK(f.placenta.cell.tasteRadiusFactor == stemCell.tasteRadiusFactor);
    // Push v2 (D57): the placenta is seeded with the computer's hungry / full pair (unjittered).
    // Its drives and socket types (Question 12 revisited with socket types, 2026-11-27 (e); was:
    // every drive 0): its cord ends in its socket 0 and its one feed axon, into the child's
    // first cell (D89, 2026-11-27), leaves its socket 4 (D98: the placenta counts from its cord,
    // whatever bud site the cord leaves; until D98 the gen-0 plan from the computer's bud site 2
    // gave cord 6 and feed 2, read in the parent's frame, QA M1). Those are junctions, and the
    // hungry template drives the feed junction at 1.0; every other drive is 0 and every other
    // socket a vent (no bud site). (Until D89 the placenta fed every cell.)
    REQUIRE(f.placenta.cell.energyRegister.templates.size() == 2);
    const evolab::SocketType J = evolab::SocketType::Junction;
    const evolab::SocketType V = evolab::SocketType::Vent;
    const evolab::SocketTypes expectedTypes = {J, V, V, V, J, V, V, V};
    CHECK(f.placenta.cell.socketTypes == expectedTypes);
    for (std::size_t s = 0; s < evolab::kRegisterSocketCount; ++s) {
      INFO("socket " << s);
      const bool feed = s == 4;
      CHECK(f.placenta.cell.energyRegister.templates[0].drive[s] ==
            evolab::valveLevel(feed ? evolab::kPushComputerHungryDriveSeed
                                    : evolab::kPushEmptySocketDriveSeed));
      CHECK(f.placenta.cell.energyRegister.templates[1].drive[s] ==
            evolab::valveLevel(evolab::kPushEmptySocketDriveSeed));
    }
    CHECK(axonGenesEqual(f.placenta.feedAxon, evolab::axonGenesAtSeed()));
    CHECK(f.buildOrder == nodeOrder(parent));
    // Starting stores: the old fixed endowment water-filled by capacity, computed as before. D194:
    // by the capacities the body lives on (its adult store ceilings, read as the body holds them;
    // the germline's recipes hold the gestation ceilings).
    evolab::Organism sizing = evolab::buildBodyFromGenome(
        evolab::extractGenome(parent, {}, evolab::SetterRead::Body));
    for (evolab::SkeletonNode& n : sizing.nodes) {
      n.store.clear();
    }
    evolab::stem::endowOrganism(sizing, evolab::kParthenogenesisChildEndowmentBytes);
    double total = 0.0;
    for (const evolab::LocusGenes& locus : germline.loci) {
      INFO("locus " << locus.locusId);
      CHECK(locus.startingStore ==
            static_cast<float>(sizing.findNode(locus.locusId)->store.size()));
      total += locus.startingStore;
    }
    CHECK(total <= static_cast<double>(evolab::kParthenogenesisChildEndowmentBytes));
    // The body carries them (so the next extraction reads the same values).
    for (const evolab::SkeletonNode& node : parent.nodes) {
      CHECK(node.startingStoreGene == evolab::genomeLocusGenes(germline, node.id)->startingStore);
    }
    // The cord's socket under the 8-socket rule: the torpedo computer's front and back bones
    // take sockets 0 and 4. Since 2026-11-27 a socket counts only where the placenta has room
    // (GrowthPlacement.hpp): socket 1 (45 degrees) would put it 0.96 from P, inside it, so the
    // lowest available socket is 2 (90 degrees, perpendicular to the body axis: the H).
    evolab::Organism mother = parent;
    evolab::Rng rng(3);
    evolab::ParthenogenesisPassOptions exact;
    exact.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
    exact.forceBudStart = true;
    REQUIRE(evolab::initiateBud(mother, mother.computerNodeId, kCell, tick(room),
                                evolab::kEntropyRate, rng, exact));
    const evolab::SkeletonLink* bone = cordBone(mother);
    REQUIRE(bone != nullptr);
    std::cout << "[budding 0 seeds] cord socket=" << socketOf(mother, *bone) << " angle to body axis="
              << engine::core::kinematics::normalizeAngle(bone->jointAngle - mother.linkFrameYaw) *
                     180.0f / 3.14159265f
              << " deg"
              << " splits=";
    for (const evolab::LocusGenes& locus : germline.loci) {
      std::cout << locus.locusId << ":" << locus.startingStore << ' ';
    }
    std::cout << '\n';
    CHECK(socketOf(mother, *bone) == 2);
    CHECK(bone->restLength == evolab::nominalBoneLength(kCell));
    const evolab::SkeletonNode* placenta = mother.findNode(mother.buds.front().placentaNodeId);
    CHECK(evolab::capacity::storeCapacity(mother, *placenta) == evolab::kStemCellStorageMaxBytes);
  }

  SECTION("factory genes, entropy off: every one is copied exactly through a real birth") {
    // Move every factory gene off its seed first, so an exact copy is not a reseed in disguise.
    evolab::Organism mother = parent;
    evolab::FruitingGenes& f = mother.fruiting;
    f.cord.restLength *= 1.37f;
    f.cord.exitSocket = 2;
    f.cord.axon.feedWeightGene = 0.47f;
    f.cord.axon.ruleB = 0.11f;
    f.placenta.storeCapacity = 280000.0f;
    f.placenta.cell.tasteRadiusFactor = 0.5f;
    f.placenta.cell.activationBias = 0.31f;
    f.placenta.feedAxon.feedWeightGene = 0.29f;
    // A mutant order that keeps the mouth first: the child grows back from its first cell with
    // its north toward the placenta (D88), so a first cell that is not at the kite's north puts
    // the placenta inside the child (RESEARCH-LOG 2026-11-27 (j)). Was the whole order reversed.
    std::reverse(f.buildOrder.begin() + 1, f.buildOrder.end());
    for (evolab::SkeletonNode& node : mother.nodes) {
      node.startingStoreGene += static_cast<float>(node.id) * 3.0f;
    }
    evolab::testsupport::writeBodyIntoPlan(mother);  // the edits are the plan's (D53)
    const evolab::Genome before = evolab::extractGenome(mother);
    evolab::ParthenogenesisPassOptions options;
    options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
    evolab::Rng buildRng(3);
    startProvisionAndBuild(mother, tick(room), buildRng, options);
    requireGenomesEqual(before, mother.buds.front().genome, 0.0f);
    std::vector<evolab::Organism> newborns;
    std::uint32_t nextId = 500;
    evolab::BudReleaseResult result;
    for (std::uint64_t seed = 1; seed < 200 && !result.born; ++seed) {
      evolab::Organism attempt = mother;
      newborns.clear();
      evolab::Rng rng(seed);
      result = evolab::releaseBud(attempt, 0, newborns, room.energon, room.world, kCell, kHeight,
                                  tick(room), nextId, rng);
    }
    REQUIRE(result.born);
    const evolab::Organism& child = newborns.front();
    requireGenomesEqual(before, evolab::extractGenome(child), 1.0e-5f);
    requireFruitingGenesEqual(before.fruiting, child.fruiting);
  }

  SECTION("factory genes, entropy on: each varies within jitter; order and socket mutate") {
    const float r = evolab::chaosJitterRate(evolab::kEntropyRate);
    const evolab::GenomeCopyRates jitterOnly{r, 0.0f};
    int varied = 0;
    int outOfBounds = 0;
    for (int i = 0; i < 200; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 77);
      const evolab::Genome c = evolab::copyGenomeWithEntropy(germline, rng, jitterOnly);
      const evolab::FruitingGenes& p = germline.fruiting;
      const evolab::FruitingGenes& q = c.fruiting;
      const std::vector<std::tuple<float, float, bool>> genes = {
          {q.cord.restLength, p.cord.restLength, false},
          {q.cord.axon.feedWeightGene, p.cord.axon.feedWeightGene, false},
          {q.cord.axon.feedLearnRate, p.cord.axon.feedLearnRate, false},
          {q.cord.axon.believeWeightGene, p.cord.axon.believeWeightGene, true},
          {q.placenta.storeCapacity, p.placenta.storeCapacity, false},
          {q.placenta.cell.tasteRadiusFactor, p.placenta.cell.tasteRadiusFactor, false},
          {q.placenta.cell.activationBias, p.placenta.cell.activationBias, true},
          {q.placenta.feedAxon.feedWeightGene, p.placenta.feedAxon.feedWeightGene, false},
          {q.placenta.feedAxon.ruleA, p.placenta.feedAxon.ruleA, true}};
      for (const auto& [child, par, additive] : genes) {
        outOfBounds += within(child, par, r, additive) ? 0 : 1;
        varied += child != par ? 1 : 0;
      }
      for (std::size_t k = 0; k < c.loci.size(); ++k) {
        outOfBounds +=
            within(c.loci[k].startingStore, germline.loci[k].startingStore, r, false) ? 0 : 1;
        varied += c.loci[k].startingStore != germline.loci[k].startingStore ? 1 : 0;
      }
      // Jitter alone never moves the discrete genes.
      outOfBounds += q.buildOrder == p.buildOrder ? 0 : 1;
      outOfBounds += q.cord.exitSocket == p.cord.exitSocket ? 0 : 1;
    }
    INFO("varied=" << varied);
    CHECK(outOfBounds == 0);
    CHECK(varied > 2500);  // 15 continuous genes x 200 copies, nearly all moved

    // Build order: since D180 (Paul 2026-12-04) the copy no longer transposes build steps (the
    // program's order is the build order; its draws are still made and discarded): no copy is
    // transposed. Until then one transposition of two adjacent steps per copy at
    // misalignmentRate. The cord's exit socket still shifts at that rate.
    constexpr int kCopies = 4000;
    int transposed = 0;
    int socketMoved = 0;
    for (int i = 0; i < kCopies; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 31000);
      const evolab::Genome c = evolab::copyGenomeWithEntropy(
          germline, rng,
          evolab::GenomeCopyRates{0.0f, evolab::misalignmentRate(evolab::kEntropyRate)});
      std::vector<std::uint32_t> kept;
      for (std::uint32_t id : c.fruiting.buildOrder) {
        if (std::find(germline.fruiting.buildOrder.begin(), germline.fruiting.buildOrder.end(),
                      id) != germline.fruiting.buildOrder.end()) {
          kept.push_back(id);
        }
      }
      std::vector<std::uint32_t> source;
      for (std::uint32_t id : germline.fruiting.buildOrder) {
        if (evolab::genomeLocus(c, id) != nullptr) {
          source.push_back(id);
        }
      }
      transposed += kept != source ? 1 : 0;
      socketMoved += c.fruiting.cord.exitSocket != germline.fruiting.cord.exitSocket ? 1 : 0;
      // Always a permutation of the copy's loci.
      std::vector<std::uint32_t> a = c.fruiting.buildOrder;
      std::vector<std::uint32_t> b;
      for (const evolab::StemLocusSpec& l : c.morphology.loci) {
        b.push_back(l.nodeId);
      }
      std::sort(a.begin(), a.end());
      std::sort(b.begin(), b.end());
      outOfBounds += a == b ? 0 : 1;
    }
    const double p = evolab::misalignmentRate(evolab::kEntropyRate);
    const double mean = kCopies * p;
    const double sd = std::sqrt(kCopies * p * (1.0 - p));
    std::cout << "[budding 0 order] copies=" << kCopies << " transposed=" << transposed
              << " socketMoved=" << socketMoved << " expected=" << mean << " sd=" << sd << '\n';
    CHECK(outOfBounds == 0);
    CHECK(transposed == 0);  // D180: was within the rate's band (mean - 5 sd .. mean + 4 sd)
    CHECK(std::abs(static_cast<double>(socketMoved) - mean) <= 4.0 * sd);
  }

  SECTION("factory genes, hand-mutated: the child is built in that order, with those stores, "
          "on a cord of that length, by a placenta of that capacity") {
    evolab::Organism mother = parent;
    // Mutant gene values (not tuned constants), set on the body the genome is read from.
    std::vector<std::uint32_t> order = nodeOrder(mother);
    // The mouth kept first (D88; see "entropy off" above): M, C, A, P. Was C, A, P, M.
    std::reverse(order.begin() + 1, order.end());
    std::swap(order[2], order[3]);
    mother.fruiting.buildOrder = order;
    mother.fruiting.cord.restLength = evolab::nominalBoneLength(kCell) * 1.6f;
    mother.fruiting.placenta.storeCapacity = 250000.0f;
    std::map<std::uint32_t, std::uint32_t> share;
    for (evolab::SkeletonNode& node : mother.nodes) {
      node.startingStoreGene = 100.0f + 1000.0f * static_cast<float>(node.id);  // not the split
      share[node.id] = static_cast<std::uint32_t>(node.startingStoreGene);
    }
    evolab::testsupport::writeBodyIntoPlan(mother);  // the edits are the plan's (D53)
    evolab::ParthenogenesisPassOptions exact;
    exact.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
    exact.forceBudStart = true;
    evolab::Rng rng(5);
    REQUIRE(evolab::initiateBud(mother, mother.computerNodeId, kCell, tick(room),
                                evolab::kEntropyRate, rng, exact));
    const evolab::SkeletonLink* bone = cordBone(mother);
    REQUIRE(bone != nullptr);
    CHECK(bone->restLength == mother.fruiting.cord.restLength);
    evolab::SkeletonNode* placenta = mother.findNode(mother.buds.front().placentaNodeId);
    CHECK(evolab::capacity::storeCapacity(mother, *placenta) == 250000u);
    placenta->store.assign(200000u, evolab::kNeuronConfidenceNeutral);
    placenta->ledgerBirthIn += placenta->store.size();
    std::vector<std::uint32_t> builtLoci;
    while (!evolab::budPlanComplete(mother.buds.front())) {
      const evolab::BudState& bud = mother.buds.front();
      const std::uint64_t outBefore = mother.findNode(bud.placentaNodeId)->ledgerBirthOut;
      REQUIRE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, rng));
      // The cell just built: the one whose node id is newest.
      std::uint32_t locus = 0;
      std::uint32_t newest = 0;
      const evolab::BudState& after = mother.buds.front();
      for (std::size_t i = 0; i < after.builtNodeIds.size(); ++i) {
        if (after.builtNodeIds[i] > newest) {
          newest = after.builtNodeIds[i];
          locus = after.genome.morphology.loci[i].nodeId;
        }
      }
      builtLoci.push_back(locus);
      const std::uint64_t moved = mother.findNode(after.placentaNodeId)->ledgerBirthOut - outBefore;
      INFO("locus " << locus);
      CHECK(moved == share[locus]);  // the locus's own starting store left the placenta
      const evolab::SkeletonNode* cell = mother.findNode(newest);
      CHECK(cell->ledgerBirthIn <= share[locus]);  // less the hop's entropy
      CHECK(static_cast<double>(cell->ledgerBirthIn) >= share[locus] * 0.9);
    }
    // D177 (2026-12-04): the cells are built in the order the bud's program grows them (its
    // build tree, programGrowths), not in the build-order gene's: that gene no longer orders the
    // build (the old builder read it). Was CHECK(builtLoci == order).
    {
      std::vector<std::uint32_t> programOrder;
      for (const evolab::ProgramGrowth& g : evolab::programGrowths(mother.buds.front().genome)) {
        programOrder.push_back(g.locusId);
      }
      CHECK(builtLoci == programOrder);
      CHECK(mother.buds.front().genome.fruiting.buildOrder == order);  // still inherited as is
    }
    CHECK(evolab::stem::ledgerImbalancedNodes(mother) == 0);
  }

  SECTION("factory genes: a child's own bud uses its inherited genes, not the seeds") {
    evolab::Organism mother = parent;
    // Off its seed, but no shorter than a cell diameter: since 2026-11-27 a placenta is placed
    // only where it has room (GrowthPlacement.hpp), and a cord of 0.8 x nominal (1.01, under the
    // 1.2 diameter) put it inside its hub, so no socket could hold one.
    mother.fruiting.cord.restLength = evolab::nominalBoneLength(kCell) * 1.15f;
    // Socket types (D71): the forced start scans bud sites only. A mutant second bud site on the
    // computer's socket pointing along the body frame's socket 3 (south-east) lets the inherited
    // exit-socket gene choose between two. (Was socket 6, the torpedo's free socket; on the kite
    // C 6 holds the bond to P, so it is never empty. Since D98 the computer counts from M, so the
    // socket is read in its own count.)
    const std::uint8_t second =
        evolab::testsupport::socketFacing(mother, mother.computerNodeId, 3);
    mother.fruiting.cord.exitSocket = second;
    mother.findNode(mother.computerNodeId)->socketTypes[second] = evolab::SocketType::BudSite;
    mother.fruiting.cord.axon.feedWeightGene = 0.52f;
    mother.fruiting.placenta.storeCapacity = 300001.0f;
    mother.fruiting.placenta.cell.tasteRadiusFactor = 0.4f;
    mother.fruiting.placenta.feedAxon.feedWeightGene = 0.27f;
    std::vector<std::uint32_t> order = nodeOrder(mother);
    // The mouth kept first (D88; see "entropy off" above): M, P, C, A. Was A, P, C, M.
    std::rotate(order.begin() + 1, order.begin() + 2, order.end());
    mother.fruiting.buildOrder = order;
    evolab::testsupport::writeBodyIntoPlan(mother);  // the edits are the plan's (D53)
    evolab::ParthenogenesisPassOptions exact;
    exact.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
    exact.forceBudStart = true;
    evolab::Rng buildRng(8);
    startProvisionAndBuild(mother, tick(room), buildRng, exact);
    std::vector<evolab::Organism> newborns;
    std::uint32_t nextId = 600;
    evolab::BudReleaseResult result;
    for (std::uint64_t seed = 1; seed < 200 && !result.born; ++seed) {
      evolab::Organism attempt = mother;
      newborns.clear();
      evolab::Rng rng(seed);
      result = evolab::releaseBud(attempt, 0, newborns, room.energon, room.world, kCell, kHeight,
                                  tick(room), nextId, rng);
    }
    REQUIRE(result.born);
    evolab::Organism child = newborns.front();
    CHECK(child.fruiting.buildOrder == order);
    // The child fruits: its cord, placenta and plan come from its inherited genes.
    evolab::Rng rng(9);
    REQUIRE(evolab::initiateBud(child, child.computerNodeId, kCell, tick(room),
                                evolab::kEntropyRate, rng, exact));
    const evolab::SkeletonLink* bone = cordBone(child);
    REQUIRE(bone != nullptr);
    CHECK(bone->restLength == mother.fruiting.cord.restLength);
    CHECK(socketOf(child, *bone) == 3);
    const evolab::BudState& bud = child.buds.front();
    const evolab::NeuralAxon* cord = child.findNeuralAxonById(bud.cordAxonId);
    REQUIRE(cord != nullptr);
    CHECK(cord->cord);
    CHECK(cord->feedWeightGene == 0.52f);
    const evolab::SkeletonNode* placenta = child.findNode(bud.placentaNodeId);
    CHECK(evolab::capacity::storeCapacity(child, *placenta) == 300001u);
    CHECK(placenta->tasteRadiusFactor == 0.4f);
    CHECK(bud.genome.fruiting.buildOrder == order);
    CHECK(bud.genome.fruiting.placenta.feedAxon.feedWeightGene == 0.27f);
    // Its first build step (fed by the placenta) uses the placenta's feed-axon gene.
    evolab::SkeletonNode* p = child.findNode(bud.placentaNodeId);
    p->store.assign(200000u, evolab::kNeuronConfidenceNeutral);
    p->ledgerBirthIn += p->store.size();
    REQUIRE(evolab::testsupport::growNextBudCell(child, 0, evolab::kEntropyRate, rng));
    bool fedByFeedGene = false;
    for (const evolab::NeuralAxon& a : child.neuralAxons) {
      fedByFeedGene = fedByFeedGene || (a.srcNodeId == bud.placentaNodeId && !a.cord &&
                                        a.feedWeightGene == 0.27f);
    }
    CHECK(fedByFeedGene);
  }
}

// Review fix (2026-11-25): the chirality gene is signed with gen-0 value 0, so its copy error is
// additive. A multiplicative error held it at exactly 0 forever.
TEST_CASE("budding 0b: the chirality gene moves from 0 with entropy, and only then",
          "[budding][part][gate1]") {
  CleanRoom room;
  evolab::Genome germline = evolab::extractGenome(*room.camper());
  germline.organism.tumbleChiralityBias = 0.0f;  // the gen-0 value

  SECTION("entropy off: exactly 0 through copy, build and extract") {
    evolab::Rng rng(1);
    const evolab::GenomeCopyRates off{0.0f, 0.0f};
    const evolab::Genome copy = evolab::copyGenomeWithEntropy(germline, rng, off);
    CHECK(copy.organism.tumbleChiralityBias == 0.0f);
    const evolab::Organism body = evolab::buildBodyFromGenome(copy);
    CHECK(body.tumbleChiralityBias == 0.0f);
    CHECK(evolab::extractGenome(body).organism.tumbleChiralityBias == 0.0f);
  }

  SECTION("entropy on: it moves, both ways, within the additive bound") {
    const float r = evolab::chaosJitterRate(evolab::kEntropyRate);
    const evolab::GenomeCopyRates jitterOnly{r, 0.0f};
    int moved = 0;
    int positive = 0;
    int negative = 0;
    int outOfBounds = 0;
    for (int i = 0; i < 200; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 31);
      const evolab::Genome c = evolab::copyGenomeWithEntropy(germline, rng, jitterOnly);
      const float v = c.organism.tumbleChiralityBias;
      moved += v != 0.0f ? 1 : 0;
      positive += v > 0.0f ? 1 : 0;
      negative += v < 0.0f ? 1 : 0;
      outOfBounds += within(v, 0.0f, r, true) ? 0 : 1;
      // Round trip: the built body carries the moved value, and extracting gives it back.
      const evolab::Organism body = evolab::buildBodyFromGenome(c);
      CHECK(evolab::extractGenome(body).organism.tumbleChiralityBias == v);
    }
    CHECK(moved == 200);
    CHECK(positive > 50);
    CHECK(negative > 50);
    CHECK(outOfBounds == 0);
  }

  SECTION("gen-0 spawn: the seed 0 is jittered additively") {
    int moved = 0;
    int outOfBounds = 0;
    for (int i = 0; i < 200; ++i) {
      evolab::Organism o = evolab::makeCamperOrganism(
          1, 0.0f, 0.0f, 1.0f, 0, 0,
          evolab::nominalBoneLength(kCell));  // D177: a 1.0 side has no room to grow
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 501);
      o.finalizeSpawn(evolab::kEntropyRate, rng);
      moved += o.tumbleChiralityBias != 0.0f ? 1 : 0;
      outOfBounds += within(o.tumbleChiralityBias, evolab::kDefaultTumbleChiralityBias,
                            evolab::signedGeneJitter(evolab::kEntropyRate), true)
                         ? 0
                         : 1;
    }
    CHECK(moved == 200);
    CHECK(outOfBounds == 0);
  }
}

TEST_CASE("budding 1: fed every tick, a camper buds, builds a child and abscises",
          "[budding][part][.aspire]") {
  CleanRoom room;
  BirthTimeline timeline;

  // Gen-0 does not fruit (push v2, D57): there is no trigger, and every gen-0 drive on an empty
  // socket is 0, so no sac is ever filled.
  std::cout << "--- budding 1: gen-0 seeds (no drive on an empty socket) ---\n";
  runGestation(room, 20000, timeline, 4000);
  const bool natural = timeline.budStart.has_value();
  std::cout << "[natural] budStarted=" << (natural ? "yes" : "no")
            << " hubFillNow=" << (room.camper() != nullptr ? hubFill(*room.camper()) : 0.0f)
            << '\n';
  CHECK_FALSE(natural);

  // A computer that drives its empty socket 2 (a mutant gene value) fruits by the push rule:
  // the sac fills, the placenta is built there, and the drive then flows down the cord. (Socket 1
  // until 2026-11-27: it has no room for a placenta, 0.96 from P, so a drive there now delivers
  // nothing; GrowthPlacement.hpp.)
  std::cout << "--- budding 1: the computer drives its empty socket 2 at 1.0 ---\n";
  {
    // The computer's bud site, read off its socket types (gen-0: socket 2; was a literal 2).
    evolab::Organism* found = room.population.findById(room.camperId);
    REQUIRE(found != nullptr);  // a lost body fails the test instead of crashing it
    evolab::Organism& camper = *found;
    const std::uint8_t site = evolab::testsupport::budSiteSocket(camper, camper.computerNodeId);
    REQUIRE(site != evolab::kNoSocket);
    driveHubSocket(camper, site, 1.0f);
  }
  timeline = {};
  runGestation(room, 60000, timeline, 2000);

  // Physics gates: a bud started, its cord carried the hub's drive, its placenta built cells.
  REQUIRE(timeline.budStart.has_value());
  CHECK(!timeline.buildSteps.empty());
  // The title's claim: a child is built and abscises. Until 2026-11-28 a missing birth was only a
  // WARN, so the case passed without its claim (audit 2026-11-27). It is a CHECK now: when no
  // child is born within the horizon the case fails, and the timeline below says how far the
  // gestation got (QA 2026-11-27 B1: gen-0 does not complete a birth on its own yet).
  CHECK(timeline.birth.has_value());
  if (timeline.birth.has_value()) {
    const evolab::Organism* child = room.population.findById(timeline.childId);
    REQUIRE(child != nullptr);
    CHECK(evolab::organismHasCampNeuronFloor(*child));
    CHECK(evolab::countDanglingAxons(*child) == 0);
    // The parent survives the birth.
    for (int t = 0; t < 600; ++t) {
      room.step();
    }
    const evolab::Organism* parent = room.camper();
    REQUIRE(parent != nullptr);
    CHECK(parent->alive);
    CHECK(evolab::organismHasCampNeuronFloor(*parent));
  }

  std::cout << "[budding 1] budStart=" << *timeline.budStart << " steps=";
  for (std::uint64_t s : timeline.buildSteps) {
    std::cout << s << ' ';
  }
  std::cout << "birth=" << (timeline.birth ? static_cast<long long>(*timeline.birth) : -1LL)
            << " childStoreAtBirth=" << timeline.childStoreAtBirth
            << " parentStoreAtBirth=" << timeline.parentStoreAtBirth
            << " parentHubAtBirth=" << timeline.parentHubAtBirth
            << " ledgerBad=" << room.ledgerBad << " passDrift=" << room.passDriftAbs
            << " noBiteTicksChecked=" << room.conservationTicksChecked
            << " noBiteDrift=" << room.conservationDriftAbs << '\n';
  CHECK(room.ledgerBad == 0);
  CHECK(room.nonFinitePoses == 0);
  CHECK(room.passDriftAbs == 0);
  CHECK(room.conservationDriftAbs == 0);
}

TEST_CASE("budding 2: food cut mid-gestation, the bud starves and the parent survives",
          "[budding][part][.aspire]") {
  SECTION("food cut after the bud's first cell: outcome measured, physics gated") {
    CleanRoom room;
    // The forced bud's cord takes socket 2 (the first with room for its placenta since
    // 2026-11-27; socket 1 before); the hub drives it (a mutant gene value).
    {
      evolab::Organism& camper = *room.population.findById(room.camperId);
      const std::uint8_t site = evolab::testsupport::budSiteSocket(camper, camper.computerNodeId);
      REQUIRE(site != evolab::kNoSocket);
      driveHubSocket(camper, site, 1.0f);  // the bud site (gen-0: socket 2; was a literal)
    }
    evolab::ParthenogenesisPassOptions options;
    options.forceBudStart = true;
    room.population.setReproductionOptions(options);
    BirthTimeline timeline;
    bool released = false;
    runGestation(room, 80000, timeline, 2000, 1, &released);
    REQUIRE(timeline.budStart.has_value());
    const evolab::Organism* parent = room.camper();
    const bool parentAlive = parent != nullptr && parent->alive;
    std::cout << "[budding 2] budStart=" << *timeline.budStart << " endTick=" << tick(room)
              << " born=" << timeline.birth.has_value() << " released=" << released
              << " parentAlive=" << parentAlive
              << " parentStore=" << (parent != nullptr ? organismStore(*parent) : 0)
              << " ledgerBad=" << room.ledgerBad << " passDrift=" << room.passDriftAbs
              << " noBiteTicksChecked=" << room.conservationTicksChecked
              << " noBiteDrift=" << room.conservationDriftAbs << '\n';
    // The title's claim (until 2026-11-28 a WARN): the starved bud is released and the parent
    // lives.
    CHECK(released);
    CHECK(parentAlive);
    CHECK_FALSE(timeline.birth.has_value());
    CHECK(room.ledgerBad == 0);
    CHECK(room.nonFinitePoses == 0);
    CHECK(room.passDriftAbs == 0);
    CHECK(room.conservationTicksChecked > 1000);  // starvation runs without bites
    CHECK(room.conservationDriftAbs == 0);
  }

  SECTION("a parent that does not drive the cord: the placenta dies of debt, is released, parent "
          "lives") {
    CleanRoom room;
    // Push v2: the gen-0 hub's drive on the cord's socket (an empty socket at gen 0) is 0, so the
    // cord never carries energy (was the mutant pumpGain 0).
    evolab::ParthenogenesisPassOptions options;
    options.forceBudStart = true;
    room.population.setReproductionOptions(options);
    BirthTimeline timeline;
    bool released = false;
    runGestation(room, 2000, timeline, 0, -1, &released);
    REQUIRE(timeline.budStart.has_value());
    REQUIRE(released);
    const evolab::Organism* parent = room.camper();
    REQUIRE(parent != nullptr);
    CHECK(parent->alive);
    CHECK(evolab::organismHasCampNeuronFloor(*parent));
    CHECK(parent->buds.empty());
    int liveStem = 0;
    for (const evolab::SkeletonNode& node : parent->nodes) {
      liveStem += node.alive && node.neuron == NeuronType::None ? 1 : 0;
    }
    CHECK(liveStem == 0);
    // Clean or failed cut (2026-11-26: a dead placenta is reabsorbed by the host), the body is
    // back to its four cells with no open end.
    const int dangling = evolab::countDanglingAxons(*parent);
    INFO("nodes=" << parent->nodes.size() << " dangling=" << dangling);
    CHECK(parent->nodes.size() == 4);
    CHECK(dangling == 0);
    for (int t = 0; t < 600; ++t) {
      room.step();
    }
    parent = room.camper();
    REQUIRE(parent != nullptr);
    CHECK(parent->alive);
    CHECK(room.ledgerBad == 0);
    CHECK(room.passDriftAbs == 0);
    std::cout << "[budding 2b] budStart=" << *timeline.budStart
              << " parentNodes=" << parent->nodes.size()
              << " dangling=" << evolab::countDanglingAxons(*parent) << '\n';
  }
}

// The passive cut fails at the world entropy rate. A clean cut releases the child and the host
// reabsorbs the dead placenta (D45: node, cord bone and cord axon removed, so the socket is free
// and no open end remains). A failed cut makes a colony (2026-11-26, Paul; supersedes D28's
// dead-placenta outcome): nothing is released, the child stays bonded through the live placenta
// on its pumped cord, and either computer can fruit again (covered in budding 6).
TEST_CASE("budding 3: the passive cut fails at the world entropy rate", "[budding][part][gate1]") {
  CleanRoom room;
  const evolab::Organism base = *room.camper();
  evolab::Organism parent = base;
  evolab::Rng setup(5);
  // The copy's entropy off: this test is about the cut, and a structural copy error (which
  // drops a locus at misalignmentRate) would make every trial a non-viable release instead.
  evolab::ParthenogenesisPassOptions exactCopy;
  exactCopy.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  exactCopy.forceBudStart = true;  // a second fruiting is judged on the socket, not the fill
  startProvisionAndBuild(parent, tick(room), setup, exactCopy);
  const std::uint32_t placentaId = parent.buds.front().placentaNodeId;
  const std::uint32_t cordId = parent.buds.front().cordAxonId;
  const std::uint32_t hubId = parent.computerNodeId;
  const std::size_t budCells = parent.buds.front().builtNodeIds.size();
  const std::size_t placentaStoreAtCut = parent.findNode(placentaId)->store.size();
  const evolab::Organism attached = parent;
  int joinsIntoPlacenta = 0;
  for (const evolab::NeuralAxon& axon : parent.neuralAxons) {
    const auto& built = parent.buds.front().builtNodeIds;
    joinsIntoPlacenta += axon.dstNodeId == placentaId &&
                                 std::find(built.begin(), built.end(), axon.srcNodeId) != built.end()
                             ? 1
                             : 0;
  }

  // After a clean cut the parent is the body it had before it fruited: same cells, bones, axons.
  const auto backToBase = [&](const evolab::Organism& o) {
    int bad = 0;
    bad += o.nodes.size() == base.nodes.size() ? 0 : 1;
    bad += o.skeletonLinks().size() == base.skeletonLinks().size() ? 0 : 1;
    bad += o.neuralAxons.size() == base.neuralAxons.size() ? 0 : 1;
    bad += o.findNode(placentaId) == nullptr ? 0 : 1;
    for (const evolab::SkeletonNode& node : o.nodes) {
      bad += node.alive ? 0 : 1;  // no dead cell left on the parent
    }
    for (const evolab::SkeletonLink& link : o.skeletonLinks()) {
      bad += link.childNodeId == placentaId ? 1 : 0;  // the cord bone is gone: the socket is free
    }
    bad += evolab::countDanglingAxons(o) == 0 ? 0 : 1;  // no open end
    return bad;
  };
  // After a failed cut the body is the attached bud, kept whole: every cell, bone and axon.
  const auto colonyKept = [&](const evolab::Organism& o) {
    int bad = 0;
    bad += o.nodes.size() == attached.nodes.size() ? 0 : 1;
    bad += o.skeletonLinks().size() == attached.skeletonLinks().size() ? 0 : 1;
    bad += o.neuralAxons.size() == attached.neuralAxons.size() ? 0 : 1;
    for (const evolab::SkeletonNode& node : o.nodes) {
      bad += node.alive ? 0 : 1;
    }
    const evolab::NeuralAxon* cord = o.findNeuralAxonById(cordId);
    bad += cord != nullptr && cord->cord && cord->srcNodeId == hubId &&
                   cord->dstNodeId == placentaId
               ? 0
               : 1;
    bad += o.buds.empty() ? 0 : 1;
    bad += evolab::countDanglingAxons(o) == 0 ? 0 : 1;
    return bad;
  };

  constexpr int kTrials = 4000;
  int failed = 0;
  int born = 0;
  int colonies = 0;
  int bad = 0;
  std::uint64_t fieldOnClean = 0;
  int clean = 0;
  std::uint32_t nextId = 1000;
  for (int trial = 0; trial < kTrials; ++trial) {
    evolab::Organism copy = parent;
    std::vector<evolab::Organism> newborns;
    evolab::Rng rng(static_cast<std::uint64_t>(trial) + 1);
    const std::int64_t before = organismEnergy(copy);
    const std::uint64_t hubInBefore = copy.findNode(hubId)->ledgerAxonIn;
    const std::uint64_t fieldBefore = copy.ledgerReleasedToField;
    const evolab::BudReleaseResult result = evolab::releaseBud(
        copy, 0, newborns, room.energon, room.world, kCell, kHeight, tick(room), nextId, rng);
    born += result.born ? 1 : 0;
    colonies += result.colony ? 1 : 0;
    bad += result.born == result.colony ? 1 : 0;  // a viable bud is one or the other
    bad += result.colony == result.cutFailed ? 0 : 1;
    std::int64_t after = organismEnergy(copy);
    for (const evolab::Organism& child : newborns) {
      after += organismEnergy(child);
      // D236: a bud cell's joins into the placenta open there and go with the child as free
      // sticks (until D236 they went into the water at the cut); nothing else is left open.
      bad += evolab::countDanglingAxons(child) != joinsIntoPlacenta ? 1 : 0;
      bad += evolab::stem::ledgerImbalancedNodes(child) != 0 ? 1 : 0;
      bad += evolab::axonGraphLegal(child) ? 0 : 1;
    }
    // Abscission is free: nothing is lost or made (stores + booked heat + booked field release).
    bad += after != before ? 1 : 0;
    bad += evolab::stem::ledgerImbalancedNodes(copy) != 0 ? 1 : 0;
    bad += evolab::axonGraphLegal(copy) ? 0 : 1;
    bad += copy.buds.empty() ? 0 : 1;
    const std::uint64_t hubGot = copy.findNode(hubId)->ledgerAxonIn - hubInBefore;
    const std::uint64_t toField = copy.ledgerReleasedToField - fieldBefore;
    if (result.cutFailed) {
      ++failed;
      bad += newborns.empty() ? 0 : 1;  // nothing released
      bad += colonyKept(copy);
      bad += toField == 0 ? 0 : 1;
      bad += hubGot == 0 ? 0 : 1;
    } else {
      ++clean;
      bad += newborns.size() == 1 ? 0 : 1;
      // D236 (2026-12-11): the placenta is withdrawn up its cord into the hub (until D236 it was
      // cut free and its store burst into the water, and nothing returned to the hub). The hub
      // uses what comes back (its store spent each tick) so its room never stops it.
      bad += copy.withdrawals.size() == 1 ? 0 : 1;
      evolab::Rng withdrawRng(static_cast<std::uint64_t>(trial) + 7);
      for (int t = 0; t < 200000 && !copy.withdrawals.empty(); ++t) {
        evolab::stem::withdrawPlacentas(copy, room.energon, evolab::kEntropyRate, withdrawRng);
        evolab::SkeletonNode* hub = copy.findNode(hubId);
        evolab::stem::spendFromCell(copy, *hub, static_cast<std::uint32_t>(hub->store.size()));
      }
      bad += copy.withdrawals.empty() ? 0 : 1;
      bad += evolab::stem::ledgerImbalancedNodes(copy) != 0 ? 1 : 0;
      const std::uint64_t hubBack = copy.findNode(hubId)->ledgerAxonIn - hubInBefore;
      const std::uint64_t toFieldAfter = copy.ledgerReleasedToField - fieldBefore;
      fieldOnClean += toFieldAfter;
      bad += backToBase(copy);
      bad += hubBack > 0 ? 0 : 1;        // the placenta came back to the hub
      bad += toFieldAfter == 0 ? 0 : 1;  // and none of it went into the water
    }
    room.energon.purgeDepletedBlobs();
  }
  const double p = evolab::abscissionFailRate(evolab::kEntropyRate);
  const double mean = kTrials * p;
  const double sd = std::sqrt(kTrials * p * (1.0 - p));
  std::cout << "[budding 3] trials=" << kTrials << " joinsIntoPlacenta=" << joinsIntoPlacenta
            << " failedCuts=" << failed
            << " expected=" << mean << " sd=" << sd << " born=" << born
            << " colonies=" << colonies << " bad=" << bad
            << " placentaStoreAtCut=" << placentaStoreAtCut << " budCells=" << budCells
            << " meanFieldOnClean="
            << (clean > 0 ? static_cast<double>(fieldOnClean) / clean : 0.0) << '\n';
  CHECK(born + colonies == kTrials);
  CHECK(colonies == failed);
  CHECK(bad == 0);
  CHECK(std::abs(static_cast<double>(failed) - mean) <= 4.0 * sd);
}

TEST_CASE("budding 4: one sac per computer: no second bud while its own is in progress",
          "[budding][part][.aspire]") {
  // Test-only forcing: the capacity gate is skipped, so the sac is the gate that matters.
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  // Exact copies (integrator, 2026-11-27): this test is about the one-sac rule, not copy entropy.
  // With entropy on, whether the fixture's plan can be placed depends on the seed (about 4% of
  // kite copies are blocked), and the perceptor's cone genes moved the draws onto a blocked copy.
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};

  SECTION("direct: blocked while in progress, free again after the bud is born or fails") {
    CleanRoom room;
    const std::uint64_t now = tick(room);
    const auto eligible = [&](const evolab::Organism& o) {
      const evolab::SkeletonNode* hub = o.findNode(o.computerNodeId);
      REQUIRE(hub != nullptr);
      return evolab::budInitiationEligible(o, *hub, room.world, kCell, now, options);
    };
    // Born: a full bud reaches abscission.
    {
      evolab::Organism parent = *room.camper();
      REQUIRE(eligible(parent));  // no age or refractory gate, even at birth
      evolab::Rng rng(11);
      startProvisionAndBuild(parent, now, rng, options);
      CHECK_FALSE(eligible(parent));  // its own bud is in progress
      CHECK(evolab::computerHasBud(parent, parent.computerNodeId));
      std::vector<evolab::Organism> newborns;
      std::uint32_t nextId = 700;
      const evolab::BudReleaseResult result = evolab::releaseBud(
          parent, 0, newborns, room.energon, room.world, kCell, kHeight, now, nextId, rng);
      REQUIRE(result.born);
      CHECK(parent.buds.empty());
      CHECK(eligible(parent));  // the same tick, no wait
      CHECK(evolab::stem::ledgerImbalancedNodes(parent) == 0);
    }
    // Failed: a bud released before its plan is complete (not viable).
    {
      evolab::Organism parent = *room.camper();
      evolab::Rng rng(12);
      REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, now, evolab::kEntropyRate,
                                  rng, options));
      CHECK_FALSE(eligible(parent));
      std::vector<evolab::Organism> newborns;
      std::uint32_t nextId = 800;
      const evolab::BudReleaseResult result = evolab::releaseBud(
          parent, 0, newborns, room.energon, room.world, kCell, kHeight, now, nextId, rng);
      REQUIRE_FALSE(result.born);
      CHECK(parent.buds.empty());
      CHECK(eligible(parent));
      CHECK(evolab::stem::ledgerImbalancedNodes(parent) == 0);
    }
  }

  SECTION("through the pass: a new bud starts only once the last one is released") {
    CleanRoom room;
    // As in budding 2b: the gen-0 hub does not drive the cord's socket, so every placenta dies
    // of debt soon and the bud is released, giving several start / release cycles in a short run.
    room.population.setReproductionOptions(options);
    // The computer's own buds (hub = the computer), by placenta id. Since 2026-11-27 (D65) a
    // placenta may fruit too, so the organism's bud list also holds its placentas' buds; this
    // rule is about the computer's.
    // A bud is identified by its placenta id and its start tick: a placenta released and a new
    // one started in the same pass can take the same node id (freshNodeId), so the id alone
    // missed such a restart (2026-11-27 (e): with socket types the placenta no longer fruits, the
    // forced cycle is a few ticks long and every restart reused the id).
    using BudKey = std::pair<std::uint32_t, std::uint64_t>;
    const auto computerBuds = [](const evolab::Organism& o) {
      std::vector<BudKey> placentas;
      for (const evolab::BudState& bud : o.buds) {
        if (bud.hubNodeId == o.computerNodeId) {
          placentas.emplace_back(bud.placentaNodeId, bud.startTick);
        }
      }
      return placentas;
    };
    std::vector<std::uint64_t> starts;
    int releases = 0;
    int startsWhileInProgress = 0;
    int moreThanOneBud = 0;
    std::vector<BudKey> budsBefore;
    for (int t = 0; t < 3000; ++t) {
      room.step();
      const evolab::Organism* camper = room.camper();
      REQUIRE(camper != nullptr);
      const std::vector<BudKey> budsNow = computerBuds(*camper);
      const auto had = [](const std::vector<BudKey>& v, const BudKey& id) {
        return std::find(v.begin(), v.end(), id) != v.end();
      };
      int ended = 0;
      for (const BudKey& id : budsBefore) {
        ended += had(budsNow, id) ? 0 : 1;
      }
      releases += ended;
      int started = 0;
      for (const BudKey& id : budsNow) {
        started += had(budsBefore, id) ? 0 : 1;
      }
      if (started > 0) {
        starts.push_back(tick(room));
        // A start needs the computer's previous bud (if any) to have ended in this pass, before
        // initiation (release runs first).
        if (budsBefore.size() > static_cast<std::size_t>(ended)) {
          ++startsWhileInProgress;
        }
      }
      moreThanOneBud += budsNow.size() > 1 ? 1 : 0;
      budsBefore = budsNow;
    }
    std::cout << "[budding 4] starts=" << starts.size() << " releases=" << releases
              << " startsWhileInProgress=" << startsWhileInProgress
              << " ticksWithTwoBuds=" << moreThanOneBud << " firstStarts=";
    for (std::size_t i = 0; i < starts.size() && i < 6; ++i) {
      std::cout << starts[i] << ' ';
    }
    std::cout << " ledgerBad=" << room.ledgerBad << '\n';
    REQUIRE(starts.size() >= 2);  // the gate was actually exercised
    CHECK(startsWhileInProgress == 0);
    CHECK(moreThanOneBud == 0);
    CHECK(releases >= static_cast<int>(starts.size()) - 1);
    CHECK(room.ledgerBad == 0);
    CHECK(room.passDriftAbs == 0);
  }

  SECTION("two computers in one body bud independently") {
    CleanRoom room;
    const evolab::Organism& camper = *room.camper();
    const evolab::SkeletonNode* hub = camper.findNode(camper.computerNodeId);
    REQUIRE(hub != nullptr);
    std::vector<evolab::Organism> population;
    // Its endowment: 400 (the store this fixture always gave) and two placentas' price for each
    // computer (D143: a placenta is about 17,000 now, was 24), water-filled across its cells.
    const auto endowment = static_cast<std::size_t>(
        400 + 4 * evolab::placentaBuildBytes(camper.fruiting, room.world.entropyRate()));
    population.push_back(evolab::makeDualComputerCampOrganism(
        900, hub->worldX, hub->worldZ, hub->worldY, endowment, tick(room),
        evolab::nominalBoneLength(kCell)));
    evolab::Organism& dual = population.front();
    evolab::Rng spawn(21);
    dual.finalizeSpawn(evolab::kEntropyRate, spawn);
    // Laid out at rest: since 2026-11-27 a placenta is placed only where the body has room
    // (GrowthPlacement.hpp), and the factory leaves every cell on one point.
    evolab::layoutNodesFromSkeletonLinks(dual);
    keepDualArmsOnly(dual);
    REQUIRE(dual.findNode(3)->neuron == NeuronType::Computer);
    REQUIRE(dual.findNode(4)->neuron == NeuronType::Computer);
    // Socket types (D71): the gen-0 seed puts a computer's bud site on its socket 2 unless a bond
    // holds it, and the dual factory's arms hold it. Mutant bud sites (fixture) on every socket
    // of each computer with room, so the test is about the per-computer gate.
    REQUIRE(giveBudSite(dual, 3, true) >= 0);
    REQUIRE(giveBudSite(dual, 4, true) >= 0);
    const std::uint64_t now = tick(room);
    const auto eligible = [&](std::uint32_t id) {
      return evolab::budInitiationEligible(dual, *dual.findNode(id), room.world, kCell, now,
                                           options);
    };
    REQUIRE(eligible(3));
    REQUIRE(eligible(4));

    // The first computer buds; the second is not blocked by it.
    evolab::Rng rng(22);
    REQUIRE(evolab::initiateBud(dual, 3, kCell, now, evolab::kEntropyRate, rng, options));
    CHECK_FALSE(eligible(3));
    CHECK(eligible(4));
    REQUIRE(evolab::initiateBud(dual, 4, kCell, now, evolab::kEntropyRate, rng, options));
    CHECK_FALSE(eligible(4));
    REQUIRE(dual.buds.size() == 2);
    CHECK(dual.buds[0].hubNodeId != dual.buds[1].hubNodeId);

    // Releasing the first computer's bud frees only that computer.
    std::vector<evolab::Organism> newborns;
    std::uint32_t nextId = 950;
    const std::size_t first = dual.buds[0].hubNodeId == 3 ? 0 : 1;
    evolab::releaseBud(dual, first, newborns, room.energon, room.world, kCell, kHeight, now,
                       nextId, rng);
    CHECK(eligible(3));
    CHECK_FALSE(eligible(4));
    CHECK(evolab::stem::ledgerImbalancedNodes(dual) == 0);

    // Through the pass: both computers of a fresh dual body start a bud in the same pass, and
    // neither starts a second one on the next.
    std::vector<evolab::Organism> fresh;
    fresh.push_back(evolab::makeDualComputerCampOrganism(
        901, hub->worldX, hub->worldZ, hub->worldY, endowment, tick(room),
        evolab::nominalBoneLength(kCell)));
    evolab::Rng spawn2(23);
    fresh.front().finalizeSpawn(evolab::kEntropyRate, spawn2);
    evolab::layoutNodesFromSkeletonLinks(fresh.front());  // laid out at rest, as above
    keepDualArmsOnly(fresh.front());                         // arms only, as above
    REQUIRE(giveBudSite(fresh.front(), 3, true) >= 0);  // mutant bud sites, as above
    REQUIRE(giveBudSite(fresh.front(), 4, true) >= 0);
    std::uint32_t passId = 960;
    const evolab::ReproductionPassReport r1 = evolab::tickParthenogenesisPass(
        fresh, room.energon, room.world, kCell, kHeight, now, passId, options);
    const evolab::ReproductionPassReport r2 = evolab::tickParthenogenesisPass(
        fresh, room.energon, room.world, kCell, kHeight, now + 1, passId, options);
    std::cout << "[budding 4c] pass1 started=" << r1.budsStarted << " pass2 started="
              << r2.budsStarted << " buds=" << fresh.front().buds.size() << '\n';
    CHECK(r1.budsStarted == 2);
    CHECK(r2.budsStarted == 0);
    CHECK(fresh.front().buds.size() == 2);
    CHECK(r1.energyDrift == 0);
    CHECK(r2.energyDrift == 0);
  }
}

// Twins (2026-11-26): a duplicated axon is a wire of its own. A parent carrying twins passes both
// on through the genome, the bud's build and abscission.
TEST_CASE("budding 5: twin axons pass through fruiting as two wires", "[budding][twins][part][gate1]") {
  CleanRoom room;
  evolab::Organism parent = *room.camper();
  const std::uint32_t C = evolab::kCampComputerId;
  const std::uint32_t M = evolab::kCampMouthId;
  evolab::NeuralAxon twin = *parent.findNeuralAxon(C, M);
  twin.feedWeightGene = 0.61f;
  parent.addNeuralAxon(twin);
  evolab::testsupport::writeBodyIntoPlan(parent);  // the twin is a gene of the plan (D53)
  const evolab::Genome germline = evolab::extractGenome(parent);
  const auto countEdge = [](const evolab::Genome& g, std::uint32_t s, std::uint32_t d) {
    return std::count_if(g.axons.begin(), g.axons.end(), [&](const evolab::AxonGenes& a) {
      return a.srcLocusId == s && a.dstLocusId == d;
    });
  };
  REQUIRE(countEdge(germline, C, M) == 2);

  evolab::ParthenogenesisPassOptions exactCopy;
  exactCopy.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  evolab::Rng rng(31);
  startProvisionAndBuild(parent, tick(room), rng, exactCopy);
  // While attached: two wires between the bud's computer and mouth (other ids in the parent).
  const evolab::BudState& bud = parent.buds.front();
  std::uint32_t budC = 0;
  std::uint32_t budM = 0;
  for (std::size_t i = 0; i < bud.genome.morphology.loci.size(); ++i) {
    budC = bud.genome.morphology.loci[i].nodeId == C ? bud.builtNodeIds[i] : budC;
    budM = bud.genome.morphology.loci[i].nodeId == M ? bud.builtNodeIds[i] : budM;
  }
  int attachedTwins = 0;
  for (const evolab::NeuralAxon& a : parent.neuralAxons) {
    attachedTwins += a.srcNodeId == budC && a.dstNodeId == budM ? 1 : 0;
  }
  CHECK(attachedTwins == 2);

  std::vector<evolab::Organism> newborns;
  std::uint32_t nextId = 1200;
  const evolab::BudReleaseResult result = evolab::releaseBud(
      parent, 0, newborns, room.energon, room.world, kCell, kHeight, tick(room), nextId, rng);
  REQUIRE(result.born);
  const evolab::Organism& child = newborns.front();
  std::vector<const evolab::NeuralAxon*> twins;
  for (const evolab::NeuralAxon& a : child.neuralAxons) {
    if (a.srcNodeId == C && a.dstNodeId == M) {
      twins.push_back(&a);
    }
  }
  REQUIRE(twins.size() == 2);
  CHECK(twins[0]->id != twins[1]->id);
  CHECK((twins[0]->feedWeightGene == 0.61f) != (twins[1]->feedWeightGene == 0.61f));
  CHECK(countEdge(evolab::extractGenome(child), C, M) == 2);
  CHECK(evolab::extractGenome(child).axons.size() == germline.axons.size());
  CHECK(evolab::stem::ledgerImbalancedNodes(child) == 0);
  CHECK(evolab::stem::ledgerImbalancedNodes(parent) == 0);
}

// --- Colonies (2026-11-26, Paul: a failed cut makes a colony) ---------------------------------

namespace {

// Connected pieces of a body (by bones).
int bodyPieceCount(const evolab::Organism& o) {
  std::map<std::uint32_t, std::vector<std::uint32_t>> adjacent;
  for (const evolab::SkeletonLink& link : o.skeletonLinks()) {
    adjacent[link.parentNodeId].push_back(link.childNodeId);
    adjacent[link.childNodeId].push_back(link.parentNodeId);
  }
  std::vector<std::uint32_t> seen;
  int pieces = 0;
  for (const evolab::SkeletonNode& node : o.nodes) {
    if (std::find(seen.begin(), seen.end(), node.id) != seen.end()) {
      continue;
    }
    ++pieces;
    std::vector<std::uint32_t> open{node.id};
    seen.push_back(node.id);
    while (!open.empty()) {
      const std::uint32_t id = open.back();
      open.pop_back();
      for (std::uint32_t next : adjacent[id]) {
        if (std::find(seen.begin(), seen.end(), next) == seen.end()) {
          seen.push_back(next);
          open.push_back(next);
        }
      }
    }
  }
  return pieces;
}

int computersIn(const evolab::Organism& o) {
  int n = 0;
  for (const evolab::SkeletonNode& node : o.nodes) {
    n += node.alive && node.neuron == NeuronType::Computer ? 1 : 0;
  }
  return n;
}

struct ColonyIds {
  std::uint32_t hub = 0;
  std::uint32_t childComputer = 0;
  std::uint32_t placenta = 0;
  std::uint32_t cord = 0;
};

// A colony: a full bud built on the camper (the copy's entropy off), then cuts drawn until one
// fails. Returns the colony body.
evolab::Organism makeColony(CleanRoom& room, ColonyIds& ids) {
  evolab::Organism parent = *room.camper();
  evolab::ParthenogenesisPassOptions exact;
  exact.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  exact.forceBudStart = true;
  evolab::Rng setup(5);
  startProvisionAndBuild(parent, tick(room), setup, exact);
  const evolab::BudState& bud = parent.buds.front();
  ids.hub = bud.hubNodeId;
  ids.placenta = bud.placentaNodeId;
  ids.cord = bud.cordAxonId;
  for (std::size_t i = 0; i < bud.genome.morphology.loci.size(); ++i) {
    if (bud.genome.morphology.loci[i].type == NeuronType::Computer) {
      ids.childComputer = bud.builtNodeIds[i];
    }
  }
  std::uint32_t nextId = 3000;
  for (std::uint64_t seed = 1; seed < 2000; ++seed) {
    evolab::Organism attempt = parent;
    std::vector<evolab::Organism> newborns;
    evolab::Rng rng(seed);
    const evolab::BudReleaseResult result = evolab::releaseBud(
        attempt, 0, newborns, room.energon, room.world, kCell, kHeight, tick(room), nextId, rng);
    if (result.colony) {
      REQUIRE(newborns.empty());
      return attempt;
    }
  }
  FAIL("no failed cut in 2000 draws");
  return parent;
}

}  // namespace

// Ready a colony's computer for a second bud (fixture). Socket types (D71): the parent hub's
// only bud site holds the colony's cord, so a mutant second bud site goes on its first other
// socket with room; the kite's computer has no other socket with room for a placenta one nominal
// cord out while its first placenta sits there (0 and 4 are 0.96 from M and A; 1 and 3 are 0.96
// from that placenta), so its cord gene is lengthened too (mutant value, 2 x nominal), on its body
// and in the plan its cells carry (D123). The child's computer has its own inherited bud site free.
void prepareColonyBud(evolab::Organism& colony, const ColonyIds& ids, std::uint32_t computer) {
  if (computer != ids.hub) {
    return;
  }
  colony.fruiting.cord.restLength = 2.0f * evolab::nominalBoneLength(kCell);
  const evolab::SkeletonNode* hub = colony.findNode(ids.hub);
  REQUIRE(hub->plan != nullptr);
  const std::shared_ptr<const evolab::Genome> was = hub->plan;
  auto edited = std::make_shared<evolab::Genome>(*was);
  edited->fruiting.cord.restLength = colony.fruiting.cord.restLength;
  for (evolab::SkeletonNode& node : colony.nodes) {
    if (node.plan == was) {
      node.plan = edited;
    }
  }
  REQUIRE(giveBudSite(colony, computer) >= 0);
}

TEST_CASE("budding 6: a failed cut makes a colony", "[budding][colony][part][.aspire]") {
  CleanRoom room;
  ColonyIds ids;
  const evolab::Organism colony = makeColony(room, ids);

  SECTION("joined and alive, one body, ledgers balanced, either computer can fruit again") {
    CHECK(colony.alive);
    CHECK(colony.buds.empty());  // the bud's bookkeeping ended
    CHECK(colony.nodes.size() == 4 + 1 + 4);  // both CAMP sets plus the placenta
    CHECK(computersIn(colony) == 2);
    for (const evolab::SkeletonNode& node : colony.nodes) {
      CHECK(node.alive);
    }
    const evolab::SkeletonNode* placenta = colony.findNode(ids.placenta);
    REQUIRE(placenta != nullptr);
    CHECK(placenta->neuron == NeuronType::None);  // still undifferentiated living tissue
    const evolab::NeuralAxon* cord = colony.findNeuralAxonById(ids.cord);
    REQUIRE(cord != nullptr);
    CHECK(cord->cord);  // still a one-way cord, not an ordinary axon
    CHECK(cord->srcNodeId == ids.hub);
    CHECK(cord->dstNodeId == ids.placenta);
    CHECK(bodyPieceCount(colony) == 1);  // parent, placenta and child are one body
    CHECK(evolab::countDanglingAxons(colony) == 0);
    CHECK(evolab::axonGraphLegal(colony));
    CHECK(evolab::stem::ledgerImbalancedNodes(colony) == 0);
    CHECK(evolab::campGenotypeValid(colony));

    evolab::ParthenogenesisPassOptions options;
    options.forceBudStart = true;
    // Either computer can fruit again: no bud bookkeeping is left to block it. Which plan each
    // one buds (its own half's, D123) is law 7.
    for (std::uint32_t computer : {ids.hub, ids.childComputer}) {
      INFO("computer " << computer);
      evolab::Organism again = colony;
      prepareColonyBud(again, ids, computer);
      REQUIRE(evolab::budInitiationEligible(again, *again.findNode(computer), room.world, kCell,
                                            tick(room), options));
      evolab::Rng rng(computer);
      REQUIRE(evolab::initiateBud(again, computer, kCell, tick(room), evolab::kEntropyRate, rng,
                                  options));
      CHECK(again.buds.size() == 1);
      CHECK(again.buds.front().hubNodeId == computer);
      CHECK(evolab::stem::ledgerImbalancedNodes(again) == 0);
    }
  }

  SECTION("fed: the cord carries the hub's drive on its socket, the body moves as one") {
    evolab::Organism driven = colony;
    // A mutant gene value: the parent's hub drives the cord's socket at 0.5 (gen-0: 0).
    constexpr float kCordDrive = 0.5f;
    const std::uint8_t cordSocket = driven.findNeuralAxonById(ids.cord)->srcSocket;
    for (evolab::RegisterTemplate& t : driven.findNode(ids.hub)->energyRegister.templates) {
      t.drive[cordSocket] = evolab::valveLevel(kCordDrive);  // level 32 (D116)
    }
    *room.population.findById(room.camperId) = driven;
    room.energyTotal = room.recomputeEnergy();
    constexpr int kTicks = 4000;
    std::uint64_t pumped = 0;
    std::uint64_t pumpedFirstHalf = 0;
    int pumpTicks = 0;
    int budsStarted = 0;
    int bad = 0;
    std::cout << "[budding 6 colony] tick hubStore hubFill effort cordBytes placentaStore "
                 "childComputerStore childTotal parentTotal\n";
    for (int t = 0; t < kTicks; ++t) {
      room.step();
      const evolab::Organism* o = room.camper();
      REQUIRE(o != nullptr);
      REQUIRE(o->alive);
      budsStarted += room.population.lastReproductionReport().budsStarted;
      const evolab::NeuralAxon* cord = o->findNeuralAxonById(ids.cord);
      const evolab::SkeletonNode* hub = o->findNode(ids.hub);
      const evolab::SkeletonNode* placenta = o->findNode(ids.placenta);
      if (cord == nullptr || hub == nullptr || placenta == nullptr || !placenta->alive) {
        std::cout << "[budding 6 colony] the placenta is gone at tick " << t << '\n';
        break;
      }
      const float fill = hubFill(*o);
      const float effort = cord->lastDrive;
      // The cord never carries more than the hub's drive x its bandwidth (rounded up): the push
      // rule, nothing else. (The bandwidth is read after the push's feed-weight update.)
      const int bandwidth = evolab::stem::axonFeedBandwidth(*cord);
      bad += cord->lastDrive == evolab::valveDrive(evolab::valveLevel(kCordDrive)) &&
                     cord->lastCarriedBytes <=
                         static_cast<std::uint32_t>(std::ceil(effort * (bandwidth + 1))) + 1
                 ? 0
                 : 1;
      pumped += cord->lastCarriedBytes;
      pumpedFirstHalf += t < kTicks / 2 ? cord->lastCarriedBytes : 0;
      pumpTicks += cord->lastCarriedBytes > 0 ? 1 : 0;
      if (t % 500 == 0 || t == kTicks - 1) {
        std::size_t childTotal = 0;
        std::size_t parentTotal = 0;
        for (const evolab::SkeletonNode& n : o->nodes) {
          const bool child = n.id > ids.placenta;  // the bud's cells got the newest ids
          (child ? childTotal : parentTotal) += n.id == ids.placenta ? 0 : n.store.size();
        }
        const evolab::SkeletonNode* cc = o->findNode(ids.childComputer);
        std::cout << "[budding 6 colony] " << t << ' ' << hub->store.size() << ' ' << fill << ' '
                  << effort << ' ' << cord->lastCarriedBytes << ' ' << placenta->store.size()
                  << ' ' << (cc != nullptr ? cc->store.size() : 0) << ' ' << childTotal << ' '
                  << parentTotal << '\n';
      }
    }
    std::cout << "[budding 6 colony] pumped=" << pumped << " firstHalf=" << pumpedFirstHalf
              << " secondHalf=" << (pumped - pumpedFirstHalf) << " pumpTicks=" << pumpTicks
              << " budsStarted=" << budsStarted << " organisms=" << room.population.organisms().size()
              << " ledgerBad=" << room.ledgerBad << " passDrift=" << room.passDriftAbs
              << " noBiteDrift=" << room.conservationDriftAbs << '\n';
    CHECK(pumped > 0);
    CHECK(bad == 0);
    CHECK(room.ledgerBad == 0);
    CHECK(room.nonFinitePoses == 0);
    CHECK(room.passDriftAbs == 0);
    CHECK(room.conservationDriftAbs == 0);
    const evolab::Organism* o = room.camper();
    REQUIRE(o != nullptr);
    CHECK(bodyPieceCount(*o) == 1);
    // One body under the kinematics: every bone near its rest length.
    for (const evolab::SkeletonLink& bone : o->skeletonLinks()) {
      const evolab::SkeletonNode* a = o->findNode(bone.parentNodeId);
      const evolab::SkeletonNode* b = o->findNode(bone.childNodeId);
      REQUIRE(a != nullptr);
      REQUIRE(b != nullptr);
      CHECK(std::hypot(a->worldX - b->worldX, a->worldZ - b->worldZ) <=
            bone.restLength * 1.5f + 1.0e-3f);
    }
  }

  SECTION("a colony placenta that dies later is reabsorbed and the two bodies part") {
    evolab::Organism starving = colony;
    // The gen-0 hub does not drive the cord's socket (push v2): the cord does not feed the
    // placenta (was the mutant pumpGain 0).
    for (evolab::RegisterTemplate& t : starving.findNode(ids.hub)->energyRegister.templates) {
      t.drive[starving.findNeuralAxonById(ids.cord)->srcSocket] = 0.0f;
    }
    *room.population.findById(room.camperId) = starving;
    room.energyTotal = room.recomputeEnergy();
    int split = 0;
    int t = 0;
    for (; t < 40000 && split == 0; ++t) {
      room.step();
      split += room.population.lastReproductionReport().coloniesSplit;
    }
    std::cout << "[budding 6 split] tick=" << t << " split=" << split
              << " organisms=" << room.population.organisms().size()
              << " ledgerBad=" << room.ledgerBad << " passDrift=" << room.passDriftAbs
              << " noBiteDrift=" << room.conservationDriftAbs << '\n';
    REQUIRE(split == 1);
    const evolab::Organism* parent = room.camper();
    REQUIRE(parent != nullptr);
    CHECK(parent->findNode(ids.placenta) == nullptr);           // reabsorbed (D45)
    CHECK(parent->findNeuralAxonById(ids.cord) == nullptr);     // with its cord
    for (const evolab::SkeletonLink& link : parent->skeletonLinks()) {
      CHECK(link.childNodeId != ids.placenta);                  // and its cord bone
    }
    const evolab::Organism* part = nullptr;
    for (const evolab::Organism& org : room.population.organisms()) {
      if (org.id != room.camperId && org.findNode(ids.childComputer) != nullptr) {
        part = &org;
      }
    }
    REQUIRE(part != nullptr);
    for (const evolab::Organism* body : {parent, part}) {
      CHECK(body->alive);
      CHECK(bodyPieceCount(*body) == 1);
      CHECK(computersIn(*body) == 1);
      CHECK(evolab::organismHasCampNeuronFloor(*body));
      CHECK(evolab::countDanglingAxons(*body) == 0);
      CHECK(evolab::stem::ledgerImbalancedNodes(*body) == 0);
    }
    CHECK(room.ledgerBad == 0);
    CHECK(room.passDriftAbs == 0);
    CHECK(room.conservationDriftAbs == 0);
  }
}

// D46 (2026-11-26, Paul): duplicate axons are a feature. The genome copy's reversed-axon
// insertion (B -> A from A -> B) used to be skipped when a B -> A existed; now it adds a twin.

TEST_CASE("law 7: plans live in cells (D123): in a colony each half's computer buds its own "
          "half's plan, copied once with entropy; nothing is read off the body",
          "[law][gate1][genome][inheritance][colony]") {
  CleanRoom room;
  ColonyIds ids;
  const evolab::Organism colony = makeColony(room, ids);
  const evolab::SkeletonNode* parentHub = colony.findNode(ids.hub);
  const evolab::SkeletonNode* childHub = colony.findNode(ids.childComputer);
  REQUIRE(parentHub != nullptr);
  REQUIRE(childHub != nullptr);
  REQUIRE(parentHub->plan != nullptr);
  REQUIRE(childHub->plan != nullptr);
  // The halves carry different plans: the parent's, and the bud's it built the child from.
  CHECK(parentHub->plan != childHub->plan);
  for (const evolab::SkeletonNode& node : colony.nodes) {
    INFO("cell " << node.id);
    REQUIRE(node.plan != nullptr);
    const bool childHalf = node.id > ids.placenta;
    const bool placenta = node.id == ids.placenta;
    // The placenta was built from the bud's plan too (D123: a cell built from a plan carries it).
    CHECK(node.plan == (childHalf || placenta ? childHub->plan : parentHub->plan));
  }
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;  // the world's copy rates
  for (std::uint32_t computer : {ids.hub, ids.childComputer}) {
    INFO("computer " << computer);
    evolab::Organism again = colony;
    prepareColonyBud(again, ids, computer);
    const std::shared_ptr<const evolab::Genome> own = again.findNode(computer)->plan;
    evolab::Rng rng(computer);
    REQUIRE(evolab::initiateBud(again, computer, kCell, tick(room), evolab::kEntropyRate, rng,
                                options));
    const evolab::BudState& bud = again.buds.front();
    const evolab::NeuralAxon* cord = again.findNeuralAxonById(bud.cordAxonId);
    REQUIRE(cord != nullptr);
    // The bud's genome is that computer's own plan copied on the start's stream, exactly.
    evolab::Rng same(computer);
    // One generation on from that plan (D129), that plan its parent.
    evolab::Genome expected = evolab::testsupport::nextGeneration(evolab::copyGenomeWithEntropy(
        *own, same, options.copyRates.value_or(evolab::worldCopyRates(evolab::kEntropyRate)),
        evolab::PlacentaPlan{true, cord->srcSocket}));
    evolab::normaliseBuildOrder(expected);
    CHECK(evolab::genomeToJson(bud.genome) == evolab::genomeToJson(expected));
    // Its placenta carries the bud's plan (the zygote), and no cell's plan was touched.
    REQUIRE(bud.plan != nullptr);
    CHECK(evolab::genomeToJson(*bud.plan) == evolab::genomeToJson(bud.genome));
    CHECK(again.findNode(bud.placentaNodeId)->plan == bud.plan);
    CHECK(again.findNode(computer)->plan == own);
    CHECK(evolab::stem::organismLedgerDrift(again) == evolab::stem::organismLedgerDrift(colony));
  }
}
// "budding 7:..." retired 2026-12-04 (D180: the copy no longer makes that structural
// change); its text is in tests/retired/test_d180_structural_copy.cpp.
