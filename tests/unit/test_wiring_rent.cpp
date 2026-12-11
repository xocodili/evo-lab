// What a body pays for its wiring and membrane (2026-11-27, Paul: D84, D86, D93).
//
//   - D84, priced by D143 (2026-11-30): every placed thing with a length (each bone, each axon,
//     which carries its bone, and the cord) costs stem::lengthBuildCost, a cell's build
//     (kParthenogenesisStepBasalCost, kDebStructureBuildDays of its basal) x its capsule's area /
//     a cell's disc area (about 14% at 1.26, 20% at 1.78); the cell itself costs the flat step
//     cost. Held as structural mass (D55) and released at death.
//   - D86: an axon's running costs scale with its length like a resistor: rent (D132,
//     2026-11-29: cheap to run) kEntropyRate x kStemCellBasalCostPerTick x length / 1.26 per tick
//     (0.03 nominal; was kAxonTransitBasalCostPerTick x length / 1.26, 1 nominal), hop loss
//     kEntropyRate x length / 1.26 per hop.
//   - D93: every socket pays kEntropyRate per tick, wired or sealed (8 sockets: 0.24).
//
// Fractions are paid in whole bytes by stochastic rounding on the caller's keyed stream (as the
// register's 0.03-per-slot upkeep), so the means are exact; the ledger balances every tick.

#include "support/StagedDeath.hpp"
#include "support/BudProgram.hpp"
#include "harness/FeedbagHarness.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <tuple>
#include <unordered_set>
#include <vector>

namespace {

using evolab::NeuronType;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr std::uint32_t M = evolab::kCampMouthId;
constexpr std::uint32_t A = evolab::kCampActuatorId;
constexpr std::uint32_t P = evolab::kCampPerceptorId;
constexpr std::uint32_t C = evolab::kCampComputerId;

float side() { return evolab::nominalBoneLength(kCell); }
float diagonal() { return side() * std::sqrt(2.0f); }

// An undifferentiated cell that neither tastes nor holds a register: it pays basal, its socket
// rent and its outbound axons' rent (the sender pays, D86 amended 2026-12-06; was inbound),
// nothing else.
evolab::SkeletonNode plainCell(std::uint32_t id, float x, float z, std::size_t store) {
  evolab::SkeletonNode node;
  node.id = id;
  node.neuron = NeuronType::None;
  node.alive = true;
  node.worldX = x;
  node.worldZ = z;
  node.tasteRadiusFactor = 0.0f;
  node.store.assign(store, evolab::kNeuronConfidenceNeutral);
  node.ledgerBirthIn = store;
  return node;
}

evolab::Organism body(const std::vector<evolab::SkeletonNode>& cells,
                      const std::vector<std::pair<std::uint32_t, std::uint32_t>>& axons) {
  evolab::Organism o;
  o.id = 1;
  o.alive = true;
  o.nodes = cells;
  o.rootNodeId = cells.front().id;
  for (const auto& [src, dst] : axons) {
    o.addNeuralAxon(evolab::makeDevelopmentalAxon(src, dst));
  }
  for (const evolab::SkeletonNode& n : o.nodes) {
    o.ledgerEndowment += n.store.size();
  }
  return o;
}

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

evolab::EnergonConfig noSunfall() {
  evolab::EnergonConfig config;
  config.supply = 0.0f;
  return config;
}

// One fed gen-0 kite in still water, no sunfall, at the wettest open spot (as kite 4).
struct Room {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
  evolab::harness::FeedbagHarness feedbag;
  std::uint32_t camperId = 0;

  Room() : world(config.seed, config.resolution, evolab::Tide(stillWater())), energon(42, noSunfall()) {
    const int res = world.heightmap().resolution;
    const float half = static_cast<float>(res - 1) * kCell * 0.5f;
    float bestClear = 0.0f;
    float bestX = 0.0f;
    float bestZ = 0.0f;
    for (float x = -half; x <= half; x += 2.0f * kCell) {
      for (float z = -half; z <= half; z += 2.0f * kCell) {
        if (!world.isWetWorld(x, z, kCell)) {
          continue;
        }
        float clear = 1.0e9f;
        for (int i = 0; i < 16; ++i) {
          const float angle = static_cast<float>(i) * 6.2831853f / 16.0f;
          for (float r = kCell; r < 20.0f; r += kCell) {
            const float px = x + std::sin(angle) * r;
            const float pz = z + std::cos(angle) * r;
            if (std::abs(px) > half || std::abs(pz) > half || !world.isWetWorld(px, pz, kCell)) {
              clear = std::min(clear, r);
              break;
            }
          }
        }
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
  }
  evolab::Organism* camper() { return population.findByLineage(camperId); }
  void step() {
    world.tick();
    energon.tick(world, 1.0f, kCell, kHeight);
    feedbag.supply(population, energon, kCell, world.tickCount());
    population.tick(world, energon, kCell, kHeight, 1.0f);
  }
};

// Give the placenta `units` more store, booked as an endowment (so the body's drift stays 0).
void endowPlacenta(evolab::Organism& o, std::size_t units) {
  evolab::SkeletonNode* placenta = o.findNode(o.buds.front().placentaNodeId);
  REQUIRE(placenta != nullptr);
  placenta->store.insert(placenta->store.end(), units, evolab::kNeuronConfidenceNeutral);
  placenta->ledgerBirthIn += units;
  o.ledgerEndowment += units;
}

// A built cell's capacities' price (D125, D126): kParthenogenesisStepBasalCost x their size, with
// the register its plan (its bud's genome) wires.
float capacityPrice(const evolab::Organism& o, const evolab::SkeletonNode& cell) {
  const evolab::BudState& bud = o.buds.front();
  std::uint32_t locus = 0;
  for (std::size_t i = 0; i < bud.builtNodeIds.size(); ++i) {
    if (bud.builtNodeIds[i] == cell.id) {
      locus = bud.genome.morphology.loci[i].nodeId;
    }
  }
  return evolab::capacity::specialtyBuildCost(
      cell, evolab::capacity::plannedRegisterSlots(bud.genome, locus, cell), evolab::kEntropyRate);
}

}  // namespace

TEST_CASE("rent 1: prices derive from existing constants and the bone's length", "[rent][cost][part][gate1]") {
  using namespace evolab;
  // D143 (2026-11-30): a cell costs kDebStructureBuildDays of its basal; a bone is priced by its
  // capsule's area (radius kBoneColliderRadius) against a cell's disc (radius half a world cell),
  // derived here from the constants (about 14% of a cell at 1.26, 20% on the diagonal).
  const double step = static_cast<double>(kDebStructureBuildDays) * kTicksPerDay *
                      kStemCellBasalCostPerTick;
  CHECK(static_cast<double>(kParthenogenesisStepBasalCost) == Catch::Approx(step).margin(0.5));
  const double pi = 3.14159265358979323846;
  const double r = kBoneColliderRadius;
  const double cellR = 0.5 * kWorldCellSize;
  const auto capsuleShare = [&](double length) {
    return (2.0 * r * length + pi * r * r) / (pi * cellR * cellR);
  };
  const double cellBuild = kParthenogenesisStepBasalCost;
  CHECK(stem::lengthBuildCost(side()) == Catch::Approx(cellBuild * capsuleShare(side())).epsilon(1e-5));
  CHECK(stem::lengthBuildCost(diagonal()) ==
        Catch::Approx(cellBuild * capsuleShare(diagonal())).epsilon(1e-5));
  // Linear in length beyond the two end caps; no length still costs the caps.
  CHECK(stem::lengthBuildCost(0.0f) == Catch::Approx(cellBuild * capsuleShare(0.0)).epsilon(1e-5));
  CHECK(stem::lengthBuildCost(2.0f * side()) - stem::lengthBuildCost(side()) ==
        Catch::Approx(stem::lengthBuildCost(side()) - stem::lengthBuildCost(0.0f)).epsilon(1e-4));
  // Less than a cell at both kite lengths (a bone is thinner than a cell).
  CHECK(stem::lengthBuildCost(diagonal()) < static_cast<float>(kParthenogenesisStepBasalCost));
  // D147: rent by the structure rule, kEntropyRate of a cell's basal per cell's worth of volume
  // (the build's capsule share; about 0.0043 nominal, was 0.03); D86: hop loss 3% on a nominal
  // wire, 4.24% on the diagonal (unchanged).
  CHECK(stem::frameVolumeShare(side()) == Catch::Approx(capsuleShare(side())).epsilon(1e-5));
  NeuralAxon nominal;
  nominal.boneRestLength = side();
  NeuralAxon diag;
  diag.boneRestLength = diagonal();
  const double rentUnit = static_cast<double>(kEntropyRate) * kStemCellBasalCostPerTick;
  const auto nominalRent = static_cast<float>(rentUnit * capsuleShare(side()));
  CHECK(stem::axonRentPerTick(nominal, evolab::kEntropyRate) ==
        Catch::Approx(nominalRent).epsilon(1e-5));
  CHECK(stem::axonRentPerTick(diag, evolab::kEntropyRate) ==
        Catch::Approx(rentUnit * capsuleShare(diagonal())).epsilon(1e-5));
  CHECK(stem::hopLossRate(side(), evolab::kEntropyRate) == kEntropyRate);
  CHECK(stem::hopLossRate(diagonal(), evolab::kEntropyRate) ==
        Catch::Approx(0.03 * std::sqrt(2.0)).epsilon(1e-6));
  // An axon not seated yet is priced at the nominal bone.
  NeuralAxon unseated;
  CHECK(unseated.boneRestLength < 0.0f);
  CHECK(stem::axonRentPerTick(unseated, evolab::kEntropyRate) ==
        Catch::Approx(nominalRent).epsilon(1e-5));
  // D93: kEntropyRate per socket the cell has (today kRegisterSocketCount = 8): 0.24.
  SkeletonNode cell;
  CHECK(cell.socketTypes.size() == kRegisterSocketCount);
  CHECK(stem::socketRentPerTick(cell, evolab::kEntropyRate) ==
        Catch::Approx(static_cast<double>(kRegisterSocketCount) * kEntropyRate));
  CHECK(stem::socketRentPerTick(cell, evolab::kEntropyRate) == Catch::Approx(0.24).margin(1e-6));
}

TEST_CASE("rent 2: a build step pays 8 for its cell and 8 x length / 1.26 for each bone and axon; "
          "booked as structural mass and released whole at death",
          "[rent][cost][budding][part][gate1]") {
  // The kite's bud (exact copy, forced start at the computer's bud site, as kite 4): step 1 hangs
  // M off the placenta (every bone nominal, 1.26), step 2 places A off M by the diagonal (1.78).
  Room room;
  evolab::Organism mother = *room.camper();
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(mother, C, kCell, 0, evolab::kEntropyRate, rng, options));
  const std::uint32_t placentaId = mother.buds.front().placentaNodeId;
  {
    // The placenta and its cord (D84): the placenta cell 8 and its capacities (D128: its sockets,
    // taste disc and register, priced as every cell's, D125, D126); the cord axon and its bone
    // each 8 x cord length / 1.26, in whole bytes.
    const evolab::SkeletonNode* placenta = mother.findNode(placentaId);
    const evolab::NeuralAxon* cord = mother.findNeuralAxonById(mother.buds.front().cordAxonId);
    REQUIRE(placenta != nullptr);
    REQUIRE(cord != nullptr);
    const float capacities = evolab::capacity::specialtyBuildCost(
        *placenta, evolab::capacity::plannedRegisterSlots(mother.buds.front().genome, 0, *placenta),
        evolab::kEntropyRate);
    CHECK(capacities > 0.0f);
    CHECK(static_cast<float>(placenta->structuralMass) >=
          static_cast<float>(evolab::kParthenogenesisStepBasalCost) + std::floor(capacities));
    CHECK(static_cast<float>(placenta->structuralMass) <=
          static_cast<float>(evolab::kParthenogenesisStepBasalCost) + std::ceil(capacities));
    const float cordCost = 2.0f * evolab::stem::lengthBuildCost(evolab::stem::axonBoneLength(*cord));
    CHECK(static_cast<float>(cord->structuralMass) >= std::floor(cordCost));
    CHECK(static_cast<float>(cord->structuralMass) <= std::ceil(cordCost));
    CHECK(evolab::stem::ledgerImbalancedNodes(mother) == 0);
  }
  endowPlacenta(mother, 2000000);
  const std::int64_t driftBefore = evolab::stem::organismLedgerDrift(mother);

  // One step; returns the new axons' rest lengths and masses (in plan order) and what was paid.
  struct Placed {
    float length = 0.0f;
    std::uint32_t mass = 0;
  };
  const auto buildOne = [](evolab::Organism& o, evolab::Rng& r, std::vector<Placed>& placed,
                           std::uint64_t& paid) {
    evolab::SkeletonNode* placenta = o.findNode(o.buds.front().placentaNodeId);
    const std::uint64_t builtOut = placenta->ledgerBuiltOut;
    const std::size_t axonsBefore = o.neuralAxons.size();
    REQUIRE(evolab::testsupport::growNextBudCell(o, 0, evolab::kEntropyRate, r));
    paid = o.findNode(o.buds.front().placentaNodeId)->ledgerBuiltOut - builtOut;
    const evolab::SkeletonNode& cell = o.nodes.back();
    // The cell: flat, and its capacities on top (D125, D126, 2026-11-29: kParthenogenesisStepBasalCost
    // x their size, whole bytes by stochastic rounding; D112 priced the mouth's gape only, and
    // before it the cell was flat).
    // D157: and the tank that holds its starting store (exact, stem::tankStructure).
    const float capacities = capacityPrice(o, cell);
    const std::uint32_t tank = evolab::stem::tankStructure(cell.tankBytes);
    CHECK(cell.structuralMass >= evolab::kParthenogenesisStepBasalCost + tank +
                                     static_cast<std::uint32_t>(std::floor(capacities)));
    CHECK(cell.structuralMass <= evolab::kParthenogenesisStepBasalCost + tank +
                                     static_cast<std::uint32_t>(std::ceil(capacities)));
    placed.clear();
    std::uint64_t held = cell.structuralMass;
    for (std::size_t k = axonsBefore; k < o.neuralAxons.size(); ++k) {
      placed.push_back({evolab::stem::axonBoneLength(o.neuralAxons[k]), o.neuralAxons[k].structuralMass});
      held += o.neuralAxons[k].structuralMass;
    }
    CHECK(held == paid);  // every byte paid is held where it was placed
  };

  SECTION("step 1: M off the placenta, every bone 1.26: the bone price per item") {
    std::vector<Placed> placed;
    std::uint64_t paid = 0;
    buildOne(mother, rng, placed, paid);
    CHECK(mother.nodes.back().neuron == NeuronType::Mouth);
    REQUIRE(placed.size() == 1);  // the placenta's one feed axon (D89: no return axon)
    for (const Placed& p : placed) {
      CHECK(p.length == side());
    }
    // The feed axon carries the step's bone: twice the bone price at 1.26 (D143; was 8 + 8), in
    // whole units by stochastic rounding; the cell its step cost, and its capacities (D125, D126:
    // the mouth's sockets, gape, taste disc and register).
    const float feedPrice = 2.0f * evolab::stem::lengthBuildCost(side());
    CHECK(static_cast<float>(placed[0].mass) >= std::floor(feedPrice));
    CHECK(static_cast<float>(placed[0].mass) <= std::ceil(feedPrice));
    // D157: the cell's structure holds its tank too (the tank of its starting store).
    const std::uint32_t tankMass = evolab::stem::tankStructure(mother.nodes.back().tankBytes);
    const std::uint32_t capacityMass =
        mother.nodes.back().structuralMass - evolab::kParthenogenesisStepBasalCost - tankMass;
    CHECK(paid == evolab::kParthenogenesisStepBasalCost + placed[0].mass + capacityMass + tankMass);
    CHECK(static_cast<float>(capacityMass) >=
          std::floor(capacityPrice(mother, mother.nodes.back())));
    CHECK(static_cast<float>(capacityMass) <=
          std::ceil(capacityPrice(mother, mother.nodes.back())));
    CHECK(evolab::stem::ledgerImbalancedNodes(mother) == 0);
    CHECK(evolab::stem::organismLedgerDrift(mother) == driftBefore);
  }

  SECTION("step 2: A off M by the diagonal: its axons ~11.3 each (exact in the mean), the bone too") {
    REQUIRE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, rng));  // step 1 (M)
    const evolab::Organism afterStep1 = mother;
    // Over many streams: each axon's mass is its cost rounded stochastically, never further.
    constexpr int kRuns = 4000;
    std::vector<double> massSum;
    std::vector<double> costSum;
    std::uint64_t paidTotal = 0;
    double costTotal = 0.0;
    for (int run = 0; run < kRuns; ++run) {
      evolab::Organism o = afterStep1;
      evolab::Rng r(static_cast<std::uint64_t>(run) + 11);
      std::vector<Placed> placed;
      std::uint64_t paid = 0;
      buildOne(o, r, placed, paid);
      REQUIRE(o.nodes.back().neuron == NeuronType::Actuator);
      // M->A only: the GROW's joining axon, which carries the step's bone (D177, 2026-12-04: the
      // program wires A->M later, by its WIRE loop; the old builder placed both here). No feed
      // axon (D89).
      REQUIRE(placed.size() == 1);
      massSum.resize(placed.size(), 0.0);
      costSum.resize(placed.size(), 0.0);
      double cost = evolab::kParthenogenesisStepBasalCost;
      for (std::size_t j = 0; j < placed.size(); ++j) {
        double c = evolab::stem::lengthBuildCost(placed[j].length);
        if (j == 0) {
          // The step's bone (the M-A diagonal) on the first plan axon on the edge to M.
          c += evolab::stem::lengthBuildCost(placed[0].length);
        }
        CHECK(static_cast<double>(placed[j].mass) >= std::floor(c) - 1e-6);
        CHECK(static_cast<double>(placed[j].mass) <= std::ceil(c) + 1e-6);
        massSum[j] += placed[j].mass;
        costSum[j] += c;
        cost += c;
      }
      cost += capacityPrice(o, o.nodes.back());  // the actuator's capacities (D125, D126)
      // Its tank (D157), exact: the store it launched with, priced rounded up (since 2026-12-02:
      // rounded to the nearest unit it was 0 for a store this small, so it was left out).
      cost += evolab::stem::tankStructure(o.nodes.back().tankBytes);
      paidTotal += paid;
      costTotal += cost;
      if (run == 0) {
        CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
        CHECK(evolab::stem::organismLedgerDrift(o) == driftBefore);
        // The diagonal is the kite's 1.78 (one gen-0 jitter).
        CHECK(placed[0].length ==
              Catch::Approx(diagonal())
                  .epsilon(evolab::chaosJitterRate(evolab::kEntropyRate) * 1.01));
        std::cout << "[rent 2] step 2 (A off M): bone " << placed[0].length << " -> axon cost "
                  << evolab::stem::lengthBuildCost(placed[0].length) << " (1.26 -> 8); paid "
                  << paid << " (flat rule: 32)\n";
      }
    }
    for (std::size_t j = 0; j < massSum.size(); ++j) {
      INFO("axon " << j);
      CHECK(massSum[j] / kRuns == Catch::Approx(costSum[j] / kRuns).margin(0.03));
    }
    std::cout << "[rent 2] step 2 mean paid " << static_cast<double>(paidTotal) / kRuns
              << " vs exact " << costTotal / kRuns << '\n';
    CHECK(static_cast<double>(paidTotal) / kRuns == Catch::Approx(costTotal / kRuns).margin(0.06));
  }

  SECTION("round trip: the bud's tissue dies; every byte its build booked is released, no more") {
    REQUIRE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, rng));  // M
    REQUIRE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, rng));  // A, by the diagonal
    const evolab::BudState bud = mother.buds.front();
    std::unordered_set<std::uint32_t> dying{placentaId};
    for (std::uint32_t id : bud.builtNodeIds) {
      if (id != 0) {
        dying.insert(id);
      }
    }
    REQUIRE(dying.size() == 3);
    // What the bud's tissue holds: its cells and every axon among them (the cord stays on C).
    std::uint64_t booked = 0;
    for (const evolab::SkeletonNode& n : mother.nodes) {
      if (dying.count(n.id) != 0) {
        booked += n.structuralMass;
      }
    }
    for (const evolab::NeuralAxon& a : mother.neuralAxons) {
      if (dying.count(a.srcNodeId) != 0 && dying.count(a.dstNodeId) != 0) {
        booked += a.structuralMass;
      }
    }
    std::uint64_t builtOut = 0;
    for (const evolab::SkeletonNode& n : mother.nodes) {
      builtOut += n.ledgerBuiltOut;
    }
    const evolab::NeuralAxon* cord = mother.findNeuralAxonById(bud.cordAxonId);
    REQUIRE(cord != nullptr);
    // The hub paid the placenta and cord; the placenta paid both steps: all of it is held.
    CHECK(builtOut == booked + cord->structuralMass);

    evolab::EnergonField field(42);
    evolab::Rng deathRng(9);
    const std::uint64_t structureBefore = evolab::stem::organismStructuralMass(mother);
    // D236: their staged death ends at once (as if their first push moved nothing): what their
    // stores still hold goes to the field with their shells at deletion.
    evolab::testsupport::killAndEndDeath(
        mother, std::vector<std::uint32_t>(dying.begin(), dying.end()), field,
        evolab::kEntropyRate, deathRng);
    CHECK(evolab::stem::organismStructuralMass(mother) == structureBefore);  // held until deletion
    std::uint64_t stores = 0;
    for (const evolab::SkeletonNode& n : mother.nodes) {
      stores += dying.count(n.id) != 0 ? n.store.size() : 0u;
    }
    const std::uint64_t heatBefore = mother.ledgerEntropy;
    const std::uint64_t fieldBefore = mother.ledgerReleasedToField;
    const evolab::stem::DisposalReport report =
        evolab::stem::disposeDeadCells(mother, field, evolab::kEntropyRate, deathRng);
    CHECK(report.cellsRemoved == 3);
    CHECK(report.structureReleased == booked);
    CHECK(evolab::stem::organismStructuralMass(mother) == structureBefore - booked);
    CHECK(mother.ledgerEntropy - heatBefore + mother.ledgerReleasedToField - fieldBefore ==
          booked + stores);
    CHECK(evolab::stem::ledgerImbalancedNodes(mother) == 0);
    CHECK(evolab::stem::organismLedgerDrift(mother) == driftBefore);
    std::cout << "[rent 2] bud tissue booked " << booked << ", released " << report.structureReleased
              << '\n';
  }
}

TEST_CASE("rent 3: an axon's rent is 0.03 x length / 1.26 a tick in the mean (0.042 on the "
          "diagonal; D132), "
          "paid by its sender (D86 amended 2026-12-06; was its receiver), the ledger balanced",
          "[rent][upkeep][part][gate1]") {
  // Cell 1 sends one axon to cell 2; cell 2 sends none. Both pay basal and socket rent alike, so
  // what cell 1 pays more is the axon's rent (D86 amended by Paul 2026-12-06: the sender pays;
  // until then cell 2, the receiver, did).
  const auto measure = [](float dx, float dz, int ticks, std::uint64_t seed) {
    evolab::Organism o = body({plainCell(1, 0, 0, 200000), plainCell(2, dx, dz, 200000)}, {{1, 2}});
    REQUIRE(o.neuralAxons.size() == 1);
    evolab::EnergonField field(42);
    evolab::Rng rng(seed);
    const std::int64_t energyBefore = evolab::stem::organismEnergy(o);
    const std::uint64_t spent1 = o.findNode(1)->ledgerSpent;
    const std::uint64_t spent2 = o.findNode(2)->ledgerSpent;
    int bad = 0;
    std::int64_t drift = 0;
    for (int t = 0; t < ticks; ++t) {
      evolab::stem::payUpkeep(o, field, evolab::kEntropyRate, rng);
      bad += evolab::stem::ledgerImbalancedNodes(o);
      drift += std::abs(evolab::stem::organismEnergy(o) - energyBefore);
    }
    CHECK(bad == 0);
    CHECK(drift == 0);
    CHECK(o.findNode(1)->debtBytes == 0u);
    CHECK(o.neuralAxons.front().upkeepDebtBytes == 0u);
    const double rent =
        (static_cast<double>(o.findNode(1)->ledgerSpent - spent1) -
         static_cast<double>(o.findNode(2)->ledgerSpent - spent2)) /
        static_cast<double>(ticks);
    return std::pair<double, float>{rent, evolab::stem::axonBoneLength(o.neuralAxons.front())};
  };

  // The two cells' basal draws (0.24 fractions each) add noise of about 0.6 / sqrt(ticks) to the
  // difference, so the means are measured over 40,000 ticks (sd about 0.003).
  SECTION("a nominal axon pays its structure rent a tick in the mean (D147; D132 0.03; was 1)") {
    const auto [rent, length] = measure(0.0f, side(), 40000, 5);
    CHECK(length == Catch::Approx(side()).epsilon(1e-6));
    evolab::NeuralAxon a;
    a.boneRestLength = length;
    const double exact = evolab::stem::axonRentPerTick(a, evolab::kEntropyRate);
    std::cout << "[rent 3] axon length " << length << " rent/tick " << rent << " (exact " << exact
              << ")\n";
    CHECK(rent == Catch::Approx(exact).margin(0.01));
  }
  SECTION("the kite's diagonal (1.78) pays 0.0424 a tick in the mean") {
    const float d = side();  // (1.26, 1.26) away: 1.78
    const auto [rent, length] = measure(d, d, 40000, 7);
    CHECK(length == Catch::Approx(diagonal()).epsilon(1e-5));
    evolab::NeuralAxon a;
    a.boneRestLength = length;
    const double exact = evolab::stem::axonRentPerTick(a, evolab::kEntropyRate);
    std::cout << "[rent 3] axon length " << length << " rent/tick " << rent << " (exact " << exact
              << ")\n";
    CHECK(rent == Catch::Approx(exact).margin(0.01));
  }
  SECTION("unpaid rent becomes debt on the axon by the existing rule") {
    evolab::Organism o = body({plainCell(1, 0, 0, 0), plainCell(2, side(), side(), 0)}, {{1, 2}});
    evolab::EnergonField field(42);
    evolab::Rng rng(13);
    evolab::stem::payUpkeep(o, field, evolab::kEntropyRate, rng);
    const std::uint32_t debt = o.neuralAxons.front().upkeepDebtBytes;
    CHECK(debt <= 1u);  // 0.0424 rounded stochastically
    CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  }
}

TEST_CASE("rent 4: the hop loss is 3% x length / 1.26 in the mean: 3% on a 1.26 axon, 4.24% on a "
          "1.78 one",
          "[rent][push][heat][part][gate1]") {
  const auto measure = [](float dx, float dz) {
    evolab::Organism o = body({plainCell(1, 0, 0, 200000), plainCell(2, dx, dz, 0)}, {{1, 2}});
    evolab::NeuralAxon& axon = o.neuralAxons.front();
    axon.feedWeight = axon.feedWeightGene = 1.0f;  // 64 bytes a hop
    evolab::RegisterTemplate t;
    // D165: a lone template that cares about no bit (was expected 3.5, width 7)
    t.drive.fill(0.0f);
    t.drive[axon.srcSocket] = evolab::valveLevel(1.0f);
    o.findNode(1)->energyRegister.templates = {t};
    std::uint64_t carried = 0;
    std::uint64_t delivered = 0;
    int bad = 0;
    std::int64_t drift = 0;
    for (int tick = 1; tick <= 4000; ++tick) {
      evolab::Organism c = o;  // from the same stores every tick
      evolab::Rng r(static_cast<std::uint64_t>(tick) * 31u + 1u);
      const std::int64_t before = evolab::stem::organismEnergy(c);
      const std::uint64_t heatBefore = c.ledgerEntropy;
      evolab::stem::push(c, static_cast<std::uint64_t>(tick), evolab::kEntropyRate, r);
      const std::uint64_t sent = c.neuralAxons.front().lastCarriedBytes;
      const std::uint64_t got = c.findNode(2)->ledgerAxonIn;
      CHECK(c.ledgerEntropy - heatBefore == sent - got);  // the loss is heat
      bad += evolab::stem::ledgerImbalancedNodes(c);
      drift += std::abs(evolab::stem::organismEnergy(c) - before);
      carried += sent;
      delivered += got;
    }
    CHECK(bad == 0);
    CHECK(drift == 0);
    REQUIRE(carried > 0);
    return std::pair<double, float>{
        1.0 - static_cast<double>(delivered) / static_cast<double>(carried),
        evolab::stem::axonBoneLength(o.neuralAxons.front())};
  };
  const auto [nominalLoss, nominalLength] = measure(0.0f, side());
  const auto [diagLoss, diagLength] = measure(side(), side());
  std::cout << "[rent 4] hop loss: " << nominalLength << " -> " << nominalLoss << ", " << diagLength
            << " -> " << diagLoss << '\n';
  CHECK(nominalLoss == Catch::Approx(evolab::kEntropyRate).margin(5.0e-4));
  CHECK(diagLoss ==
        Catch::Approx(evolab::stem::hopLossRate(diagLength, evolab::kEntropyRate)).margin(5.0e-4));
  CHECK(diagLoss == Catch::Approx(0.0424).margin(6.0e-4));
}

TEST_CASE("rent 5: every socket pays 0.03 a tick, wired or sealed: 0.24 for 8 sockets",
          "[rent][upkeep][part][gate1]") {
  // A lone cell (no axon, no register, no taste): it pays basal 1 and its 8 sockets' rent.
  evolab::Organism o = body({plainCell(1, 0, 0, 200000)}, {});
  evolab::EnergonField field(42);
  evolab::Rng rng(17);
  constexpr int kTicks = 40000;
  const std::uint64_t spentBefore = o.findNode(1)->ledgerSpent;
  int bad = 0;
  for (int t = 0; t < kTicks; ++t) {
    evolab::stem::payUpkeep(o, field, evolab::kEntropyRate, rng);
    bad += evolab::stem::ledgerImbalancedNodes(o);
  }
  const double perTick =
      static_cast<double>(o.findNode(1)->ledgerSpent - spentBefore) / static_cast<double>(kTicks);
  // D162: less touch's rent (a cheap specialty of every live cell, in the basal).
  const double socketRent =
      perTick - static_cast<double>(evolab::kStemCellBasalCostPerTick) -
      evolab::kStemCellBasalCostPerTick *
          evolab::capacity::specialtySize(*o.findNode(1), 0, evolab::kEntropyRate).touch;
  std::cout << "[rent 5] lone cell pays " << perTick << " a tick: socket rent " << socketRent
            << '\n';
  CHECK(bad == 0);
  CHECK(socketRent == Catch::Approx(0.24).margin(0.01));
  // Wired or sealed, the same: a cell with sealed (junction) sockets and wired ones pays alike.
  evolab::Organism wired = body({plainCell(1, 0, 0, 200000), plainCell(2, 0, side(), 200000)},
                                {{1, 2}, {2, 1}});
  for (evolab::SkeletonNode& n : wired.nodes) {
    n.socketTypes.fill(evolab::SocketType::Junction);
    CHECK(evolab::stem::socketRentPerTick(n, evolab::kEntropyRate) ==
          evolab::stem::socketRentPerTick(o.nodes.front(), evolab::kEntropyRate));
  }
}

TEST_CASE("rent 6: the gen-0 kite's rent by cell, and the world ledger drift 0 every tick",
          "[rent][kite][ledger][part][gate1]") {
  Room room;
  const evolab::Organism& kite = *room.camper();
  double bodyBefore = 0.0;
  double bodyAfter = 0.0;
  for (const evolab::SkeletonNode& n : kite.nodes) {
    int inbound = 0;
    double axonRent = 0.0;
    for (const evolab::NeuralAxon& a : kite.neuralAxons) {
      if (a.srcNodeId == n.id && a.uncappedNodeId == 0) {  // D86 amended: the sender pays
        ++inbound;
        axonRent += evolab::stem::axonRentPerTick(a, evolab::kEntropyRate);
      }
    }
    const double reg = static_cast<double>(evolab::stem::registerSlotCount(kite, n)) *
                       evolab::registerSlotUpkeepPerTick(evolab::kEntropyRate);
    // Sensing upkeep: taste (D42) or the perceptor's own cone (D94), one price per area.
    const double taste = evolab::capacity::senseCostPerTick(n);
    const double basal = evolab::kStemCellBasalCostPerTick;
    const double before = basal + reg + taste + inbound * 1.0;
    // The basal capacities' rent (D125, D126, 2026-11-29: sockets, the mouth's gape, D112, the
    // actuator's resistance receptor and flagellum; was the sockets and the gape) is basal too.
    // D157: and the tank's rent (structure rule on its share of a cell's volume), charged first.
    const double after = basal + reg + taste + axonRent +
                         evolab::capacity::specialtyRentPerTick(n, evolab::kEntropyRate) +
                         evolab::stem::tankRentPerTick(n, evolab::kEntropyRate);
    bodyBefore += before;
    bodyAfter += after;
    std::cout << "[rent 6] cell " << n.id << " (" << static_cast<int>(n.neuron) << "): basal "
              << basal << " register " << reg << " taste " << taste << " axons " << inbound
              << " -> " << axonRent << " sockets "
              << evolab::stem::socketRentPerTick(n, evolab::kEntropyRate) << " | before " << before
              << " after " << after << '\n';
    // Every kite cell sends (since D86's amendment of 2026-12-06 it pays for what it sends; it
    // paid for what it received before: the kite mirrors them) two sides and one diagonal, each at
    // the structure rule (D147; one gen-0 jitter).
    CHECK(inbound == 3);
    const double side1 = evolab::stem::frameVolumeShare(side());
    const double diag1 = evolab::stem::frameVolumeShare(diagonal());
    CHECK(axonRent == Catch::Approx(evolab::kEntropyRate * evolab::kStemCellBasalCostPerTick *
                                    (2.0 * side1 + diag1))
                          .epsilon(evolab::chaosJitterRate(evolab::kEntropyRate) * 1.01));
  }
  std::cout << "[rent 6] kite body rent per tick: before " << bodyBefore << " after " << bodyAfter
            << '\n';
  // The inspector's "days of energon" reads this sim function (the same rules).
  CHECK(evolab::stem::meanUpkeepPerTick(kite, evolab::kEntropyRate) ==
        Catch::Approx(bodyAfter).epsilon(1e-5));

  std::int64_t worstDrift = 0;
  int ledgerBad = 0;
  int ticks = 0;
  for (int t = 0; t < 600; ++t) {
    room.step();
    const evolab::Organism* o = room.camper();
    if (o == nullptr || !o->alive) {
      break;
    }
    ++ticks;
    ledgerBad += evolab::stem::ledgerImbalancedNodes(*o);
    worstDrift = std::max<std::int64_t>(worstDrift, std::abs(room.population.energyAudit().drift()));
  }
  CHECK(ticks == 600);
  CHECK(ledgerBad == 0);
  CHECK(worstDrift == 0);
}

TEST_CASE("rent 7: an axon's grace is one tick of its paying cell's upkeep, scaled by its length "
          "and a heritable gene (D95, D133)",
          "[rent][upkeep][genome][part][gate1]") {
  using namespace evolab;
  // D133: the debt an axon tolerates is its grace gene x its payer's whole upkeep a tick
  // (stem::cellUpkeepPerTick) x length / 1.26. Cell 1, the axon's SENDER (D86 amended by Paul
  // 2026-12-06; cell 2, the receiver, paid until then; a plain cell: basal 1, 8 sockets 0.24, no
  // register or sense) pays the axon's rent too: 1.24 + its structure rent (D147). Since D162
  // every live cell also rents touch, a cheap specialty (the entropy rate of a cell): 1.27.
  const auto touchRent = [](const SkeletonNode& n) {
    return static_cast<double>(kStemCellBasalCostPerTick) *
           capacity::specialtySize(n, 0, evolab::kEntropyRate).touch;
  };
  const auto pair = [](float dx, float dz, float gene) {
    Organism o = body({plainCell(1, 0, 0, 0), plainCell(2, dx, dz, 0)}, {{1, 2}});
    o.neuralAxons.front().upkeepGraceGene = gene;
    return o;
  };
  {
    const Organism o = pair(0.0f, side(), 1.0f);
    const NeuralAxon& a = o.neuralAxons.front();
    CHECK(a.upkeepGraceGene == 1.0f);
    CHECK(stem::axonBoneLength(a) == Catch::Approx(side()).epsilon(1e-6));
    const double upkeep = stem::cellUpkeepPerTick(o, *o.findNode(1), evolab::kEntropyRate);
    CHECK(upkeep == Catch::Approx(kStemCellBasalCostPerTick +
                                  stem::socketRentPerTick(*o.findNode(1), evolab::kEntropyRate) +
                                  stem::axonRentPerTick(a, evolab::kEntropyRate) +
                                  touchRent(*o.findNode(1)))
                        .epsilon(1e-6));
    CHECK(upkeep == Catch::Approx(1.24 + touchRent(*o.findNode(1)) +
                                  stem::axonRentPerTick(a, evolab::kEntropyRate))
                        .epsilon(1e-5));
    CHECK(stem::cellUpkeepPerTick(o, *o.findNode(2), evolab::kEntropyRate) ==
          Catch::Approx(1.24 + touchRent(*o.findNode(2))).epsilon(1e-5));
    CHECK(stem::axonGraceBytes(o, a, evolab::kEntropyRate) == Catch::Approx(upkeep).epsilon(1e-6));
  }
  {
    const Organism o = pair(side(), side(), 1.0f);
    const NeuralAxon& a = o.neuralAxons.front();
    CHECK(stem::axonBoneLength(a) == Catch::Approx(diagonal()).epsilon(1e-5));
    const double upkeep = stem::cellUpkeepPerTick(o, *o.findNode(1), evolab::kEntropyRate);
    CHECK(upkeep == Catch::Approx(1.24 + touchRent(*o.findNode(1)) +
                                  stem::axonRentPerTick(a, evolab::kEntropyRate))
                        .epsilon(1e-5));
    CHECK(stem::axonGraceBytes(o, a, evolab::kEntropyRate) ==
          Catch::Approx(upkeep * std::sqrt(2.0)).epsilon(1e-5));
  }
  {
    const Organism o = pair(0.0f, side(), 2.0f);
    CHECK(stem::axonGraceBytes(o, o.neuralAxons.front(), evolab::kEntropyRate) ==
          Catch::Approx(2.0 * stem::cellUpkeepPerTick(o, *o.findNode(1), evolab::kEntropyRate))
              .epsilon(1e-5));
  }
  {
    // No live payer, no grace.
    Organism o = pair(0.0f, side(), 1.0f);
    o.findNode(1)->alive = false;
    CHECK(stem::axonGraceBytes(o, o.neuralAxons.front(), evolab::kEntropyRate) == 0.0f);
  }
  {
    // The gen-0 kite: the cells' upkeep sums to the body's (the inspector's figure), with each
    // cell's tank rent (D157: charged by payUpkeep, not part of the cell's upkeep for its grace).
    Room room;
    const Organism& kite = *room.camper();
    double sum = 0.0;
    for (const SkeletonNode& n : kite.nodes) {
      sum += stem::cellUpkeepPerTick(kite, n, evolab::kEntropyRate) +
             stem::tankRentPerTick(n, evolab::kEntropyRate);
    }
    CHECK(sum == Catch::Approx(stem::meanUpkeepPerTick(kite, evolab::kEntropyRate)).epsilon(1e-5));
    for (const NeuralAxon& a : kite.neuralAxons) {
      std::cout << "[rent 7] kite axon " << a.srcNodeId << ">" << a.dstNodeId << " length "
                << stem::axonBoneLength(a) << " payer upkeep "
                << stem::cellUpkeepPerTick(kite, *kite.findNode(a.srcNodeId), evolab::kEntropyRate)
                << " grace " << stem::axonGraceBytes(kite, a, evolab::kEntropyRate) << '\n';
    }
  }

  // Behaviour: the sender (the payer since 2026-12-06) holds nothing, so the rent becomes the
  // axon's debt (0 or 1 byte more
  // a tick); it is marked for pruning on the tick its debt passes its grace.
  const auto marked = [&](float dz, float dx, float gene, std::uint32_t debtBefore,
                          std::uint64_t seed) {
    evolab::Organism o = pair(dx, dz, gene);
    evolab::NeuralAxon& axon = o.neuralAxons.front();
    axon.upkeepDebtBytes = debtBefore;
    evolab::EnergonField field(42);
    evolab::Rng rng(seed);
    evolab::stem::payUpkeep(o, field, evolab::kEntropyRate, rng);
    REQUIRE(o.findNode(1)->alive);  // the payer itself is still within its own grace
    return std::pair<bool, std::uint32_t>{evolab::axonMarkedForPruning(o.neuralAxons.front()),
                                          o.neuralAxons.front().upkeepDebtBytes};
  };
  for (std::uint64_t seed = 1; seed <= 20; ++seed) {
    INFO("seed " << seed);
    // (Since D162 each grace is 1.27 / 1.24 of these, touch's rent; the cases below hold.)
    // Nominal, seed gene: grace 1.27 bytes: 0 (+0..1) is tolerated, 2 (+0..1) is not.
    const auto fresh = marked(side(), 0.0f, 1.0f, 0, seed);
    CHECK_FALSE(fresh.first);
    CHECK(fresh.second <= 1u);
    CHECK(marked(side(), 0.0f, 1.0f, 2, seed).first);
    // A gene of 2: 2.54: 1 (+0..1) is tolerated, 3 (+0..1) is not.
    CHECK_FALSE(marked(side(), 0.0f, 2.0f, 1, seed).first);
    CHECK(marked(side(), 0.0f, 2.0f, 3, seed).first);
    // A gene of 10: 12.7 nominal (11 tolerated, 13 not); 18.1 on the diagonal (16, which the
    // nominal wire would not tolerate, is; 19 is not).
    CHECK_FALSE(marked(side(), 0.0f, 10.0f, 11, seed).first);
    CHECK(marked(side(), 0.0f, 10.0f, 13, seed).first);
    CHECK_FALSE(marked(side(), side(), 10.0f, 16, seed).first);
    CHECK(marked(side(), side(), 10.0f, 19, seed).first);
  }
}

TEST_CASE("rent 8: the grace gene is seeded, built, extracted, copied with jitter and "
          "round-trips (D95)",
          "[rent][genome][part][gate1]") {
  using namespace evolab;
  // Gen-0: seed 3 (D133: three ticks of the paying cell's upkeep; was 1), jittered like the
  // other positive axon genes. The placenta's plan axons (cord, feed) take the same gene seed.
  CHECK(axonGenesAtSeed().upkeepGraceGene == 3.0f);
  Room room;
  const Organism& kite = *room.camper();
  REQUIRE(kite.neuralAxons.size() == 12);
  bool moved = false;
  for (const NeuralAxon& a : kite.neuralAxons) {
    CHECK(a.upkeepGraceGene >= 3.0f * (1.0f - chaosJitterRate(kEntropyRate)) - 1e-5f);
    CHECK(a.upkeepGraceGene <= 3.0f * (1.0f + chaosJitterRate(kEntropyRate)) + 1e-5f);
    moved = moved || a.upkeepGraceGene != 3.0f;
  }
  for (const AxonGenes* g : {&kite.fruiting.cord.axon, &kite.fruiting.placenta.feedAxon}) {
    CHECK(g->upkeepGraceGene >= 3.0f * (1.0f - chaosJitterRate(kEntropyRate)) - 1e-5f);
    CHECK(g->upkeepGraceGene <= 3.0f * (1.0f + chaosJitterRate(kEntropyRate)) + 1e-5f);
  }
  CHECK(moved);
  // Body -> genome -> body: the gene goes with each axon.
  const Genome genome = extractGenome(kite);
  REQUIRE(genome.axons.size() == kite.neuralAxons.size());
  for (const AxonGenes& g : genome.axons) {
    const NeuralAxon* a = kite.findNeuralAxon(g.srcLocusId, g.dstLocusId);
    REQUIRE(a != nullptr);
    CHECK(g.upkeepGraceGene == a->upkeepGraceGene);
    CHECK(buildAxon(g, g.srcLocusId, g.dstLocusId).upkeepGraceGene == g.upkeepGraceGene);
  }
  CHECK(genome.fruiting.cord.axon.upkeepGraceGene == kite.fruiting.cord.axon.upkeepGraceGene);
  CHECK(genome.fruiting.placenta.feedAxon.upkeepGraceGene ==
        kite.fruiting.placenta.feedAxon.upkeepGraceGene);

  Genome source = genome;
  for (AxonGenes& g : source.axons) {
    g.upkeepGraceGene = 2.0f;
  }
  source.fruiting.cord.axon.upkeepGraceGene = 2.0f;
  source.fruiting.placenta.feedAxon.upkeepGraceGene = 2.0f;
  SECTION("entropy off: copied exactly") {
    Rng rng(5);
    const Genome copy = copyGenomeWithEntropy(source, rng, GenomeCopyRates{0.0f, 0.0f});
    for (const AxonGenes& g : copy.axons) {
      CHECK(g.upkeepGraceGene == 2.0f);
    }
    CHECK(copy.fruiting.cord.axon.upkeepGraceGene == 2.0f);
    CHECK(copy.fruiting.placenta.feedAxon.upkeepGraceGene == 2.0f);
  }
  SECTION("entropy on: multiplicative jitter within the world rate, every axon gene its own") {
    double sum = 0.0;
    int n = 0;
    for (std::uint64_t seed = 1; seed <= 300; ++seed) {
      Rng rng(seed);
      const Genome copy =
          copyGenomeWithEntropy(source, rng, GenomeCopyRates{chaosJitterRate(kEntropyRate), 0.0f});
      std::vector<float> genes;
      for (const AxonGenes& g : copy.axons) {
        genes.push_back(g.upkeepGraceGene);
      }
      genes.push_back(copy.fruiting.cord.axon.upkeepGraceGene);
      genes.push_back(copy.fruiting.placenta.feedAxon.upkeepGraceGene);
      for (float g : genes) {
        CHECK(g >= 2.0f * (1.0f - chaosJitterRate(kEntropyRate)) - 1e-5f);
        CHECK(g <= 2.0f * (1.0f + chaosJitterRate(kEntropyRate)) + 1e-5f);
        sum += g;
        ++n;
      }
      CHECK(std::adjacent_find(genes.begin(), genes.end()) == genes.end());  // independent draws
    }
    CHECK(sum / n == Catch::Approx(2.0).margin(0.005));
  }
}

TEST_CASE("rent 9: socket rent is basal (D96): debt, death (D134) and the one-tick reserve count it",
          "[rent][upkeep][part][gate1]") {
  using namespace evolab;
  SkeletonNode cell;
  // D162: with touch's rent (a cheap specialty of every live cell, the entropy rate of a cell).
  const double touchRent = static_cast<double>(kStemCellBasalCostPerTick) *
                           capacity::specialtySize(cell, 0, evolab::kEntropyRate).touch;
  CHECK(stem::cellBasalPerTick(cell, evolab::kEntropyRate) ==
        Catch::Approx(kStemCellBasalCostPerTick +
                      stem::socketRentPerTick(cell, evolab::kEntropyRate) + touchRent));
  // Death (D134): a cell dies past its cell grace gene x its whole upkeep a tick
  // (cellUpkeepPerTick, socket rent included): at the seed 3, 3 x 1.24 = 3.72; with a gene of 10,
  // 12.4 (was kNeuronBasalGraceTicks x its basal, 8 x 1.24 = 9.92, for every cell).
  CHECK(cell.cellGraceGene == 3.0f);
  CHECK(LocusGenes{}.cellGraceGene == 3.0f);
  for (std::uint64_t seed = 1; seed <= 20; ++seed) {
    INFO("seed " << seed);
    for (const auto& [gene, debt, dies] :
         {std::tuple<float, std::uint32_t, bool>{3.0f, 1, false}, {3.0f, 3, true},
          {10.0f, 10, false}, {10.0f, 12, true}}) {
      INFO("gene " << gene << " debt " << debt);
      Organism o = body({plainCell(1, 0, 0, 0), plainCell(2, 0, side(), 200000)}, {});
      o.findNode(1)->debtBytes = debt;
      o.findNode(1)->cellGraceGene = gene;
      CHECK(stem::cellUpkeepPerTick(o, *o.findNode(1), evolab::kEntropyRate) ==
            Catch::Approx(1.24 + touchRent).epsilon(1e-5));  // D162: 1.27
      EnergonField field(42);
      Rng rng(seed);
      stem::payUpkeep(o, field, evolab::kEntropyRate, rng);
      // Gene 3: 1 + 1..2 = 2..3 survives, 3 + 1..2 = 4..5 dies; gene 10: 10 + 1..2 = 11..12
      // survives, 12 + 1..2 = 13..14 dies.
      CHECK(o.findNode(1)->alive == !dies);
      CHECK(stem::ledgerImbalancedNodes(o) == 0);
    }
  }
  // The push's one-tick reserve is the cell's whole upkeep a tick (D150, cellUpkeepPerTick, socket
  // rent included; since D86's amendment of 2026-12-06 its two outbound axons' rent too): a sender
  // holding 10 can spend 10 less that.
  Organism o = body({plainCell(1, 0, 0, 10), plainCell(2, 0, side(), 0), plainCell(3, side(), 0, 0)},
                    {{1, 2}, {1, 3}});
  RegisterTemplate t;
  // D165: a lone template that cares about no bit (was expected 3.5, width 7)
  t.drive.fill(0.0f);
  for (const NeuralAxon& a : o.neuralAxons) {
    t.drive[a.srcSocket] = evolab::valveLevel(1.0f);
  }
  o.findNode(1)->energyRegister.templates = {t};
  std::uint64_t sum = 0;
  constexpr int kRuns = 4000;
  for (int run = 0; run < kRuns; ++run) {
    Organism c = o;
    Rng r(static_cast<std::uint64_t>(run) + 3);
    stem::push(c, 1, evolab::kEntropyRate, r);
    sum += c.findNode(1)->ledgerAxonOut;
  }
  const double spent = static_cast<double>(sum) / kRuns;
  const double reserve = stem::cellUpkeepPerTick(o, *o.findNode(1), evolab::kEntropyRate);
  std::cout << "[rent 9] spendable of 10: " << spent << " (reserve " << reserve << ")\n";
  CHECK(reserve >= stem::cellBasalPerTick(*o.findNode(1), evolab::kEntropyRate));  // rent counted
  CHECK(spent == Catch::Approx(10.0 - reserve).margin(0.03));
}
