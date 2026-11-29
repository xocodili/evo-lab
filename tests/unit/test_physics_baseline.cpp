// Physics-first baseline invariants (2026-11-23). See the "Baseline plan" tab of the research
// proposal. These gate the generic stem-cell core on physics, not on population counts.

#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"

#include <cmath>
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct Tank {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::DayCycle dayCycle;
  evolab::EnergonField energon;
  evolab::CellPopulation cells;

  Tank(std::uint64_t seed, int campers, float supply)
      : config(makeConfig(seed, campers)),
        world(config.seed, config.resolution, evolab::makeTideFromConfig(config)),
        dayCycle(static_cast<float>(evolab::kTicksPerDay)),
        energon(config.seed, makeEnergon(supply, campers)) {
    cells.seedCampers(world, evolab::kWorldCellSize, evolab::kTerrainHeightScale, campers,
                      config.seed);
  }

  static evolab::SimConfig makeConfig(std::uint64_t seed, int campers) {
    evolab::SimConfig c;
    c.seed = seed;
    c.camperCount = campers;
    return c;
  }
  static evolab::EnergonConfig makeEnergon(float supply, int campers) {
    evolab::EnergonConfig e;
    e.indifferentSun = true;
    e.spawnRateMax = supply;
    e.maxBlobs = std::max(4000, campers * 100);
    return e;
  }

  void step() {
    world.tick();
    const float sun = dayCycle.sunIntensity(world.tickCount());
    energon.tick(world, sun, evolab::kWorldCellSize, evolab::kTerrainHeightScale,
                 cells.liveCamperCount());
    cells.tick(world, energon, evolab::kWorldCellSize, evolab::kTerrainHeightScale, sun);
  }
};

std::string readSource(const char* relative) {
  std::ifstream in(std::string(EVOLAB_SOURCE_DIR) + "/" + relative);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

}  // namespace

TEST_CASE("I1/I3: every cell's energy ledger balances every tick (no teleports)",
          "[invariant][ledger][law][gate3]") {
  Tank tank(7, 12, 10.0f);
  int imbalanced = 0;
  bool reported = false;
  for (int t = 0; t < 2400; ++t) {
    tank.step();
    for (const evolab::Organism& organism : tank.cells.organisms()) {
      const int bad = evolab::stem::ledgerImbalancedNodes(organism);
      imbalanced += bad;
      if (bad > 0 && !reported) {
        reported = true;
        for (const evolab::SkeletonNode& n : organism.nodes) {
          std::cout << "first imbalance tick=" << t << " org=" << organism.id << " node=" << n.id
                    << " type=" << static_cast<int>(n.neuron) << " alive=" << n.alive
                    << " store=" << n.store.size() << " in=" << n.ledgerIngested << "+"
                    << n.ledgerAxonIn << "+" << n.ledgerBirthIn << " out=" << n.ledgerAxonOut
                    << "+" << n.ledgerSpent << "+" << n.ledgerReleased << "+" << n.ledgerBirthOut
                    << "+" << n.ledgerDiscarded << '\n';
        }
      }
    }
  }
  REQUIRE(imbalanced == 0);
}

TEST_CASE("I4: the push loses energy as entropy, never creates it", "[invariant][heat][law][gate1]") {
  Tank tank(11, 1, 0.0f);
  evolab::Organism& camper = *tank.cells.findById(tank.cells.organisms().front().id);
  const auto totalStore = [&]() {
    std::size_t total = 0;
    for (const evolab::SkeletonNode& node : camper.nodes) {
      total += node.store.size();
    }
    // Push v2: a drive on an empty socket fills a bud sac, which is a store too.
    total += evolab::stem::organismSacStore(camper);
    return total;
  };
  // Create a gradient: empty every cell except the fullest, so energy has to flow.
  evolab::SkeletonNode* fullest = nullptr;
  for (evolab::SkeletonNode& node : camper.nodes) {
    if (node.alive && node.neuron != evolab::NeuronType::None &&
        (fullest == nullptr || node.store.size() > fullest->store.size())) {
      fullest = &node;
    }
  }
  REQUIRE(fullest != nullptr);
  for (evolab::SkeletonNode& node : camper.nodes) {
    if (&node != fullest) {
      node.store.clear();
    }
  }
  // Push v2 (D57): the fullest cell drives every socket in every template (a mutant gene value),
  // so energy has to move whichever template wins.
  for (evolab::RegisterTemplate& t : fullest->energyRegister.templates) {
    t.drive.fill(evolab::valveLevel(1.0f));
  }
  const std::size_t before = totalStore();
  const std::uint64_t heatBefore = camper.ledgerEntropy;
  const std::uint64_t emittedBefore = evolab::stem::organismEmissionUnits(camper);
  std::uint64_t carried = 0;
  for (int i = 0; i < 200; ++i) {
    evolab::Rng rng(static_cast<std::uint64_t>(i));
    evolab::stem::push(camper, static_cast<std::uint64_t>(i) + 1, rng);
    for (const evolab::NeuralAxon& axon : camper.neuralAxons) {
      carried += axon.lastCarriedBytes;
    }
  }
  const std::size_t after = totalStore();
  REQUIRE(carried > 0);         // the push actually ran
  REQUIRE(after < before);      // and lost something on the way
  // D107: what left the stores is entropy (hop losses, the vents' dial, the flagellum's work) or
  // on its way to the water (the vents' tape, the sacs' leak: the body's emissions, released by
  // the emission phase, which this push-only loop does not run).
  REQUIRE(before - after == (camper.ledgerEntropy - heatBefore) +
                                (evolab::stem::organismEmissionUnits(camper) - emittedBefore));
}

TEST_CASE("I5: unpaid upkeep becomes debt, is repaid first, and kills past the grace amount",
          "[invariant][debt][law][gate1]") {
  Tank tank(13, 1, 0.0f);
  evolab::Organism& camper = *tank.cells.findById(tank.cells.organisms().front().id);
  for (evolab::SkeletonNode& node : camper.nodes) {
    node.store.clear();
    node.ledgerBirthIn = 0;
  }
  // The perceptor (the first cell of the torpedo, which this test took before the gen-0 kite of
  // 2026-11-27 put the mouth first): its upkeep this tick is its basal alone. The mouth's also
  // carries its register's and its taste's stochastic upkeep.
  evolab::SkeletonNode* cell = nullptr;
  for (evolab::SkeletonNode& node : camper.nodes) {
    if (node.alive && node.neuron == evolab::NeuronType::Perceptor) {
      cell = &node;
      break;
    }
  }
  REQUIRE(cell != nullptr);
  // Since D82a/D94 (2026-11-27) the perceptor also pays for its sense cone as upkeep, by its cone
  // genes: a zero range senses nothing and costs nothing, so its upkeep is again its basal alone.
  cell->senseConeRangeFactor = 0.0f;
  // Since D93/D96 (2026-11-27) basal includes socket rent (1 + 0.03 per socket = 1.24 for 8),
  // paid by stochastic rounding: a tick's due is the floor or the ceiling of the mean (QA M4: the
  // old exact-1 checks passed for only some seeds).
  const float basal = evolab::stem::cellBasalPerTick(*cell);
  const auto basalFloor = static_cast<std::uint32_t>(std::floor(basal));
  const auto basalCeil = static_cast<std::uint32_t>(std::ceil(basal));
  REQUIRE(basalFloor >= evolab::kStemCellBasalCostPerTick);
  evolab::Rng rng(13);
  evolab::stem::payUpkeep(camper, tank.energon, rng);
  const std::uint32_t debt = cell->debtBytes;
  REQUIRE(debt >= basalFloor);
  REQUIRE(debt <= basalCeil);
  // Income arrives: the debt is paid before this tick's basal (nothing forgiven). The store covers
  // the debt and the largest possible due, so what is left is the rounding difference.
  const std::uint32_t income = debt + basalCeil;
  cell->store.assign(income, 0);
  cell->ledgerBirthIn = income;
  evolab::stem::payUpkeep(camper, tank.energon, rng);
  REQUIRE(cell->debtBytes == 0);
  REQUIRE(cell->store.size() <= basalCeil - basalFloor);
  for (int i = 0; i < 20 && cell->alive; ++i) {
    evolab::stem::payUpkeep(camper, tank.energon, rng);
  }
  REQUIRE_FALSE(cell->alive);
}

TEST_CASE("I2/I6: the stem core reads no oracle and never branches on cell type",
          "[invariant][typeblind][law][gate1]") {
  const std::string src = readSource("src/sim/StemPhysics.cpp");
  REQUIRE_FALSE(src.empty());
  for (const char* forbidden :
       {"famineUnit", "findComputerHubNode", "hubStore", "computerHub", "isCamper",
        "coordinatorDutyScale", "trustBelieveByConfidence", "trustFeed"}) {
    INFO("forbidden token: " << forbidden);
    REQUIRE(src.find(forbidden) == std::string::npos);
  }
  // NeuronType may appear only in the gen-0 seed and the "is this a cell" check (the one
  // capacity line, the actuator's stroke size, is retired with the stroke, D74, 2026-11-29).
  std::istringstream lines(src);
  std::string line;
  bool inSeed = false;
  int typedLines = 0;
  while (std::getline(lines, line)) {
    if (line.find("float activationBiasSeed(") != std::string::npos) {
      inSeed = true;
    }
    if (inSeed) {
      if (line == "}") {
        inSeed = false;
      }
      continue;
    }
    if (line.find("NeuronType::") == std::string::npos) {
      continue;
    }
    if (line.find("NeuronType::None") != std::string::npos &&
        line.find("NeuronType::None") == line.rfind("NeuronType::")) {
      continue;  // "is this a cell at all" checks
    }
    INFO("typed line: " << line);
    ++typedLines;
  }
  REQUIRE(typedLines == 0);
}

TEST_CASE("Indifferent sun: rain does not depend on how many organisms are alive",
          "[invariant][sun][law][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::makeTideFromConfig(config));
  evolab::EnergonConfig e;
  e.indifferentSun = true;
  e.spawnRateMax = 6.0f;
  evolab::EnergonField few(3, e);
  evolab::EnergonField many(3, e);
  for (int t = 0; t < 50; ++t) {
    world.tick();
    few.tick(world, 1.0f, evolab::kWorldCellSize, evolab::kTerrainHeightScale, 1);
    many.tick(world, 1.0f, evolab::kWorldCellSize, evolab::kTerrainHeightScale, 500);
  }
  REQUIRE(few.cumulativeSunfallSpawns() == many.cumulativeSunfallSpawns());
}

// Baseline measurement (hidden; run explicitly): survival and births against the supply dial.
// Env: EVOLAB_BASELINE_TICKS (default 18000 = 10 days), EVOLAB_BASELINE_SEEDS (default 3).
TEST_CASE("Baseline measurement: survival against food supply", "[.baseline][part][.measure]") {
  const char* ticksEnv = std::getenv("EVOLAB_BASELINE_TICKS");
  const char* seedsEnv = std::getenv("EVOLAB_BASELINE_SEEDS");
  const int ticks = ticksEnv != nullptr ? std::atoi(ticksEnv) : 18000;
  const int seeds = seedsEnv != nullptr ? std::atoi(seedsEnv) : 3;
  const int campers = 60;
  std::cout << "supply,seed,day,alive,intactCampers,offspringAlive,meanRichestCell,meanIngested,meanStore,ledgerBad\n";
  for (float supply : {5.0f, 10.0f, 20.0f, 40.0f}) {
    for (int s = 0; s < seeds; ++s) {
      Tank tank(static_cast<std::uint64_t>(1000 + s), campers, supply);
      std::uint32_t maxId = 0;
      for (const evolab::Organism& o : tank.cells.organisms()) {
        maxId = std::max(maxId, o.id);
      }
      int ledgerBad = 0;
      for (int t = 1; t <= ticks; ++t) {
        tank.step();
        if (t % static_cast<int>(evolab::kTicksPerDay) == 0 || t == ticks) {
          int alive = 0;
          int intact = 0;  // all four cell types alive (a degraded camper may never eat again)
          int births = 0;
          double hub = 0.0;
          double ingested = 0.0;
          double storeSum = 0.0;
          for (const evolab::Organism& o : tank.cells.organisms()) {
            if (!o.alive) {
              continue;
            }
            ++alive;
            if (evolab::organismHasCampNeuronFloor(o)) {
              ++intact;
            }
            if (o.id > maxId) {
              ++births;
            }
            std::size_t biggest = 0;
            for (const evolab::SkeletonNode& n : o.nodes) {
              biggest = std::max(biggest, n.store.size());
              ingested += static_cast<double>(n.ledgerIngested);
              storeSum += static_cast<double>(n.store.size());
            }
            hub += static_cast<double>(biggest);
            ledgerBad += evolab::stem::ledgerImbalancedNodes(o);
          }
          std::cout << supply << ',' << s << ',' << t / static_cast<int>(evolab::kTicksPerDay)
                    << ',' << alive << ',' << intact << ',' << births << ','
                    << (alive > 0 ? hub / alive : 0.0) << ','
                    << (alive > 0 ? ingested / alive : 0.0) << ','
                    << (alive > 0 ? storeSum / alive : 0.0) << ',' << ledgerBad << '\n';
          if (alive == 0) {
            break;
          }
        }
      }
    }
  }
  SUCCEED();
}
