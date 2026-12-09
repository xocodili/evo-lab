// Stage 1 of the seed search (D106): the tools under the life tests and evo-lab-search.
//   stage1 1  the bud-off fixture: no sac ever fills, and the genome is untouched
//   stage1 2  the regulation rule (QA M-4, D137): net income, starving while another holds a
//             surplus, the store's trend; debt within grace is not a criterion; no reward or
//             penalty for a low store
//   stage1 8  D130 (2), (3): the rent share is graded (a slower drain scores higher, never a
//             cliff), and a larger reserve never scores lower (QA 2026-11-29 M-1's bodies)
//   stage1 10 D137: the trend term (least squares of store - debt, projected to the death
//             threshold of D134) and the death threshold the recorder reads off the physics
//   stage1 3  the life-2 window covers whole feeding periods
//   stage1 4  the gene catalog walks every genome value and the committed gene list matches it
//   stage1 5  NSGA-II: sorting, crowding, selection, operators within bounds, determinism; a
//             flagged individual (D130 (5)) ranks after every unflagged one
//   stage1 6  evaluations are deterministic and the same on any number of threads; each room is
//             its own world (D130 (1)), every room runs at both rates (D152) and each objective
//             is the worst over rooms x rates
//   stage1 7  the search writes its files and a resumed search continues as an uninterrupted one;
//             a resume with other settings and a fresh search into an old run are refused

#include "engine/core/random/Random.hpp"
#include "harness/CleanRoom.hpp"
#include "harness/GeneCatalog.hpp"
#include "harness/LifeObjectives.hpp"
#include "harness/Nsga2.hpp"
#include "harness/SeedSearch.hpp"
#include "harness/Stage1.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"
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
#include <map>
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

// D137's trend, computed here from the series independently of rung1Regulation: the
// least-squares line of (store - debt) on the tick over the window ticks it was alive, its slope,
// its value at the window's last tick, the ticks until it reaches -deathDebt and the term.
struct Trend {
  double slope = 0.0;
  double fitEnd = 0.0;
  double ticksToDeath = 0.0;
  double term = 0.0;
};
Trend expectedTrend(const std::vector<h::CellTick>& ticks, std::uint32_t id, std::uint64_t first,
                    std::uint64_t last) {
  double n = 0, st = 0, ss = 0, stt = 0, sts = 0, death = 0;
  for (const h::CellTick& r : ticks) {
    if (r.cellId != id || !r.alive || r.tick < first || r.tick > last) {
      continue;
    }
    const double t = static_cast<double>(r.tick - first);
    const double v = static_cast<double>(r.store) - static_cast<double>(r.debt);
    n += 1;
    st += t;
    ss += v;
    stt += t * t;
    sts += t * v;
    death = r.deathDebt;
  }
  Trend out;
  const double denom = n * stt - st * st;
  out.slope = denom > 0 ? (n * sts - st * ss) / denom : 0.0;
  out.fitEnd = (ss - out.slope * st) / n + out.slope * static_cast<double>(last - first);
  const double w = static_cast<double>(last - first + 1);
  if (out.slope >= 0) {
    out.ticksToDeath = std::numeric_limits<double>::infinity();
    out.term = 1.0;
  } else {
    out.ticksToDeath = std::max(0.0, (out.fitEnd + death) / -out.slope);
    out.term = out.ticksToDeath / (out.ticksToDeath + w);
  }
  return out;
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
          "starving while another holds a surplus fails, a declining store fails, debt within "
          "grace is not a criterion, and a low store is neither rewarded nor penalised",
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
      CHECK(c.debtFree);  // a diagnostic (D137)
      CHECK(c.notStarving);
      CHECK_FALSE(c.paysRent);  // a diagnostic (D137)
      // The store falls one a tick: D137's trend, projected to the threshold (here 0).
      const Trend e = expectedTrend(t, id, 1, 10);
      CHECK(std::abs(c.slope - -1.0) < 1e-12);
      CHECK(std::abs(c.slope - e.slope) < 1e-12);
      CHECK(std::abs(c.fitEnd - e.fitEnd) < 1e-9);
      CHECK(std::abs(c.ticksToDeath - e.ticksToDeath) < 1e-9);
      CHECK(std::abs(c.trendTerm - e.term) < 1e-12);
      CHECK_FALSE(c.notDeclining);
      CHECK_FALSE(c.regulated);
      CHECK(c.rentShare == 0.0);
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
    CHECK(m.notDeclining);  // its store rises from empty: the trend term is 1
    CHECK(m.trendTerm == 1.0);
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
  SECTION("debt on one tick counts as starving (it fails while another holds a surplus) but is "
          "not itself a criterion: debt within grace is inside the viable range (D137)") {
    std::vector<h::CellTick> t;
    for (std::uint64_t k = 1; k <= 10; ++k) {
      t.push_back(row(k, 1, M, k == 5 ? 0 : 4, 2, 0, 1, 1, k == 5 ? 2 : 0));
      t.push_back(row(k, 4, C, 1000, 0, 1, 0, 1));
    }
    const h::RegulationScore s = h::rung1Regulation(t, 1, 10);
    const h::CellRegulation& m = cell(s, 1);
    CHECK(m.ticksInDebt == 1);
    CHECK(m.maxDebt == 2);
    CHECK_FALSE(m.debtFree);  // a diagnostic
    CHECK(m.ticksStarvedWhileSurplus == 1);
    CHECK_FALSE(m.regulated);
    // Its store dips to -2 mid-window and recovers: the trend's slope (derived) is not negative.
    const Trend e = expectedTrend(t, 1, 1, 10);
    CHECK(e.slope >= 0.0);
    CHECK(m.trendTerm == e.term);
    // The score: the share of window ticks not starved while C held a surplus (9 of 10) x the
    // rent share (it keeps 1 of 2 eaten and pays 1: 1); no factor for the tick in debt (D137;
    // was 0.9 x 0.9 under D130's debt-free share).
    CHECK(m.rentShare == 1.0);
    CHECK(std::abs(m.score - (1.0 - 1.0 / 10.0) * e.term * m.rentShare) < 1e-12);
  }
  SECTION("in debt within grace with nobody holding a surplus, and no decline: regulated") {
    std::vector<h::CellTick> t;
    for (std::uint64_t k = 1; k <= 10; ++k) {
      // Both cells alternate between an empty store and a debt of 1 (store - debt: 0, -1, 0 ...;
      // an even count of each, so the line is flat to the last tick only by symmetry: derived).
      const std::uint32_t debt = (k == 1 || k == 10 || k == 5 || k == 6) ? 1 : 0;
      t.push_back(row(k, 1, M, 0, 1, 0, 0, 1, debt));
      t.push_back(row(k, 4, C, 0, 1, 0, 0, 1, debt));
    }
    const h::RegulationScore s = h::rung1Regulation(t, 1, 10);
    for (const std::uint32_t id : {1u, 4u}) {
      const h::CellRegulation& c = cell(s, id);
      const Trend e = expectedTrend(t, id, 1, 10);
      CHECK(std::abs(c.slope - e.slope) < 1e-12);
      CHECK(c.ticksInDebt == 4);
      CHECK(c.ticksStarvedWhileSurplus == 0);
      CHECK_FALSE(c.debtFree);
      CHECK(c.regulated == (e.slope >= 0.0));
      CHECK(c.score == (e.slope >= 0.0 ? 1.0 : e.term));
    }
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
      // A searchable entry is a float gene on a range (D202 step 5: no bit field is left);
      // never a structural entry (Paul 2026-12-02: the search keeps the seed's architecture;
      // was: a template stack the structural operator acted on).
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
  // D202 step 5: an axon layout width at mid-range (16 per sense, 96 bits) is cut back by the
  // repair until the axon's total fits 32 bits, never below the seed's width.
  const std::vector<float> applied = h::readGenes(moved, space);
  REQUIRE(applied.size() == values.size());
  int repairedWidths = 0;
  for (std::size_t i = 0; i < values.size(); ++i) {
    if (space.genes[i].path.find(".layout[") != std::string::npos) {
      CHECK(applied[i] >= space.genes[i].seed);
      CHECK(applied[i] <= std::round(values[i]));
      repairedWidths += applied[i] < std::round(values[i]) ? 1 : 0;
      continue;
    }
    CHECK((applied[i] == evolab::geneDecimal(values[i]) ||
           std::abs(applied[i] - values[i]) <= 0.5f));
  }
  CHECK(repairedWidths > 0);
  for (const evolab::AxonGenes& a : moved.axons) {
    CHECK(evolab::signalLayoutBits(a.layout) == evolab::kSignalWordBits);  // 96 cut to exactly 32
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
          "and on two; every room is its own world, every room runs at each entropy rate (D152), "
          "and each objective is the worst over rooms x rates",
          "[part][gate1]") {
  const evolab::Genome gen0 = loadGen0();
  h::Stage1Params p;
  p.life1Ticks = 120;
  p.life2Ticks = 160;
  p.life2Schedule.onTicks = 40;
  p.life2Schedule.offTicks = 40;
  p.roomSeeds = {42, 43};
  // D152, D153: the default rates, the world's and twice it.
  REQUIRE(p.entropyRates == std::vector<float>{evolab::kEntropyRate, 2.0f * evolab::kEntropyRate});
  const std::size_t rates = p.entropyRates.size();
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
    CHECK(one[i].ticks == p.roomSeeds.size() * rates * (p.life1Ticks + p.life2Ticks));
    CHECK(one[i].auditBadTicks == 0);
    CHECK(one[i].ledgerBadCellTicks == 0);
    CHECK(one[i].sacByteTicks == 0);
    CHECK_FALSE(one[i].flagged());
    REQUIRE(one[i].rooms.size() == p.roomSeeds.size() * rates);
    double worst1 = 1.0, worst2 = 1.0;
    for (std::size_t k = 0; k < one[i].rooms.size(); ++k) {
      const h::Stage1Room& a = one[i].rooms[k];
      const h::Stage1Room& b = two[i].rooms[k];
      CHECK(a.roomSeed == p.roomSeeds[k / rates]);  // room-major, each room's rates in order
      CHECK(a.entropyRate == p.entropyRates[k % rates]);
      CHECK(b.entropyRate == a.entropyRate);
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
    // A rate is the world's (D138): the same room at 6% is another run (its upkeep is priced by
    // the rate, so some cell's rent differs).
    for (std::size_t k = 0; k < p.roomSeeds.size(); ++k) {
      const h::Stage1Room& at3 = one[i].rooms[k * rates];
      const h::Stage1Room& at6 = one[i].rooms[k * rates + 1];
      bool rentDiffers = false;
      for (std::size_t c = 0; c < at3.life1.cells.size() && c < at6.life1.cells.size(); ++c) {
        rentDiffers = rentDiffers || at3.life1.cells[c].rent != at6.life1.cells[c].rent;
      }
      CHECK(rentDiffers);
    }
  }
  // One rate alone (--entropy-rates X): one entry per room, run at that rate.
  {
    h::Stage1Params single = p;
    single.entropyRates = {0.06f};
    const auto e = h::evaluateBatch({gen0}, single, 2);
    REQUIRE(e.front().rooms.size() == p.roomSeeds.size());
    for (std::size_t k = 0; k < p.roomSeeds.size(); ++k) {
      CHECK(e.front().rooms[k].entropyRate == 0.06f);
      CHECK(e.front().rooms[k].life1.score == one.front().rooms[k * rates + 1].life1.score);
      CHECK(e.front().rooms[k].life2.score == one.front().rooms[k * rates + 1].life2.score);
    }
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
  // Per room and rate (D152): s<seed>_e<rate>_..., with D137's trend per cell.
  for (const float rate : o.stage1.entropyRates) {
    const std::string S = "s42_e" + h::entropyRateLabel(rate) + "_";
    CHECK(header.find(S + "l2_1M_rent_share") != std::string::npos);
    CHECK(header.find(S + "l1_4C_slope,") != std::string::npos);
    CHECK(header.find(S + "l2_2A_ticks_to_death,") != std::string::npos);
    CHECK(header.find(S + "l2_3P_fit_start,") != std::string::npos);
  }
  CHECK(header.find(",life1_worst_room,life1_worst_rate,") != std::string::npos);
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
  const std::string at6 = "_e" + h::entropyRateLabel(o.stage1.entropyRates.back()) + "_";
  CHECK(header.find("s" + std::to_string(drawn[1]) + at6 + "l2_1M_rent_share") !=
        std::string::npos);
  CHECK(header.find("s" + std::to_string(drawn[2]) + at6 + "life1,") != std::string::npos);
  CHECK(state.find("ticks1 40") != std::string::npos);
  CHECK(state.find("feed_off 10") != std::string::npos);
  CHECK(state.find("genes " + std::to_string(space.genes.size()) + " ") != std::string::npos);
  {
    // D138, D152: the rates, each exactly, in order (the default: the world's and 6%).
    std::string rates;
    for (const float r : o.stage1.entropyRates) {
      char buf[24];
      std::snprintf(buf, sizeof buf, "%.9g", static_cast<double>(r));
      rates += (rates.empty() ? "" : ",") + std::string(buf);
    }
    REQUIRE(o.stage1.entropyRates.size() == 2);
    CHECK(state.find("entropy_rates " + rates + "\n") != std::string::npos);
    CHECK(state.find("score_rule D137\n") != std::string::npos);  // D137's trend score
  }
  std::vector<h::SearchOptions> changed;
  for (int k = 0; k < 10; ++k) {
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
      case 7: x.stage1.entropyRates = {0.06f}; break;  // one rate alone: another set (D152)
      case 8: x.stage1.entropyRates = {0.06f, evolab::kEntropyRate}; break;  // another order
      case 9: x.stage1.entropyRates = {evolab::kEntropyRate, 0.09f}; break;  // another stress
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
    // A state written before D152, with no entropy_rates line, is refused like any setting not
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
      if (line.rfind("entropy_rates ", 0) != 0) {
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
    CHECK(why.find("entropy_rates: not recorded") != std::string::npos);
    CHECK_FALSE(fs::exists(x.outDir));
  }
  {
    // A state scored by D130's endpoint rule (pass 4's) is another search (D137).
    const fs::path old = root / "pre-d137" / "gen-0001";
    fs::create_directories(old);
    for (const char* file : {"evaluated.csv", "population.csv", "front.csv"}) {
      fs::copy_file(root / "part" / "gen-0001" / file, old / file);
    }
    std::istringstream lines(state);
    std::ofstream rewritten(old / "state.txt", std::ios::trunc);
    std::string line;
    while (std::getline(lines, line)) {
      rewritten << (line.rfind("score_rule ", 0) == 0 ? std::string("score_rule D130") : line)
                << '\n';
    }
    rewritten.close();
    h::SearchOptions x = resumed;
    x.resumeDir = old.string();
    x.outDir = (root / "refused-pre-d137").string();
    std::string why;
    CHECK_FALSE(h::runSeedSearch(gen0, space, x, &why));
    INFO(why);
    CHECK(why.find("score_rule: recorded D130, flags D137") != std::string::npos);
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
    // M, A and C hold their stores flat (trend 1) and pay their rent: 1 each. P is starved on a
    // quarter of the ticks, and its store's line (empty on every fourth tick, so lower at the
    // end of each cycle) has a small negative slope: its trend term, derived, is just below 1
    // (D137; was 1 under D130, which gave the body 0.9375 = (3 + 0.75) / 4).
    for (const auto* body : {&rich, &poor}) {
      const h::CellRegulation& p3 = cell(*body, 3);
      CHECK(p3.slope < 0.0);
      CHECK(p3.trendTerm < 1.0);
      CHECK(p3.trendTerm > 0.99);
      CHECK(std::abs(p3.score - 0.75 * p3.trendTerm) < 1e-12);
      CHECK(std::abs(body->score - (3.0 + 0.75 * p3.trendTerm) / 4.0) < 1e-12);
    }
    const std::vector<h::CellTick> richTicks =
        qaBody(1000, [](std::uint64_t) -> std::uint32_t { return 200000; }, 10);
    const Trend e = expectedTrend(richTicks, 3, 1, 1000);
    CHECK(std::abs(cell(rich, 3).trendTerm - e.term) < 1e-12);
    CHECK(cell(rich, 4).score == 1.0);
    CHECK(cell(poor, 4).score == 1.0);
  }
  SECTION("a larger reserve never scores lower: the computer's store raised by 100,000 on every "
          "tick, the same flows: no cell scores lower; with its store rising, the same score cell "
          "for cell, and with it falling, the computer scores higher (further from its death)") {
    // D130 (3) under D137: the trend reads the store's slope, which the same flows fix; a larger
    // reserve only moves the line further above the death threshold. (Until D137 this section
    // scaled every non-empty store by 1,000; a scaled store is a scaled slope, other flows.)
    for (const bool falling : {false, true}) {
      std::vector<h::CellTick> t;
      for (std::uint64_t k = 1; k <= 40; ++k) {
        t.push_back(row(k, 1, M, k % 5 == 0 ? 0 : 3, 4, 1, 3, 2));
        t.push_back(row(k, 2, A, k % 7 == 0 ? 0 : 1, 0, 3, 0, 2, k % 14 == 0 ? 1 : 0));
        t.push_back(row(k, 3, P, k % 3 == 0 ? 0 : 2, 0, 1, 1, 1));
        const std::uint32_t c = falling ? 1000 - 10 * static_cast<std::uint32_t>(k)
                                        : 100 + static_cast<std::uint32_t>(k);
        t.push_back(row(k, 4, C, c, 2, 3, 4, 1));  // eats 2: it pays its rent of 1
      }
      std::vector<h::CellTick> larger = t;
      for (h::CellTick& r : larger) {
        if (r.cellId == 4) {
          r.store += 100000;
        }
      }
      const auto a = h::rung1Regulation(t, 1, 40);
      const auto b = h::rung1Regulation(larger, 1, 40);
      CHECK(b.score >= a.score);
      for (const h::CellRegulation& c : a.cells) {
        CHECK(cell(b, c.cellId).score >= c.score);
        CHECK(cell(b, c.cellId).ticksStarvedWhileSurplus == c.ticksStarvedWhileSurplus);
        CHECK(std::abs(cell(b, c.cellId).slope - c.slope) < 1e-9);
        if (c.cellId != 4) {
          CHECK(cell(b, c.cellId).score == c.score);
        }
      }
      CHECK(cell(a, 4).rentShare == 1.0);
      if (falling) {
        CHECK(cell(a, 4).slope < 0.0);
        CHECK(cell(b, 4).trendTerm > cell(a, 4).trendTerm);
        CHECK(cell(b, 4).score > cell(a, 4).score);
      } else {
        CHECK(a.score == b.score);
      }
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
  // And its rates (D152).
  h::Stage1Params noRates = none;
  noRates.roomSeeds = {42};
  noRates.entropyRates.clear();
  CHECK_THROWS(h::evaluateStage1(gen0, noRates));
  CHECK_THROWS(h::evaluateBatch({gen0}, noRates, 1));
}

TEST_CASE("stage1 10: D137: each cell's trend is the least-squares line of its store (debt as a "
          "negative store) over the window, graded T / (T + W) by the ticks T its line takes to "
          "reach its death threshold (D134); the recorder reads the threshold off the physics",
          "[part][gate1]") {
  constexpr std::uint64_t kW = 100;  // the window, ticks 1..100
  // A cell whose store falls `drop` a tick from `start`, with death threshold `death`.
  const auto falling = [&](double start, double drop, float death) {
    std::vector<h::CellTick> t;
    for (std::uint64_t k = 1; k <= kW; ++k) {
      const double v = start - drop * static_cast<double>(k - 1);
      h::CellTick r = row(k, 1, M, v > 0 ? static_cast<std::uint32_t>(v) : 0, 1, 0, 0, 1,
                          v < 0 ? static_cast<std::uint32_t>(-v) : 0);
      r.deathDebt = death;
      t.push_back(r);
    }
    return t;
  };
  SECTION("the projection: T from the window's end to a store of -deathDebt, term T / (T + W)") {
    const std::vector<h::CellTick> t = falling(1000, 2, 30.0f);
    const h::CellRegulation& c = cell(h::rung1Regulation(t, 1, kW), 1);
    // Exact line: the store at the window's last tick 1000 - 2 x 99 = 802; T = (802 + 30) / 2.
    CHECK(std::abs(c.slope - -2.0) < 1e-9);
    CHECK(std::abs(c.fitEnd - (1000.0 - 2.0 * static_cast<double>(kW - 1))) < 1e-6);
    CHECK(c.deathDebt == 30.0);
    CHECK(std::abs(c.ticksToDeath - (c.fitEnd + 30.0) / 2.0) < 1e-6);
    CHECK(std::abs(c.trendTerm - c.ticksToDeath / (c.ticksToDeath + kW)) < 1e-12);
    CHECK(std::abs(c.score - c.trendTerm) < 1e-12);  // alive, never starved, pays its rent
    CHECK_FALSE(c.notDeclining);
    CHECK_FALSE(c.regulated);
    const Trend e = expectedTrend(t, 1, 1, kW);
    CHECK(std::abs(c.trendTerm - e.term) < 1e-12);
  }
  SECTION("a store whose line dies within one window scores below 0.5, beyond it above; a slower "
          "decline, a larger reserve or a larger grace always score higher") {
    // Death within the window: from 150 at 2 a tick the line ends at -48 and reaches -60 in 6.
    const h::CellRegulation soon = cell(h::rung1Regulation(falling(150, 2, 60.0f), 1, kW), 1);
    CHECK(soon.ticksToDeath < static_cast<double>(kW));
    CHECK(soon.trendTerm < 0.5);
    const h::CellRegulation later = cell(h::rung1Regulation(falling(1000, 2, 60.0f), 1, kW), 1);
    CHECK(later.ticksToDeath > static_cast<double>(kW));
    CHECK(later.trendTerm > 0.5);
    const h::CellRegulation slower = cell(h::rung1Regulation(falling(1000, 1, 60.0f), 1, kW), 1);
    CHECK(slower.trendTerm > later.trendTerm);
    const h::CellRegulation richer = cell(h::rung1Regulation(falling(2000, 2, 60.0f), 1, kW), 1);
    CHECK(richer.trendTerm > later.trendTerm);
    const h::CellRegulation graced = cell(h::rung1Regulation(falling(1000, 2, 600.0f), 1, kW), 1);
    CHECK(graced.trendTerm > later.trendTerm);
    // A line already past the threshold at the window's end: T = 0, term 0.
    const h::CellRegulation past = cell(h::rung1Regulation(falling(10, 2, 5.0f), 1, kW), 1);
    CHECK(past.ticksToDeath == 0.0);
    CHECK(past.trendTerm == 0.0);
    CHECK(past.score == 0.0);
  }
  SECTION("the trend, not the endpoints: a store that ends below where it started but rises over "
          "the window is not declining; a flat store scores 1 and never dies") {
    std::vector<h::CellTick> t;
    for (std::uint64_t k = 1; k <= 10; ++k) {
      const std::uint32_t v = k < 10 ? static_cast<std::uint32_t>(10 * k + 10) : 5;  // 20..100, 5
      t.push_back(row(k, 1, M, v, 1, 0, 0, 1));
      t.push_back(row(k, 4, C, 50, 1, 0, 0, 1));
    }
    const h::RegulationScore s = h::rung1Regulation(t, 1, 10);
    const h::CellRegulation& m = cell(s, 1);
    const Trend e = expectedTrend(t, 1, 1, 10);
    CHECK(t[t.size() - 2].store < t.front().store);  // M ends below where it started
    CHECK(e.slope > 0.0);
    CHECK(std::abs(m.slope - e.slope) < 1e-12);
    CHECK(m.notDeclining);
    CHECK(m.trendTerm == 1.0);
    CHECK(std::isinf(m.ticksToDeath));
    CHECK(m.regulated);
    CHECK(m.score == 1.0);
    const h::CellRegulation& c = cell(s, 4);
    CHECK(c.slope == 0.0);
    CHECK(c.regulated);
    CHECK(c.score == 1.0);
    CHECK(s.regulated);
  }
  SECTION("the recorder: every live cell's death threshold is its grace gene x its whole upkeep a "
          "tick (D134, as payUpkeep reads it), at the room's entropy rate") {
    const evolab::Genome gen0 = loadGen0();
    for (const float rate : h::Stage1Params{}.entropyRates) {
      h::CleanRoom room(42, 42, rate);
      const std::uint32_t id = room.seedGenome(gen0, 42);
      REQUIRE(id != 0);
      room.feedbag.attach(id);
      h::CellRecorder recorder(id);
      recorder.baseline(room.population);
      for (int k = 0; k < 5; ++k) {
        room.step();
        recorder.sample(room.population, room.world.tickCount(), room.world.entropyRate());
      }
      const evolab::Organism* body = room.population.findByLineage(id);
      REQUIRE(body != nullptr);
      int checked = 0;
      for (const h::CellTick& r : recorder.ticks()) {
        if (r.tick != room.world.tickCount()) {
          continue;
        }
        const evolab::SkeletonNode* node = body->findNode(r.cellId);
        REQUIRE(node != nullptr);
        REQUIRE(r.alive);
        const float expected = std::max(0.0f, node->cellGraceGene) *
                               evolab::stem::cellUpkeepPerTick(*body, *node, rate);
        CHECK(r.deathDebt == expected);
        CHECK(r.deathDebt > 0.0f);
        ++checked;
      }
      CHECK(checked == static_cast<int>(gen0.loci.size()));
    }
  }
}

namespace {

// D226 test helpers: a state.txt line's value, a room list, and a CSV's data rows (stage 1's
// leading cells and values hold no quotes, so a plain split is exact for them).
std::string stateValue(const std::string& state, const std::string& key) {
  std::istringstream in(state);
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind(key + " ", 0) == 0) {
      return line.substr(key.size() + 1);
    }
  }
  return "";
}
std::vector<std::uint64_t> roomList(const std::string& text) {
  std::vector<std::uint64_t> rooms;
  std::istringstream in(text);
  std::string cell;
  while (std::getline(in, cell, ',')) {
    rooms.push_back(std::stoull(cell));
  }
  return rooms;
}
std::vector<std::vector<std::string>> dataRows(const std::string& csv) {
  std::vector<std::vector<std::string>> rows;
  std::istringstream in(csv);
  std::string line;
  std::getline(in, line);  // the header
  while (std::getline(in, line)) {
    std::vector<std::string> cells;
    std::istringstream cs(line);
    std::string cell;
    while (std::getline(cs, cell, ',')) {
      cells.push_back(cell);
    }
    rows.push_back(cells);
  }
  return rows;
}

}  // namespace

TEST_CASE("stage1 11: D226: fresh seeds differ on every call; a fresh-rooms search draws new rooms "
          "every generation, records them, scores the carried parents on them alone, replays "
          "from the record and resumes",
          "[part][gate1]") {
  namespace rnd = engine::core::random;
  {
    std::set<std::uint64_t> seen;
    for (int k = 0; k < 1000; ++k) {
      seen.insert(rnd::freshSeed());
    }
    CHECK(seen.size() == 1000);
    CHECK(rnd::freshSeed() != rnd::freshSeed());
    const std::vector<std::uint64_t> a = h::drawFreshRoomSeeds(5);
    const std::vector<std::uint64_t> b = h::drawFreshRoomSeeds(5);
    REQUIRE(a.size() == 5);
    CHECK(std::set<std::uint64_t>(a.begin(), a.end()).size() == 5);
    for (const std::uint64_t room : a) {
      CHECK(room <= 0xFFFFFFFFull);  // the 32-bit range
    }
    CHECK(a != b);
  }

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
  o.freshRooms = 2;
  o.stage1.entropyRates = {evolab::kEntropyRate};  // one rate: half the runs
  o.stage1.life1Ticks = 40;
  o.stage1.life2Ticks = 40;
  o.stage1.life2Schedule.onTicks = 10;
  o.stage1.life2Schedule.offTicks = 10;
  const std::size_t n = 4;
  const std::size_t lead = 10;  // gen..flagged, life1, life2
  const fs::path root = fs::path("stage1_fresh_test");
  fs::remove_all(root);
  o.outDir = (root / "whole").string();
  INFO(error);
  REQUIRE(h::runSeedSearch(gen0, space, o, &error));

  std::vector<std::vector<std::uint64_t>> rooms;
  for (int g = 0; g <= 2; ++g) {
    char name[16];
    std::snprintf(name, sizeof name, "gen-%04d", g);
    const fs::path dir = root / "whole" / name;
    const std::string state = readText(dir / "state.txt");
    CHECK(stateValue(state, "fresh_rooms") == "2");
    rooms.push_back(roomList(stateValue(state, "room_seeds")));
    REQUIRE(rooms.back().size() == 2);
    // The CSV columns name the generation's rooms.
    const std::string csv = readText(dir / "evaluated.csv");
    for (const std::uint64_t room : rooms.back()) {
      CHECK(csv.find("s" + std::to_string(room) + "_e" +
                     h::entropyRateLabel(o.stage1.entropyRates.front()) + "_life1,") !=
            std::string::npos);
    }
    // No room of a generation is one of the previous generation's (2^32 rooms: a repeat is a
    // one-in-a-billion event).
    if (g > 0) {
      for (const std::uint64_t room : rooms[g]) {
        CHECK(std::find(rooms[g - 1].begin(), rooms[g - 1].end(), room) == rooms[g - 1].end());
      }
    }
    const auto evaluated = dataRows(csv);
    const auto population = dataRows(readText(dir / "population.csv"));
    REQUIRE(population.size() == n);
    // gen 0 evaluates the first population; later generations the n carried parents, re-scored,
    // and the n children.
    CHECK(evaluated.size() == (g == 0 ? n : 2 * n));
    std::map<std::string, std::vector<std::string>> byId;
    for (const auto& row : evaluated) {
      REQUIRE(row.size() > lead);
      byId[row[1]] = row;
    }
    if (g > 0) {
      char prev[16];
      std::snprintf(prev, sizeof prev, "gen-%04d", g - 1);
      for (const auto& parent : dataRows(readText(root / "whole" / prev / "population.csv"))) {
        INFO("parent " << parent[1]);
        REQUIRE(byId.count(parent[1]) == 1);
        CHECK(std::stoi(byId[parent[1]][4]) < g);  // born earlier: a carried parent
      }
    }
    // Every survivor's score is the one this generation's evaluation gave it, on its rooms; and
    // replays from the record (its genome and the recorded rooms) exactly.
    h::Stage1Params replay = o.stage1;
    replay.roomSeeds = rooms.back();
    for (const auto& row : population) {
      INFO("generation " << g << ", individual " << row[1]);
      REQUIRE(byId.count(row[1]) == 1);
      CHECK(byId[row[1]][8] == row[8]);
      CHECK(byId[row[1]][9] == row[9]);
      evolab::Genome genome;
      REQUIRE(evolab::loadGenomeFile(
          (dir / "population" / ("ind-" + row[1] + ".json")).string(), genome, &error));
      const h::Stage1Evaluation e = h::evaluateStage1(genome, replay);
      CHECK(e.life1 == std::strtod(row[8].c_str(), nullptr));
      CHECK(e.life2 == std::strtod(row[9].c_str(), nullptr));
    }
  }

  // The search's seed still drives variation: another fresh search with the same seed makes the
  // same first population (its genes), on other rooms.
  {
    h::SearchOptions again = o;
    again.generations = 0;
    again.outDir = (root / "again").string();
    REQUIRE(h::runSeedSearch(gen0, space, again, &error));
    const auto first = dataRows(readText(root / "whole" / "gen-0000" / "evaluated.csv"));
    const auto second = dataRows(readText(root / "again" / "gen-0000" / "evaluated.csv"));
    REQUIRE(first.size() == second.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
      CHECK(first[i][1] == second[i][1]);
      for (std::size_t k = lead; k < lead + space.genes.size(); ++k) {
        CHECK(first[i][k] == second[i][k]);
      }
    }
    CHECK(roomList(stateValue(readText(root / "again" / "gen-0000" / "state.txt"),
                              "room_seeds")) != rooms[0]);
  }

  // Resume: continues from the recorded population on new rooms, the parents re-scored.
  h::SearchOptions part = o;
  part.outDir = (root / "part").string();
  part.generations = 1;
  REQUIRE(h::runSeedSearch(gen0, space, part, &error));
  h::SearchOptions resumed = part;
  resumed.generations = 2;
  resumed.resumeDir = (root / "part" / "gen-0001").string();
  REQUIRE(h::runSeedSearch(gen0, space, resumed, &error));
  {
    const std::vector<std::uint64_t> before =
        roomList(stateValue(readText(root / "part" / "gen-0001" / "state.txt"), "room_seeds"));
    const std::vector<std::uint64_t> after =
        roomList(stateValue(readText(root / "part" / "gen-0002" / "state.txt"), "room_seeds"));
    REQUIRE(after.size() == 2);
    CHECK(after != before);
    const auto evaluated = dataRows(readText(root / "part" / "gen-0002" / "evaluated.csv"));
    CHECK(evaluated.size() == 2 * n);
    std::set<std::string> ids;
    for (const auto& row : evaluated) {
      ids.insert(row[1]);
    }
    for (const auto& parent : dataRows(readText(root / "part" / "gen-0001" / "population.csv"))) {
      CHECK(ids.count(parent[1]) == 1);
    }
  }
  // D130's checks stay: a fixed-room resume of a fresh-rooms state, or one with another number of
  // fresh rooms, is refused; fresh rooms and given rooms exclude each other.
  const std::vector<std::uint64_t> recorded2 =
      roomList(stateValue(readText(root / "part" / "gen-0002" / "state.txt"), "room_seeds"));
  for (int k = 0; k < 3; ++k) {
    h::SearchOptions x = resumed;
    x.generations = 3;
    x.resumeDir = (root / "part" / "gen-0002").string();
    x.outDir = (root / ("refused" + std::to_string(k))).string();
    switch (k) {
      case 0: x.freshRooms = 0; break;  // the D135 rooms from the seed
      case 1: x.freshRooms = 0; x.stage1.roomSeeds = recorded2; break;  // even its own rooms
      case 2: x.freshRooms = 3; break;
    }
    std::string why;
    CHECK_FALSE(h::runSeedSearch(gen0, space, x, &why));
    INFO(why);
    CHECK(why.find("resume refused") != std::string::npos);
    CHECK(why.find("fresh_rooms") != std::string::npos);
    CHECK_FALSE(fs::exists(x.outDir));
  }
  {
    h::SearchOptions x = o;
    x.stage1.roomSeeds = {42};
    x.outDir = (root / "both").string();
    std::string why;
    CHECK_FALSE(h::runSeedSearch(gen0, space, x, &why));
    CHECK(why.find("exclude") != std::string::npos);
  }
  // A fixed-room state: resumed with fresh rooms is refused; one written before D226 (no
  // fresh_rooms line) still resumes as a fixed-room search.
  {
    h::SearchOptions fixed = o;
    fixed.freshRooms = 0;
    fixed.stage1.roomSeeds = {42};
    fixed.generations = 0;
    fixed.outDir = (root / "fixed").string();
    REQUIRE(h::runSeedSearch(gen0, space, fixed, &error));
    const fs::path dir = root / "fixed" / "gen-0000";
    const std::string state = readText(dir / "state.txt");
    CHECK(stateValue(state, "fresh_rooms") == "0");
    CHECK(stateValue(state, "room_seeds") == "42");
    h::SearchOptions x = fixed;
    x.stage1.roomSeeds.clear();
    x.freshRooms = 2;
    x.generations = 1;
    x.resumeDir = dir.string();
    x.outDir = (root / "fixed-fresh").string();
    std::string why;
    CHECK_FALSE(h::runSeedSearch(gen0, space, x, &why));
    CHECK(why.find("fresh_rooms: recorded 0, flags 2") != std::string::npos);
    const fs::path old = root / "pre-d226" / "gen-0000";
    fs::create_directories(old / "population");
    for (const char* file : {"evaluated.csv", "population.csv", "front.csv"}) {
      fs::copy_file(dir / file, old / file);
    }
    for (const auto& entry : fs::directory_iterator(dir / "population")) {
      fs::copy_file(entry.path(), old / "population" / entry.path().filename());
    }
    {
      std::istringstream lines(state);
      std::ofstream stripped(old / "state.txt", std::ios::trunc);
      std::string line;
      while (std::getline(lines, line)) {
        if (line.rfind("fresh_rooms ", 0) != 0) {
          stripped << line << '\n';
        }
      }
    }
    h::SearchOptions y = fixed;
    y.generations = 1;
    y.resumeDir = old.string();
    y.outDir = (root / "pre-d226").string();
    CHECK(h::runSeedSearch(gen0, space, y, &why));
    INFO(why);
    CHECK(fs::exists(root / "pre-d226" / "gen-0001" / "population.csv"));
  }
  fs::remove_all(root);
}
