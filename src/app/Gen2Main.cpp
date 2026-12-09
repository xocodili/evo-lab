// evo-lab-gen2: the second-generation test (life 4c, Stage3.hpp runSecondGeneration) on any genome,
// without the test framework (for the search's winners). Headless; one room after another, or
// several at once with --threads.
//
//   evo-lab-gen2 --genome PATH [--rooms 1001,2002,...] [--entropy-rate 0.03] [--ticks 60000]
//                [--health-ticks 5400] [--terrain-seed 42 | --terrain-from-room]
//                [--csv PREFIX] [--threads N]
//
// Defaults: life 4c's 8 rooms (1001 ... 8008) at 3%, 60,000 ticks at most, the health bar at
// 3 days. --csv PREFIX writes PREFIX_rooms.csv (one row per room) and PREFIX_lineage.csv (one row
// per organism). Exit code 0 when every room ran with the ledger law held, 1 otherwise.

#include "harness/Stage1.hpp"
#include "harness/Stage3.hpp"
#include "sim/GenomeIO.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace h = evolab::harness;

namespace {

void usage() {
  std::cout << "evo-lab-gen2 --genome PATH [--rooms A,B,...] [--entropy-rate X] [--ticks N]\n"
               "             [--health-ticks N] [--terrain-seed N | --terrain-from-room]\n"
               "             [--csv PREFIX] [--threads N]\n"
               "The second-generation test (life 4c): the parent and its children fed, the\n"
               "grandchildren not; every child and grandchild counted; health = all four cell\n"
               "types alive N ticks after birth (default 5,400). Defaults: rooms 1001,...,8008,\n"
               "entropy 0.03, 60,000 ticks.\n";
}

std::vector<std::uint64_t> parseList(const std::string& text) {
  std::vector<std::uint64_t> out;
  std::stringstream in(text);
  std::string item;
  while (std::getline(in, item, ',')) {
    if (!item.empty()) {
      out.push_back(std::stoull(item));
    }
  }
  return out;
}

}  // namespace

int main(int argc, char** argv) {
  std::string genomePath;
  std::string csvPrefix;
  std::vector<std::uint64_t> rooms = {1001, 2002, 3003, 4004, 5005, 6006, 7007, 8008};
  float rate = 0.03f;
  int threads = 1;
  h::Stage1Params params;
  h::SecondGenerationParams gen;
  try {
    for (int i = 1; i < argc; ++i) {
      const std::string arg = argv[i];
      auto next = [&]() -> std::string {
        if (i + 1 >= argc) {
          throw std::runtime_error(arg + " needs a value");
        }
        return argv[++i];
      };
      if (arg == "--help" || arg == "-h") {
        usage();
        return 0;
      } else if (arg == "--genome") {
        genomePath = next();
      } else if (arg == "--rooms") {
        rooms = parseList(next());
      } else if (arg == "--entropy-rate") {
        rate = std::stof(next());
      } else if (arg == "--ticks") {
        gen.maxTicks = std::stoull(next());
      } else if (arg == "--health-ticks") {
        gen.healthTicks = std::stoull(next());
      } else if (arg == "--terrain-seed") {
        params.terrainSeed = std::stoull(next());
      } else if (arg == "--terrain-from-room") {
        params.terrainFromRoom = true;
      } else if (arg == "--csv") {
        csvPrefix = next();
      } else if (arg == "--threads") {
        threads = std::max(1, std::stoi(next()));
      } else {
        throw std::runtime_error("unknown option " + arg);
      }
    }
    if (genomePath.empty()) {
      throw std::runtime_error("--genome is required");
    }
    if (rooms.empty()) {
      throw std::runtime_error("--rooms is empty");
    }
    if (!(rate > 0.0f && rate < 1.0f)) {
      throw std::runtime_error("--entropy-rate must be in (0, 1)");
    }
  } catch (const std::exception& e) {
    std::cerr << "evo-lab-gen2: " << e.what() << "\n";
    usage();
    return 2;
  }
  evolab::Genome genome;
  std::string error;
  if (!evolab::loadGenomeFile(genomePath, genome, &error)) {
    std::cerr << "evo-lab-gen2: cannot load " << genomePath << ": " << error << "\n";
    return 2;
  }
  std::cout << "second generation: " << genomePath << ", " << rooms.size() << " rooms at "
            << h::entropyRateLabel(rate) << ", up to " << gen.maxTicks << " ticks, health at "
            << gen.healthTicks << " ticks\n"
            << std::flush;

  std::vector<h::SecondGenerationRun> runs(rooms.size());
  std::vector<double> seconds(rooms.size(), 0.0);
  std::atomic<std::size_t> nextRoom{0};
  std::mutex printing;
  auto worker = [&]() {
    for (std::size_t i = nextRoom++; i < rooms.size(); i = nextRoom++) {
      const auto start = std::chrono::steady_clock::now();
      runs[i] = h::runSecondGeneration(genome, params, rooms[i], rate, gen);
      seconds[i] =
          std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
      std::lock_guard<std::mutex> lock(printing);
      std::cout << h::formatSecondGeneration(runs[i]) << "    (" << seconds[i] << " s)\n"
                << std::flush;
    }
  };
  std::vector<std::thread> pool;
  for (int t = 1; t < threads; ++t) {
    pool.emplace_back(worker);
  }
  worker();
  for (std::thread& t : pool) {
    t.join();
  }
  if (!csvPrefix.empty()) {
    h::writeSecondGenerationRoomsCsv(csvPrefix + "_rooms.csv", runs, seconds);
    h::writeSecondGenerationLineageCsv(csvPrefix + "_lineage.csv", runs);
  }
  bool lawful = true;
  int children = 0, childrenHealthy = 0, childrenPlacenta = 0, childrenBirthed = 0;
  int grandchildren = 0, grandchildrenHealthy = 0, parentsAlive = 0;
  for (const h::SecondGenerationRun& r : runs) {
    lawful = lawful && r.seeded && r.auditBadTicks == 0 && r.ledgerBadCellTicks == 0;
    children += r.count(1);
    childrenHealthy += r.healthy(1);
    childrenPlacenta += r.reached(1, h::ReproStage::Placenta);
    childrenBirthed += r.reached(1, h::ReproStage::Born);
    grandchildren += r.count(2);
    grandchildrenHealthy += r.healthy(2);
    parentsAlive += r.parentAliveAtEnd() ? 1 : 0;
  }
  std::cout << "summary: parents alive " << parentsAlive << "/" << runs.size() << "; children "
            << children << " (healthy at day 3 " << childrenHealthy << ", reached a placenta "
            << childrenPlacenta << ", birthed " << childrenBirthed << "); grandchildren "
            << grandchildren << " (healthy at day 3 " << grandchildrenHealthy << "); ledger "
            << (lawful ? "held" : "BROKEN") << "\n";
  return lawful ? 0 : 1;
}
