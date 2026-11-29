// What a body pays for its wiring and membrane (2026-11-27, Paul: D84, D86, D93).
//
//   - D84: a bone costs in proportion to its length. Every placed thing with a length (each bone,
//     each axon, which carries its bone, and the cord) costs kParthenogenesisStepBasalCost x
//     length / nominalBoneLength(kWorldCellSize) (8 at 1.26, ~11.3 at 1.78); the cell itself
//     stays the flat 8. Held as structural mass (D55) and released at death.
//   - D86: an axon's running costs scale with its length like a resistor: rent
//     kAxonTransitBasalCostPerTick x length / 1.26 per tick, hop loss kEntropyRate x length / 1.26
//     per hop.
//   - D93: every socket pays kEntropyRate per tick, wired or sealed (8 sockets: 0.24).
//
// Fractions are paid in whole bytes by stochastic rounding on the caller's keyed stream (as the
// register's 0.03-per-slot upkeep), so the means are exact; the ledger balances every tick.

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
// rent and its inbound axons' rent, nothing else.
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
  config.spawnRateMax = 0.0f;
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
    energon.tick(world, 1.0f, kCell, kHeight, 1);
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
      cell, evolab::capacity::plannedRegisterSlots(bud.genome, locus, cell));
}

}  // namespace

TEST_CASE("rent 1: prices derive from existing constants and the bone's length", "[rent][cost][part][gate1]") {
  using namespace evolab;
  // D84: 8 for a nominal bone, 8 x sqrt 2 for the kite's diagonal; the cell stays 8.
  CHECK(stem::lengthBuildCost(side()) == static_cast<float>(kParthenogenesisStepBasalCost));
  CHECK(stem::lengthBuildCost(diagonal()) == Catch::Approx(8.0 * std::sqrt(2.0)).epsilon(1e-6));
  CHECK(stem::lengthBuildCost(diagonal()) == Catch::Approx(11.31).margin(0.01));
  // D86: rent 1 and hop loss 3% on a nominal wire; 1.41 and 4.24% on the diagonal.
  NeuralAxon nominal;
  nominal.boneRestLength = side();
  NeuralAxon diag;
  diag.boneRestLength = diagonal();
  CHECK(stem::axonRentPerTick(nominal) == static_cast<float>(kAxonTransitBasalCostPerTick));
  CHECK(stem::axonRentPerTick(diag) == Catch::Approx(std::sqrt(2.0)).epsilon(1e-6));
  CHECK(stem::hopLossRate(side()) == kEntropyRate);
  CHECK(stem::hopLossRate(diagonal()) == Catch::Approx(0.03 * std::sqrt(2.0)).epsilon(1e-6));
  // An axon not seated yet is priced at the nominal bone.
  NeuralAxon unseated;
  CHECK(unseated.boneRestLength < 0.0f);
  CHECK(stem::axonRentPerTick(unseated) == static_cast<float>(kAxonTransitBasalCostPerTick));
  // D93: kEntropyRate per socket the cell has (today kRegisterSocketCount = 8): 0.24.
  SkeletonNode cell;
  CHECK(cell.socketTypes.size() == kRegisterSocketCount);
  CHECK(stem::socketRentPerTick(cell) ==
        Catch::Approx(static_cast<double>(kRegisterSocketCount) * kEntropyRate));
  CHECK(stem::socketRentPerTick(cell) == Catch::Approx(0.24).margin(1e-6));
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
  REQUIRE(evolab::initiateBud(mother, C, kCell, 0, rng, options));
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
        *placenta,
        evolab::capacity::plannedRegisterSlots(mother.buds.front().genome, 0, *placenta));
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
    REQUIRE(evolab::tryBuildStep(o, 0, r));
    paid = o.findNode(o.buds.front().placentaNodeId)->ledgerBuiltOut - builtOut;
    const evolab::SkeletonNode& cell = o.nodes.back();
    // The cell: flat, and its capacities on top (D125, D126, 2026-11-29: kParthenogenesisStepBasalCost
    // x their size, whole bytes by stochastic rounding; D112 priced the mouth's gape only, and
    // before it the cell was flat).
    const float capacities = capacityPrice(o, cell);
    CHECK(cell.structuralMass >= evolab::kParthenogenesisStepBasalCost +
                                     static_cast<std::uint32_t>(std::floor(capacities)));
    CHECK(cell.structuralMass <= evolab::kParthenogenesisStepBasalCost +
                                     static_cast<std::uint32_t>(std::ceil(capacities)));
    placed.clear();
    std::uint64_t held = cell.structuralMass;
    for (std::size_t k = axonsBefore; k < o.neuralAxons.size(); ++k) {
      placed.push_back({evolab::stem::axonBoneLength(o.neuralAxons[k]), o.neuralAxons[k].structuralMass});
      held += o.neuralAxons[k].structuralMass;
    }
    CHECK(held == paid);  // every byte paid is held where it was placed
  };

  SECTION("step 1: M off the placenta, every bone 1.26: 8 per item, as before") {
    std::vector<Placed> placed;
    std::uint64_t paid = 0;
    buildOne(mother, rng, placed, paid);
    CHECK(mother.nodes.back().neuron == NeuronType::Mouth);
    REQUIRE(placed.size() == 1);  // the placenta's one feed axon (D89: no return axon)
    for (const Placed& p : placed) {
      CHECK(p.length == side());
    }
    // The feed axon carries the step's bone: 8 + 8; the cell 8, and its capacities (D125, D126:
    // the mouth's sockets, gape, taste disc and register; D112 priced the gape alone, and before
    // it the step was 24 in all).
    CHECK(placed[0].mass == 16u);
    const std::uint32_t capacityMass =
        mother.nodes.back().structuralMass - evolab::kParthenogenesisStepBasalCost;
    CHECK(paid == 24u + capacityMass);
    CHECK(static_cast<float>(capacityMass) >=
          std::floor(capacityPrice(mother, mother.nodes.back())));
    CHECK(static_cast<float>(capacityMass) <=
          std::ceil(capacityPrice(mother, mother.nodes.back())));
    CHECK(evolab::stem::ledgerImbalancedNodes(mother) == 0);
    CHECK(evolab::stem::organismLedgerDrift(mother) == driftBefore);
  }

  SECTION("step 2: A off M by the diagonal: its axons ~11.3 each (exact in the mean), the bone too") {
    REQUIRE(evolab::tryBuildStep(mother, 0, rng));  // step 1 (M)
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
      REQUIRE(placed.size() == 2);  // M->A and A->M (the diagonal); no feed axon (D89)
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
      paidTotal += paid;
      costTotal += cost;
      if (run == 0) {
        CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
        CHECK(evolab::stem::organismLedgerDrift(o) == driftBefore);
        // The diagonal is the kite's 1.78 (one gen-0 jitter).
        CHECK(placed[0].length == Catch::Approx(diagonal()).epsilon(evolab::kChaosJitterRate * 1.01));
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
    REQUIRE(evolab::tryBuildStep(mother, 0, rng));  // M
    REQUIRE(evolab::tryBuildStep(mother, 0, rng));  // A, by the diagonal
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
    evolab::stem::killCells(mother, std::vector<std::uint32_t>(dying.begin(), dying.end()), field,
                            deathRng);
    CHECK(evolab::stem::organismStructuralMass(mother) == structureBefore);  // held until deletion
    const std::uint64_t heatBefore = mother.ledgerEntropy;
    const std::uint64_t fieldBefore = mother.ledgerReleasedToField;
    const evolab::stem::DisposalReport report = evolab::stem::disposeDeadCells(mother, field, deathRng);
    CHECK(report.cellsRemoved == 3);
    CHECK(report.structureReleased == booked);
    CHECK(evolab::stem::organismStructuralMass(mother) == structureBefore - booked);
    CHECK(mother.ledgerEntropy - heatBefore + mother.ledgerReleasedToField - fieldBefore == booked);
    CHECK(evolab::stem::ledgerImbalancedNodes(mother) == 0);
    CHECK(evolab::stem::organismLedgerDrift(mother) == driftBefore);
    std::cout << "[rent 2] bud tissue booked " << booked << ", released " << report.structureReleased
              << '\n';
  }
}

TEST_CASE("rent 3: an axon's rent is 1 x length / 1.26 a tick in the mean (1.41 on the diagonal), "
          "paid by its receiver, the ledger balanced",
          "[rent][upkeep][part][gate1]") {
  // Cell 2 receives one axon from cell 1; cell 1 receives none. Both pay basal and socket rent
  // alike, so what cell 2 pays more is the axon's rent.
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
      evolab::stem::payUpkeep(o, field, rng);
      bad += evolab::stem::ledgerImbalancedNodes(o);
      drift += std::abs(evolab::stem::organismEnergy(o) - energyBefore);
    }
    CHECK(bad == 0);
    CHECK(drift == 0);
    CHECK(o.findNode(1)->debtBytes == 0u);
    CHECK(o.neuralAxons.front().upkeepDebtBytes == 0u);
    const double rent =
        (static_cast<double>(o.findNode(2)->ledgerSpent - spent2) -
         static_cast<double>(o.findNode(1)->ledgerSpent - spent1)) /
        static_cast<double>(ticks);
    return std::pair<double, float>{rent, evolab::stem::axonBoneLength(o.neuralAxons.front())};
  };

  SECTION("a nominal axon pays exactly 1 a tick, as before") {
    const auto [rent, length] = measure(0.0f, side(), 2000, 5);
    CHECK(length == Catch::Approx(side()).epsilon(1e-6));
    CHECK(rent == Catch::Approx(1.0).margin(0.03));
  }
  SECTION("the kite's diagonal (1.78) pays 1.41 a tick in the mean") {
    const float d = side();  // (1.26, 1.26) away: 1.78
    const auto [rent, length] = measure(d, d, 40000, 7);
    CHECK(length == Catch::Approx(diagonal()).epsilon(1e-5));
    std::cout << "[rent 3] axon length " << length << " rent/tick " << rent << " (exact "
              << length / side() << ")\n";
    CHECK(rent == Catch::Approx(length / side()).margin(0.02));
    CHECK(rent == Catch::Approx(1.414).margin(0.02));
  }
  SECTION("unpaid rent becomes debt on the axon by the existing rule") {
    evolab::Organism o = body({plainCell(1, 0, 0, 0), plainCell(2, side(), side(), 0)}, {{1, 2}});
    evolab::EnergonField field(42);
    evolab::Rng rng(13);
    evolab::stem::payUpkeep(o, field, rng);
    const std::uint32_t debt = o.neuralAxons.front().upkeepDebtBytes;
    CHECK((debt == 1u || debt == 2u));  // 1.41 rounded stochastically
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
    t.expected.fill(3.5f);
    t.width = 7.0f;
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
      evolab::stem::push(c, static_cast<std::uint64_t>(tick), r);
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
  CHECK(diagLoss == Catch::Approx(evolab::stem::hopLossRate(diagLength)).margin(5.0e-4));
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
    evolab::stem::payUpkeep(o, field, rng);
    bad += evolab::stem::ledgerImbalancedNodes(o);
  }
  const double perTick =
      static_cast<double>(o.findNode(1)->ledgerSpent - spentBefore) / static_cast<double>(kTicks);
  const double socketRent = perTick - static_cast<double>(evolab::kStemCellBasalCostPerTick);
  std::cout << "[rent 5] lone cell pays " << perTick << " a tick: socket rent " << socketRent
            << '\n';
  CHECK(bad == 0);
  CHECK(socketRent == Catch::Approx(0.24).margin(0.01));
  // Wired or sealed, the same: a cell with sealed (junction) sockets and wired ones pays alike.
  evolab::Organism wired = body({plainCell(1, 0, 0, 200000), plainCell(2, 0, side(), 200000)},
                                {{1, 2}, {2, 1}});
  for (evolab::SkeletonNode& n : wired.nodes) {
    n.socketTypes.fill(evolab::SocketType::Junction);
    CHECK(evolab::stem::socketRentPerTick(n) == evolab::stem::socketRentPerTick(o.nodes.front()));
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
      if (a.dstNodeId == n.id && a.uncappedNodeId == 0) {
        ++inbound;
        axonRent += evolab::stem::axonRentPerTick(a);
      }
    }
    const double reg = static_cast<double>(evolab::stem::registerSlotCount(kite, n)) *
                       evolab::kRegisterSlotUpkeepPerTick;
    // Sensing upkeep: taste (D42) or the perceptor's own cone (D94), one price per area.
    const double taste = evolab::capacity::senseCostPerTick(n);
    const double basal = evolab::kStemCellBasalCostPerTick;
    const double before = basal + reg + taste + inbound * 1.0;
    // The basal capacities' rent (D125, D126, 2026-11-29: sockets, the mouth's gape, D112, the
    // actuator's resistance receptor and flagellum; was the sockets and the gape) is basal too.
    const double after = basal + reg + taste + axonRent + evolab::capacity::specialtyRentPerTick(n);
    bodyBefore += before;
    bodyAfter += after;
    std::cout << "[rent 6] cell " << n.id << " (" << static_cast<int>(n.neuron) << "): basal "
              << basal << " register " << reg << " taste " << taste << " axons " << inbound
              << " -> " << axonRent << " sockets " << evolab::stem::socketRentPerTick(n)
              << " | before " << before << " after " << after << '\n';
    // Every kite cell receives two sides and one diagonal: 2 + sqrt 2 (one gen-0 jitter).
    CHECK(inbound == 3);
    CHECK(axonRent == Catch::Approx(2.0 + std::sqrt(2.0)).epsilon(evolab::kChaosJitterRate * 1.01));
  }
  std::cout << "[rent 6] kite body rent per tick: before " << bodyBefore << " after " << bodyAfter
            << '\n';
  // The inspector's "days of energon" reads this sim function (the same rules).
  CHECK(evolab::stem::meanUpkeepPerTick(kite) == Catch::Approx(bodyAfter).epsilon(1e-5));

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

TEST_CASE("rent 7: an axon's grace scales with its length and a heritable gene (D95)",
          "[rent][upkeep][genome][part][gate1]") {
  using namespace evolab;
  // The debt an axon tolerates: 8 (the old threshold) x length / 1.26 x its grace gene.
  NeuralAxon nominal;
  nominal.boneRestLength = side();
  CHECK(nominal.upkeepGraceGene == 1.0f);
  CHECK(stem::axonGraceBytes(nominal) ==
        static_cast<float>(kNeuronBasalGraceTicks * kAxonTransitBasalCostPerTick));
  NeuralAxon diag;
  diag.boneRestLength = diagonal();
  CHECK(stem::axonGraceBytes(diag) == Catch::Approx(8.0 * std::sqrt(2.0)).epsilon(1e-6));
  NeuralAxon doubled = nominal;
  doubled.upkeepGraceGene = 2.0f;
  CHECK(stem::axonGraceBytes(doubled) == Catch::Approx(16.0).epsilon(1e-6));

  // Behaviour: the receiver holds nothing, so the rent becomes the axon's debt; it is marked for
  // pruning on the tick its debt passes its grace.
  const auto marked = [](float dz, float dx, float gene, std::uint32_t debtBefore,
                         std::uint64_t seed) {
    evolab::Organism o = body({plainCell(1, 0, 0, 0), plainCell(2, dx, dz, 0)}, {{1, 2}});
    evolab::NeuralAxon& axon = o.neuralAxons.front();
    axon.upkeepGraceGene = gene;
    axon.upkeepDebtBytes = debtBefore;
    evolab::EnergonField field(42);
    evolab::Rng rng(seed);
    evolab::stem::payUpkeep(o, field, rng);
    REQUIRE(o.findNode(2)->alive);  // the payer itself is still within its own grace
    return std::pair<bool, std::uint32_t>{evolab::axonMarkedForPruning(o.neuralAxons.front()),
                                          o.neuralAxons.front().upkeepDebtBytes};
  };
  for (std::uint64_t seed = 1; seed <= 20; ++seed) {
    INFO("seed " << seed);
    // A nominal axon: the old threshold, exactly (rent 1 a tick, no fraction).
    CHECK(marked(side(), 0.0f, 1.0f, 7, seed) == std::pair<bool, std::uint32_t>{false, 8u});
    CHECK(marked(side(), 0.0f, 1.0f, 8, seed) == std::pair<bool, std::uint32_t>{true, 9u});
    // The diagonal: x 1.41 (11.3): a debt of 10-11 is tolerated (the old rule pruned it), 12+ not.
    CHECK_FALSE(marked(side(), side(), 1.0f, 9, seed).first);
    CHECK(marked(side(), side(), 1.0f, 11, seed).first);
    // A gene of 2 doubles it: 16.
    CHECK(marked(side(), 0.0f, 2.0f, 15, seed) == std::pair<bool, std::uint32_t>{false, 16u});
    CHECK(marked(side(), 0.0f, 2.0f, 16, seed) == std::pair<bool, std::uint32_t>{true, 17u});
  }
}

TEST_CASE("rent 8: the grace gene is seeded, built, extracted, copied with jitter and "
          "round-trips (D95)",
          "[rent][genome][part][gate1]") {
  using namespace evolab;
  // Gen-0: seed 1, jittered like the other positive axon genes.
  Room room;
  const Organism& kite = *room.camper();
  REQUIRE(kite.neuralAxons.size() == 12);
  bool moved = false;
  for (const NeuralAxon& a : kite.neuralAxons) {
    CHECK(a.upkeepGraceGene >= 1.0f - kChaosJitterRate - 1e-6f);
    CHECK(a.upkeepGraceGene <= 1.0f + kChaosJitterRate + 1e-6f);
    moved = moved || a.upkeepGraceGene != 1.0f;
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
          copyGenomeWithEntropy(source, rng, GenomeCopyRates{kChaosJitterRate, 0.0f});
      std::vector<float> genes;
      for (const AxonGenes& g : copy.axons) {
        genes.push_back(g.upkeepGraceGene);
      }
      genes.push_back(copy.fruiting.cord.axon.upkeepGraceGene);
      genes.push_back(copy.fruiting.placenta.feedAxon.upkeepGraceGene);
      for (float g : genes) {
        CHECK(g >= 2.0f * (1.0f - kChaosJitterRate) - 1e-5f);
        CHECK(g <= 2.0f * (1.0f + kChaosJitterRate) + 1e-5f);
        sum += g;
        ++n;
      }
      CHECK(std::adjacent_find(genes.begin(), genes.end()) == genes.end());  // independent draws
    }
    CHECK(sum / n == Catch::Approx(2.0).margin(0.005));
  }
}

TEST_CASE("rent 9: socket rent is basal (D96): debt, death and the one-tick reserve count it",
          "[rent][upkeep][part][gate1]") {
  using namespace evolab;
  SkeletonNode cell;
  CHECK(stem::cellBasalPerTick(cell) ==
        Catch::Approx(kStemCellBasalCostPerTick + stem::socketRentPerTick(cell)));
  // Death: a cell dies past kNeuronBasalGraceTicks of its basal, now 8 x 1.24 = 9.92.
  for (std::uint64_t seed = 1; seed <= 20; ++seed) {
    INFO("seed " << seed);
    for (const auto& [debt, dies] : {std::pair<std::uint32_t, bool>{7, false}, {9, true}}) {
      Organism o = body({plainCell(1, 0, 0, 0), plainCell(2, 0, side(), 200000)}, {});
      o.findNode(1)->debtBytes = debt;
      EnergonField field(42);
      Rng rng(seed);
      stem::payUpkeep(o, field, rng);
      // 7 + 1..2 = 8..9 survives (the old 8-byte rule killed a 9); 9 + 1..2 dies.
      CHECK(o.findNode(1)->alive == !dies);
      CHECK(stem::ledgerImbalancedNodes(o) == 0);
    }
  }
  // The push's one-tick reserve: a sender holding 10 with no inbound axon can spend 10 - 1.24.
  Organism o = body({plainCell(1, 0, 0, 10), plainCell(2, 0, side(), 0), plainCell(3, side(), 0, 0)},
                    {{1, 2}, {1, 3}});
  RegisterTemplate t;
  t.expected.fill(3.5f);
  t.width = 7.0f;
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
    stem::push(c, 1, r);
    sum += c.findNode(1)->ledgerAxonOut;
  }
  const double spent = static_cast<double>(sum) / kRuns;
  std::cout << "[rent 9] spendable of 10: " << spent << '\n';
  CHECK(spent == Catch::Approx(10.0 - stem::cellBasalPerTick(*o.findNode(1))).margin(0.03));
}
