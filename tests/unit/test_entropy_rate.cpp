// The entropy rate is the world's (D138, Paul 2026-11-30): a per-world experimental setting, swept
// between worlds, never tuned and never a gene. One value per world: every conversion loss, every
// entropy-priced cost and the chaos of copying and placement read BarrenWorld::entropyRate().
// There is no global: two worlds of different rates run side by side in one process, on their own
// threads, each exactly as it runs alone.
//
//   entropy 1  the world carries its rate; out of (0, 1) it is refused (the world, the flag)
//   entropy 2  the derived rates are the world's rate (the dial's functions, the copy's rates, the
//              entropy-priced costs), at the default and at another rate
//   entropy 3  two worlds of different rates run on two threads at once, each bit-identical to its
//              own run alone; the rates make different worlds (so the rate is read)
//   entropy 4  two clean-room lives of different rates on two threads at once, each identical to its
//              run alone; a different rate gives a different life

#include "harness/CleanRoom.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/WorldConstants.hpp"
#include "support/WorldStateHash.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace ts = evolab::testsupport;
namespace h = evolab::harness;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;

// The full world (tides, sunfall, day cycle) at an entropy rate: law 1's world (test_laws.cpp).
struct RatedWorld {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::DayCycle dayCycle;
  evolab::EnergonField energon;
  evolab::CellPopulation cells;

  RatedWorld(std::uint64_t seed, int campers, float entropyRate)
      : config(makeConfig(seed, campers, entropyRate)),
        world(config.seed, config.resolution, evolab::makeTideFromConfig(config),
              config.entropyRate),
        dayCycle(static_cast<float>(evolab::kTicksPerDay)),
        energon(config.seed, makeEnergon(campers)) {
    cells.seedCampers(world, kCell, kHeight, campers, config.seed);
  }
  static evolab::SimConfig makeConfig(std::uint64_t seed, int campers, float entropyRate) {
    evolab::SimConfig c;
    c.seed = seed;
    c.camperCount = campers;
    c.entropyRate = entropyRate;
    return c;
  }
  static evolab::EnergonConfig makeEnergon(int campers) {
    evolab::EnergonConfig e;
    e.supply = evolab::kSunfallSupplySeed;  // D141: today's delivery (10 strings at full sun)
    e.maxBlobs = std::max(4000, campers * 100);
    return e;
  }
  void step() {
    world.tick();
    const float sun = dayCycle.sunIntensity(world.tickCount());
    energon.tick(world, sun, kCell, kHeight);
    cells.tick(world, energon, kCell, kHeight, sun);
  }
};

// A world's state hash every `every` ticks (and at the start).
std::vector<std::uint64_t> worldHashes(float entropyRate, int ticks, int every) {
  RatedWorld w(7, 12, entropyRate);
  std::vector<std::uint64_t> hashes{ts::worldStateHash(w.cells, w.energon)};
  for (int t = 1; t <= ticks; ++t) {
    w.step();
    if (t % every == 0 || t == ticks) {
      hashes.push_back(ts::worldStateHash(w.cells, w.energon));
    }
  }
  return hashes;
}

// A clean-room life's whole record (every cell every tick), as text, plus its ledgers.
std::string lifeRecord(const evolab::Genome& genome, float entropyRate, std::uint64_t ticks) {
  h::LifeConfig config;
  config.horizonTicks = ticks;
  config.blockBudding = true;
  config.roomSeed = 42;
  config.entropyRate = entropyRate;
  const h::LifeRun run = h::runLife(genome, config);
  std::string out = std::to_string(run.ticks) + " " + std::to_string(run.auditBadTicks) + " " +
                    std::to_string(run.ledgerBadCellTicks) + " " +
                    std::to_string(run.bodyAliveAtEnd) + "\n";
  for (const h::CellTick& c : run.cells.ticks()) {
    out += std::to_string(c.tick) + " " + std::to_string(c.cellId) + " " +
           std::to_string(c.store) + " " + std::to_string(c.debt) + " " +
           std::to_string(c.spent) + " " + std::to_string(c.stateByte) + " " +
           std::to_string(c.x) + " " + std::to_string(c.z) + "\n";
  }
  return out;
}

}  // namespace

TEST_CASE("entropy 1: the world carries its entropy rate; out of (0, 1) it is refused",
          "[law][gate1][entropy]") {
  const evolab::BarrenWorld standard(42, 32);
  CHECK(standard.entropyRate() == evolab::kEntropyRate);  // the default world
  const evolab::BarrenWorld hot(42, 32, {}, 0.06f);
  CHECK(hot.entropyRate() == 0.06f);
  evolab::BarrenWorld kept(42, 32, {}, 0.01f);
  kept.regenerate(43);
  CHECK(kept.entropyRate() == 0.01f);  // a world's rate is fixed for its life
  for (const float bad : {0.0f, 1.0f, -0.01f, 1.5f}) {
    CHECK_THROWS_AS(evolab::BarrenWorld(42, 32, {}, bad), std::invalid_argument);
  }
  // The flag (evo-lab, evo-lab-search): a number in (0, 1).
  CHECK(evolab::parseEntropyRate("0.06") == 0.06f);
  CHECK(evolab::parseEntropyRate("0.03") == evolab::kEntropyRate);
  for (const char* bad : {"0", "1", "-0.1", "2", "abc", "0.03x", "", "nan", "inf"}) {
    CHECK_THROWS_AS(evolab::parseEntropyRate(bad), std::runtime_error);
  }
  // The clean room's world is its config's.
  const h::CleanRoom room(42, 42, 0.06f);
  CHECK(room.world.entropyRate() == 0.06f);
  CHECK(room.config.entropyRate == 0.06f);
}

TEST_CASE("entropy 2: every derived rate is the world's rate (one dial: cost and chaos)",
          "[law][gate1][entropy]") {
  for (const float r : {evolab::kEntropyRate, 0.01f, 0.06f}) {
    INFO("rate " << r);
    CHECK(evolab::conversionLossRate(r) == r);
    CHECK(evolab::chaosJitterRate(r) == r);
    CHECK(evolab::misalignmentRate(r) == r);
    CHECK(evolab::axonDockRate(r) == r);
    CHECK(evolab::signedGeneJitter(r) == r);
    CHECK(evolab::registerSlotUpkeepPerTick(r) == r);
    CHECK(evolab::abscissionFailRate(r) == r);
    const evolab::GenomeCopyRates copy = evolab::worldCopyRates(r);
    CHECK(copy.jitter == r);
    CHECK(copy.structural == r);
    // The entropy-priced costs: a nominal wire's hop loss and rent, a cell's socket rent.
    evolab::NeuralAxon nominal;
    nominal.boneRestLength = evolab::nominalBoneLength(kCell);
    CHECK(evolab::stem::hopLossRate(nominal.boneRestLength, r) == Catch::Approx(r));
    // D147: an axon rents by the structure rule, the rate x a cell's basal x its volume share.
    CHECK(evolab::stem::axonRentPerTick(nominal, r) ==
          Catch::Approx(r * static_cast<float>(evolab::kStemCellBasalCostPerTick) *
                        evolab::stem::frameVolumeShare(nominal.boneRestLength)));
    evolab::SkeletonNode cell;
    cell.socketTypes = evolab::allVents(8);
    CHECK(evolab::stem::socketRentPerTick(cell, r) == Catch::Approx(8.0f * r));
    CHECK(evolab::capacity::specialtySize(cell, 3, r).sockets ==
          Catch::Approx(8.0f * r / static_cast<float>(evolab::kStemCellBasalCostPerTick)));
    CHECK(evolab::capacity::specialtySize(cell, 3, r).registers ==
          Catch::Approx(3.0f * r / static_cast<float>(evolab::kStemCellBasalCostPerTick)));
    // The chaos of placement: a jitter stays within its rate.
    evolab::Rng rng(11);
    for (int i = 0; i < 200; ++i) {
      const float m = evolab::chaosJitterMultiplier(r, rng);
      CHECK(m >= 1.0f - r);
      CHECK(m <= 1.0f + r);
    }
  }
}

TEST_CASE("entropy 3: two worlds of different entropy rates run side by side on two threads, "
          "each exactly as it runs alone",
          "[law][gate1][entropy]") {
  // 12 gen-0 campers in the full world (tides, sunfall, day cycle), 150 ticks, hashed every 25.
  constexpr int kTicks = 150;
  constexpr int kEvery = 25;
  const std::vector<std::uint64_t> coldAlone = worldHashes(0.01f, kTicks, kEvery);
  const std::vector<std::uint64_t> hotAlone = worldHashes(0.06f, kTicks, kEvery);
  std::vector<std::uint64_t> cold;
  std::vector<std::uint64_t> hot;
  std::thread a([&] { cold = worldHashes(0.01f, kTicks, kEvery); });
  std::thread b([&] { hot = worldHashes(0.06f, kTicks, kEvery); });
  a.join();
  b.join();
  CHECK(cold == coldAlone);
  CHECK(hot == hotAlone);
  // The rate is read: the two worlds differ from the spawn on (jitter), and so on every hash.
  REQUIRE(cold.size() == hot.size());
  for (std::size_t i = 0; i < cold.size(); ++i) {
    CHECK(cold[i] != hot[i]);
  }
  // And a world at the default rate is the default world.
  const std::vector<std::uint64_t> standard = worldHashes(evolab::kEntropyRate, kTicks, kEvery);
  RatedWorld implicit(7, 12, evolab::kEntropyRate);
  CHECK(standard.front() == ts::worldStateHash(implicit.cells, implicit.energon));
}

TEST_CASE("entropy 4: two clean-room lives of different entropy rates on two threads at once, "
          "each identical to its run alone",
          "[law][gate1][entropy]") {
  evolab::Genome gen0;
  std::string error;
  REQUIRE(evolab::loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json",
                                 gen0, &error));
  constexpr std::uint64_t kTicks = 300;
  const std::string coldAlone = lifeRecord(gen0, 0.01f, kTicks);
  const std::string hotAlone = lifeRecord(gen0, 0.06f, kTicks);
  std::string cold;
  std::string hot;
  std::thread a([&] { cold = lifeRecord(gen0, 0.01f, kTicks); });
  std::thread b([&] { hot = lifeRecord(gen0, 0.06f, kTicks); });
  a.join();
  b.join();
  CHECK(cold == coldAlone);
  CHECK(hot == hotAlone);
  CHECK(cold != hot);  // the rate is read: the lives differ
  // Each world's ledger holds at its own rate (first line: ticks, drift ticks, bad cell-ticks).
  CHECK(cold.substr(0, cold.find('\n')).find(std::to_string(kTicks) + " 0 0") == 0);
  CHECK(hot.substr(0, hot.find('\n')).find(std::to_string(kTicks) + " 0 0") == 0);
}
