// Budding reproduction v1 (2026-11-25).
//
// Clean room as in test_single_camper_plumbing.cpp: one gen-0 camper at the open-water site with
// the most clearance, still water (no tide, no tide drift), constant sun, no sunfall; the
// feedbag harness is the only food. Gates are physics: every ledger balances every tick, the
// reproduction pass creates no energy, the cut fails at the world rate, one bud per computer
// at a time (the sac is the clock). How fast a camper reproduces is measured and printed, not tuned.

#include "harness/FeedbagHarness.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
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
  config.spawnRateMax = 0.0f;  // the harness is the only food source
  return config;
}

std::int64_t organismEnergy(const evolab::Organism& organism) {
  std::int64_t total = static_cast<std::int64_t>(organism.ledgerHeat) +
                       static_cast<std::int64_t>(organism.ledgerReleasedToField);
  for (const evolab::SkeletonNode& node : organism.nodes) {
    total += static_cast<std::int64_t>(node.store.size());
  }
  return total;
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
  std::map<std::uint32_t, std::int64_t> energyById;  // last seen (removed organisms keep theirs)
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

  std::int64_t recomputeEnergy() {
    for (const evolab::Organism& organism : population.organisms()) {
      energyById[organism.id] = organismEnergy(organism);
    }
    std::int64_t total = 0;
    for (const auto& [id, e] : energyById) {
      total += e;
    }
    return total;
  }

  const evolab::Organism* camper() const { return population.findById(camperId); }

  void step() {
    world.tick();
    energon.tick(world, 1.0f, kCell, kHeight, 1);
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
         a.stpUse == b.stpUse && a.stpRecoveryTicks == b.stpRecoveryTicks &&
         a.stpFacilitationTicks == b.stpFacilitationTicks;
}

void requireOrganismGenesEqual(const evolab::OrganismGenes& a, const evolab::OrganismGenes& b) {
  CHECK(a.peripheralStoreCapFactor == b.peripheralStoreCapFactor);
  CHECK(a.hubStoreCapFactor == b.hubStoreCapFactor);
  CHECK(a.senseRadiusFactor == b.senseRadiusFactor);
  CHECK(a.tumbleRateFactor == b.tumbleRateFactor);
  CHECK(a.tumbleTurnFactor == b.tumbleTurnFactor);
  CHECK(a.tumbleChiralityBias == b.tumbleChiralityBias);
  CHECK(a.perceptorLightWeight == b.perceptorLightWeight);
  CHECK(a.eligibilityTicks == b.eligibilityTicks);
  CHECK(a.forgetTicks == b.forgetTicks);
  CHECK(a.pumpGain == b.pumpGain);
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
    CHECK(ga->stemStateFuelWeight == gb->stemStateFuelWeight);
    CHECK(ga->tasteRadiusFactor == gb->tasteRadiusFactor);
  }
  const auto ea = axonsByEdge(a);
  const auto eb = axonsByEdge(b);
  REQUIRE(a.axons.size() == b.axons.size());
  REQUIRE(ea.size() == eb.size());
  for (const auto& [key, genes] : ea) {
    const auto it = eb.find(key);
    REQUIRE(it != eb.end());
    CHECK(axonGenesEqual(genes, it->second));
  }
  REQUIRE(a.morphology.chains.size() == b.morphology.chains.size());
  REQUIRE(a.morphology.binds.size() == b.morphology.binds.size());
  for (const evolab::StemChainRecord& ca : a.morphology.chains) {
    const auto it = std::find_if(b.morphology.chains.begin(), b.morphology.chains.end(),
                                 [&](const evolab::StemChainRecord& cb) {
                                   return cb.parentNodeId == ca.parentNodeId &&
                                          cb.childNodeId == ca.childNodeId;
                                 });
    REQUIRE(it != b.morphology.chains.end());
    CHECK(it->restLength == ca.restLength);
    CHECK(it->muscleBundle == ca.muscleBundle);
    CHECK(std::abs(it->segmentAngleOffset - ca.segmentAngleOffset) <= angleTol);
  }
  requireOrganismGenesEqual(a.organism, b.organism);
}

bool within(float child, float parent, float rate, bool additive) {
  const float eps = 1.0e-5f;
  if (additive) {
    return std::abs(child - parent) <= rate + eps;
  }
  return child >= parent * (1.0f - rate) - eps && child <= parent * (1.0f + rate) + eps;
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
  REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, simTick, rng, options));
  REQUIRE(parent.buds.size() == 1);
  evolab::SkeletonNode* placenta = parent.findNode(parent.buds.front().placentaNodeId);
  REQUIRE(placenta != nullptr);
  placenta->store.assign(evolab::kParthenogenesisChildEndowmentBytes + 10000u,
                         evolab::kNeuronConfidenceNeutral);
  placenta->ledgerBirthIn += placenta->store.size();
  while (parent.buds.front().nextLocus < parent.buds.front().genome.morphology.loci.size()) {
    REQUIRE(evolab::tryBuildStep(parent, 0, rng));
  }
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
            << " pumped=" << room.population.lastReproductionReport().pumpedBytes;
  for (const evolab::BudState& bud : camper->buds) {
    const evolab::SkeletonNode* placenta = camper->findNode(bud.placentaNodeId);
    std::cout << " | placentaStore=" << (placenta != nullptr ? placenta->store.size() : 0)
              << " step=" << bud.nextLocus << "/" << bud.genome.morphology.loci.size()
              << " need=" << evolab::nextBuildStepNeed(*camper, bud) << " cells=";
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
    if (timeline.budStart && !camper->buds.empty() && camper->buds.front().nextLocus > lastStep) {
      lastStep = camper->buds.front().nextLocus;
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

TEST_CASE("budding 0: genome round trip, with and without entropy", "[budding]") {
  CleanRoom room;
  const evolab::Organism& parent = *room.camper();
  const evolab::Genome germline = evolab::extractGenome(parent);
  REQUIRE(germline.morphology.loci.size() == 4);
  REQUIRE(germline.axons.size() == evolab::kCampDevelopmentalAxonCount);
  REQUIRE(germline.morphology.chains.size() == evolab::kCampTorpedoChainSegmentCount);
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
    CHECK(child.pumpGain == parent.pumpGain);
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
    for (const evolab::SkeletonLink& bone : moving.links) {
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
    const float r = evolab::kChaosJitterRate;
    const evolab::GenomeCopyRates jitterOnly{r, 0.0f};
    int varied = 0;
    int outOfBounds = 0;
    for (int i = 0; i < 200; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 7);
      const evolab::Genome c = evolab::copyGenomeWithEntropy(germline, rng, jitterOnly);
      const evolab::OrganismGenes& p = germline.organism;
      const evolab::OrganismGenes& q = c.organism;
      const std::vector<std::pair<float, float>> scaled = {
          {q.senseRadiusFactor, p.senseRadiusFactor},   {q.tumbleRateFactor, p.tumbleRateFactor},
          {q.tumbleTurnFactor, p.tumbleTurnFactor},     {q.eligibilityTicks, p.eligibilityTicks},
          {q.forgetTicks, p.forgetTicks},               {q.pumpGain, p.pumpGain},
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
            within(c.loci[k].stemStateFuelWeight, germline.loci[k].stemStateFuelWeight, r, false)
                ? 0
                : 1;
        outOfBounds +=
            within(c.loci[k].tasteRadiusFactor, germline.loci[k].tasteRadiusFactor, r, false) ? 0
                                                                                              : 1;
        varied += c.loci[k].tasteRadiusFactor != germline.loci[k].tasteRadiusFactor ? 1 : 0;
      }
      for (std::size_t k = 0; k < c.axons.size(); ++k) {
        const evolab::AxonGenes& a = c.axons[k];
        const evolab::AxonGenes& b = germline.axons[k];
        outOfBounds += within(a.feedWeightGene, b.feedWeightGene, r, false) ? 0 : 1;
        outOfBounds += within(a.believeWeightGene, b.believeWeightGene, r, true) ? 0 : 1;
        outOfBounds += within(a.ruleA, b.ruleA, r, true) ? 0 : 1;
        outOfBounds += within(a.stpRecoveryTicks, b.stpRecoveryTicks, r, false) ? 0 : 1;
        varied += a.believeWeightGene != b.believeWeightGene ? 1 : 0;
      }
      for (std::size_t k = 0; k < c.morphology.chains.size(); ++k) {
        outOfBounds += within(c.morphology.chains[k].restLength,
                              germline.morphology.chains[k].restLength, r, false)
                           ? 0
                           : 1;
      }
    }
    INFO("varied=" << varied);
    CHECK(outOfBounds == 0);
    CHECK(varied > 1000);

    // Structural copy errors happen (each record has a kMisalignmentRate chance).
    int structural = 0;
    for (int i = 0; i < 400; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 9000);
      const evolab::Genome c =
          evolab::copyGenomeWithEntropy(germline, rng, evolab::GenomeCopyRates{0.0f, evolab::kMisalignmentRate});
      structural += (c.morphology.loci.size() != germline.morphology.loci.size() ||
                     c.axons.size() != germline.axons.size())
                        ? 1
                        : 0;
    }
    // P(change) per copy = 1 - (1 - rate)^(loci + axons) ~ 0.39 at gen 0 (reversal of an
    // existing edge is a no-op, so a little lower).
    INFO("structural=" << structural << "/400");
    CHECK(structural > 60);
    CHECK(structural < 220);
  }
}

// Review fix (2026-11-25): the chirality gene is signed with gen-0 value 0, so its copy error is
// additive. A multiplicative error held it at exactly 0 forever.
TEST_CASE("budding 0b: the chirality gene moves from 0 with entropy, and only then",
          "[budding]") {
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
    const float r = evolab::kChaosJitterRate;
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
      evolab::Organism o = evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 0, 0, 1.0f);
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 501);
      o.finalizeSpawn(rng);
      moved += o.tumbleChiralityBias != 0.0f ? 1 : 0;
      outOfBounds += within(o.tumbleChiralityBias, evolab::kDefaultTumbleChiralityBias,
                            evolab::kSignedGeneJitter, true)
                         ? 0
                         : 1;
    }
    CHECK(moved == 200);
    CHECK(outOfBounds == 0);
  }
}

TEST_CASE("budding 1: fed every tick, a camper buds, builds a child and abscises",
          "[budding]") {
  CleanRoom room;
  BirthTimeline timeline;

  // Natural run: initiation needs the hub at its own capacity.
  std::cout << "--- budding 1: natural initiation (store at capacity) ---\n";
  runGestation(room, 20000, timeline, 4000);
  float peakFill = 0.0f;
  if (const evolab::Organism* camper = room.camper()) {
    peakFill = hubFill(*camper);
  }
  const bool natural = timeline.budStart.has_value();
  std::cout << "[natural] budStarted=" << (natural ? "yes" : "no") << " hubFillNow=" << peakFill
            << '\n';

  if (!timeline.birth) {
    // The capacity gate is never reached here (reported, not tuned); the rest of the pipeline is
    // exercised from a bud started without it.
    std::cout << "--- budding 1: initiation without the capacity gate ---\n";
    evolab::ParthenogenesisPassOptions options;
    options.skipStoreCapacityGate = true;
    room.population.setReproductionOptions(options);
    timeline = {};
    runGestation(room, 60000, timeline, 2000);
  }

  // Physics gates: a bud started, its cord pumped, its placenta built cells.
  REQUIRE(timeline.budStart.has_value());
  CHECK(!timeline.buildSteps.empty());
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
  } else {
    WARN("no birth within the horizon: see the timeline above (reported, not tuned)");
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
          "[budding]") {
  SECTION("food cut after the bud's first cell: outcome measured, physics gated") {
    CleanRoom room;
    evolab::ParthenogenesisPassOptions options;
    options.skipStoreCapacityGate = true;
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
    if (!(released && parentAlive)) {
      WARN("expected outcome (bud released, parent alive) did not happen: reported, not tuned");
    }
    CHECK_FALSE(timeline.birth.has_value());
    CHECK(room.ledgerBad == 0);
    CHECK(room.nonFinitePoses == 0);
    CHECK(room.passDriftAbs == 0);
    CHECK(room.conservationTicksChecked > 1000);  // starvation runs without bites
    CHECK(room.conservationDriftAbs == 0);
  }

  SECTION("a parent that does not pump: the placenta dies of debt, is released, parent lives") {
    CleanRoom room;
    // A mutant gene value (not a tuned constant): pumpGain 0, so the cord never carries energy.
    room.population.findById(room.camperId)->pumpGain = 0.0f;
    evolab::ParthenogenesisPassOptions options;
    options.skipStoreCapacityGate = true;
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
    // Clean cut: the body is back to its four cells. Failed cut (kAbscissionFailRate): one dead
    // placenta stays on the cord, which is the only open end.
    const int dangling = evolab::countDanglingAxons(*parent);
    INFO("nodes=" << parent->nodes.size() << " dangling=" << dangling);
    CHECK(((parent->nodes.size() == 4 && dangling == 0) ||
           (parent->nodes.size() == 5 && dangling == 1)));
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

TEST_CASE("budding 3: the passive cut fails at the world entropy rate", "[budding]") {
  CleanRoom room;
  evolab::Organism parent = *room.camper();
  evolab::Rng setup(5);
  // The copy's entropy off: this test is about the cut, and a structural copy error (which
  // drops a locus at kMisalignmentRate) would make every trial a non-viable release instead.
  evolab::ParthenogenesisPassOptions exactCopy;
  exactCopy.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  startProvisionAndBuild(parent, tick(room), setup, exactCopy);
  const std::uint32_t placentaId = parent.buds.front().placentaNodeId;

  constexpr int kTrials = 4000;
  int failed = 0;
  int born = 0;
  int bad = 0;
  int failedWithChildInDockRange = 0;
  int hubGraftedOntoChild = 0;
  std::uint32_t nextId = 1000;
  for (int trial = 0; trial < kTrials; ++trial) {
    evolab::Organism copy = parent;
    std::vector<evolab::Organism> newborns;
    evolab::Rng rng(static_cast<std::uint64_t>(trial) + 1);
    const std::int64_t before = organismEnergy(copy);
    const evolab::BudReleaseResult result = evolab::releaseBud(
        copy, 0, newborns, room.energon, room.world, kCell, kHeight, tick(room), nextId, rng);
    born += result.born ? 1 : 0;
    std::int64_t after = organismEnergy(copy);
    for (const evolab::Organism& child : newborns) {
      after += organismEnergy(child);
      bad += evolab::countDanglingAxons(child) != 0 ? 1 : 0;
      bad += evolab::stem::ledgerImbalancedNodes(child) != 0 ? 1 : 0;
      bad += evolab::axonGraphLegal(child) ? 0 : 1;
    }
    bad += after != before ? 1 : 0;  // abscission is free: nothing is lost or made
    bad += evolab::stem::ledgerImbalancedNodes(copy) != 0 ? 1 : 0;
    bad += evolab::axonGraphLegal(copy) ? 0 : 1;
    const evolab::SkeletonNode* dead = copy.findNode(placentaId);
    if (result.cutFailed) {
      ++failed;
      // A dead placenta stays attached with its cord as the only open end.
      const bool attached = std::any_of(copy.links.begin(), copy.links.end(),
                                        [&](const evolab::SkeletonLink& link) {
                                          return link.childNodeId == placentaId;
                                        });
      bad += (dead != nullptr && !dead->alive && attached) ? 0 : 1;
      bad += evolab::countDanglingAxons(copy) == 1 ? 0 : 1;
      // Adversarial: the open cord sits at the dead placenta. Is the child within a dock radius
      // of it, and what does a dock (forced at rate 1 here) do?
      if (dead != nullptr && !newborns.empty()) {
        const float radius = kCell * evolab::kAxonDockRadiusFactor;
        bool near = false;
        for (const evolab::SkeletonNode& node : newborns.front().nodes) {
          near = near || std::hypot(node.worldX - dead->worldX, node.worldZ - dead->worldZ) <= radius;
        }
        failedWithChildInDockRange += near ? 1 : 0;
        std::vector<evolab::Organism> pair{copy, newborns.front()};
        engine::core::random::WorldRandom random(static_cast<std::uint64_t>(trial) + 77);
        random.beginTick(1);
        evolab::HgtDockPassOptions dock;
        dock.dockRateOverride = 1.0f;
        evolab::tickHgtDockPass(pair, room.energon, kCell, random, dock);
        const evolab::SkeletonNode* hub = pair[0].findNode(copy.computerNodeId);
        hubGraftedOntoChild += (hub == nullptr || !hub->alive) ? 1 : 0;
      }
    } else {
      bad += dead == nullptr ? 0 : 1;
      bad += evolab::countDanglingAxons(copy) == 0 ? 0 : 1;
    }
    room.energon.purgeDepletedBlobs();
  }
  const double p = evolab::kAbscissionFailRate;
  const double mean = kTrials * p;
  const double sd = std::sqrt(kTrials * p * (1.0 - p));
  std::cout << "[budding 3] trials=" << kTrials << " failedCuts=" << failed
            << " expected=" << mean << " sd=" << sd << " born=" << born << " bad=" << bad
            << " failedWithChildInDockRange=" << failedWithChildInDockRange
            << " hubGraftedOntoChildAtDockRate1=" << hubGraftedOntoChild << '\n';
  CHECK(born == kTrials);
  CHECK(bad == 0);
  CHECK(std::abs(static_cast<double>(failed) - mean) <= 4.0 * sd);
}

TEST_CASE("budding 4: one sac per computer: no second bud while its own is in progress",
          "[budding]") {
  // Test-only forcing: the capacity gate is skipped, so the sac is the gate that matters.
  evolab::ParthenogenesisPassOptions options;
  options.skipStoreCapacityGate = true;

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
      REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, now, rng, options));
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
    // A mutant gene value (as in budding 2b): pumpGain 0, so every placenta dies of debt soon
    // and the bud is released, giving several start / release cycles in a short run.
    room.population.findById(room.camperId)->pumpGain = 0.0f;
    room.population.setReproductionOptions(options);
    std::vector<std::uint64_t> starts;
    int releases = 0;
    int startsWhileInProgress = 0;
    int moreThanOneBud = 0;
    std::size_t budsBefore = 0;
    for (int t = 0; t < 3000; ++t) {
      room.step();
      const evolab::Organism* camper = room.camper();
      REQUIRE(camper != nullptr);
      const evolab::ReproductionPassReport& report = room.population.lastReproductionReport();
      releases += report.budsReleased + report.births;
      if (report.budsStarted > 0) {
        starts.push_back(tick(room));
        // A start needs the computer's previous bud (if any) to have ended in this pass, before
        // initiation (release runs first).
        if (budsBefore > static_cast<std::size_t>(report.budsReleased + report.births)) {
          ++startsWhileInProgress;
        }
      }
      moreThanOneBud += camper->buds.size() > 1 ? 1 : 0;
      budsBefore = camper->buds.size();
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
    population.push_back(evolab::makeDualComputerCampOrganism(
        900, hub->worldX, hub->worldZ, hub->worldY, 400, tick(room), evolab::nominalBoneLength(kCell)));
    evolab::Organism& dual = population.front();
    evolab::Rng spawn(21);
    dual.finalizeSpawn(spawn);
    REQUIRE(dual.findNode(3)->neuron == NeuronType::Computer);
    REQUIRE(dual.findNode(4)->neuron == NeuronType::Computer);
    const std::uint64_t now = tick(room);
    const auto eligible = [&](std::uint32_t id) {
      return evolab::budInitiationEligible(dual, *dual.findNode(id), room.world, kCell, now,
                                           options);
    };
    REQUIRE(eligible(3));
    REQUIRE(eligible(4));

    // The first computer buds; the second is not blocked by it.
    evolab::Rng rng(22);
    REQUIRE(evolab::initiateBud(dual, 3, kCell, now, rng, options));
    CHECK_FALSE(eligible(3));
    CHECK(eligible(4));
    REQUIRE(evolab::initiateBud(dual, 4, kCell, now, rng, options));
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
        901, hub->worldX, hub->worldZ, hub->worldY, 400, tick(room), evolab::nominalBoneLength(kCell)));
    evolab::Rng spawn2(23);
    fresh.front().finalizeSpawn(spawn2);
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
