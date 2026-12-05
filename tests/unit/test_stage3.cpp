// Stage 3 of the seed search (D182, 2026-12-04): reproduction, values only (D167, D178, D190).
//   stage3 1  the graded reproductive progress (rung 4, LifeObjectives.hpp) is monotone across its
//             stages on fixtures (recorded tick series): no sac < sac filling < placenta < its cells
//             grown < the launch < BIRTH reached < a viable child born < the child alive at the
//             horizon (score 1); a resorbed bud scores below a born child; a child that dies
//             before the horizon scores below one that survives it
//   stage3 2  the stage-3 catalog lists each SET and ADD value of the program (D190) and no other
//             program part (D178); setting one keeps the architecture, changing anything else of
//             the program does not; the budding genes are open in stage 3 and closed in stage 1
//   stage3 3  a stage-3 evaluation runs with budding on (whatever blockBudding says), is not
//             flagged for its sacs, grades a parent that buds above one that does not, charges
//             the budding to the parent's homeostasis, and is deterministic on 1 and 2 threads
//   stage3 4  the search runs stage 3: it records the stage, its run length, child horizon and
//             objectives, writes the per-room reproduction columns, and refuses a resume as
//             another stage

#include "harness/GeneCatalog.hpp"
#include "harness/LifeObjectives.hpp"
#include "harness/SeedSearch.hpp"
#include "harness/Stage1.hpp"
#include "harness/Stage3.hpp"
#include "sim/BuildProgram.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"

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
#include <vector>

namespace {

namespace h = evolab::harness;
namespace b = evolab::build;
namespace fs = std::filesystem;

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

// A recorded tick at a stage (the fixtures' rows).
h::ReproTick row(std::uint64_t tick, h::ReproStage stage, double fraction = 0.0) {
  h::ReproTick r;
  r.tick = tick;
  r.stage = stage;
  r.fraction = fraction;
  return r;
}

double scoreOf(const std::vector<h::ReproTick>& ticks) { return h::rung4Progress(ticks).score; }

}  // namespace

TEST_CASE("stage3 1: reproductive progress is graded and monotone across its stages; a resorbed "
          "bud scores below a born child, a child dead before the horizon below one alive at it",
          "[part][gate1]") {
  using S = h::ReproStage;
  // Each fixture is a run that got one point further than the one before it.
  const std::vector<std::vector<h::ReproTick>> ladder = {
      {row(1, S::None)},
      {row(1, S::None), row(2, S::Sac, 0.1)},
      {row(1, S::Sac, 0.1), row(2, S::Sac, 0.9)},
      {row(1, S::Sac, 0.9), row(2, S::Placenta, 0.0)},
      {row(1, S::Placenta, 0.0), row(2, S::Placenta, 1.0 / 5.0)},   // one of 4 cells grown
      {row(1, S::Placenta, 0.2), row(2, S::Placenta, 4.0 / 5.0)},   // all 4, before the launch
      {row(1, S::Placenta, 0.8), row(2, S::Launch)},
      {row(1, S::Launch), row(2, S::BirthReached)},
      {row(1, S::Launch), row(2, S::Born)},
      {row(1, S::Born), row(2, S::ChildSurvived)},
  };
  double previous = -1.0;
  for (const std::vector<h::ReproTick>& run : ladder) {
    const double s = scoreOf(run);
    CHECK(s >= 0.0);
    CHECK(s <= 1.0);
    CHECK(s > previous);
    previous = s;
  }
  CHECK(scoreOf(ladder.front()) == 0.0);
  CHECK(scoreOf(ladder.back()) == 1.0);
  CHECK(h::reproductiveProgressScore(static_cast<double>(h::kReproStageMax)) == 1.0);

  // A resorbed bud: its placenta built three cells, then ran dry (the run falls back to no bud);
  // the furthest point is kept, and it is below any birth.
  const std::vector<h::ReproTick> resorbed = {row(10, S::Sac, 0.5), row(20, S::Placenta, 0.6),
                                              row(30, S::None), row(40, S::Sac, 0.2)};
  const std::vector<h::ReproTick> born = {row(10, S::Sac, 0.5), row(20, S::Placenta, 0.6),
                                          row(30, S::Launch), row(40, S::Born)};
  CHECK(h::rung4Progress(resorbed).tick == 20);
  CHECK(scoreOf(resorbed) < scoreOf(born));
  // A colony or an unviable bud (BIRTH reached, no viable child) is also below a born child.
  CHECK(scoreOf({row(1, S::BirthReached)}) < scoreOf(born));

  // A born child that dies before the horizon (Born to the end) against one alive at it.
  std::vector<h::ReproTick> died = born;
  died.push_back(row(50, S::Born));
  died.back().childId = 7;
  died.back().childAge = 900;
  std::vector<h::ReproTick> survived = born;
  survived.push_back(row(50, S::ChildSurvived));
  survived.back().childId = 7;
  survived.back().childAlive = true;
  CHECK(scoreOf(died) < scoreOf(survived));
  CHECK(scoreOf(died) < 1.0);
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
    REQUIRE(h::varyIndividual(g, space, y, 0.25f, rng, architecture, out, &why));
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
