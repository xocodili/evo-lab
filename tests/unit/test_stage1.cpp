// Stage 1 of the seed search (D106): the tools under the life tests and evo-lab-search.
//   stage1 1  the bud-off fixture: no sac ever fills, and the genome is untouched
//   stage1 2  the regulation rule (QA M-4): net income, starving while another holds a surplus,
//             debt; no reward or penalty for a low store
//   stage1 8  D130 (2), (3): the rent share is graded (a slower drain scores higher, never a
//             cliff), and a larger reserve never scores lower (QA 2026-11-29 M-1's bodies)
//   stage1 3  the life-2 window covers whole feeding periods
//   stage1 4  the gene catalog walks every genome value and the committed gene list matches it
//   stage1 5  NSGA-II: sorting, crowding, selection, operators within bounds, determinism; a
//             flagged individual (D130 (5)) ranks after every unflagged one
//   stage1 6  evaluations are deterministic and the same on any number of threads; each room is
//             its own world (D130 (1)) and each objective is the worst over the rooms
//   stage1 7  the search writes its files and a resumed search continues as an uninterrupted one;
//             a resume with other settings and a fresh search into an old run are refused

#include "harness/CleanRoom.hpp"
#include "harness/GeneCatalog.hpp"
#include "harness/LifeObjectives.hpp"
#include "harness/Nsga2.hpp"
#include "harness/SeedSearch.hpp"
#include "harness/Stage1.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/Organism.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace h = evolab::harness;
namespace fs = std::filesystem;

evolab::Genome loadGen0() {
  evolab::Genome genome;
  std::string error;
  const bool ok = evolab::loadGenomeFile(
      std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json", genome, &error);
  INFO(error);
  REQUIRE(ok);
  return genome;
}

// The computer's bud-site sockets, read off its socket types (never a literal).
std::vector<std::size_t> budSites(const evolab::LocusGenes& cell) {
  std::vector<std::size_t> out;
  for (std::size_t s = 0; s < cell.socketTypes.size(); ++s) {
    if (cell.socketTypes[s] == evolab::SocketType::BudSite) {
      out.push_back(s);
    }
  }
  return out;
}

// life 4b's mutant: every bud-site drive of every cell 1.0 in every template.
evolab::Genome budMutant() {
  evolab::Genome g = loadGen0();
  int set = 0;
  for (evolab::LocusGenes& cell : g.loci) {
    for (const std::size_t s : budSites(cell)) {
      for (evolab::RegisterTemplate& t : cell.energyRegister.templates) {
        t.drive[s] = evolab::valveLevel(1.0f);
        ++set;
      }
    }
  }
  REQUIRE(set > 0);
  return g;
}

h::CellTick row(std::uint64_t tick, std::uint32_t id, evolab::NeuronType type, std::uint32_t store,
                std::uint64_t eaten, std::uint64_t in, std::uint64_t out, std::uint64_t spent,
                std::uint32_t debt = 0) {
  h::CellTick r;
  r.tick = tick;
  r.cellId = id;
  r.type = type;
  r.alive = true;
  r.store = store;
  r.capacity = 1000000;
  r.ingested = eaten;
  r.axonIn = in;
  r.axonOut = out;
  r.spent = spent;
  r.debt = debt;
  return r;
}

const h::CellRegulation& cell(const h::RegulationScore& s, std::uint32_t id) {
  for (const h::CellRegulation& c : s.cells) {
    if (c.cellId == id) {
      return c;
    }
  }
  FAIL("no cell " << id);
  return s.cells.front();
}

constexpr auto M = evolab::NeuronType::Mouth;
constexpr auto C = evolab::NeuronType::Computer;
constexpr auto A = evolab::NeuronType::Actuator;
constexpr auto P = evolab::NeuronType::Perceptor;

std::string readText(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::ostringstream s;
  s << in.rdbuf();
  return s.str();
}

// A CSV with its last column (wall time) dropped from every line.
std::string withoutLastColumn(const std::string& text) {
  std::istringstream in(text);
  std::string line, out;
  while (std::getline(in, line)) {
    out += line.substr(0, line.rfind(',')) + "\n";
  }
  return out;
}

}  // namespace

TEST_CASE("stage1 1: bud-off fixture: with every bud-site drive at 1.0 in the genome, the fixture "
          "keeps every sac empty on every tick and the genome's drives untouched; without it a sac "
          "fills",
          "[part][gate1]") {
  const evolab::Genome mutant = budMutant();
  constexpr std::uint64_t kTicks = 200;
  for (const bool blocked : {true, false}) {
    h::CleanRoom room;
    room.blockBudding = blocked;
    const std::uint32_t id = room.seedGenome(mutant, 42);
    REQUIRE(id != 0);
    room.feedbag.attach(id);
    std::uint64_t ticksWithSacBytes = 0;
    for (std::uint64_t t = 0; t < kTicks; ++t) {
      room.step();
      const evolab::Organism* body = room.population.findById(id);
      REQUIRE(body != nullptr);
      std::size_t bytes = 0;
      for (const evolab::BudSac& sac : body->sacs) {
        bytes += sac.store.size();
      }
      ticksWithSacBytes += bytes > 0 ? 1 : 0;
    }
    const evolab::Organism* body = room.population.findById(id);
    std::cout << "[stage1 1] bud-off " << (blocked ? "on" : "off") << ": ticks with sac bytes "
              << ticksWithSacBytes << " of " << kTicks << ", sac byte-ticks " << room.sacByteTicks
              << ", buds started " << room.budsEver << ", drive-ticks forced "
              << room.budDrivesForced << '\n';
    CHECK(room.auditBadTicks == 0);
    CHECK(room.ledgerBadCellTicks == 0);
    if (blocked) {
      CHECK(ticksWithSacBytes == 0);
      CHECK(room.sacByteTicks == 0);
      CHECK(room.budsEver == 0);
      CHECK(room.budDrivesForced > 0);
      // The genome is untouched: the body's own genes, read back off it, keep the drive.
      const evolab::Genome read = evolab::extractGenome(*body);
      int checked = 0;
      for (const evolab::LocusGenes& c : read.loci) {
        for (const std::size_t s : budSites(c)) {
          for (const evolab::RegisterTemplate& t : c.energyRegister.templates) {
            CHECK(t.drive[s] == evolab::valveLevel(1.0f));
            ++checked;
          }
        }
      }
      CHECK(checked > 0);
    } else {
      // The control: the same genome without the fixture fills a sac (life 4b's mutant).
      CHECK((room.sacByteTicks > 0 || room.budsEver > 0));
    }
  }
  // D130 (5): an evaluation whose fixture leaked is flagged (the search ranks it last); with the
  // fixture on, it is not.
  for (const bool blocked : {true, false}) {
    h::Stage1Params p;
    p.life1Ticks = kTicks;
    p.life2Ticks = kTicks;
    p.roomSeeds = {42};
    p.blockBudding = blocked;
    const h::Stage1Evaluation e = h::evaluateStage1(mutant, p);
    CHECK(e.flagged() == !blocked);
    CHECK((e.sacByteTicks > 0) == !blocked);
  }
}

TEST_CASE("stage1 2: regulation: rent is paid from net income (recirculation cancels), a cell "
          "starving while another holds a surplus fails, debt fails, and a low store is neither "
          "rewarded nor penalised",
          "[part][gate1]") {
  SECTION("unfed ring: bytes going round the ring are gross inflow but no income") {
    std::vector<h::CellTick> t;
    for (std::uint64_t k = 1; k <= 10; ++k) {
      t.push_back(row(k, 1, M, static_cast<std::uint32_t>(30 - k), 0, 10, 10, 1));
      t.push_back(row(k, 4, C, static_cast<std::uint32_t>(1000 - k), 0, 10, 10, 1));
    }
    const h::RegulationScore s = h::rung1Regulation(t, 1, 10);
    for (const std::uint32_t id : {1u, 4u}) {
      const h::CellRegulation& c = cell(s, id);
      CHECK(c.grossInflow == 100);
      CHECK(c.netIncome == 0);
      CHECK(c.rent == 10);
      CHECK(c.debtFree);
      CHECK(c.notStarving);
      CHECK_FALSE(c.paysRent);
      CHECK_FALSE(c.regulated);
      CHECK(c.score == 0.0);
    }
    CHECK_FALSE(s.regulated);
  }
  SECTION("fed: each cell keeps at least its rent; a low store and a large reserve both pass") {
    std::vector<h::CellTick> t;
    for (std::uint64_t k = 1; k <= 10; ++k) {
      t.push_back(row(k, 1, M, 1, 12, 10, 21, 1));  // a low store, never empty
      t.push_back(row(k, 4, C, static_cast<std::uint32_t>(100000 + 10 * k), 0, 21, 10, 1));
    }
    const h::RegulationScore s = h::rung1Regulation(t, 1, 10);
    CHECK(cell(s, 1).netIncome == 10);
    CHECK(cell(s, 4).netIncome == 110);
    CHECK(cell(s, 1).regulated);
    CHECK(cell(s, 4).regulated);
    CHECK(cell(s, 1).score == 1.0);
    CHECK(cell(s, 4).score == 1.0);
    CHECK(s.regulated);
    CHECK(s.score == 1.0);
  }
  SECTION("a cell at an empty store while another holds a surplus fails; the holder does not") {
    std::vector<h::CellTick> t;
    for (std::uint64_t k = 1; k <= 10; ++k) {
      const std::uint32_t store = k <= 3 ? 0 : 5;
      t.push_back(row(k, 1, M, store, 2, 0, 1, 1));
      t.push_back(row(k, 4, C, 1000, 0, 1, 0, 1));
    }
    const h::RegulationScore s = h::rung1Regulation(t, 1, 10);
    const h::CellRegulation& m = cell(s, 1);
    CHECK(m.ticksAtEmpty == 3);
    CHECK(m.ticksStarvedWhileSurplus == 3);
    CHECK(m.paysRent);
    CHECK(m.debtFree);
    CHECK_FALSE(m.notStarving);
    CHECK_FALSE(m.regulated);
    CHECK(std::abs(m.score - 0.7) < 1e-12);
    CHECK(cell(s, 4).regulated);
    CHECK_FALSE(s.regulated);
  }
  SECTION("every cell at an empty store together, paying its rent: nobody holds a surplus") {
    std::vector<h::CellTick> t;
    for (std::uint64_t k = 1; k <= 10; ++k) {
      t.push_back(row(k, 1, M, 0, 3, 0, 2, 1));
      t.push_back(row(k, 4, C, 0, 0, 2, 0, 2));
    }
    const h::RegulationScore s = h::rung1Regulation(t, 1, 10);
    CHECK(cell(s, 1).ticksStarving == 10);
    CHECK(cell(s, 1).ticksStarvedWhileSurplus == 0);
    CHECK(cell(s, 1).regulated);
    CHECK(cell(s, 4).regulated);
  }
  SECTION("debt on one tick fails the cell, and counts as starving") {
    std::vector<h::CellTick> t;
    for (std::uint64_t k = 1; k <= 10; ++k) {
      t.push_back(row(k, 1, M, k == 5 ? 0 : 4, 2, 0, 1, 1, k == 5 ? 2 : 0));
      t.push_back(row(k, 4, C, 1000, 0, 1, 0, 1));
    }
    const h::RegulationScore s = h::rung1Regulation(t, 1, 10);
    const h::CellRegulation& m = cell(s, 1);
    CHECK(m.ticksInDebt == 1);
    CHECK(m.maxDebt == 2);
    CHECK_FALSE(m.debtFree);
    CHECK(m.ticksStarvedWhileSurplus == 1);
    CHECK_FALSE(m.regulated);
    CHECK(std::abs(m.score - 0.9 * 0.9) < 1e-12);
  }
  SECTION("a cell dead for part of the run fails, and only its live window ticks count") {
    std::vector<h::CellTick> t;
    for (std::uint64_t k = 1; k <= 10; ++k) {
      h::CellTick r = row(k, 1, M, 4, 2, 0, 1, 1);
      r.alive = k <= 5;
      t.push_back(r);
      t.push_back(row(k, 4, C, 1000, 0, 1, 0, 1));
    }
    const h::RegulationScore s = h::rung1Regulation(t, 1, 10);
    CHECK(cell(s, 1).windowTicks == 5);
    CHECK_FALSE(cell(s, 1).aliveWholeRun);
    CHECK(std::abs(cell(s, 1).score - 0.5) < 1e-12);
    CHECK_FALSE(s.allAlive);
  }
}

TEST_CASE("stage1 3: the life-2 window is the second half of the run rounded down to whole feeding "
          "periods, and the default schedule feeds the first half of each day",
          "[part][gate1]") {
  const h::FoodSchedule day = h::defaultIntermittentSchedule();
  CHECK(day.onTicks + day.offTicks == static_cast<int>(evolab::kTicksPerDay));
  CHECK(day.onTicks == static_cast<int>(evolab::kTicksPerDay / 2));
  CHECK(day.foodOn(1));
  CHECK(day.foodOn(evolab::kTicksPerDay / 2 - 1));
  CHECK_FALSE(day.foodOn(evolab::kTicksPerDay / 2));
  CHECK_FALSE(day.foodOn(evolab::kTicksPerDay - 1));
  CHECK(day.foodOn(evolab::kTicksPerDay));
  const std::uint64_t period = evolab::kTicksPerDay;
  const h::TickWindow w4 = h::life2Window(4 * period, 4 * period, day);
  CHECK(w4.last - w4.first + 1 == 2 * period);
  const h::TickWindow w3 = h::life2Window(3 * period, 3 * period, day);
  CHECK(w3.last - w3.first + 1 == period);  // 1.5 days rounds down to 1
  int fed = 0;
  for (std::uint64_t t = w4.first; t <= w4.last; ++t) {
    fed += day.foodOn(t) ? 1 : 0;
  }
  CHECK(fed == 2 * day.onTicks);
  // Always fed: the life-1 window.
  const h::TickWindow w1 = h::life2Window(5400, 5400, h::FoodSchedule{});
  CHECK(w1.first == 2701);
  CHECK(w1.last == 5400);
}

TEST_CASE("stage1 4: the gene catalog walks every value of the gen-0 genome once, its setters reach "
          "the genome, and the committed gene list (data/search/stage1-genes.json) lists exactly "
          "the gen-0 catalog with its seeds",
          "[part][gate1]") {
  const evolab::Genome gen0 = loadGen0();
  evolab::Genome g = gen0;
  const std::vector<h::GeneEntry> genes = h::catalogGenes(g);
  std::set<std::string> paths;
  std::set<const float*> pointers;
  int floats = 0, searchable = 0;
  const std::string before = evolab::genomeToJson(g);
  for (const h::GeneEntry& e : genes) {
    CHECK(paths.insert(e.path).second);
    CHECK_FALSE(e.reason.empty());
    if (e.kind == h::GeneKind::Float && e.level != nullptr) {
      // A valve level (D116): searched on 0..63, applied rounded.
      CHECK(e.lo <= static_cast<float>(*e.level));
      CHECK(static_cast<float>(*e.level) <= e.hi);
      ++floats;
      if (e.searchable) {
        ++searchable;
      }
      continue;
    }
    if (e.kind == h::GeneKind::Float) {
      REQUIRE(e.value != nullptr);
      CHECK(pointers.insert(e.value).second);
      CHECK(e.lo <= *e.value);
      CHECK(*e.value <= e.hi);
      ++floats;
      // Every catalogued float is a value of the genome (the file changes when it does).
      const float old = *e.value;
      *e.value = evolab::geneDecimal(old + 1.0f);  // held (D121), so it can be written
      CHECK(evolab::genomeToJson(g) != before);
      *e.value = old;
    }
    searchable += e.searchable ? 1 : 0;
    if (e.searchable) {
      CHECK(e.kind == h::GeneKind::Float);
      CHECK(e.lo < e.hi);
    }
  }
  CHECK(evolab::genomeToJson(g) == before);
  // D130 (4): the emission-pattern genes are searched on their copy guard, the field bytes 1..255.
  int emissionGenes = 0;
  for (const h::GeneEntry& e : genes) {
    if (e.path.find(".emission[") != std::string::npos) {
      emissionGenes += e.searchable ? 1 : 0;
      CHECK(e.lo == 1.0f);
      CHECK(e.hi == 255.0f);
    }
  }
  CHECK(emissionGenes > 0);
  std::cout << "[stage1 4] catalog: " << genes.size() << " entries, " << floats << " floats, "
            << searchable << " searchable\n";
  CHECK(searchable > 0);

  h::SearchSpace space;
  std::string error;
  const bool ok = h::loadSearchSpace(
      std::string(EVOLAB_SOURCE_DIR) + "/data/search/stage1-genes.json", gen0, space, &error);
  INFO(error);
  REQUIRE(ok);
  CHECK(space.listedGenes == static_cast<int>(genes.size()));
  CHECK(space.missingFromFile.empty());
  CHECK(space.seedMismatches == 0);
  int emissionSearched = 0;
  for (const h::SearchGene& sg : space.genes) {
    if (sg.path.find(".emission[") != std::string::npos) {
      ++emissionSearched;
      CHECK(sg.lo == 1.0f);
      CHECK(sg.hi == 255.0f);
    }
  }
  CHECK(emissionSearched == emissionGenes);
  // Set and read back through the space.
  std::vector<float> values = h::readGenes(gen0, space);
  REQUIRE(values.size() == space.genes.size());
  for (std::size_t i = 0; i < values.size(); ++i) {
    CHECK(values[i] == space.genes[i].seed);
    values[i] = 0.5f * (space.genes[i].lo + space.genes[i].hi);
  }
  evolab::Genome moved;
  REQUIRE(h::applyGenes(gen0, space, values, moved, &error));
  // As applied: a real gene held to 6 decimals (D121), a valve level rounded to its level (D116).
  const std::vector<float> applied = h::readGenes(moved, space);
  REQUIRE(applied.size() == values.size());
  for (std::size_t i = 0; i < values.size(); ++i) {
    CHECK((applied[i] == evolab::geneDecimal(values[i]) ||
           std::abs(applied[i] - values[i]) <= 0.5f));
  }
  // Only the searchable genes moved: the same structure, and a round trip through the file.
  CHECK(moved.loci.size() == gen0.loci.size());
  CHECK(moved.axons.size() == gen0.axons.size());
  evolab::Genome back;
  REQUIRE(evolab::genomeFromJson(evolab::genomeToJson(moved), back, &error));
  CHECK(h::readGenes(back, space) == applied);
}

TEST_CASE("stage1 5: NSGA-II: fronts, crowding, selection and operators within bounds, "
          "reproducible from the seed",
          "[part][gate1]") {
  namespace n = h::nsga2;
  // Maximised: (1,1) dominates everything; (0.9,0.1) and (0.1,0.9) form front 2; (0,0) the last.
  const std::vector<std::vector<double>> f = {{0.1, 0.9}, {1, 1}, {0, 0}, {0.9, 0.1}, {0.5, 0.5}};
  const auto fronts = n::nonDominatedSort(f);
  REQUIRE(fronts.size() == 3);
  CHECK(fronts[0] == std::vector<std::size_t>{1});
  CHECK(fronts[1] == std::vector<std::size_t>{0, 3, 4});
  CHECK(fronts[2] == std::vector<std::size_t>{2});
  const std::vector<double> d = n::crowdingDistances(f, fronts[1]);
  CHECK(std::isinf(d[0]));
  CHECK(std::isinf(d[1]));
  CHECK(std::abs(d[2] - 2.0) < 1e-12);
  CHECK(n::dominates({1, 1}, {1, 0}));
  CHECK_FALSE(n::dominates({1, 0}, {0, 1}));
  CHECK_FALSE(n::dominates({1, 1}, {1, 1}));

  std::vector<n::Individual> pool;
  for (std::size_t i = 0; i < f.size(); ++i) {
    n::Individual x;
    x.id = i + 1;
    x.genes = {0.0f, 0.5f};
    x.objectives = f[i];
    pool.push_back(x);
  }
  const auto kept = n::selectSurvivors(pool, 3);
  REQUIRE(kept.size() == 3);
  CHECK(kept[0].id == 2);
  std::set<std::uint64_t> ids;
  for (const auto& x : kept) {
    ids.insert(x.id);
  }
  CHECK(ids.count(3) == 0);

  // D130 (5): flagged individuals rank after every unflagged one, whatever their objectives; the
  // unflagged ranks are what they would be without them.
  {
    std::vector<n::Individual> flaggedPool = pool;
    flaggedPool[1].flagged = true;  // (1, 1): the best objectives
    n::rankAndCrowd(flaggedPool);
    int lastUnflagged = 0;
    for (const auto& x : flaggedPool) {
      if (!x.flagged) {
        lastUnflagged = std::max(lastUnflagged, x.rank);
      }
    }
    CHECK(flaggedPool[1].rank > lastUnflagged);
    CHECK(flaggedPool[0].rank == 0);  // (0.1, 0.9) is now on the first front
    const auto survivors = n::selectSurvivors(flaggedPool, 3);
    for (const auto& x : survivors) {
      CHECK(x.id != 2);
    }
  }

  n::Bounds b{{-1.0f, 0.0f}, {1.0f, 63.0f}};
  const auto make = [&](std::uint64_t seed) {
    n::Rng rng(seed);
    std::uint64_t next = 100;
    return n::makeOffspring(kept, b, n::Params{}, 50, 1, next, rng);
  };
  const auto kids = make(7);
  CHECK(kids.size() == 50);
  for (const auto& k : kids) {
    CHECK(k.genes[0] >= -1.0f);
    CHECK(k.genes[0] <= 1.0f);
    CHECK(k.genes[1] >= 0.0f);
    CHECK(k.genes[1] <= 63.0f);
    CHECK(k.parentA != 0);
    CHECK(k.born == 1);
  }
  const auto again = make(7);
  for (std::size_t i = 0; i < kids.size(); ++i) {
    CHECK(kids[i].genes == again[i].genes);
  }
  n::Rng rng(3);
  std::uint64_t next = 1;
  const auto first = n::firstPopulation({0.25f, 10.0f}, b, n::Params{}, 6, next, rng);
  REQUIRE(first.size() == 6);
  CHECK(first[0].genes == std::vector<float>{0.25f, 10.0f});
  int moved = 0;
  for (std::size_t i = 1; i < first.size(); ++i) {
    moved += first[i].genes != first[0].genes ? 1 : 0;
  }
  CHECK(moved == 5);
  CHECK(n::generationSeed(1, 0) != n::generationSeed(1, 1));
}

TEST_CASE("stage1 6: stage-1 evaluations are deterministic and give the same scores on one thread "
          "and on two; every room is its own world, and each objective is the worst over them",
          "[part][gate1]") {
  const evolab::Genome gen0 = loadGen0();
  h::Stage1Params p;
  p.life1Ticks = 120;
  p.life2Ticks = 160;
  p.life2Schedule.onTicks = 40;
  p.life2Schedule.offTicks = 40;
  p.roomSeeds = {42, 43};
  std::vector<evolab::Genome> genomes(4, gen0);
  for (std::size_t i = 1; i < genomes.size(); ++i) {
    genomes[i].organism.hubStoreCapFactor *= 1.0f + 0.1f * static_cast<float>(i);
    genomes[i].loci.front().activationBias *= 0.5f;
  }
  const auto one = h::evaluateBatch(genomes, p, 1);
  const auto two = h::evaluateBatch(genomes, p, 2);
  REQUIRE(one.size() == genomes.size());
  REQUIRE(two.size() == genomes.size());
  for (std::size_t i = 0; i < genomes.size(); ++i) {
    CHECK(one[i].life1 == two[i].life1);
    CHECK(one[i].life2 == two[i].life2);
    CHECK(one[i].ticks == p.roomSeeds.size() * (p.life1Ticks + p.life2Ticks));
    CHECK(one[i].auditBadTicks == 0);
    CHECK(one[i].ledgerBadCellTicks == 0);
    CHECK(one[i].sacByteTicks == 0);
    CHECK_FALSE(one[i].flagged());
    REQUIRE(one[i].rooms.size() == p.roomSeeds.size());
    double worst1 = 1.0, worst2 = 1.0;
    for (std::size_t k = 0; k < one[i].rooms.size(); ++k) {
      const h::Stage1Room& a = one[i].rooms[k];
      const h::Stage1Room& b = two[i].rooms[k];
      CHECK(a.roomSeed == p.roomSeeds[k]);
      CHECK(a.life1.score == b.life1.score);
      CHECK(a.life2.score == b.life2.score);
      worst1 = std::min(worst1, a.life1.score);
      worst2 = std::min(worst2, a.life2.score);
      REQUIRE(a.life1.cells.size() == b.life1.cells.size());
      for (std::size_t c = 0; c < a.life1.cells.size(); ++c) {
        CHECK(a.life1.cells[c].netIncome == b.life1.cells[c].netIncome);
        CHECK(a.life1.cells[c].rent == b.life1.cells[c].rent);
        CHECK(a.life2.cells[c].ticksStarvedWhileSurplus ==
              b.life2.cells[c].ticksStarvedWhileSurplus);
      }
    }
    // The objectives are the worst rooms' scores.
    CHECK(one[i].life1 == worst1);
    CHECK(one[i].life2 == worst2);
    CHECK(one[i].rooms[one[i].life1WorstRoom].life1.score == worst1);
    CHECK(one[i].rooms[one[i].life2WorstRoom].life2.score == worst2);
  }
  // Each room is its own draw (D130 (1)): the world's randomness, the field's and the spawn's are
  // the room seed (on the same terrain), so the same genome lives a different run in rooms 42 and
  // 43 (QA 2026-11-29: with
  // only the spawn seed changed, gen-0 scored the same at 42, 44 and 45).
  h::LifeConfig c42;
  c42.horizonTicks = 60;
  c42.roomSeed = 42;
  h::LifeConfig c43 = c42;
  c43.roomSeed = 43;
  const h::LifeRun r42 = h::runLife(gen0, c42);
  const h::LifeRun r43 = h::runLife(gen0, c43);
  const h::LifeRun again = h::runLife(gen0, c42);
  {
    // The same tank (terrain 42, the same site), different luck: the world's random streams.
    h::CleanRoom a(42);
    h::CleanRoom b(43);
    CHECK(a.world.seed() == 42);
    CHECK(b.world.seed() == 42);
    CHECK(a.world.random().worldSeed() == 42);
    CHECK(b.world.random().worldSeed() == 43);
    CHECK(a.siteX == b.siteX);
    CHECK(a.siteZ == b.siteZ);
    CHECK(a.world.random().tickSeed() != b.world.random().tickSeed());
  }
  REQUIRE(r42.cells.ticks().size() == again.cells.ticks().size());
  bool same = true;
  bool differs = r42.cells.ticks().size() != r43.cells.ticks().size();
  for (std::size_t k = 0; k < r42.cells.ticks().size(); ++k) {
    const h::CellTick& x = r42.cells.ticks()[k];
    const h::CellTick& y = again.cells.ticks()[k];
    same = same && x.store == y.store && x.x == y.x && x.z == y.z;
    if (k < r43.cells.ticks().size()) {
      const h::CellTick& z = r43.cells.ticks()[k];
      differs = differs || x.store != z.store || x.x != z.x || x.z != z.z;
    }
  }
  CHECK(same);
  CHECK(differs);
  // D135: the default is 3 rooms, 42 and two drawn from the search's seed (stage1 9).
  CHECK(h::Stage1Params{}.roomCount == 3);
  CHECK(h::Stage1Params{}.roomSeeds.empty());
  CHECK(h::Stage1Params{}.roomsFor(1) == h::drawRoomSeeds(3, 1));
}

TEST_CASE("stage1 7: the search writes every individual, the front and its genomes per generation, "
          "and a search resumed from a generation's files ends where an uninterrupted one does",
          "[part][gate1]") {
  const evolab::Genome gen0 = loadGen0();
  h::SearchSpace space;
  std::string error;
  REQUIRE(h::loadSearchSpace(std::string(EVOLAB_SOURCE_DIR) + "/data/search/stage1-genes.json",
                             gen0, space, &error));
  h::SearchOptions o;
  o.population = 4;
  o.generations = 2;
  o.threads = 2;
  o.seed = 5;
  o.stage1.life1Ticks = 40;
  o.stage1.life2Ticks = 40;
  o.stage1.life2Schedule.onTicks = 10;
  o.stage1.life2Schedule.offTicks = 10;
  const fs::path root = fs::path("stage1_search_test");
  fs::remove_all(root);
  o.outDir = (root / "whole").string();
  REQUIRE(h::runSeedSearch(gen0, space, o, &error));
  h::SearchOptions part = o;
  part.outDir = (root / "part").string();
  part.generations = 1;
  REQUIRE(h::runSeedSearch(gen0, space, part, &error));
  h::SearchOptions resumed = part;
  resumed.generations = 2;
  resumed.resumeDir = (root / "part" / "gen-0001").string();
  INFO(error);
  REQUIRE(h::runSeedSearch(gen0, space, resumed, &error));

  for (const char* g : {"gen-0000", "gen-0001", "gen-0002"}) {
    const fs::path dir = root / "whole" / g;
    REQUIRE(fs::exists(dir / "evaluated.csv"));
    REQUIRE(fs::exists(dir / "population.csv"));
    REQUIRE(fs::exists(dir / "front.csv"));
    std::istringstream rows(readText(dir / "evaluated.csv"));
    std::string line;
    int lines = 0;
    while (std::getline(rows, line)) {
      ++lines;
    }
    CHECK(lines == 1 + o.population);
    int genomesSaved = 0;
    for (const auto& entry : fs::directory_iterator(dir / "front")) {
      evolab::Genome back;
      CHECK(evolab::loadGenomeFile(entry.path().string(), back, &error));
      ++genomesSaved;
    }
    CHECK(genomesSaved > 0);
  }
  const std::string header = readText(root / "whole" / "gen-0000" / "population.csv");
  CHECK(header.find(space.genes.front().path) != std::string::npos);
  CHECK(header.find("l2_1M_starved_ticks") != std::string::npos);
  CHECK(header.find("s42_l2_1M_rent_share") != std::string::npos);
  CHECK(header.find(",flagged,") != std::string::npos);
  // Resumed = uninterrupted (wall time aside).
  for (const char* file : {"evaluated.csv", "population.csv", "front.csv"}) {
    CHECK(withoutLastColumn(readText(root / "whole" / "gen-0002" / file)) ==
          withoutLastColumn(readText(root / "part" / "gen-0002" / file)));
  }
  // The settings are recorded, and a resume whose flags differ is refused (D130 (5); QA
  // 2026-11-29 M-3), each setting in turn.
  const std::string state = readText(root / "part" / "gen-0001" / "state.txt");
  // D135: the rooms the search drew from its seed (42 first) are recorded and name the columns.
  const std::vector<std::uint64_t> drawn = h::drawRoomSeeds(3, o.seed);
  REQUIRE(drawn.size() == 3);
  CHECK(state.find("room_seeds 42," + std::to_string(drawn[1]) + "," + std::to_string(drawn[2]) +
                   "\n") != std::string::npos);
  CHECK(header.find("s" + std::to_string(drawn[1]) + "_l2_1M_rent_share") != std::string::npos);
  CHECK(header.find("s" + std::to_string(drawn[2]) + "_life1,") != std::string::npos);
  CHECK(state.find("ticks1 40") != std::string::npos);
  CHECK(state.find("feed_off 10") != std::string::npos);
  CHECK(state.find("genes " + std::to_string(space.genes.size()) + " ") != std::string::npos);
  CHECK(state.find("entropy_rate 0.0299999993\n") != std::string::npos);  // D138, the default
  std::vector<h::SearchOptions> changed;
  for (int k = 0; k < 8; ++k) {
    h::SearchOptions x = resumed;
    x.outDir = (root / ("refused" + std::to_string(k))).string();
    switch (k) {
      case 0: x.stage1.roomSeeds = {42, 43, 44}; break;  // given, not the drawn rooms
      case 1: x.population = 6; break;
      case 2: x.seed = 99; break;
      case 3: x.stage1.life1Ticks = 30; break;
      case 4: x.stage1.life2Ticks = 30; break;
      case 5: x.stage1.life2Schedule.offTicks = 20; break;
      case 6: x.nsga.etaMutation = 5.0; break;
      case 7: x.stage1.entropyRate = 0.06f; break;  // another world (D138)
    }
    std::string why;
    CHECK_FALSE(h::runSeedSearch(gen0, space, x, &why));
    INFO(why);
    CHECK(why.find("resume refused") != std::string::npos);
    CHECK_FALSE(fs::exists(x.outDir));
  }
  {
    // A different gene list (one gene's range narrowed).
    h::SearchSpace narrower = space;
    narrower.genes.front().hi = narrower.genes.front().lo + 0.5f * (narrower.genes.front().hi -
                                                                    narrower.genes.front().lo);
    std::string why;
    CHECK_FALSE(h::runSeedSearch(gen0, narrower, resumed, &why));
    CHECK(why.find("genes") != std::string::npos);
  }
  {
    // D141: the world's supply is recorded (the clean room has no sunfall, so it changes no run)
    // and a resume with another supply is refused.
    char seedText[40];
    std::snprintf(seedText, sizeof seedText, "%.17g",
                  static_cast<double>(evolab::kSunfallSupplySeed));
    CHECK(state.find(std::string("supply ") + seedText + "\n") != std::string::npos);
    h::SearchOptions x = resumed;
    x.outDir = (root / "refused-supply").string();
    x.stage1.supply = 2.0f * evolab::kSunfallSupplySeed;
    std::string why;
    CHECK_FALSE(h::runSeedSearch(gen0, space, x, &why));
    INFO(why);
    CHECK(why.find("resume refused") != std::string::npos);
    CHECK(why.find("supply") != std::string::npos);
    CHECK_FALSE(fs::exists(x.outDir));
  }
  {
    // A state written before D138, with no entropy_rate line, is refused like any setting not
    // recorded (as the supply, D141; fx 2026-11-30: was taken as the default rate).
    const fs::path old = root / "pre-d138" / "gen-0001";
    fs::create_directories(old);
    for (const char* file : {"evaluated.csv", "population.csv", "front.csv"}) {
      fs::copy_file(root / "part" / "gen-0001" / file, old / file);
    }
    std::istringstream lines(state);
    std::ofstream stripped(old / "state.txt", std::ios::trunc);
    std::string line;
    while (std::getline(lines, line)) {
      if (line.rfind("entropy_rate ", 0) != 0) {
        stripped << line << '\n';
      }
    }
    stripped.close();
    h::SearchOptions x = resumed;
    x.resumeDir = old.string();
    x.outDir = (root / "refused-pre-d138").string();
    std::string why;
    CHECK_FALSE(h::runSeedSearch(gen0, space, x, &why));
    INFO(why);
    CHECK(why.find("resume refused") != std::string::npos);
    CHECK(why.find("entropy_rate: not recorded") != std::string::npos);
    CHECK_FALSE(fs::exists(x.outDir));
  }
  // A fresh search into a directory that holds an earlier run is refused.
  {
    std::string why;
    CHECK_FALSE(h::runSeedSearch(gen0, space, o, &why));
    CHECK(why.find("earlier run") != std::string::npos);
  }
  // A resume into a directory that holds a later generation than the one resumed (here the part
  // run's own gen-0002) is refused (QA 2026-11-29 minor 12; fx 2026-11-30).
  {
    std::string why;
    CHECK_FALSE(h::runSeedSearch(gen0, space, resumed, &why));
    INFO(why);
    CHECK(why.find("later generation") != std::string::npos);
  }
  fs::remove_all(root);
}

namespace {

// QA 2026-11-29 M-1's bodies: M, A, P, C, each eating 6 and paying rent 6 every tick; P empty on a
// quarter of the ticks. `cStore(k)`, `otherStore`: the stores of C and of M and A at tick k; `cEats`
// what C eats a tick.
std::vector<h::CellTick> qaBody(std::uint64_t ticks, std::uint32_t (*cStore)(std::uint64_t),
                                std::uint32_t otherStore, std::uint64_t cEats = 6) {
  std::vector<h::CellTick> t;
  for (std::uint64_t k = 1; k <= ticks; ++k) {
    t.push_back(row(k, 1, M, otherStore, 6, 0, 0, 6));
    t.push_back(row(k, 2, A, otherStore, 6, 0, 0, 6));
    t.push_back(row(k, 3, P, k % 4 == 0 ? 0 : otherStore, 6, 0, 0, 6));
    t.push_back(row(k, 4, C, cStore(k), cEats, 0, 0, 6));
  }
  return t;
}

}  // namespace

TEST_CASE("stage1 8: D130: the rent share is graded (a cell whose reserve drains slower scores "
          "higher, no cliff at a net loss) and a larger reserve never scores lower (QA "
          "2026-11-29 M-1's bodies)",
          "[part][gate1]") {
  SECTION("QA M-1: a computer holding 200,000 and every cell nearly empty score the same") {
    const auto rich = h::rung1Regulation(
        qaBody(1000, [](std::uint64_t) -> std::uint32_t { return 200000; }, 10), 1, 1000);
    const auto poor = h::rung1Regulation(
        qaBody(1000, [](std::uint64_t) -> std::uint32_t { return 5; }, 5), 1, 1000);
    std::cout << "[stage1 8] QA M-1 bodies: C holds 200,000 " << rich.score
              << ", every cell holds 5 " << poor.score << '\n';
    CHECK(cell(rich, 3).ticksStarvedWhileSurplus == 250);
    CHECK(cell(poor, 3).ticksStarvedWhileSurplus == 250);  // a store of 5 is a surplus too
    CHECK(rich.score == poor.score);
    CHECK(std::abs(rich.score - 0.9375) < 1e-12);
    CHECK(cell(rich, 4).score == 1.0);
    CHECK(cell(poor, 4).score == 1.0);
  }
  SECTION("a larger reserve never scores lower: every store that is not empty scaled by 1,000, "
          "the same flows, the same score, cell for cell") {
    std::vector<h::CellTick> t;
    for (std::uint64_t k = 1; k <= 40; ++k) {
      t.push_back(row(k, 1, M, k % 5 == 0 ? 0 : 3, 4, 1, 3, 2));
      t.push_back(row(k, 2, A, k % 7 == 0 ? 0 : 1, 0, 3, 0, 2, k % 14 == 0 ? 1 : 0));
      t.push_back(row(k, 3, P, k % 3 == 0 ? 0 : 2, 0, 1, 1, 1));
      t.push_back(row(k, 4, C, 100 + static_cast<std::uint32_t>(k), 0, 3, 4, 1));
    }
    std::vector<h::CellTick> larger = t;
    for (h::CellTick& r : larger) {
      r.store *= 1000;
    }
    const auto a = h::rung1Regulation(t, 1, 40);
    const auto b = h::rung1Regulation(larger, 1, 40);
    CHECK(a.score == b.score);
    for (const h::CellRegulation& c : a.cells) {
      CHECK(cell(b, c.cellId).score == c.score);
      CHECK(cell(b, c.cellId).ticksStarvedWhileSurplus == c.ticksStarvedWhileSurplus);
    }
  }
  SECTION("the rent share: 1 when income covers rent, I / (O + rent) otherwise; a computer on a "
          "net loss is graded by how fast its reserve drains, never 0 while it takes anything "
          "in") {
    // C receives 30 on the first half of the window and sends `out` a tick on every tick (it
    // funds the others): net income 30 * 50 - out * 100 over 100 ticks, rent 100.
    double last = 2.0;
    for (const std::uint64_t out : {14u, 15u, 20u, 25u, 40u}) {
      std::vector<h::CellTick> t;
      for (std::uint64_t k = 1; k <= 100; ++k) {
        t.push_back(row(k, 1, M, 50, 0, out, 0, 1));
        t.push_back(row(k, 4, C, 100000, 0, k <= 50 ? 30 : 0, out, 1));
      }
      const auto s = h::rung1Regulation(t, 1, 100);
      const h::CellRegulation& c = cell(s, 4);
      const std::uint64_t netPerFedTick = 30 > out ? 30 - out : 0;
      CHECK(c.inflow == 50 * netPerFedTick);
      CHECK(c.netIncome == static_cast<std::int64_t>(c.inflow) -
                               static_cast<std::int64_t>(c.outflow));
      CHECK(c.netIncome == 1500 - static_cast<std::int64_t>(100 * out));
      const double expected =
          std::min(1.0, static_cast<double>(c.inflow) / static_cast<double>(c.outflow + c.rent));
      CHECK(std::abs(c.rentShare - expected) < 1e-12);
      CHECK(c.score == c.rentShare);  // alive, no debt, never starved
      CHECK(c.paysRent == (c.rentShare == 1.0));
      std::cout << "[stage1 8] C sends " << out << " a tick: net income " << c.netIncome
                << ", rent " << c.rent << ", I " << c.inflow << ", O " << c.outflow
                << ", rent share " << c.rentShare << '\n';
      CHECK(c.rentShare < last);  // a faster drain scores lower
      if (out < 30) {
        CHECK(c.rentShare > 0.0);  // a net loss is graded, not a cliff
      }
      last = c.rentShare;
    }
  }
  SECTION("the rent share is 1 exactly when the cell pays its rent, and rises continuously to it") {
    double previous = -1.0;
    for (std::uint64_t eats = 0; eats <= 4; ++eats) {
      std::vector<h::CellTick> t;
      for (std::uint64_t k = 1; k <= 10; ++k) {
        t.push_back(row(k, 1, M, 10, eats, 0, 0, 2));
      }
      const auto s = h::rung1Regulation(t, 1, 10);
      const h::CellRegulation& c = cell(s, 1);
      CHECK(std::abs(c.rentShare - std::min(1.0, static_cast<double>(eats) / 2.0)) < 1e-12);
      CHECK(c.paysRent == (eats >= 2));
      CHECK(c.rentShare >= previous);
      previous = c.rentShare;
    }
  }
}

TEST_CASE("stage1 9: D135: room 42 is always evaluated and the other rooms are drawn from 1..128 "
          "by the search's seed, never 42 and never repeated, the same for the same seed; given "
          "rooms are used as given; an evaluation without rooms is refused",
          "[part][gate1]") {
  std::set<std::uint64_t> seen;
  int differ = 0;
  for (std::uint64_t searchSeed = 1; searchSeed <= 200; ++searchSeed) {
    INFO("search seed " << searchSeed);
    const std::vector<std::uint64_t> rooms = h::drawRoomSeeds(3, searchSeed);
    REQUIRE(rooms.size() == 3);
    CHECK(rooms[0] == h::kBaseRoomSeed);
    CHECK(rooms[0] == 42);
    const std::set<std::uint64_t> distinct(rooms.begin(), rooms.end());
    CHECK(distinct.size() == rooms.size());
    for (std::size_t k = 1; k < rooms.size(); ++k) {
      CHECK(rooms[k] >= 1);
      CHECK(rooms[k] <= h::kDrawnRoomSeedMax);
      CHECK(rooms[k] != 42);
      seen.insert(rooms[k]);
    }
    // The same seed draws the same rooms; a count draws a prefix of a larger count's rooms.
    CHECK(h::drawRoomSeeds(3, searchSeed) == rooms);
    const std::vector<std::uint64_t> five = h::drawRoomSeeds(5, searchSeed);
    CHECK(std::vector<std::uint64_t>(five.begin(), five.begin() + 3) == rooms);
    differ += h::drawRoomSeeds(3, searchSeed + 1) != rooms ? 1 : 0;
  }
  // The draws spread over the range (400 draws of 127 candidates) and differ between seeds.
  CHECK(seen.size() > 100);
  CHECK(differ >= 190);
  // One room is the base room alone; every candidate at most (42 and the other 127).
  CHECK(h::drawRoomSeeds(1, 7) == std::vector<std::uint64_t>{42});
  CHECK(h::drawRoomSeeds(0, 7) == std::vector<std::uint64_t>{42});
  const std::vector<std::uint64_t> all = h::drawRoomSeeds(500, 7);
  CHECK(all.size() == h::kDrawnRoomSeedMax);
  CHECK(std::set<std::uint64_t>(all.begin(), all.end()).size() == h::kDrawnRoomSeedMax);
  // Given rooms are used as given, in their order.
  h::Stage1Params p;
  p.roomSeeds = {43, 44};
  CHECK(p.roomsFor(1) == std::vector<std::uint64_t>{43, 44});
  CHECK(p.roomsFor(99) == std::vector<std::uint64_t>{43, 44});
  h::Stage1Params drawn;
  drawn.roomCount = 4;
  CHECK(drawn.roomsFor(11) == h::drawRoomSeeds(4, 11));
  // An evaluation needs its rooms resolved.
  const evolab::Genome gen0 = loadGen0();
  h::Stage1Params none;
  none.life1Ticks = 10;
  none.life2Ticks = 10;
  CHECK_THROWS(h::evaluateStage1(gen0, none));
  CHECK_THROWS(h::evaluateBatch({gen0}, none, 1));
}
