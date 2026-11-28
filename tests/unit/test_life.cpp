// Life categories 1 and 4 (tests/TEST_PLAN.md, D87), on the gen-0 kite loaded from its genome
// file (data/genomes/gen0-kite.json, D59). Together they measure the two objectives of H1 (D104):
// (1) the parent alive with every cell regulated (rung 1) and (2) reproductive progress graded
// from sac fill through placenta, build steps and birth (rung 4). Objective definitions:
// harness/LifeObjectives.hpp and TEST_PLAN.md "The H1 objectives".
//
// Each test records its raw series to CSV in the working directory, asserts the ledger law on
// every tick, prints its verdict as a structured summary and passes only on its rung's bar. They
// are measurements: a failure says where the kite stands, not that the test is wrong.
//
// Test parameters (recorded with the results in TEST_PLAN.md and the research log):
//   spawn seed 42 (the clean room's; the gen-0 file was written from it);
//   cornucopia horizon 3 days (5,400 ticks); steady-state window its second half;
//   fruiting horizon 3 days, child horizon 1 day (1,800 ticks) after its birth.

#include "harness/LifeObjectives.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/Organism.hpp"
#include "sim/WorldConstants.hpp"
#include "support/CleanTank.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <iostream>
#include <string>

namespace {

namespace h = evolab::harness;

constexpr std::uint64_t kSpawnSeed = 42;
constexpr std::uint64_t kCornucopiaHorizonTicks = 3ull * evolab::kTicksPerDay;
constexpr std::uint64_t kFruitingHorizonTicks = 3ull * evolab::kTicksPerDay;
constexpr std::uint64_t kChildHorizonTicks = 1ull * evolab::kTicksPerDay;

evolab::Genome loadGen0() {
  evolab::Genome genome;
  std::string error;
  const bool ok = evolab::loadGenomeFile(
      std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json", genome, &error);
  INFO(error);
  REQUIRE(ok);
  return genome;
}

struct CornucopiaRun {
  h::RegulationScore regulation;
  std::uint64_t ticks = 0;
  std::uint64_t auditBadTicks = 0;
  std::int64_t auditWorst = 0;
  std::uint64_t ledgerBadCellTicks = 0;
};

// The cornucopia tank for `horizon` ticks, fed (the feed bag at the mouth every tick) or not.
CornucopiaRun runCornucopia(const evolab::Genome& genome, bool fed, std::uint64_t horizon,
                            const std::string& csv) {
  evolab::testsupport::CleanTank tank;
  const std::uint32_t id = tank.seedGenome(genome, kSpawnSeed);
  REQUIRE(id != 0);
  if (fed) {
    tank.feedbag.attach(id);
  }
  h::CellRecorder cells(id);
  cells.baseline(tank.population);
  for (std::uint64_t t = 0; t < horizon; ++t) {
    tank.step();
    cells.sample(tank.population, tank.world.tickCount());
  }
  REQUIRE(cells.writeCsv(csv));
  CornucopiaRun run;
  run.ticks = tank.auditTicks;
  run.auditBadTicks = tank.auditBadTicks;
  run.auditWorst = tank.auditWorst;
  run.ledgerBadCellTicks = tank.ledgerBadCellTicks;
  const std::uint64_t last = tank.world.tickCount();
  const std::uint64_t first = last - horizon / 2 + 1;  // the steady-state window: the second half
  run.regulation = h::rung1Regulation(cells.ticks(), first, last);
  return run;
}

struct FruitingRun {
  h::ReproductiveProgress progress;
  h::RegulationScore regulation;
  std::uint64_t ticks = 0;
  std::uint64_t auditBadTicks = 0;
  std::uint64_t ledgerBadCellTicks = 0;
};

FruitingRun runFruiting(const evolab::Genome& genome, const std::string& csv,
                        const std::string& cellsCsv) {
  evolab::testsupport::CleanTank tank;
  const std::uint32_t id = tank.seedGenome(genome, kSpawnSeed);
  REQUIRE(id != 0);
  tank.feedbag.attach(id);
  h::ReproRecorder repro(id, kChildHorizonTicks);
  h::CellRecorder cells(id);
  cells.baseline(tank.population);
  // The parent's horizon; a child born within it is followed for the child horizon.
  std::uint64_t horizon = kFruitingHorizonTicks;
  bool extended = false;
  for (std::uint64_t t = 0; t < horizon; ++t) {
    tank.step();
    repro.sample(tank.population, tank.world.tickCount());
    cells.sample(tank.population, tank.world.tickCount());
    if (!extended && repro.childId() != 0) {
      horizon = t + 1 + kChildHorizonTicks;
      extended = true;
    }
  }
  REQUIRE(repro.writeCsv(csv));
  REQUIRE(cells.writeCsv(cellsCsv));
  FruitingRun run;
  run.progress = h::rung4Progress(repro.ticks());
  const std::uint64_t last = tank.world.tickCount();
  run.regulation = h::rung1Regulation(cells.ticks(), last - horizon / 2 + 1, last);
  run.ticks = tank.auditTicks;
  run.auditBadTicks = tank.auditBadTicks;
  run.ledgerBadCellTicks = tank.ledgerBadCellTicks;
  const h::ReproTick& end = repro.ticks().back();
  std::cout << "  furthest stage: " << static_cast<int>(run.progress.stage) << " ("
            << h::reproStageName(run.progress.stage) << "), fraction " << run.progress.fraction
            << ", value " << run.progress.value << " (H1 objective 2), first at tick "
            << run.progress.tick << "\n  at the end (tick " << end.tick
            << "): buds started " << end.budsStarted << ", build steps " << end.buildSteps
            << ", steps blocked " << end.stepsBlocked << ", births " << end.births
            << ", colonies " << end.colonies << ", buds released " << end.budsReleased
            << ", largest sac now " << end.sacBytes << " of " << end.sacNeed << '\n'
            << "  H1 objective 1 on the same run (parent regulation score): "
            << run.regulation.score << " (worst cell " << run.regulation.worst << ")\n";
  return run;
}

}  // namespace

TEST_CASE("life 1: cornucopia: the gen-0 kite, fed at the mouth every tick in a perfect tank for 3 "
          "days, keeps every cell alive and regulated",
          "[life1][gate2]") {
  const evolab::Genome gen0 = loadGen0();
  std::cout << "--- life 1: cornucopia (gen-0 kite from data/genomes/gen0-kite.json, spawn seed "
            << kSpawnSeed << ", horizon " << kCornucopiaHorizonTicks
            << " ticks, steady-state window the second half; CSV life1_cornucopia.csv) ---\n";
  const CornucopiaRun fed =
      runCornucopia(gen0, true, kCornucopiaHorizonTicks, "life1_cornucopia.csv");
  std::cout << h::formatRegulation(fed.regulation);
  std::cout << "  ledger: world audit checked " << fed.ticks << " ticks, drift on "
            << fed.auditBadTicks << " (worst " << fed.auditWorst << "); cell ledgers off on "
            << fed.ledgerBadCellTicks << " cell-ticks\n";

  // Control (TEST_PLAN: the same body unfed). Printed, not a bar.
  std::cout << "--- life 1 control: the same body unfed (CSV life1_cornucopia_unfed.csv) ---\n";
  const CornucopiaRun unfed =
      runCornucopia(gen0, false, kCornucopiaHorizonTicks, "life1_cornucopia_unfed.csv");
  std::cout << h::formatRegulation(unfed.regulation);

  // The laws, every tick.
  CHECK(fed.ticks == kCornucopiaHorizonTicks);
  CHECK(fed.auditBadTicks == 0);
  CHECK(fed.ledgerBadCellTicks == 0);
  CHECK(unfed.auditBadTicks == 0);
  CHECK(unfed.ledgerBadCellTicks == 0);
  // The rung-1 bar: every cell alive the whole run and regulated.
  CHECK(fed.regulation.allAlive);
  CHECK(fed.regulation.regulated);
}

TEST_CASE("life 4: fruiting: a cornucopia parent (the gen-0 kite) fills a sac, builds a placenta "
          "and the child, the cut succeeds and the viable child lives 1 day",
          "[life4][gate2]") {
  const evolab::Genome gen0 = loadGen0();
  std::cout << "--- life 4: fruiting (gen-0 kite from data/genomes/gen0-kite.json, spawn seed "
            << kSpawnSeed << ", parent horizon " << kFruitingHorizonTicks
            << " ticks, child horizon " << kChildHorizonTicks
            << " ticks; CSV life4_fruiting.csv, life4_fruiting_cells.csv) ---\n";
  const FruitingRun run = runFruiting(gen0, "life4_fruiting.csv", "life4_fruiting_cells.csv");
  CHECK(run.auditBadTicks == 0);
  CHECK(run.ledgerBadCellTicks == 0);
  // The rung-4 bar: a viable birth whose child is alive at the child horizon.
  CHECK(run.progress.stage == h::ReproStage::ChildSurvived);
}

TEST_CASE("life 4b: fruiting reference: the gen-0 kite with its computer driving its bud site at "
          "1.0 (a mutant gene value), the graded progress it reaches",
          "[life4][.measure]") {
  evolab::Genome mutant = loadGen0();
  // The computer's bud site, read off its socket types (never a literal); its drive 1.0 in every
  // template (budding 1's mutant, on the genome instead of the body).
  bool found = false;
  for (std::size_t i = 0; i < mutant.loci.size(); ++i) {
    if (mutant.morphology.loci[i].type != evolab::NeuronType::Computer) {
      continue;
    }
    evolab::LocusGenes& c = mutant.loci[i];
    for (std::size_t s = 0; s < c.socketTypes.size(); ++s) {
      if (c.socketTypes[s] == evolab::SocketType::BudSite) {
        for (evolab::RegisterTemplate& t : c.energyRegister.templates) {
          t.drive[s] = 1.0f;
        }
        found = true;
      }
    }
  }
  REQUIRE(found);
  std::cout << "--- life 4b: fruiting reference, bud-site drive 1.0 (CSV life4b_fruiting.csv, "
               "life4b_fruiting_cells.csv) ---\n";
  const FruitingRun run =
      runFruiting(mutant, "life4b_fruiting.csv", "life4b_fruiting_cells.csv");
  std::cout << h::formatRegulation(run.regulation);
  CHECK(run.auditBadTicks == 0);
  CHECK(run.ledgerBadCellTicks == 0);
}
