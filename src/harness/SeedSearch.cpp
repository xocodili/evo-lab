#include "harness/SeedSearch.hpp"

#include "sim/GenomeIO.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace evolab::harness {

namespace fs = std::filesystem;

std::vector<Stage1Evaluation> evaluateBatch(const std::vector<Genome>& genomes,
                                            const Stage1Params& params, int threads) {
  // One job per (genome, room, rate), so the rooms and rates of one genome run in parallel too;
  // each job is its own clean room, so the results do not depend on the threads or the order.
  if (params.roomSeeds.empty()) {
    throw std::invalid_argument("evaluateBatch: no rooms (resolve them: Stage1Params::roomsFor)");
  }
  if (params.entropyRates.empty()) {
    throw std::invalid_argument("evaluateBatch: no entropy rates");
  }
  const std::size_t rates = params.entropyRates.size();
  const std::size_t rooms = params.roomSeeds.size() * rates;  // entries: rooms x rates
  std::vector<Stage1Evaluation> results(genomes.size());
  for (Stage1Evaluation& e : results) {
    e.rooms.resize(rooms);
  }
  std::vector<double> jobMs(genomes.size() * rooms, 0.0);
  std::atomic<std::size_t> next{0};
  std::mutex errorMutex;
  std::exception_ptr error;
  const std::size_t jobs = genomes.size() * rooms;
  const auto work = [&]() {
    while (true) {
      const std::size_t j = next.fetch_add(1);
      if (j >= jobs) {
        return;
      }
      const std::size_t i = j / rooms;
      const std::size_t k = j % rooms;
      try {
        const auto start = std::chrono::steady_clock::now();
        results[i].rooms[k] = evaluateStage1Room(genomes[i], params, params.roomSeeds[k / rates],
                                                 params.entropyRates[k % rates]);
        jobMs[j] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                             start)
                       .count();
      } catch (...) {
        const std::lock_guard<std::mutex> lock(errorMutex);
        if (!error) {
          error = std::current_exception();
        }
      }
    }
  };
  const std::size_t workers = std::max<std::size_t>(
      1, std::min<std::size_t>(static_cast<std::size_t>(std::max(1, threads)), jobs));
  if (workers <= 1) {
    work();
  } else {
    std::vector<std::thread> pool;
    for (std::size_t t = 0; t < workers; ++t) {
      pool.emplace_back(work);
    }
    for (std::thread& t : pool) {
      t.join();
    }
  }
  if (error) {
    std::rethrow_exception(error);
  }
  for (std::size_t i = 0; i < genomes.size(); ++i) {
    finishStage1(results[i]);
    results[i].milliseconds = 0.0;
    for (std::size_t k = 0; k < rooms; ++k) {
      results[i].milliseconds += jobMs[i * rooms + k];  // the evaluation's cost, summed
    }
  }
  return results;
}

std::vector<std::pair<std::string, std::string>> searchSettings(const Genome& seed,
                                                                const SearchSpace& space,
                                                                const SearchOptions& o) {
  const auto exactText = [](double v) {
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.17g", v);
    return std::string(buf);
  };
  // FNV-1a over a text: the identity of the gene list and of the seed genome.
  const auto hashText = [](const std::string& text) {
    std::uint64_t h = 1469598103934665603ULL;
    for (const unsigned char c : text) {
      h = (h ^ c) * 1099511628211ULL;
    }
    char buf[24];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf);
  };
  // A float exactly (round-trips: 9 significant digits).
  const auto exactFloatText = [](float v) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%.9g", static_cast<double>(v));
    return std::string(buf);
  };
  // The rates (D152), each exactly, in order.
  std::string rates;
  for (std::size_t k = 0; k < o.stage1.entropyRates.size(); ++k) {
    rates += (k == 0 ? "" : ",") + exactFloatText(o.stage1.entropyRates[k]);
  }
  // The rooms as the search runs them (D135: drawn from the search's seed unless given).
  const std::vector<std::uint64_t> rooms = o.stage1.roomsFor(o.seed);
  std::string seeds;
  for (std::size_t k = 0; k < rooms.size(); ++k) {
    seeds += (k == 0 ? "" : ",") + std::to_string(rooms[k]);
  }
  std::string genes;
  for (const SearchGene& g : space.genes) {
    char buf[64];
    std::snprintf(buf, sizeof buf, " %.9g %.9g\n", static_cast<double>(g.lo),
                  static_cast<double>(g.hi));
    genes += g.path + buf;
  }
  return {
      // D137's trend score (D152): a state scored by D130's endpoint rule is another search.
      {"score_rule", "D137"},
      {"room_seeds", seeds},
      {"terrain", o.stage1.terrainFromRoom ? std::string("room")
                                           : std::to_string(o.stage1.terrainSeed)},
      {"population", std::to_string(std::max(1, o.population))},
      {"seed", std::to_string(o.seed)},
      {"ticks1", std::to_string(o.stage1.life1Ticks)},
      {"ticks2", std::to_string(o.stage1.life2Ticks)},
      {"feed_on", std::to_string(o.stage1.life2Schedule.onTicks)},
      {"feed_off", std::to_string(o.stage1.life2Schedule.offTicks)},
      {"feed_offset", std::to_string(o.stage1.life2Schedule.offset)},
      {"block_budding", o.stage1.blockBudding ? "1" : "0"},
      {"supply", exactText(o.stage1.supply)},
      // The world's entropy rates (D138, D152): a resume at another set is another search.
      {"entropy_rates", rates},
      {"eta_c", exactText(o.nsga.etaCrossover)},
      {"eta_m", exactText(o.nsga.etaMutation)},
      {"p_cross", exactText(o.nsga.crossoverProbability)},
      {"p_mut", exactText(o.nsga.mutationProbability)},
      {"genes", std::to_string(space.genes.size()) + " " + hashText(genes)},
      {"seed_genome", hashText(genomeToJson(seed))},
  };
}

namespace {

const char* letterOf(NeuronType t) {
  switch (t) {
    case NeuronType::Mouth: return "M";
    case NeuronType::Perceptor: return "P";
    case NeuronType::Computer: return "C";
    case NeuronType::Actuator: return "A";
    case NeuronType::None: break;
  }
  return "-";
}

std::string num(double v) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "%.9g", v);
  return buf;
}

// Exact (round-trips a double): objectives and crowding are read back on --resume.
std::string exact(double v) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "%.17g", v);
  return buf;
}

std::string genName(int g) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "gen-%04d", g);
  return buf;
}

// The columns of a search CSV: the leading fields, the genes, then the breakdown (opaque on
// resume): the worst rooms and their rates, then per room and rate (s<seed>_e<rate>_...) both
// scores and the per-cell breakdown of both rungs and the laws, then the laws over every room and
// the wall time (last).
struct Layout {
  std::vector<std::string> genePaths;
  std::vector<std::pair<std::uint32_t, NeuronType>> cells;  // the seed's loci
  std::vector<std::uint64_t> rooms;
  std::vector<float> rates;

  std::string header() const {
    std::string h = "gen,id,parent_a,parent_b,born,rank,crowding,flagged,life1,life2";
    for (const std::string& p : genePaths) {
      h += "," + p;
    }
    h += ",life1_worst_room,life1_worst_rate,life2_worst_room,life2_worst_rate";
    for (const std::uint64_t seed : rooms) {
      for (const float rate : rates) {
        const std::string S = "s" + std::to_string(seed) + "_e" + entropyRateLabel(rate) + "_";
        h += "," + S + "life1," + S + "life2";
        for (const char* life : {"l1", "l2"}) {
          const std::string L = S + life;
          h += "," + L + "_regulated," + L + "_worst," + L + "_window_first," + L + "_window_last";
          for (const auto& [id, type] : cells) {
            const std::string c = L + "_" + std::to_string(id) + letterOf(type);
            h += "," + c + "_score," + c + "_regulated," + c + "_alive," + c + "_debt_ticks," + c +
                 "_starved_ticks," + c + "_net_income," + c + "_inflow," + c + "_outflow," + c +
                 "_rent," + c + "_rent_share," + c + "_min_store," + c + "_mean_store," + c +
                 "_fit_start," + c + "_fit_end," + c + "_slope," + c + "_ticks_to_death," + c +
                 "_trend";
          }
        }
        h += "," + S + "audit_bad_ticks," + S + "ledger_bad_cell_ticks," + S + "sac_byte_ticks";
      }
    }
    h += ",audit_bad_ticks,ledger_bad_cell_ticks,sac_byte_ticks,eval_ms";
    return h;
  }

  std::string breakdown(const Stage1Evaluation& e) const {
    std::string out;
    const auto seedOf = [&](std::size_t k) {
      return k < e.rooms.size() ? std::to_string(e.rooms[k].roomSeed) + "," +
                                      entropyRateLabel(e.rooms[k].entropyRate)
                                : std::string(",");
    };
    out += "," + seedOf(e.life1WorstRoom) + "," + seedOf(e.life2WorstRoom);
    for (const Stage1Room& room : e.rooms) {
      out += "," + num(room.life1.score) + "," + num(room.life2.score);
      for (const RegulationScore* s : {&room.life1, &room.life2}) {
        out += "," + std::string(s->regulated ? "1" : "0") + "," + num(s->worst) + "," +
               std::to_string(s->windowFirst) + "," + std::to_string(s->windowLast);
        for (const auto& [id, type] : cells) {
          const CellRegulation* c = nullptr;
          for (const CellRegulation& x : s->cells) {
            if (x.cellId == id) {
              c = &x;
            }
          }
          if (c == nullptr) {
            out += ",,,,,,,,,,,,,,,,,";
            continue;
          }
          out += "," + num(c->score) + "," + (c->regulated ? "1" : "0") + "," +
                 num(c->aliveFraction) + "," + std::to_string(c->ticksInDebt) + "," +
                 std::to_string(c->ticksStarvedWhileSurplus) + "," +
                 std::to_string(c->netIncome) + "," + std::to_string(c->inflow) + "," +
                 std::to_string(c->outflow) + "," + std::to_string(c->rent) + "," +
                 num(c->rentShare) + "," + std::to_string(c->minStore) + "," +
                 num(c->meanStore) + "," + num(c->fitStart) + "," + num(c->fitEnd) + "," +
                 num(c->slope) + "," +
                 (std::isinf(c->ticksToDeath) ? std::string("inf") : num(c->ticksToDeath)) +
                 "," + num(c->trendTerm);
        }
      }
      out += "," + std::to_string(room.auditBadTicks) + "," +
             std::to_string(room.ledgerBadCellTicks) + "," + std::to_string(room.sacByteTicks);
    }
    out += "," + std::to_string(e.auditBadTicks) + "," + std::to_string(e.ledgerBadCellTicks) +
           "," + std::to_string(e.sacByteTicks) + "," + num(e.milliseconds);
    return out;
  }
};

struct Row {
  nsga2::Individual x;
  bool ranked = false;
  std::string breakdown;  // the CSV tail from the gene columns on (starts with ',')
};

std::string rowText(int gen, const Row& r) {
  std::string s = std::to_string(gen) + "," + std::to_string(r.x.id) + "," +
                  std::to_string(r.x.parentA) + "," + std::to_string(r.x.parentB) + "," +
                  std::to_string(r.x.born) + ",";
  s += r.ranked ? std::to_string(r.x.rank) + "," +
                      (std::isinf(r.x.crowding) ? std::string("inf") : exact(r.x.crowding))
                : std::string(",");
  s += std::string(",") + (r.x.flagged ? "1" : "0");
  s += "," + exact(r.x.objectives[0]) + "," + exact(r.x.objectives[1]);
  for (const float g : r.x.genes) {
    s += "," + geneFloatText(geneDecimal(g));  // the value as applied (D121)
  }
  return s + r.breakdown;
}

bool writeRows(const std::string& path, const Layout& layout, int gen,
               const std::vector<const Row*>& rows) {
  std::ofstream out(path, std::ios::trunc);
  out << layout.header() << '\n';
  for (const Row* r : rows) {
    out << rowText(gen, *r) << '\n';
  }
  return static_cast<bool>(out);
}

std::vector<std::string> splitCsv(const std::string& line) {
  std::vector<std::string> out;
  std::string cell;
  std::istringstream in(line);
  while (std::getline(in, cell, ',')) {
    out.push_back(cell);
  }
  if (!line.empty() && line.back() == ',') {
    out.emplace_back();
  }
  return out;
}

bool readPopulation(const std::string& dir, const Layout& layout,
                    const std::vector<std::pair<std::string, std::string>>& settings,
                    std::vector<Row>& rows, int& generation, std::uint64_t& nextId,
                    std::string* error) {
  const auto fail = [&](const std::string& what) {
    if (error != nullptr) {
      *error = what;
    }
    return false;
  };
  {
    std::ifstream state(dir + "/state.txt");
    std::map<std::string, std::string> recorded;
    std::string line;
    while (std::getline(state, line)) {
      const std::size_t space = line.find(' ');
      if (space != std::string::npos) {
        recorded[line.substr(0, space)] = line.substr(space + 1);
      }
    }
    generation = recorded.count("generation") ? std::atoi(recorded["generation"].c_str()) : -1;
    nextId = recorded.count("next_id") ? std::strtoull(recorded["next_id"].c_str(), nullptr, 10)
                                       : 0;
    if (generation < 0 || nextId == 0) {
      return fail("resume: no usable " + dir + "/state.txt");
    }
    // D130 (5): a resume continues the same search or none. Every recorded setting must be the
    // one the flags give.
    std::string mismatches;
    for (const auto& [key, value] : settings) {
      // A setting not recorded is refused, the entropy rate (D138) as the supply (D141): a state
      // written before it is another search.
      const auto it = recorded.find(key);
      if (it == recorded.end()) {
        mismatches += "\n  " + key + ": not recorded (flags: " + value + ")";
      } else if (it->second != value) {
        mismatches += "\n  " + key + ": recorded " + it->second + ", flags " + value;
      }
    }
    if (!mismatches.empty()) {
      return fail("resume refused: " + dir +
                  " was written by a search with other settings:" + mismatches);
    }
  }
  std::ifstream in(dir + "/population.csv");
  std::string line;
  if (!std::getline(in, line)) {
    return fail("resume: no " + dir + "/population.csv");
  }
  const std::vector<std::string> header = splitCsv(line);
  const std::size_t lead = 10;
  if (header.size() < lead + layout.genePaths.size()) {
    return fail("resume: population.csv has too few columns");
  }
  for (std::size_t g = 0; g < layout.genePaths.size(); ++g) {
    if (header[lead + g] != layout.genePaths[g]) {
      return fail("resume: population.csv's genes differ from the gene list (" + header[lead + g] +
                  ")");
    }
  }
  while (std::getline(in, line)) {
    if (line.empty()) {
      continue;
    }
    const std::vector<std::string> cells = splitCsv(line);
    if (cells.size() < lead + layout.genePaths.size()) {
      return fail("resume: a short row in population.csv");
    }
    Row r;
    r.x.id = std::strtoull(cells[1].c_str(), nullptr, 10);
    r.x.parentA = std::strtoull(cells[2].c_str(), nullptr, 10);
    r.x.parentB = std::strtoull(cells[3].c_str(), nullptr, 10);
    r.x.born = std::atoi(cells[4].c_str());
    r.x.rank = std::atoi(cells[5].c_str());
    r.x.crowding = std::strtod(cells[6].c_str(), nullptr);
    r.ranked = true;
    r.x.flagged = cells[7] == "1";
    r.x.objectives = {std::strtod(cells[8].c_str(), nullptr),
                      std::strtod(cells[9].c_str(), nullptr)};
    for (std::size_t g = 0; g < layout.genePaths.size(); ++g) {
      r.x.genes.push_back(std::strtof(cells[lead + g].c_str(), nullptr));
    }
    for (std::size_t k = lead + layout.genePaths.size(); k < cells.size(); ++k) {
      r.breakdown += "," + cells[k];
    }
    rows.push_back(std::move(r));
  }
  if (rows.empty()) {
    return fail("resume: population.csv has no individuals");
  }
  return true;
}

}  // namespace

bool runSeedSearch(const Genome& seed, const SearchSpace& space, const SearchOptions& options,
                   std::string* error) {
  // D135: the rooms are resolved once, for the whole search (drawn from its seed unless given).
  SearchOptions o = options;
  o.stage1.roomSeeds = options.stage1.roomsFor(options.seed);
  const auto fail = [&](const std::string& what) {
    if (error != nullptr) {
      *error = what;
    }
    return false;
  };
  std::ostream* log = o.log;
  Layout layout;
  for (const SearchGene& g : space.genes) {
    layout.genePaths.push_back(g.path);
  }
  for (const StemLocusSpec& s : seed.morphology.loci) {
    layout.cells.emplace_back(s.nodeId, s.type);
  }
  layout.rooms = o.stage1.roomSeeds;
  layout.rates = o.stage1.entropyRates;
  if (layout.rooms.empty()) {
    return fail("no room seeds");
  }
  if (layout.rates.empty()) {
    return fail("no entropy rates");
  }
  const std::vector<std::pair<std::string, std::string>> settings =
      searchSettings(seed, space, o);
  std::string layoutRooms;
  for (const std::uint64_t r : layout.rooms) {
    layoutRooms += (layoutRooms.empty() ? "" : ",") + std::to_string(r);
  }
  layoutRooms += " at entropy rates";
  for (std::size_t k = 0; k < layout.rates.size(); ++k) {
    layoutRooms += (k == 0 ? " " : ",") + entropyRateLabel(layout.rates[k]);
  }
  nsga2::Bounds bounds;
  std::vector<float> seedGenes;
  for (const SearchGene& g : space.genes) {
    bounds.lo.push_back(g.lo);
    bounds.hi.push_back(g.hi);
    seedGenes.push_back(g.seed);
  }
  const std::size_t n = static_cast<std::size_t>(std::max(1, o.population));

  // Evaluate a batch of individuals in place (objectives and breakdown).
  const auto evaluate = [&](std::vector<Row>& rows) -> bool {
    std::vector<Genome> genomes(rows.size());
    for (std::size_t i = 0; i < rows.size(); ++i) {
      // D121: the search's own vector is held to 6 decimals too, so what is written, resumed
      // and applied is one value.
      for (float& v : rows[i].x.genes) {
        v = geneDecimal(v);
      }
      std::string e;
      if (!applyGenes(seed, space, rows[i].x.genes, genomes[i], &e)) {
        return fail(e);
      }
    }
    const std::vector<Stage1Evaluation> results = evaluateBatch(genomes, o.stage1, o.threads);
    for (std::size_t i = 0; i < rows.size(); ++i) {
      rows[i].x.objectives = {results[i].life1, results[i].life2};
      rows[i].x.flagged = results[i].flagged();  // D130 (5): ranked last
      rows[i].breakdown = layout.breakdown(results[i]);
    }
    return true;
  };

  // Write one generation's files.
  const auto writeGeneration = [&](int g, const std::vector<Row>& evaluated,
                                   const std::vector<Row>& population,
                                   std::uint64_t nextId) -> bool {
    const fs::path dir = fs::path(o.outDir) / genName(g);
    std::error_code ec;
    fs::create_directories(dir / "front", ec);
    if (ec) {
      return fail("cannot create " + dir.string());
    }
    std::vector<const Row*> all, pop, front;
    for (const Row& r : evaluated) {
      all.push_back(&r);
    }
    for (const Row& r : population) {
      pop.push_back(&r);
      if (r.x.rank == 0) {
        front.push_back(&r);
      }
    }
    if (!writeRows((dir / "evaluated.csv").string(), layout, g, all) ||
        !writeRows((dir / "population.csv").string(), layout, g, pop) ||
        !writeRows((dir / "front.csv").string(), layout, g, front)) {
      return fail("cannot write the CSVs in " + dir.string());
    }
    for (const Row* r : front) {
      Genome genome;
      std::string e;
      if (!applyGenes(seed, space, r->x.genes, genome, &e)) {
        return fail(e);
      }
      const std::string note = "stage-1 search front, generation " + std::to_string(g) +
                               ", individual " + std::to_string(r->x.id) + ": life1 " +
                               num(r->x.objectives[0]) + ", life2 " + num(r->x.objectives[1]);
      if (!saveGenomeFile((dir / "front" / ("ind-" + std::to_string(r->x.id) + ".json")).string(),
                          genome, note, &e)) {
        return fail(e);
      }
    }
    std::ofstream state(dir / "state.txt", std::ios::trunc);
    state << "generation " << g << "\nnext_id " << nextId << "\n";
    for (const auto& [key, value] : settings) {
      state << key << ' ' << value << '\n';
    }
    if (log != nullptr) {
      double best1 = 0.0, best2 = 0.0;
      int flaggedNow = 0;
      for (const Row& r : evaluated) {
        flaggedNow += r.x.flagged ? 1 : 0;
      }
      for (const Row& r : population) {
        if (!r.x.flagged) {
          best1 = std::max(best1, r.x.objectives[0]);
          best2 = std::max(best2, r.x.objectives[1]);
        }
      }
      *log << genName(g) << ": evaluated " << evaluated.size() << " (" << flaggedNow
           << " flagged), front " << front.size() << ", best life1 " << num(best1)
           << ", best life2 " << num(best2) << " (worst over rooms " << layoutRooms
           << ")\n";
      for (const Row* r : front) {
        *log << "  front ind " << r->x.id << ": life1 " << num(r->x.objectives[0]) << ", life2 "
             << num(r->x.objectives[1]) << (r->x.flagged ? " FLAGGED" : "") << '\n';
      }
      log->flush();
    }
    return static_cast<bool>(state);
  };

  // Rank and crowd a population of rows (through nsga2's individuals).
  const auto select = [&](std::vector<Row> pool, std::size_t count) {
    std::vector<nsga2::Individual> xs;
    std::map<std::uint64_t, std::string> tails;
    for (Row& r : pool) {
      tails[r.x.id] = r.breakdown;
      xs.push_back(std::move(r.x));
    }
    xs = nsga2::selectSurvivors(std::move(xs), count);
    std::vector<Row> out;
    for (nsga2::Individual& x : xs) {
      Row r;
      r.breakdown = tails[x.id];
      r.x = std::move(x);
      r.ranked = true;
      out.push_back(std::move(r));
    }
    return out;
  };

  std::vector<Row> population;
  std::uint64_t nextId = 1;
  int generation = 0;
  if (!o.resumeDir.empty()) {
    if (!readPopulation(o.resumeDir, layout, settings, population, generation, nextId, error)) {
      return false;
    }
    // A resume never writes into generations an older run left after the one it resumes (they
    // would stay and mix in where this run stops sooner; QA 2026-11-29 minor 12).
    {
      std::error_code ec;
      if (fs::exists(o.outDir, ec)) {
        for (const auto& entry : fs::directory_iterator(o.outDir, ec)) {
          const std::string name = entry.path().filename().string();
          if (name.rfind("gen-", 0) != 0 || name.size() <= 4) {
            continue;
          }
          char* end = nullptr;
          const long g = std::strtol(name.c_str() + 4, &end, 10);
          if (end != nullptr && *end == '\0' && g > generation) {
            return fail("refusing to resume generation " + std::to_string(generation) + " into " +
                        o.outDir + ": it holds a later generation (" + name +
                        ") of an earlier run; use another --out");
          }
        }
      }
    }
    // The population as it was written (its order and ranks are what the next generation's
    // tournaments draw from).
    if (log != nullptr) {
      *log << "resumed from " << o.resumeDir << " (generation " << generation << ", "
           << population.size() << " individuals, next id " << nextId << ")\n";
    }
  } else {
    // A fresh search never writes into an older run's directory (its later generations would stay
    // and mix in; QA 2026-11-29 minor 12).
    std::error_code ec;
    if (fs::exists(o.outDir, ec)) {
      for (const auto& entry : fs::directory_iterator(o.outDir, ec)) {
        if (entry.path().filename().string().rfind("gen-", 0) == 0) {
          return fail("refusing to start a fresh search in " + o.outDir +
                      ": it holds an earlier run (" + entry.path().filename().string() +
                      "); use another --out or --resume");
        }
      }
    }
    nsga2::Rng rng(nsga2::generationSeed(o.seed, 0));
    std::vector<nsga2::Individual> first =
        nsga2::firstPopulation(seedGenes, bounds, o.nsga, n, nextId, rng);
    std::vector<Row> rows;
    for (nsga2::Individual& x : first) {
      Row r;
      r.x = std::move(x);
      rows.push_back(std::move(r));
    }
    if (!evaluate(rows)) {
      return false;
    }
    population = select(rows, n);
    // The evaluated rows carry the ranks they were given.
    std::map<std::uint64_t, const Row*> ranked;
    for (const Row& r : population) {
      ranked[r.x.id] = &r;
    }
    for (Row& r : rows) {
      if (ranked.count(r.x.id)) {
        r.x.rank = ranked[r.x.id]->x.rank;
        r.x.crowding = ranked[r.x.id]->x.crowding;
        r.ranked = true;
      }
    }
    if (!writeGeneration(0, rows, population, nextId)) {
      return false;
    }
  }
  for (int g = generation + 1; g <= o.generations; ++g) {
    nsga2::Rng rng(nsga2::generationSeed(o.seed, g));
    std::vector<nsga2::Individual> parents;
    for (const Row& r : population) {
      parents.push_back(r.x);
    }
    std::vector<nsga2::Individual> kids =
        nsga2::makeOffspring(parents, bounds, o.nsga, n, g, nextId, rng);
    std::vector<Row> rows;
    for (nsga2::Individual& x : kids) {
      Row r;
      r.x = std::move(x);
      rows.push_back(std::move(r));
    }
    if (!evaluate(rows)) {
      return false;
    }
    std::vector<Row> pool = population;
    pool.insert(pool.end(), rows.begin(), rows.end());
    population = select(std::move(pool), n);
    std::map<std::uint64_t, const Row*> ranked;
    for (const Row& r : population) {
      ranked[r.x.id] = &r;
    }
    for (Row& r : rows) {
      if (ranked.count(r.x.id)) {
        r.x.rank = ranked[r.x.id]->x.rank;
        r.x.crowding = ranked[r.x.id]->x.crowding;
        r.ranked = true;
      }
    }
    if (!writeGeneration(g, rows, population, nextId)) {
      return false;
    }
  }
  return true;
}

}  // namespace evolab::harness
