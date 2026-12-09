// Life categories 1, 2 and 4 (tests/TEST_PLAN.md, D87), on the gen-0 kite loaded from its genome
// file (data/genomes/gen0-kite.json, D59).
//   life 1 cornucopia and life 2 intermittent feeding are stage 1 of the seed search (D106,
//   homeostasis): the clean room with budding blocked by the bud-off fixture, scored by the
//   regulation rule (harness/LifeObjectives.hpp, rung1Regulation: D137's homeostasis, each cell's
//   store trend within its viable range; harness/Stage1.hpp: the same functions the search
//   calls). Life 1's unfed control is asserted to fail.
//   life 4 fruiting measures reproductive progress (D104; stage 2 of D106).
//   life 4c second generation (Paul 2026-12-09): can a fed child reproduce too? Every child and
//   grandchild of the stage-3 breeder's best generaliser, over 8 fixed rooms (Stage3.hpp,
//   runSecondGeneration).
//
// Each test records its raw series to CSV in the working directory, asserts the ledger law on
// every tick, prints its verdict as a structured summary and passes only on its rung's bar. They
// are measurements: a failure says where the kite stands, not that the test is wrong.
//
// Test parameters (recorded with the results in TEST_PLAN.md and the research log):
//   room seed 42 alone at the world's entropy rate (the clean room's world, field and spawn seed;
//   the gen-0 file was written from it; the search takes the worst of 3 rooms at 3% and 6%, D130,
//   D152, and the tests print room 42's verdict at the first rate);
//   cornucopia horizon 3 days (5,400 ticks); steady-state window its second half;
//   intermittent feeding horizon 4 days, fed the first half of each day; window the last 2 days;
//   fruiting horizon 3 days, child horizon 1 day (1,800 ticks) after its birth.

#include "harness/LifeObjectives.hpp"
#include "harness/Stage1.hpp"
#include "harness/Stage3.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/Organism.hpp"
#include "sim/WorldConstants.hpp"
#include "support/CleanTank.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>

namespace {

namespace h = evolab::harness;

constexpr std::uint64_t kSpawnSeed = 42;  // the room seed of every run here (CleanTank's)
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
    repro.sample(tank.population, tank.world.tickCount(), tank.world.entropyRate());
    cells.sample(tank.population, tank.world.tickCount(), tank.world.entropyRate());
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

void printLedger(const h::LifeRun& run) {
  std::cout << "  ledger: world audit checked " << run.ticks << " ticks, drift on "
            << run.auditBadTicks << " (worst " << run.auditWorst << "); cell ledgers off on "
            << run.ledgerBadCellTicks << " cell-ticks; bud-off fixture: " << run.budDrivesForced
            << " drive-ticks forced to 0, sac byte-ticks " << run.sacByteTicks << ", buds "
            << run.budsEver << "\n";
}

}  // namespace

TEST_CASE("life 1: cornucopia: the gen-0 kite, fed at the mouth every tick in a perfect tank for 3 "
          "days with budding blocked, keeps every cell alive and regulated; unfed, it is not",
          "[life1][gate2]") {
  const evolab::Genome gen0 = loadGen0();
  const h::Stage1Params params;
  std::cout << "--- life 1: cornucopia (gen-0 kite from data/genomes/gen0-kite.json, room seed "
            << kSpawnSeed << ", horizon " << params.life1Ticks
            << " ticks, window the second half, bud-off fixture on; CSV life1_cornucopia.csv) ---\n";
  const h::LifeRun fed = h::runLife1(gen0, params, kSpawnSeed, params.worldRate(), true);
  REQUIRE(fed.organismId != 0);
  REQUIRE(fed.cells.writeCsv("life1_cornucopia.csv"));
  const h::RegulationScore score = h::life1Score(fed, params.life1Ticks);
  std::cout << h::formatRegulation(score);
  printLedger(fed);

  // The control (TEST_PLAN: the same body unfed), asserted to fail: the bar must be able to fail.
  std::cout << "--- life 1 control: the same body unfed (CSV life1_cornucopia_unfed.csv) ---\n";
  const h::LifeRun unfed = h::runLife1(gen0, params, kSpawnSeed, params.worldRate(), false);
  REQUIRE(unfed.organismId != 0);
  REQUIRE(unfed.cells.writeCsv("life1_cornucopia_unfed.csv"));
  const h::RegulationScore control = h::life1Score(unfed, params.life1Ticks);
  std::cout << h::formatRegulation(control);
  printLedger(unfed);

  // The laws, every tick, and the fixture.
  CHECK(fed.ticks == params.life1Ticks);
  CHECK(fed.auditBadTicks == 0);
  CHECK(fed.ledgerBadCellTicks == 0);
  CHECK(unfed.auditBadTicks == 0);
  CHECK(unfed.ledgerBadCellTicks == 0);
  CHECK(fed.sacByteTicks == 0);
  CHECK(unfed.sacByteTicks == 0);
  // The control fails the bar, and scores below the fed body.
  CHECK_FALSE(control.regulated);
  CHECK(control.score < score.score);
  // The rung-1 bar (D137): every cell alive the whole run and regulated (alive the whole window,
  // its store's trend not declining, never starving while another holds a surplus).
  CHECK(score.allAlive);
  CHECK(score.regulated);
}

TEST_CASE("life 2: intermittent feeding: the gen-0 kite, fed the first half of each day for 4 days "
          "with budding blocked, survives the off periods and keeps every cell regulated across "
          "the cycle",
          "[life2][gate2]") {
  const evolab::Genome gen0 = loadGen0();
  const h::Stage1Params params;
  const h::TickWindow w =
      h::life2Window(params.life2Ticks, params.life2Ticks, params.life2Schedule);
  std::cout << "--- life 2: intermittent feeding (gen-0 kite, room seed " << kSpawnSeed
            << ", horizon " << params.life2Ticks << " ticks, fed " << params.life2Schedule.onTicks
            << " on / " << params.life2Schedule.offTicks << " off, window ticks " << w.first << ".."
            << w.last << ", bud-off fixture on; CSV life2_intermittent.csv) ---\n";
  const h::LifeRun run = h::runLife2(gen0, params, kSpawnSeed, params.worldRate());
  REQUIRE(run.organismId != 0);
  REQUIRE(run.cells.writeCsv("life2_intermittent.csv"));
  const h::RegulationScore score = h::life2Score(run, params.life2Ticks, params.life2Schedule);
  std::cout << h::formatRegulation(score);
  printLedger(run);

  // The control (TEST_PLAN: the cornucopia run), over the same horizon and window. Printed.
  std::cout << "--- life 2 control: the same body fed every tick, same horizon and window (CSV "
               "life2_control_fed.csv) ---\n";
  h::Stage1Params fedParams = params;
  fedParams.life2Schedule = h::FoodSchedule{};
  const h::LifeRun fed = h::runLife2(gen0, fedParams, kSpawnSeed, fedParams.worldRate());
  REQUIRE(fed.cells.writeCsv("life2_control_fed.csv"));
  std::cout << h::formatRegulation(h::rung1Regulation(fed.cells.ticks(), w.first, w.last));

  CHECK(run.ticks == params.life2Ticks);
  CHECK(run.auditBadTicks == 0);
  CHECK(run.ledgerBadCellTicks == 0);
  CHECK(run.sacByteTicks == 0);
  CHECK(fed.auditBadTicks == 0);
  CHECK(fed.ledgerBadCellTicks == 0);
  // The rung-2 bar (D137): every cell alive the whole run and regulated across the cycle (its
  // store's trend over whole feeding periods not declining, never starving while another holds a
  // surplus).
  CHECK(score.allAlive);
  CHECK(score.regulated);
}

TEST_CASE("life 4: fruiting: a cornucopia parent (the gen-0 kite) fills a sac, builds a placenta "
          "and the child, the cut succeeds and the viable child lives 1 day",
          "[life4][.aspire]") {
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
          t.drive[s] = evolab::valveLevel(1.0f);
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

TEST_CASE("life 4c: second generation: a fed parent's children, fed from birth, reproduce too; every "
          "child and grandchild counted (ind290, 8 rooms at 3%)",
          "[life4][.aspire]") {
  // The stage-3 breeder 2's best generaliser (D223); the rooms are fixed (Paul 2026-12-09).
  evolab::Genome genome;
  std::string error;
  const bool ok = evolab::loadGenomeFile(
      std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/library/stage3-breeder2-ind290.json", genome,
      &error);
  INFO(error);
  REQUIRE(ok);
  const std::vector<std::uint64_t> rooms = {1001, 2002, 3003, 4004, 5005, 6006, 7007, 8008};
  constexpr float kRate = 0.03f;
  const h::Stage1Params params;
  const h::SecondGenerationParams gen;  // 60,000 ticks at most; health at 3 days (D229)
  std::cout << "--- life 4c: second generation (stage3-breeder2-ind290, entropy "
            << h::entropyRateLabel(kRate) << ", up to " << gen.maxTicks
            << " ticks, health bar all four cell types alive " << gen.healthTicks
            << " ticks after birth; children fed, grandchildren not; CSV "
               "life4c_second_generation.csv, life4c_second_generation_lineage.csv) ---\n";
  std::vector<h::SecondGenerationRun> runs;
  std::vector<double> seconds;
  for (const std::uint64_t room : rooms) {
    const auto start = std::chrono::steady_clock::now();
    runs.push_back(h::runSecondGeneration(genome, params, room, kRate, gen));
    seconds.push_back(
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
    std::cout << h::formatSecondGeneration(runs.back()) << "    (" << seconds.back() << " s)\n"
              << std::flush;
  }
  h::writeSecondGenerationRoomsCsv("life4c_second_generation.csv", runs, seconds);
  h::writeSecondGenerationLineageCsv("life4c_second_generation_lineage.csv", runs);
  int children = 0, childrenHealthy = 0, childrenPlacenta = 0, childrenBirthed = 0;
  int grandchildren = 0, grandchildrenHealthy = 0;
  for (const h::SecondGenerationRun& r : runs) {
    children += r.count(1);
    childrenHealthy += r.healthy(1);
    childrenPlacenta += r.reached(1, h::ReproStage::Placenta);
    childrenBirthed += r.reached(1, h::ReproStage::Born);
    grandchildren += r.count(2);
    grandchildrenHealthy += r.healthy(2);
  }
  std::cout << "life 4c summary: children " << children << " (healthy at day 3 " << childrenHealthy
            << ", reached a placenta " << childrenPlacenta << ", birthed " << childrenBirthed
            << "); grandchildren " << grandchildren << " (healthy at day 3 "
            << grandchildrenHealthy << ")\n";
  // Asserted: the runs complete and the ledger law holds every tick. The generation counts are a
  // measurement (aspirational), printed, not asserted.
  for (const h::SecondGenerationRun& r : runs) {
    INFO("room " << r.roomSeed);
    CHECK(r.seeded);
    CHECK(r.ticksRun > 0);
    CHECK(r.auditTicks == r.ticksRun);
    CHECK(r.auditBadTicks == 0);
    CHECK(r.ledgerBadCellTicks == 0);
  }
}
