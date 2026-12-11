// Stage 3 of the seed search (D182, 2026-12-04): reproduction, values only (D167, D178, D190).
//   stage3 1  the birth score (D211; rung 4, LifeObjectives.hpp) is 0.5 x plan progress + 0.5 x
//             child health, monotone on fixtures (recorded tick series): no sac < sac filling <
//             placenta < cells and axons built < launch readiness < the loop left < adult setters
//             < BIRTH < a child healthy part of its horizon < the whole horizon (score 1); the run
//             keeps its best (a resorbed bud); a child that dies before the horizon scores below
//             one that survives it; the furthest stage is still reported
//   stage3 2  the stage-3 catalog lists each SET and ADD value of the program (D190) and no other
//             program part (D178); setting one keeps the architecture, changing anything else of
//             the program does not; the budding genes are open in stage 3 and closed in stage 1
//   stage3 3  a stage-3 evaluation runs with budding on (whatever blockBudding says), is not
//             flagged for its sacs, grades a parent that buds above one that does not, charges
//             the budding to the parent's homeostasis, and is deterministic on 1 and 2 threads
//   stage3 4  the search runs stage 3: it records the stage, its run length, child horizon and
//             objectives, writes the per-room reproduction columns, and refuses a resume as
//             another stage
//   stage3 5  D211 (revised: what is built): the birth plan is read from the program by the
//             general rule (ind1166's: 4 GROWs, each a cell and its joining axon, 9 WIREs, the
//             launch loop's 4 checks, 39 adult setters, BIRTH: 62 steps; no LABEL, a LABEL heading
//             no loop, no BIRTH); progress counts the cells standing and the axons' grown
//             fractions of what the plan's GROWs and WIREs built (a fizzle builds nothing, moves
//             count nothing), the best pass's sum of check closeness (a backward move starts a new
//             pass); D211 amended: leaving the loop (every check), the setters and BIRTH count only
//             with a viable child released; an unviable BIRTH keeps the build and the best pass
//   stage3 6  D211: a launch check's closeness on a body: a fill check its level / threshold
//             (threshold 0 reads 1, a dead cell 0); an RX its plan axon (the bonded inbound axon,
//             else the neighbour's growth cone from the socket facing the cursor) grown fraction
//             x the sender's fill closeness, 0 with none; a NOT test or another kind its reading
//   stage3 7  D214: a seed-pool genome enters as the seed's architecture carrying its values of
//             the searched genes by path (clamped to the list's range; program values only with
//             the seed's program structure; a path it lacks keeps the seed's); the search puts
//             the pool after the seed in generation 0, records it in state.txt (paths and hashes)
//             and refuses a resume with another pool
//   stage3 8  D211 amended (2026-12-08): plan progress is measured against the parent's plan:
//             its items (a cell by its locus and its parent locus in the plan's tree, an axon by
//             its gene), matched one to one by what the bud built; a copy that lost the computer's
//             GROW and the loop is still measured on 62 steps; a cell grown elsewhere and a
//             duplicated WIRE earn nothing; the readiness is capped at the parent's checks
//   stage3 9  the patch-fed breeding test (2026-12-10): with --feed patch no bag is attached,
//             the stage-2 test-A patch lies 4 units straight ahead of the parent's mouth at
//             spawn (from the room seed), one string a tick for the whole run, budding not
//             blocked, the parent's intake and time at the patch accounted, deterministic; the
//             bag (default) gives the result it gave before the option (a pinned short run);
//             the search records the feed in state.txt and refuses a resume with another feed

#include "harness/CleanRoom.hpp"
#include "harness/GeneCatalog.hpp"
#include "harness/LifeObjectives.hpp"
#include "harness/SeedSearch.hpp"
#include "harness/Stage1.hpp"
#include "harness/Stage3.hpp"
#include "sim/BuildProgram.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace h = evolab::harness;
namespace b = evolab::build;
namespace fs = std::filesystem;

evolab::Genome loadLibrary(const std::string& name) {
  evolab::Genome genome;
  std::string error;
  const bool ok = evolab::loadGenomeFile(
      std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/library/" + name, genome, &error);
  INFO(name << ": " << error);
  REQUIRE(ok);
  return genome;
}

evolab::Genome loadInd646() {
  evolab::Genome genome;
  std::string error;
  const bool ok = evolab::loadGenomeFile(
      std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/library/stage2-pass1-ind646.v4.json",
      genome, &error);
  INFO(error);
  REQUIRE(ok);
  return genome;
}

std::string readText(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

// Every bud-site drive of every template of every locus at `level` (a test-only genome value: the
// bud world's mutant, D182: ind646's were never selected, budding being blocked in stages 1-2).
evolab::Genome withBudSiteDrives(evolab::Genome g, std::uint8_t level) {
  for (evolab::LocusGenes& l : g.loci) {
    for (std::size_t s = 0; s < l.socketTypes.size(); ++s) {
      if (l.socketTypes[s] != evolab::SocketType::BudSite) {
        continue;
      }
      for (evolab::RegisterTemplate& t : l.energyRegister.templates) {
        if (s < t.drive.size()) {
          t.drive[s] = level;
        }
      }
    }
  }
  return g;
}

// A recorded tick (the fixtures' rows): its stage (reports) and the birth score's parts (D211):
// plan steps achieved of `steps` (the run's furthest share so far is the recorder's; the fixtures
// give each row its own) and child health.
constexpr int kSteps = 62;  // ind1166's plan (stage3 5)
h::ReproTick row(std::uint64_t tick, h::ReproStage stage, double achieved, double health = 0.0) {
  h::ReproTick r;
  r.tick = tick;
  r.stage = stage;
  r.planAchieved = achieved;
  r.planSteps = kSteps;
  r.planProgress = achieved / kSteps;
  r.childHealth = health;
  return r;
}

double scoreOf(const std::vector<h::ReproTick>& ticks) { return h::rung4Progress(ticks).score; }

}  // namespace

TEST_CASE("stage3 1: the birth score is plan progress plus child health, graded and monotone; "
          "the run keeps its best; a child dead before the horizon scores below one alive at it",
          "[part][gate1]") {
  using S = h::ReproStage;
  // Each fixture is a run that got one point further than the one before it (ind1166's plan: 1
  // placenta step, 4 cells, 13 axons, 4 launch checks, 39 setters, BIRTH).
  const std::vector<std::vector<h::ReproTick>> ladder = {
      {row(1, S::None, 0.0)},
      {row(1, S::None, 0.0), row(2, S::Sac, 0.1)},          // the sac 10% toward the placenta
      {row(1, S::Sac, 0.1), row(2, S::Sac, 0.9)},
      {row(1, S::Sac, 0.9), row(2, S::Placenta, 1.0)},      // the placenta formed
      {row(1, S::Placenta, 1.0), row(2, S::Placenta, 7.0)},   // 3 cells, their 3 axons grown
      {row(1, S::Placenta, 7.0), row(2, S::Launch, 10.6)},    // 4 cells, axons 5.6 of 13
      {row(1, S::Launch, 10.6), row(2, S::Launch, 11.6)},     // readiness 1 of 4
      {row(1, S::Launch, 11.6), row(2, S::Launch, 12.6)},     // readiness 2 of 4
      {row(1, S::Launch, 12.6), row(2, S::Placenta, 22.0)},   // every axon grown, the loop left
      {row(1, S::Placenta, 22.0), row(2, S::Placenta, 61.0)},  // every setter
      {row(1, S::Placenta, 61.0), row(2, S::Born, 62.0)},     // BIRTH: the plan done
      {row(1, S::Born, 62.0), row(2, S::Born, 62.0, 0.5)},    // healthy half the horizon
      {row(1, S::Born, 62.0, 0.5), row(2, S::ChildSurvived, 62.0, 1.0)},
  };
  double previous = -1.0;
  for (const std::vector<h::ReproTick>& run : ladder) {
    const double s = scoreOf(run);
    CHECK(s >= 0.0);
    CHECK(s <= 1.0);
    CHECK(s > previous);
    CHECK(s == h::birthScore(run.back().planProgress, run.back().childHealth));
    previous = s;
  }
  CHECK(scoreOf(ladder.front()) == 0.0);
  CHECK(scoreOf(ladder.back()) == 1.0);
  // The plan alone is half the score; the child's health the other half.
  CHECK(scoreOf({row(1, S::Born, 62.0)}) == 0.5);
  CHECK(h::rung4Progress(ladder[7]).readiness == 0.0);  // the fixtures' rows give no parts
  {
    std::vector<h::ReproTick> launch = ladder[7];
    launch.back().planCells = 4;
    launch.back().planCellsPlanned = 4;
    launch.back().planAxonGrowth = 5.6;
    launch.back().planAxons = 13;
    launch.back().readiness = 2.0;
    launch.back().launchChecks = 4;
    const h::ReproductiveProgress p = h::rung4Progress(launch);
    CHECK(p.planAchieved == 12.6);
    CHECK(p.planSteps == kSteps);
    CHECK(p.planCells == 4);
    CHECK(p.planCellsPlanned == 4);
    CHECK(p.planAxonGrowth == 5.6);
    CHECK(p.planAxons == 13);
    CHECK(p.readiness == 2.0);
    CHECK(p.launchChecks == 4);
  }

  // A resorbed bud: it reached 8 steps, then its placenta ran dry (the run falls back to a sac);
  // the best is kept (score and the furthest stage), and it is below any birth.
  const std::vector<h::ReproTick> resorbed = {row(10, S::Sac, 0.5), row(20, S::Placenta, 8.0),
                                              row(30, S::None, 0.0), row(40, S::Sac, 0.2)};
  const std::vector<h::ReproTick> born = {row(10, S::Sac, 0.5), row(20, S::Placenta, 8.0),
                                          row(30, S::Launch, 12.6), row(40, S::Born, 62.0)};
  CHECK(h::rung4Progress(resorbed).tick == 20);
  CHECK(h::rung4Progress(resorbed).scoreTick == 20);
  CHECK(h::rung4Progress(resorbed).stage == S::Placenta);
  CHECK(scoreOf(resorbed) == h::birthScore(8.0 / kSteps, 0.0));
  CHECK(scoreOf(resorbed) < scoreOf(born));
  CHECK(h::rung4Progress(born).stage == S::Born);

  // A born child that dies before the horizon (healthy a share of it) against one alive at it.
  std::vector<h::ReproTick> died = born;
  died.push_back(row(50, S::Born, 62.0, 0.5));
  died.back().childId = 7;
  died.back().childAge = 900;
  std::vector<h::ReproTick> survived = born;
  survived.push_back(row(50, S::ChildSurvived, 62.0, 1.0));
  survived.back().childId = 7;
  survived.back().childAlive = true;
  CHECK(scoreOf(died) < scoreOf(survived));
  CHECK(scoreOf(died) == 0.75);
  CHECK(scoreOf(survived) == 1.0);
  CHECK_FALSE(h::reproOutcome(died).childSurvived);
  CHECK(h::reproOutcome(survived).childSurvived);
  CHECK(h::reproOutcome(died).childAge == 900);
}

TEST_CASE("stage3 2: the catalog lists each SET and ADD value of the program (D190) and no other "
          "program part (D178); the budding genes are open in stage 3",
          "[part][gate1]") {
  const evolab::Genome ind646 = loadInd646();
  // ind646's program (the general conversion rule's) has its adult-value SETs (D181, 2026-12-04:
  // one SET drive per valve whose adult level is not its gestation level; D191, 2026-12-05: and
  // one SET threshold[fill] per cell whose adult fill threshold is not the gestation 16, four):
  // exactly those are listed, each once. D192 (2026-12-05): the computer's gestation junction
  // drives are 21, so its hungry template's two junctions whose adult level is 63 gain a SET: 18.
  // D194 (2026-12-05): and one SET ceiling per actuator, perceptor and computer (their adult
  // capacity against the gestation ceiling, the starting store): 21. D195 (2026-12-05): plus the
  // mouth's SET ceiling and one more drive SET (an adult junction at 63 against the gestation 8):
  // 23. D196 (2026-12-05): plus one drive SET per bud-site, vent and flagellum valve whose adult
  // level is not 0 (the gestation seed shuts them): A's four in template 0, C's three in template
  // 1: 30.
  // Was: no SET or ADD, nothing of the program listed; then 12 (D181's drives alone); then 16, 18,
  // 21, 23.
  std::set<std::size_t> ownSetters;
  for (std::size_t i = 0; i < ind646.program.size(); ++i) {
    if (ind646.program[i].op == b::Op::Set || ind646.program[i].op == b::Op::Add) {
      ownSetters.insert(i);
    }
  }
  CHECK(ownSetters.size() == 30);
  {
    evolab::Genome copy = ind646;
    std::set<std::size_t> seen;
    for (const h::GeneEntry& g : h::catalogGenes(copy, 3)) {
      if (g.path.rfind("program[", 0) != 0) {
        CHECK(g.path.find("program") == std::string::npos);
        continue;
      }
      const std::size_t i = std::stoul(g.path.substr(8));
      CHECK(ownSetters.count(i) == 1);
      CHECK(seen.insert(i).second);
    }
    CHECK(seen == ownSetters);
  }
  // A small test genome: ind646 with setters appended after its BIRTH (never run; the catalog reads
  // the program, not a run): a drive, a threshold, a socket type, a length, and an ADD; a GE and a
  // PTR around them (not values the search may tune).
  evolab::Genome g = ind646;
  const std::size_t n0 = g.program.size();
  b::GenePath drive{b::GeneKind::Drive, 1, 0};
  b::GenePath threshold{b::GeneKind::Threshold, 0, 1};  // taste
  b::GenePath type{b::GeneKind::Type, 2, 0};
  b::GenePath length{b::GeneKind::Length, 0, 0};
  g.program.push_back(b::ptr(1));
  g.program.push_back(b::set(drive, 40.0f));            // n0 + 1
  g.program.push_back(b::ge(b::TestMode::If, drive, 12.0f));
  g.program.push_back(b::set(threshold, 20.0f));        // n0 + 3
  g.program.push_back(b::add(threshold, -3.0f));        // n0 + 4
  g.program.push_back(b::set(type, 1.0f));              // n0 + 5
  g.program.push_back(b::set(length, 1.5f));            // n0 + 6
  std::set<std::size_t> setters = {n0 + 1, n0 + 3, n0 + 4, n0 + 5, n0 + 6};
  setters.insert(ownSetters.begin(), ownSetters.end());  // D181: ind646's own SETs too

  evolab::Genome walked = g;
  const std::vector<h::GeneEntry> catalog = h::catalogGenes(walked, 3);
  std::map<std::size_t, const h::GeneEntry*> listed;
  for (const h::GeneEntry& e : catalog) {
    if (e.path.rfind("program[", 0) != 0) {
      CHECK(e.path.find("program") == std::string::npos);
      continue;
    }
    const std::size_t i = std::stoul(e.path.substr(8));
    INFO(e.path);
    CHECK(setters.count(i) == 1);  // only SET and ADD values
    CHECK(listed.count(i) == 0);   // each once
    CHECK(e.kind == h::GeneKind::Float);
    CHECK(e.value == &walked.program[i].value);
    listed[i] = &e;
  }
  CHECK(listed.size() == setters.size());
  INFO(listed[n0 + 1]->path);
  CHECK(listed[n0 + 1]->path == "program[" + std::to_string(n0 + 1) + "].SET.drive[t0,@+1]");
  CHECK(listed[n0 + 4]->path == "program[" + std::to_string(n0 + 4) + "].ADD.threshold[taste]");
  // Draft flags: drive and threshold values searchable; a socket type and a length are not.
  CHECK(listed[n0 + 1]->searchable);
  CHECK(listed[n0 + 3]->searchable);
  CHECK(listed[n0 + 4]->searchable);
  CHECK_FALSE(listed[n0 + 5]->searchable);
  CHECK_FALSE(listed[n0 + 6]->searchable);
  CHECK(listed[n0 + 1]->integer);
  CHECK(listed[n0 + 1]->lo == 0.0f);
  CHECK(listed[n0 + 1]->hi == 63.0f);
  CHECK(listed[n0 + 4]->lo < 0.0f);  // an ADD's step may be negative

  // The budding genes: open in stage 3, closed in stage 1 (the bud-off fixture).
  {
    evolab::Genome c1 = g;
    std::map<std::string, bool> stage1;
    std::set<std::string> budSitePaths;  // the drives stage 1's fixture forces to 0
    for (const h::GeneEntry& e : h::catalogGenes(c1, 1)) {
      stage1[e.path] = e.searchable;
      if (e.reason.find("bud-site drive") != std::string::npos) {
        budSitePaths.insert(e.path);
      }
    }
    int budDrives = 0, childStores = 0;
    bool placentaCapacity = false, placentaCell = false, feedAxon = false;
    for (const h::GeneEntry& e : catalog) {
      if (budSitePaths.count(e.path) != 0) {
        CHECK(e.searchable);
        CHECK_FALSE(stage1[e.path]);
        ++budDrives;
      }
      if (e.path.rfind("locus[", 0) == 0 &&
          e.path.find(".startingStore") != std::string::npos) {
        CHECK(e.searchable);
        CHECK_FALSE(stage1[e.path]);
        ++childStores;
      }
      if (e.path == "fruiting.placenta.storeCapacity") {
        placentaCapacity = e.searchable && !stage1[e.path];
      }
      if (e.path == "fruiting.placenta.cell.activationBias") {
        placentaCell = e.searchable && !stage1[e.path];
      }
      if (e.path == "fruiting.placenta.feedAxon.feedWeightGene") {
        feedAxon = e.searchable && !stage1[e.path];
      }
      if (e.path.find(".boneRestLength") != std::string::npos ||
          e.path == "fruiting.cord.restLength" || e.path == "fruiting.placenta.cell.startingStore") {
        CHECK_FALSE(e.searchable);  // bone geometry; the placenta's store is never read
      }
    }
    CHECK(budDrives > 0);
    CHECK(childStores == static_cast<int>(g.loci.size()));
    CHECK(placentaCapacity);
    CHECK(placentaCell);
    CHECK(feedAxon);
  }

  // D190: the search moves SET and ADD values and keeps the architecture; anything else of the
  // program is architecture (D178).
  h::SearchSpace space;
  std::string error;
  {
    evolab::Genome c = g;
    const std::string list = h::geneListToJson(h::catalogGenes(c, 3), "test", "stage-3 test", 0.03f,
                                               3);
    CHECK(list.find("\"bud-off fixture\", \"value\": \"off\"") != std::string::npos);
    REQUIRE(h::searchSpaceFromJson(list, g, space, &error));
  }
  std::size_t driveAt = space.genes.size();
  for (std::size_t k = 0; k < space.genes.size(); ++k) {
    if (space.genes[k].path == listed[n0 + 1]->path) {
      driveAt = k;
    }
  }
  REQUIRE(driveAt < space.genes.size());
  const std::string architecture = h::architectureText(g);
  std::vector<float> x = h::readGenes(g, space);
  x[driveAt] = 51.4f;
  evolab::Genome moved = g;
  REQUIRE(h::applyGenesOnto(moved, space, x, &error));
  CHECK(moved.program[n0 + 1].value == 51.0f);  // an integer gene: applied rounded
  std::string why;
  CHECK(h::sameArchitecture(architecture, moved, &why));
  // The search's variation keeps the program's structure; only SET and ADD values may move.
  for (std::uint64_t k = 1; k <= 20; ++k) {
    evolab::Rng rng(k);
    std::vector<float> y = h::readGenes(g, space);
    for (std::size_t j = 0; j < y.size(); ++j) {
      y[j] = space.genes[j].lo + (space.genes[j].hi - space.genes[j].lo) * rng.range(0.0f, 1.0f);
    }
    evolab::Genome out;
    REQUIRE(h::varyIndividual(g, space, y, architecture, out, &why));
    REQUIRE(out.program.size() == g.program.size());
    for (std::size_t i = 0; i < g.program.size(); ++i) {
      b::Instruction a = out.program[i];
      if (setters.count(i) != 0) {
        a.value = g.program[i].value;
      }
      CHECK(b::sameInstruction(a, g.program[i]));
    }
  }
  // The gene a SET targets, a GE's value and a socket type SET's place are architecture.
  {
    evolab::Genome target = g;
    target.program[n0 + 1].gene.offset += 1;
    CHECK_FALSE(h::sameArchitecture(architecture, target, &why));
    evolab::Genome geValue = g;
    geValue.program[n0 + 2].value = 13.0f;
    CHECK_FALSE(h::sameArchitecture(architecture, geValue, &why));
    evolab::Genome op = g;
    op.program[n0 + 1].op = b::Op::Add;
    CHECK_FALSE(h::sameArchitecture(architecture, op, &why));
  }
}

TEST_CASE("stage3 3: a stage-3 evaluation runs with budding on, is not flagged for its sacs, grades "
          "a parent that buds above one that does not and charges it to the parent's homeostasis",
          "[part][gate1]") {
  const evolab::Genome ind646 = loadInd646();
  const evolab::Genome budding = withBudSiteDrives(ind646, 63);
  h::Stage1Params p;
  p.stage = 3;
  p.blockBudding = true;  // not read by stage 3 (D182)
  p.roomSeeds = {42};
  p.entropyRates = {0.03f};
  p.reproTicks = 2400;
  p.childHorizonTicks = 600;
  const h::Stage1Evaluation still = h::evaluateStage1(ind646, p);
  const h::Stage1Evaluation buds = h::evaluateStage1(budding, p);
  REQUIRE(buds.rooms.size() == 1);
  const h::Stage1Room& r = buds.rooms.front();
  std::cout << "[stage3 3] ind646: " << h::formatReproOutcome(still.rooms.front().repro)
            << "  homeostasis " << still.homeostasis << "\n[stage3 3] ind646, bud-site drives 63: "
            << h::formatReproOutcome(r.repro) << "  homeostasis " << buds.homeostasis << "\n";
  // Budding happened (the fixture is off): a sac filled and a placenta formed.
  CHECK(r.repro.end.budsStarted > 0);
  CHECK(r.repro.firstSacTick > 0);
  CHECK(r.repro.firstPlacentaTick > r.repro.firstSacTick);
  CHECK(static_cast<int>(r.repro.progress.stage) >= static_cast<int>(h::ReproStage::Placenta));
  CHECK(buds.progress == r.repro.progress.score);
  // D211: the score is the birth score on the bud's plan: past the placenta's step, no child.
  CHECK(r.repro.progress.planSteps == h::birthPlan(budding.program).steps());
  CHECK(r.repro.progress.planAchieved >= 1.0);
  CHECK(r.repro.progress.score == h::birthScore(r.repro.progress.planProgress, 0.0));
  CHECK(buds.progress > still.progress);
  // The parent's cells exclude the bud: the same four cells, scored on the run length.
  CHECK(r.parent.cells.size() == budding.loci.size());
  CHECK(r.parent.windowLast - r.parent.windowFirst + 1 == p.reproTicks / 2);
  // Budding costs the parent (its push into the sac and the placenta's cord).
  CHECK(buds.homeostasis < still.homeostasis);
  // The laws hold and the sacs are not a fixture leak.
  CHECK(buds.auditBadTicks == 0);
  CHECK(buds.ledgerBadCellTicks == 0);
  CHECK(buds.sacByteTicks == 0);
  CHECK_FALSE(buds.flagged());
  // Deterministic, on one thread and on two.
  const h::Stage1Evaluation again = h::evaluateStage1(budding, p);
  CHECK(again.progress == buds.progress);
  CHECK(again.homeostasis == buds.homeostasis);
  const std::vector<h::Stage1Evaluation> batch = h::evaluateBatch({ind646, budding}, p, 2);
  CHECK(batch[1].progress == buds.progress);
  CHECK(batch[1].homeostasis == buds.homeostasis);
  CHECK(batch[0].progress == still.progress);
}

TEST_CASE("stage3 4: the search runs stage 3, records its settings and objectives, writes the "
          "reproduction columns, and refuses a resume as another stage",
          "[part][gate1]") {
  const evolab::Genome seed = withBudSiteDrives(loadInd646(), 63);
  h::SearchSpace space;
  std::string error;
  {
    evolab::Genome c = seed;
    REQUIRE(h::searchSpaceFromJson(
        h::geneListToJson(h::catalogGenes(c, 3), "test", "stage-3 test", 0.03f, 3), seed, space,
        &error));
  }
  h::SearchOptions o;
  o.population = 2;
  o.generations = 1;
  o.threads = 2;
  o.seed = 3;
  o.stage1.stage = 3;
  o.stage1.roomSeeds = {42};
  o.stage1.entropyRates = {0.03f};
  o.stage1.reproTicks = 120;
  o.stage1.childHorizonTicks = 60;
  const fs::path root = fs::path("stage3_search_test");
  fs::remove_all(root);
  o.outDir = (root / "a").string();
  INFO(error);
  REQUIRE(h::runSeedSearch(seed, space, o, &error));
  const fs::path dir = root / "a" / "gen-0001";
  const std::string state = readText(dir / "state.txt");
  CHECK(state.find("stage 3\n") != std::string::npos);
  CHECK(state.find("block_budding 0\n") != std::string::npos);
  CHECK(state.find("ticks_repro 120\n") != std::string::npos);
  CHECK(state.find("child_horizon 60\n") != std::string::npos);
  CHECK(state.find("objectives repro_progress,homeostasis\n") != std::string::npos);
  const std::string csv = readText(dir / "population.csv");
  CHECK(csv.find(",flagged,repro_progress,homeostasis,") != std::string::npos);
  for (const char* column : {"s42_e0.03_repro_progress,", "s42_e0.03_r_stage,",
                             "s42_e0.03_r_child_survived,", "s42_e0.03_r_resorbed,",
                             "s42_e0.03_p_4C_score,"}) {
    INFO(column);
    CHECK(csv.find(column) != std::string::npos);
  }
  CHECK(csv.find("_l1_") == std::string::npos);
  // A resume as stage 1 is another search.
  h::SearchOptions other = o;
  other.stage1.stage = 1;
  other.generations = 2;
  other.outDir = (root / "b").string();
  other.resumeDir = dir.string();
  CHECK_FALSE(h::runSeedSearch(seed, space, other, &error));
  CHECK(error.find("stage") != std::string::npos);
  fs::remove_all(root);
}

TEST_CASE("stage3 5: D211: the birth plan is read from the program by a general rule; progress "
          "counts what is built, the best pass's check closeness, setters and BIRTH",
          "[part][gate1]") {
  evolab::Genome ind1166;
  std::string error;
  REQUIRE(evolab::loadGenomeFile(
      std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/library/stage3-pass12-ind1166.json", ind1166,
      &error));
  const b::Program& program = ind1166.program;
  // Its plan: every GROW (a cell and its joining axon) and every WIRE (an axon) before BIRTH; the
  // launch loop from the first LABEL to the last jump landing on it backward, its checks its tests
  // (BIT fill and three RX fill); the adult setters the SETs between the loop and BIRTH.
  const h::BirthPlan plan = h::birthPlan(program);
  CHECK(plan.grows == std::vector<int>{1, 4, 9, 21});
  CHECK(plan.wires == std::vector<int>{6, 11, 13, 18, 23, 25, 27, 32, 37});
  for (const int g : plan.grows) {
    CHECK(program[static_cast<std::size_t>(g)].op == b::Op::Grow);
  }
  for (const int w : plan.wires) {
    CHECK(program[static_cast<std::size_t>(w)].op == b::Op::Wire);
  }
  CHECK(plan.axons() == 13);
  CHECK(plan.buildEnd == 40);
  CHECK(program[40].op == b::Op::Label);
  CHECK(plan.loopFirst == 40);
  CHECK(plan.loopLast == 49);
  CHECK(program[49].op == b::Op::Jmp);
  CHECK(plan.checks == std::vector<int>{41, 42, 44, 46});
  CHECK(program[41].op == b::Op::Bit);
  for (const int c : {42, 44, 46}) {
    CHECK(program[static_cast<std::size_t>(c)].op == b::Op::Rx);
  }
  CHECK(plan.setters.size() == 39);
  CHECK(plan.setters.front() == 51);
  CHECK(plan.setters.back() == 109);
  CHECK(plan.birth == 110);
  CHECK(plan.steps() == 62);  // 1 + 4 + 13 + 4 + 39 + 1
  // Every program the converter writes has this shape (ind646's: 30 setters).
  {
    const h::BirthPlan p646 = h::birthPlan(loadInd646().program);
    CHECK(p646.grows.size() == 4);
    CHECK(p646.axons() == 13);
    CHECK(p646.checks.size() == 4);
    CHECK(p646.setters.size() == 30);
    CHECK(p646.steps() == 1 + 4 + 13 + 4 + 30 + 1);
  }
  // No LABEL: no loop, no setters (a SET before any LABEL is no adult setter); moves count nothing.
  {
    const b::Program p = {b::ptr(1), b::grow(0, 0), b::to(),
                          b::set({b::GeneKind::Ceiling, 0, 0}, 5.0f), b::wire(1), b::birth(),
                          b::wire(1)};
    const h::BirthPlan q = h::birthPlan(p);
    CHECK(q.grows == std::vector<int>{1});
    CHECK(q.wires == std::vector<int>{4});  // the WIRE after BIRTH is not in the plan
    CHECK(q.loopFirst == -1);
    CHECK(q.checks.empty());
    CHECK(q.setters.empty());
    CHECK(q.steps() == 1 + 1 + 2 + 0 + 0 + 1);
  }
  // A first LABEL no jump lands on backward heads no loop: no checks, the setters from it.
  {
    const b::Program p = {b::ptr(1), b::label(1), b::bit(b::TestMode::If, evolab::SenseBit::Fill),
                          b::set({b::GeneKind::Ceiling, 0, 0}, 5.0f), b::birth()};
    const h::BirthPlan q = h::birthPlan(p);
    CHECK(q.loopFirst == -1);
    CHECK(q.checks.empty());
    CHECK(q.setters == std::vector<int>{3});
    CHECK(q.steps() == 1 + 0 + 0 + 0 + 1 + 1);
  }
  // No BIRTH: the plan runs to the end; its BIRTH step stays in the count (never reached).
  {
    const b::Program p = {b::ptr(1), b::wire(0)};
    const h::BirthPlan q = h::birthPlan(p);
    CHECK(q.birth == -1);
    CHECK(q.wires == std::vector<int>{1});
    CHECK(q.steps() == 1 + 1 + 1);
  }

  // The tracker, fed the head's executed instructions and the structure as it stands. Parent and
  // bud: the same plan (an unchanged copy).
  h::BirthPlanTracker t(ind1166, ind1166);
  CHECK(t.achieved() == 1.0);  // the placenta's step
  CHECK(t.steps() == 62);
  CHECK(t.structure().cellsPlanned == 4);
  CHECK(t.structure().axonsPlanned == 13);
  const std::uint32_t mouthLocus = ind1166.morphology.loci[static_cast<std::size_t>(program[1].a)].nodeId;
  // The build: moves build nothing; the first GROW (the head on the placenta) builds cell 6 on
  // axon 14; a WIRE axon 16; the second GROW fizzles (nothing built) and records nothing.
  t.executed(0, false, 0, 0, 0.0, 0);
  t.executed(1, false, 6, 14, 0.0, 0);
  t.executed(2, false, 0, 0, 0.0, mouthLocus);
  t.executed(4, false, 0, 0, 0.0, mouthLocus);   // a fizzled GROW
  t.executed(6, false, 0, 16, 0.0, mouthLocus);  // a WIRE
  REQUIRE(t.builtCells().size() == 1);
  CHECK(t.builtCells()[0].id == 6);
  CHECK(t.builtCells()[0].key.locus == mouthLocus);
  CHECK(t.builtCells()[0].key.parentLocus == 0);
  REQUIRE(t.builtAxons().size() == 2);
  CHECK(t.builtAxons()[0].id == 14);
  CHECK(t.builtAxons()[0].key.feed);  // the mouth's joining axon is the placenta's feed
  CHECK(t.builtAxons()[1].id == 16);
  t.executed(1, false, 7, 99, 0.0, 0);  // the same GROW again builds over nothing it built first
  CHECK(t.builtCells().size() == 1);
  CHECK(t.achieved() == 1.0);  // nothing counts before the structure is read
  {
    // The structure on a body: cell 6 alive; axon 14 at 0.5 of its reach; axon 16 absent
    // (pruned or broken).
    evolab::Organism body;
    evolab::SkeletonNode cell;
    cell.id = 6;
    cell.alive = true;
    body.nodes.push_back(cell);
    evolab::NeuralAxon axon;
    axon.id = 14;
    axon.boneRestLength = 0.63f;
    axon.boneReach = 1.26f;
    body.neuralAxons.push_back(axon);
    h::PlanStructure st = h::planStructure(t, body);
    CHECK(st.cells == 1);
    CHECK(st.cellsPlanned == 4);
    CHECK(st.axonGrowth == Catch::Approx(0.5));
    CHECK(st.axonsPlanned == 13);
    body.nodes.front().alive = false;  // a dead cell counts nothing
    body.neuralAxons.front().boneRestLength = 2.0f;  // the fraction is capped at 1
    st = h::planStructure(t, body);
    CHECK(st.cells == 0);
    CHECK(st.axonGrowth == 1.0);
    // An axon with no reach recorded (its rest length is its gene) counts 1.
    body.neuralAxons.front().boneReach = -1.0f;
    CHECK(h::axonGrownFraction(body.neuralAxons.front()) == 1.0);
  }
  t.setStructure({4, 4, 5.5, 13});
  CHECK(t.achieved() == 1.0 + 4 + 5.5);
  // The launch readiness: the best pass's sum of check closeness (each as the head executed it).
  const auto pass = [&](int from, double c41, double c42, double c44, double c46) {
    for (int i = from; i <= 47; ++i) {
      const double c = i == 41 ? c41 : i == 42 ? c42 : i == 44 ? c44 : i == 46 ? c46 : 0.0;
      t.executed(i, c >= 1.0, 0, 0, c, 0);
    }
  };
  CHECK(t.readiness() == 0.0);  // before the head reaches the loop
  pass(40, 1.0, 0.8, 0.0, 0.1);
  t.executed(48, false, 0, 0, 0.0, 0);
  t.executed(49, false, 0, 0, 0.0, 0);
  CHECK(t.readiness() == Catch::Approx(1.9));
  // A weaker pass leaves the best; closeness on different passes never adds up.
  pass(41, 0.5, 0.9, 0.0, 0.3);
  t.executed(48, false, 0, 0, 0.0, 0);
  t.executed(49, false, 0, 0, 0.0, 0);
  CHECK(t.readiness() == Catch::Approx(1.9));
  // A backward move inside the loop starts a new pass.
  t.executed(41, false, 0, 0, 1.0, 0);
  t.executed(42, false, 0, 0, 0.95, 0);
  t.executed(43, false, 0, 0, 0.0, 0);
  t.executed(41, false, 0, 0, 0.0, 0);  // moved backward: a new pass
  t.executed(42, false, 0, 0, 0.0, 0);
  t.executed(43, false, 0, 0, 0.0, 0);
  t.executed(44, false, 0, 0, 0.0, 0);
  CHECK(t.readiness() == Catch::Approx(1.95));
  t.executed(45, false, 0, 0, 0.0, 0);
  t.executed(46, false, 0, 0, 0.0, 0);
  t.executed(47, false, 0, 0, 0.0, 0);
  t.executed(48, false, 0, 0, 0.0, 0);
  t.executed(49, false, 0, 0, 0.0, 0);
  pass(41, 1.0, 1.0, 1.0, 0.5);
  CHECK(t.readiness() == Catch::Approx(3.5));
  // Leaving the loop forward (JMP? taken to after LABEL 0010) counts every check.
  t.executed(48, true, 0, 0, 0.0, 0);
  CHECK_FALSE(t.loopLeft());
  t.executed(51, false, 0, 0, 0.0, 0);  // the first setter
  CHECK(t.loopLeft());
  CHECK(t.settersExecuted() == 1);
  // D211 amended: leaving the loop and the setters count only once a viable child is released.
  CHECK(t.readiness() == Catch::Approx(3.5));
  CHECK(t.achieved() == Catch::Approx(1.0 + 4 + 5.5 + 3.5));
  for (int i = 52; i < 110; ++i) {
    t.executed(i, false, 0, 0, 0.0, 0);
  }
  CHECK(t.settersExecuted() == 39);
  t.setStructure({4, 4, 13.0, 13});
  // D211 amended: past the build counts only with a viable child. An unviable BIRTH (or none
  // yet) earns the build and the best pass alone, as it stood when the head left the loop.
  {
    h::BirthPlanTracker unviable = t;
    CHECK(unviable.achieved() == Catch::Approx(1.0 + 4 + 13 + 3.5));  // no BIRTH yet
    unviable.birthExecuted(false);
    CHECK_FALSE(unviable.viableBirth());
    CHECK(unviable.readiness() == Catch::Approx(3.5));
    CHECK(unviable.achieved() == Catch::Approx(1.0 + 4 + 13 + 3.5));
  }
  t.birthExecuted(true);
  CHECK(t.viableBirth());
  CHECK(t.readiness() == 4.0);
  CHECK(t.achieved() == static_cast<double>(plan.steps()));
}

TEST_CASE("stage3 6: D211: launch-check closeness on a body: fill level / threshold, and an RX's "
          "plan axon (bonded, else the neighbour's growth cone) x its sender's fill closeness",
          "[part][gate1]") {
  evolab::Organism body;
  const auto addCell = [&](std::uint32_t id, std::size_t store, std::uint32_t ceiling,
                           std::uint8_t fillThreshold) {
    evolab::SkeletonNode c;
    c.id = id;
    c.alive = true;
    c.neuron = evolab::NeuronType::Computer;  // a typed cell holds up to its store ceiling (D194)
    c.store.assign(store, 1);
    c.storeCeiling = ceiling;
    c.senseThresholds[evolab::senseThresholdSlot(evolab::SenseBit::Fill)] = fillThreshold;
    body.nodes.push_back(c);
  };
  // The capacity the fill reads against is the physics' (stem::cellCapacity); the tests take the
  // level from it rather than assuming a number.
  addCell(1, 10, 100, 20);  // the cursor
  addCell(2, 50, 100, 20);  // a neighbour across socket 3 (bonded both ways)
  addCell(3, 50, 100, 0);   // a neighbour across socket 4 (only its cone back)
  const auto levelOf = [&](std::uint32_t id) {
    const evolab::SkeletonNode& n = *body.findNode(id);
    const float fill = static_cast<float>(n.store.size()) /
                       static_cast<float>(std::max<std::size_t>(
                           1, evolab::stem::cellCapacity(body, n)));
    return static_cast<double>(std::lround(fill * 63.0f));
  };
  const auto axon = [&](std::uint32_t id, std::uint32_t src, std::uint8_t srcSocket,
                        std::uint32_t dst, std::uint8_t dstSocket, float rest, float reach,
                        std::uint32_t uncapped = 0) {
    evolab::NeuralAxon a;
    a.id = id;
    a.srcNodeId = src;
    a.srcSocket = srcSocket;
    a.dstNodeId = dst;
    a.dstSocket = dstSocket;
    a.boneRestLength = rest;
    a.boneReach = reach;
    a.uncappedNodeId = uncapped;
    body.neuralAxons.push_back(a);
  };
  axon(1, 1, 3, 2, 0, 1.26f, 1.26f);          // cursor -> 2, out of socket 3
  axon(2, 2, 0, 1, 3, 1.26f, 1.26f);          // 2 -> cursor, into socket 3 (bonded)
  axon(3, 1, 4, 3, 0, 1.26f, 1.26f);          // cursor -> 3, out of socket 4
  axon(4, 3, 0, 99, evolab::kNoSocket, 0.3f, 1.2f, 99);  // 3's cone from the socket facing it
  // BIT fill: the cursor's level / its threshold.
  const double own = std::min(1.0, levelOf(1) / 20.0);
  REQUIRE(own < 1.0);
  CHECK(h::senseCloseness(body, *body.findNode(1), 0) == Catch::Approx(own));
  CHECK(h::checkCloseness(body, b::bit(b::TestMode::If, evolab::SenseBit::Fill), 1, 0, false) ==
        Catch::Approx(own));
  // A threshold of 0 reads 1; a dead cell 0.
  CHECK(h::senseCloseness(body, *body.findNode(3), 0) == 1.0);
  body.findNode(2)->alive = false;
  CHECK(h::senseCloseness(body, *body.findNode(2), 0) == 0.0);
  body.findNode(2)->alive = true;
  // RX at socket 3: the bonded inbound axon (complete) x the sender's closeness.
  REQUIRE(h::rxPlanAxon(body, 1, 3) != nullptr);
  CHECK(h::rxPlanAxon(body, 1, 3)->id == 2);
  CHECK(h::checkCloseness(body, b::rx(b::TestMode::And, evolab::SenseBit::Fill), 1, 3, false) ==
        Catch::Approx(std::min(1.0, levelOf(2) / 20.0)));
  // RX at socket 4: no inbound bond; the neighbour's cone from the socket facing the cursor:
  // its grown fraction (0.25) x the sender's closeness (threshold 0: 1).
  REQUIRE(h::rxPlanAxon(body, 1, 4) != nullptr);
  CHECK(h::rxPlanAxon(body, 1, 4)->id == 4);
  CHECK(h::checkCloseness(body, b::rx(b::TestMode::And, evolab::SenseBit::Fill), 1, 4, false) ==
        Catch::Approx(0.25));
  // RX at a socket with nothing across it: 0. A NOT test or another kind: its reading.
  CHECK(h::rxPlanAxon(body, 1, 5) == nullptr);
  CHECK(h::checkCloseness(body, b::rx(b::TestMode::And, evolab::SenseBit::Fill), 1, 5, false) ==
        0.0);
  CHECK(h::checkCloseness(body, b::bit(b::TestMode::If, evolab::SenseBit::Fill, true), 1, 0, true) ==
        1.0);
  CHECK(h::checkCloseness(body, b::kind(b::TestMode::If, evolab::NeuronType::Mouth), 1, 0,
                          false) == 0.0);
}

TEST_CASE("stage3 7: D214: a seed-pool genome is transplanted by gene path onto the seed's "
          "architecture; the search puts the pool in generation 0 and records it",
          "[part][gate1]") {
  const evolab::Genome seed = loadLibrary("stage3-noah-ind646.json");
  h::SearchSpace space;
  std::string error;
  REQUIRE(h::loadSearchSpace(std::string(EVOLAB_SOURCE_DIR) + "/data/search/stage3-genes-noah.json",
                             seed, space, &error));
  INFO(error);
  const std::string architecture = h::architectureText(seed);
  const std::vector<float> seedGenes = h::readGenes(seed, space);
  std::map<std::string, std::size_t> at;
  std::size_t programGenes = 0;
  for (std::size_t i = 0; i < space.genes.size(); ++i) {
    at[space.genes[i].path] = i;
    programGenes += space.genes[i].path.rfind("program[", 0) == 0 ? 1 : 0;
  }
  REQUIRE(programGenes > 0);
  const auto locusOf = [](evolab::Genome& g, evolab::NeuronType type) -> evolab::LocusGenes& {
    for (std::size_t i = 0; i < g.loci.size(); ++i) {
      if (g.morphology.loci[i].type == type) {
        return g.loci[i];
      }
    }
    FAIL("no such locus");
    return g.loci.front();
  };
  REQUIRE(at.count("locus[2:A].startingStore"));
  REQUIRE(at.count("locus[3:P].startingStore"));
  REQUIRE(at.count("program[55].SET.ceiling"));

  // A donor of the seed's architecture with three values changed: one inside its range, one above
  // it (the actuator's starting store, range [1, 32]) and one SET value.
  evolab::Genome donor = seed;
  locusOf(donor, evolab::NeuronType::Perceptor).startingStore = 20.0f;
  locusOf(donor, evolab::NeuronType::Actuator).startingStore = 100.0f;
  donor.program[55].value = 70.0f;
  {
    evolab::Genome out;
    h::TransplantReport r;
    REQUIRE(h::transplantGenes(seed, space, donor, out, &r, &error));
    CHECK(h::sameArchitecture(architecture, out));
    CHECK(r.programMatches);
    CHECK(r.kept == 0);
    CHECK(r.keptProgram == 0);
    CHECK(r.clamped == 1);
    CHECK(r.taken == static_cast<int>(space.genes.size()) - 1);
    CHECK(r.repaired == 0);
    const std::vector<float> got = h::readGenes(out, space);
    CHECK(got[at["locus[3:P].startingStore"]] == 20.0f);
    CHECK(got[at["locus[2:A].startingStore"]] == space.genes[at["locus[2:A].startingStore"]].hi);
    CHECK(got[at["locus[2:A].startingStore"]] == 32.0f);
    CHECK(got[at["program[55].SET.ceiling"]] == 70.0f);
    for (std::size_t i = 0; i < got.size(); ++i) {
      if (space.genes[i].path.find("startingStore") == std::string::npos &&
          space.genes[i].path != "program[55].SET.ceiling") {
        INFO(space.genes[i].path);
        CHECK(got[i] == seedGenes[i]);
      }
    }
  }
  // The same donor with another program structure (one instruction more): its program values are
  // not taken (the seed's are kept), its recipe values are.
  {
    evolab::Genome other = donor;
    b::Instruction ptr;
    ptr.op = b::Op::Ptr;
    ptr.a = 1;
    other.program.insert(other.program.begin(), ptr);
    evolab::Genome out;
    h::TransplantReport r;
    REQUIRE(h::transplantGenes(seed, space, other, out, &r, &error));
    CHECK(h::sameArchitecture(architecture, out));
    CHECK_FALSE(r.programMatches);
    CHECK(r.keptProgram == static_cast<int>(programGenes));
    CHECK(r.kept == static_cast<int>(programGenes));
    CHECK(r.clamped == 1);
    REQUIRE(out.program.size() == seed.program.size());
    for (std::size_t i = 0; i < seed.program.size(); ++i) {
      CHECK(b::sameInstruction(out.program[i], seed.program[i]));
      CHECK(out.program[i].value == seed.program[i].value);
    }
    CHECK(locusOf(out, evolab::NeuronType::Perceptor).startingStore == 20.0f);
  }
  // A donor lacking paths (the computer's second template removed): those keep the seed's values.
  {
    evolab::Genome fewer = donor;
    evolab::LocusGenes& c = locusOf(fewer, evolab::NeuronType::Computer);
    REQUIRE(c.energyRegister.templates.size() == 2);
    c.energyRegister.templates.pop_back();
    std::size_t secondTemplate = 0;
    for (const h::SearchGene& g : space.genes) {
      secondTemplate += g.path.rfind("locus[4:C].register[1].", 0) == 0 ? 1 : 0;
    }
    REQUIRE(secondTemplate > 0);
    evolab::Genome out;
    h::TransplantReport r;
    REQUIRE(h::transplantGenes(seed, space, fewer, out, &r, &error));
    CHECK(h::sameArchitecture(architecture, out));
    CHECK(r.kept == static_cast<int>(secondTemplate));
    for (const std::string& p : r.keptPaths) {
      CHECK(p.rfind("locus[4:C].register[1].", 0) == 0);
    }
    CHECK(locusOf(out, evolab::NeuronType::Computer).energyRegister.templates.size() == 2);
  }
  // A real pool genome (stage-3 pass 14's ind2515, another program): the seed's architecture.
  const evolab::Genome ind2515 = loadLibrary("stage3-pass14-ind2515.json");
  h::TransplantReport poolReport;
  evolab::Genome poolOut;
  REQUIRE(h::transplantGenes(seed, space, ind2515, poolOut, &poolReport, &error));
  CHECK(h::sameArchitecture(architecture, poolOut));
  CHECK_FALSE(poolReport.programMatches);
  CHECK(poolReport.keptProgram == static_cast<int>(programGenes));
  CHECK(poolReport.taken + poolReport.clamped + poolReport.kept ==
        static_cast<int>(space.genes.size()));
  CHECK(poolReport.taken > static_cast<int>(space.genes.size()) / 2);

  // The search: population 4 = the seed, the two pool members, one variation; generation 0 only.
  h::SearchOptions o;
  o.population = 4;
  o.generations = 0;
  o.threads = 2;
  o.seed = 5;
  o.stage1.stage = 3;
  o.stage1.roomSeeds = {42};
  o.stage1.entropyRates = {0.03f};
  o.stage1.reproTicks = 60;
  o.stage1.childHorizonTicks = 30;
  o.seedPool = {{"donor.json", donor}, {"ind2515.json", ind2515}};
  const fs::path root = fs::path("stage3_pool_test");
  fs::remove_all(root);
  o.outDir = (root / "a").string();
  REQUIRE(h::runSeedSearch(seed, space, o, &error));
  const fs::path dir = root / "a" / "gen-0000";
  const std::string state = readText(dir / "state.txt");
  const std::size_t line = state.find("\nseed_pool 2 donor.json ");
  CHECK(line != std::string::npos);
  CHECK(state.find(" ind2515.json ", line) != std::string::npos);
  // Individual 1 the seed, 2 and 3 the pool's transplants (exactly), 4 a variation of the seed.
  {
    evolab::Genome donorOut;
    REQUIRE(h::transplantGenes(seed, space, donor, donorOut, nullptr, &error));
    evolab::Genome g1, g2, g3, g4;
    REQUIRE(evolab::loadGenomeFile((dir / "population" / "ind-1.json").string(), g1, &error));
    REQUIRE(evolab::loadGenomeFile((dir / "population" / "ind-2.json").string(), g2, &error));
    REQUIRE(evolab::loadGenomeFile((dir / "population" / "ind-3.json").string(), g3, &error));
    REQUIRE(evolab::loadGenomeFile((dir / "population" / "ind-4.json").string(), g4, &error));
    CHECK(evolab::genomeToJson(g1) == evolab::genomeToJson(seed));
    CHECK(evolab::genomeToJson(g2) == evolab::genomeToJson(donorOut));
    CHECK(evolab::genomeToJson(g3) == evolab::genomeToJson(poolOut));
    CHECK(h::sameArchitecture(architecture, g4));
    CHECK(evolab::genomeToJson(g4) != evolab::genomeToJson(seed));
  }
  // A resume must give the same pool: none, or another order, is another search.
  for (int k = 0; k < 2; ++k) {
    h::SearchOptions other = o;
    other.generations = 1;
    other.outDir = (root / ("b" + std::to_string(k))).string();
    other.resumeDir = dir.string();
    if (k == 0) {
      other.seedPool.clear();
    } else {
      std::swap(other.seedPool[0], other.seedPool[1]);
    }
    CHECK_FALSE(h::runSeedSearch(seed, space, other, &error));
    CHECK(error.find("seed_pool") != std::string::npos);
  }
  // A population too small for the seed and the pool is refused.
  {
    h::SearchOptions small = o;
    small.population = 2;
    small.outDir = (root / "c").string();
    CHECK_FALSE(h::runSeedSearch(seed, space, small, &error));
    CHECK(error.find("seed-pool") != std::string::npos);
  }
  fs::remove_all(root);
}

TEST_CASE("stage3 8: D211 amended (2026-12-08): plan progress is measured against the parent's "
          "plan; the bud's built things match its items by what they are; a shortened copy "
          "cannot shorten the plan, and what the copy adds earns nothing",
          "[part][gate1]") {
  evolab::Genome parent;
  std::string error;
  REQUIRE(evolab::loadGenomeFile(
      std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/library/stage3-pass12-ind1166.json", parent,
      &error));
  const b::Program& program = parent.program;
  // The parent's items: each GROW's cell (its locus and its place in the plan's tree, the dry
  // run's) and every plan axon's gene; each one valid.
  const h::PlanItems items = h::planItems(parent);
  REQUIRE(items.cells.size() == 4);
  REQUIRE(items.axons.size() == 13);
  const std::uint32_t mouthLocus = parent.morphology.loci[static_cast<std::size_t>(program[1].a)].nodeId;
  const std::uint32_t actuatorLocus =
      parent.morphology.loci[static_cast<std::size_t>(program[4].a)].nodeId;
  CHECK(items.cells[0].locus == mouthLocus);
  CHECK(items.cells[0].parentLocus == 0);  // grown off the placenta
  CHECK_FALSE(items.cells[0].anyParent);
  CHECK(items.cells[1].locus == actuatorLocus);
  CHECK(items.cells[1].parentLocus == mouthLocus);  // grown off the mouth
  for (const h::PlanCellKey& k : items.cells) {
    CHECK(k.valid);
  }
  for (const h::PlanAxonKey& k : items.axons) {
    CHECK(k.valid);
  }
  CHECK(items.axons[0].feed);
  CHECK(h::sameCell(items.cells[0], {mouthLocus, 0, false, true}));
  CHECK_FALSE(h::sameCell(items.cells[0], {mouthLocus, actuatorLocus, false, true}));  // elsewhere
  CHECK_FALSE(h::sameCell(items.cells[1], {mouthLocus, 0, false, true}));  // another locus

  // A copy that lost the computer's GROW and the launch loop (s3noah1's): its own plan shrinks,
  // the plan it is measured against does not.
  evolab::Genome shortCopy = parent;
  shortCopy.program.erase(shortCopy.program.begin() + 40, shortCopy.program.begin() + 50);  // loop
  shortCopy.program.erase(shortCopy.program.begin() + 21);  // GROW computer
  REQUIRE(h::birthPlan(shortCopy.program).steps() < h::birthPlan(program).steps());
  h::BirthPlanTracker t(parent, shortCopy);
  CHECK(t.steps() == 62);
  CHECK(t.plan().checks.size() == 4);   // the parent's
  CHECK(t.budPlan().checks.empty());    // the copy's
  // It grows the mouth off the placenta (on the feed) and the actuator off the mouth.
  t.executed(1, false, 6, 14, 0.0, 0);
  t.executed(4, false, 7, 15, 0.0, mouthLocus);
  evolab::Organism body;
  for (const std::uint32_t id : {6u, 7u}) {
    evolab::SkeletonNode cell;
    cell.id = id;
    cell.alive = true;
    body.nodes.push_back(cell);
  }
  for (const std::uint32_t id : {14u, 15u}) {
    evolab::NeuralAxon axon;
    axon.id = id;
    axon.boneRestLength = 1.0f;
    axon.boneReach = 1.0f;
    body.neuralAxons.push_back(axon);
  }
  h::PlanStructure st = h::planStructure(t, body);
  CHECK(st.cells == 2);
  CHECK(st.cellsPlanned == 4);
  CHECK(st.axonGrowth == 2.0);
  CHECK(st.axonsPlanned == 13);
  t.setStructure(st);
  t.birthExecuted(false);  // its BIRTH released no viable child
  CHECK(t.achieved() == 1.0 + 2 + 2.0);
  CHECK(t.achieved() / t.steps() < 0.1);  // was 8 of 9 against its own plan

  // A cell grown somewhere the parent's plan does not grow it matches nothing.
  {
    h::BirthPlanTracker moved(parent, parent);
    moved.executed(4, false, 7, 15, 0.0, 0);  // the actuator, grown off the placenta
    CHECK(h::planStructure(moved, body).cells == 0);
  }
  // What the copy adds earns nothing: a second WIRE of the same gene (a duplicated instruction)
  // builds an axon the parent's one item has already taken.
  {
    evolab::Genome dup = parent;
    dup.program.insert(dup.program.begin() + 7, program[6]);  // WIRE axon#4 twice
    h::BirthPlanTracker extra(parent, dup);
    extra.executed(6, false, 0, 14, 0.0, actuatorLocus);
    extra.executed(7, false, 0, 15, 0.0, actuatorLocus);
    CHECK(extra.builtAxons().size() == 2);
    CHECK(h::planStructure(extra, body).axonGrowth == 1.0);
  }
  // The readiness is capped at the parent's checks: a copy with a fifth check.
  {
    evolab::Genome more = parent;
    more.program.insert(more.program.begin() + 47, program[46]);  // another AND RX fill
    h::BirthPlanTracker five(parent, more);
    REQUIRE(five.budPlan().checks.size() == 5);
    int previous = -1;
    for (int i = five.budPlan().loopFirst; i <= five.budPlan().loopLast - 2; ++i) {
      CHECK(i > previous);
      previous = i;
      five.executed(i, true, 0, 0, 1.0, mouthLocus);
    }
    CHECK(five.bestPass() == 5.0);
    CHECK(five.readiness() == 4.0);
  }
  // An unchanged copy: parent and bud items are the same things, so it measures as before.
  {
    h::BirthPlanTracker same(parent, parent);
    same.executed(1, false, 6, 14, 0.0, 0);
    same.executed(4, false, 7, 15, 0.0, mouthLocus);
    const h::PlanStructure s2 = h::planStructure(same, body);
    CHECK(s2.cells == 2);
    CHECK(s2.axonGrowth == 2.0);
  }
}

TEST_CASE("stage3 9: patch-fed stage 3: no bag, the test-A patch ahead of the parent's mouth from "
          "the room seed, budding on; the bag mode gives its result from before the option",
          "[part][gate1]") {
  // The bag (default): ind368 in room 77, 3,000 ticks, child horizon 600. Pinned from the tree
  // before the option (2026-12-10, the D234 physics): a sac from tick 1, a placenta at 1,713.
  {
    const evolab::Genome ind368 = loadLibrary("stage3-breeder7-ind368.json");
    h::Stage1Params p;
    p.stage = 3;
    p.reproTicks = 3000;
    p.childHorizonTicks = 600;
    CHECK(p.reproFeed == h::ReproFeed::Bag);
    const h::ReproRun r = h::runReproduction(ind368, p, 77, 0.03f);
    CHECK(r.outcome.progress.score == 0.047267343397328271);
    // 2026-12-11 (D239): ind368 vents, and its vents' recoil moves it: re-pinned from
    // 0.99885534344672799 (the parent's score) and 699 (the placenta's store) on the same tree
    // with the recoil; every other value here is unchanged.
    CHECK(r.parent.score == 0.99662788166837157);
    CHECK(r.outcome.progress.planAchieved == 5.1048730869114536);
    CHECK(r.outcome.end.budsStarted == 1);
    CHECK(r.outcome.firstSacTick == 1);
    CHECK(r.outcome.firstPlacentaTick == 1713);
    CHECK(r.outcome.end.instructions == 7);
    CHECK(r.outcome.end.instructionWaits == 1146);
    CHECK(r.outcome.end.placentaStore == 703);
    CHECK(r.outcome.maxCellsBuilt == 2);
    CHECK(r.sacByteTicks == 15641342);
    CHECK(r.ticksRun == 3000);
    CHECK(r.run.bodyAliveAtEnd);
    CHECK(r.feed.feed == h::ReproFeed::Bag);
    CHECK(r.feed.bagAttached);
    CHECK_FALSE(r.feed.patchPlaced);
    CHECK(r.feed.stringsLaid == 0);
    CHECK(r.feed.runTicks == 3000);
    CHECK(r.feed.parentIntake > 0.0);
    CHECK(r.feed.parentAtPatchTicks == 0);
  }
  // The patch: ind622 (search A's groover), two rooms, 600 ticks.
  const evolab::Genome ind622 = loadLibrary("stage2-groove1-ind622.json");
  h::Stage1Params p;
  p.stage = 3;
  p.reproFeed = h::ReproFeed::Patch;
  p.reproTicks = 600;
  p.childHorizonTicks = 600;
  std::vector<std::pair<float, float>> centres;
  for (const std::uint64_t room : {77ull, 15ull}) {
    INFO("room " << room);
    const h::ReproRun r = h::runReproduction(ind622, p, room, 0.03f);
    // No bag; the patch placed and laid one string a tick for the whole run.
    CHECK(r.feed.feed == h::ReproFeed::Patch);
    CHECK_FALSE(r.feed.bagAttached);
    REQUIRE(r.feed.patchPlaced);
    CHECK(r.feed.stringsLaid == r.ticksRun);
    // Where: the parent's pose at spawn in the same room (an independent build), test A: the
    // patch's centre 4 units from the mouth along actuator -> mouth.
    h::CleanRoom same(room, p.terrainFor(room), 0.03f);
    const std::uint32_t id = same.seedGenome(ind622, room);
    REQUIRE(id != 0);
    const evolab::Organism& body = *same.population.findById(id);
    const evolab::SkeletonNode* mouth =
        evolab::findNeuronNode(body, evolab::NeuronType::Mouth, true);
    const evolab::SkeletonNode* actuator =
        evolab::findNeuronNode(body, evolab::NeuronType::Actuator, true);
    REQUIRE(mouth != nullptr);
    REQUIRE(actuator != nullptr);
    const double fx = mouth->worldX - actuator->worldX;
    const double fz = mouth->worldZ - actuator->worldZ;
    const double fl = std::hypot(fx, fz);
    CHECK(std::abs(r.feed.patchCentreX - (mouth->worldX + 4.0 * fx / fl)) < 1.0e-4);
    CHECK(std::abs(r.feed.patchCentreZ - (mouth->worldZ + 4.0 * fz / fl)) < 1.0e-4);
    CHECK(std::abs(r.feed.patchGapStart - (4.0 - 1.2)) < 1.0e-4);
    centres.emplace_back(r.feed.patchCentreX, r.feed.patchCentreZ);
    // Budding is not blocked: the bud-off fixture forced nothing, and the parent's sac filled.
    CHECK(r.run.budDrivesForced == 0);
    CHECK(static_cast<int>(r.outcome.progress.stage) >= static_cast<int>(h::ReproStage::Sac));
    // The accounts: the parent ate (the groover swims to the patch), all of it counted over the
    // run length; its time at the patch is a share of the ticks.
    CHECK(r.feed.runTicks == p.reproTicks);
    CHECK(r.feed.parentIntake > 0.0);
    CHECK(r.feed.parentPatchEaten <= r.feed.parentIntake);
    CHECK(r.feed.parentAtPatchTicks > 0);
    CHECK(r.feed.atPatchShare() <= 1.0);
    // The laws hold; deterministic.
    CHECK(r.run.auditBadTicks == 0);
    CHECK(r.run.ledgerBadCellTicks == 0);
    const h::ReproRun again = h::runReproduction(ind622, p, room, 0.03f);
    CHECK(again.outcome.progress.score == r.outcome.progress.score);
    CHECK(again.parent.score == r.parent.score);
    CHECK(again.feed.parentIntake == r.feed.parentIntake);
    CHECK(again.feed.parentAtPatchTicks == r.feed.parentAtPatchTicks);
  }
  // Another room, another place (the spawn heading is drawn from the room seed).
  CHECK(centres[0] != centres[1]);

  // The search records the feed (and the patch) and refuses a resume with another feed.
  const evolab::Genome seed = withBudSiteDrives(loadInd646(), 63);
  h::SearchSpace space;
  std::string error;
  {
    evolab::Genome c = seed;
    REQUIRE(h::searchSpaceFromJson(
        h::geneListToJson(h::catalogGenes(c, 3), "test", "stage-3 test", 0.03f, 3), seed, space,
        &error));
  }
  h::SearchOptions o;
  o.population = 2;
  o.generations = 1;
  o.threads = 2;
  o.seed = 3;
  o.stage1.stage = 3;
  o.stage1.reproFeed = h::ReproFeed::Patch;
  o.stage1.roomSeeds = {42};
  o.stage1.entropyRates = {0.03f};
  o.stage1.reproTicks = 60;
  o.stage1.childHorizonTicks = 60;
  const fs::path root = fs::path("stage3_feed_test");
  fs::remove_all(root);
  o.outDir = (root / "a").string();
  INFO(error);
  REQUIRE(h::runSeedSearch(seed, space, o, &error));
  const fs::path dir = root / "a" / "gen-0001";
  const std::string state = readText(dir / "state.txt");
  CHECK(state.find("feed patch\n") != std::string::npos);
  CHECK(state.find("patch_distance 4\n") != std::string::npos);
  CHECK(state.find("patch_radius 1.20000005\n") != std::string::npos);
  const std::string csv = readText(dir / "population.csv");
  for (const char* column : {"s42_e0.03_r_feed,", "s42_e0.03_r_parent_intake_per_tick,",
                             "s42_e0.03_r_parent_at_patch_share,", "s42_e0.03_r_child_ate_patch,"}) {
    INFO(column);
    CHECK(csv.find(column) != std::string::npos);
  }
  CHECK(csv.find(",patch,") != std::string::npos);
  h::SearchOptions bag = o;
  bag.stage1.reproFeed = h::ReproFeed::Bag;
  bag.generations = 2;
  bag.outDir = (root / "b").string();
  bag.resumeDir = dir.string();
  CHECK_FALSE(h::runSeedSearch(seed, space, bag, &error));
  CHECK(error.find("feed") != std::string::npos);
  // A bag search records the bag.
  h::SearchOptions bagFresh = o;
  bagFresh.stage1.reproFeed = h::ReproFeed::Bag;
  bagFresh.outDir = (root / "c").string();
  REQUIRE(h::runSeedSearch(seed, space, bagFresh, &error));
  const std::string bagState = readText(root / "c" / "gen-0001" / "state.txt");
  CHECK(bagState.find("feed bag\n") != std::string::npos);
  CHECK(bagState.find("patch_distance") == std::string::npos);
  fs::remove_all(root);
}
