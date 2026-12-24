// evo-lab-two-socket (Paul 2026-12-24): the two-socket placenta's converter for evolved genomes, and
// the measurements that prove it. A tool only: no sim behaviour changes.
//
//   evo-lab-two-socket migrate-sockets OUTDIR FILE...   convert each FILE's placenta to two sockets,
//                                               into OUTDIR under its own name ("-" for OUTDIR:
//                                               report only, nothing written)
//   evo-lab-two-socket migrate OUTDIR STRAND FILE...   the same, and the default plan's read head:
//                                               a strand of STRAND bytes (-1: none), taste down
//   evo-lab-two-socket same A B                 build both as if born, no copy (entropy 0): the
//                                               same cells, wiring and geometry?
//   evo-lab-two-socket copies N RATE SEED FILE...   N copies of each: how many cannot grow the
//                                               child's first cell off the placenta (dry run)
//   evo-lab-two-socket strand TRIALS FILE N...   what a read-head strand of N bytes costs to build
//                                               and to keep (a command done every tick), and how
//                                               long it lasts with none done
//   evo-lab-two-socket wait FILE ROOM TICKS [break]   one fed parent in a clean room: each
//                                               pregnancy's waits and what they paid; "break"
//                                               blanks the program's first GROW (an empty, endless
//                                               pregnancy)

#include "harness/CleanRoom.hpp"
#include "sim/BuildProgram.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismParthenogenesis.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace evolab;

namespace {

Genome load(const std::string& path) {
  Genome g;
  std::string error;
  if (!loadGenomeFile(path, g, &error)) {
    std::cerr << path << ": " << error << '\n';
    std::exit(2);
  }
  return g;
}

// `strand`: also the default plan's read head (giveReadHeadDefaults).
int migrate(int argc, char** argv, std::optional<std::int32_t> strand) {
  const std::string dir = argv[2];
  const char letters[] = {'J', 'V', 'B', 'F'};
  int done = 0;
  for (int i = strand ? 4 : 3; i < argc; ++i) {
    const std::string in = argv[i];
    const std::string base = in.substr(in.find_last_of("/\\") + 1);
    PlacentaConversion r;
    std::string error;
    const bool ok = twoSocketGenomeFile(in, dir == "-" ? "" : dir + "/" + base, &error, &r, strand);
    std::cout << (ok ? "OK      " : "REFUSED ") << base;
    if (!ok) {
      std::cout << ": " << error << '\n';
      continue;
    }
    ++done;
    std::cout << ": " << r.oldSockets << " sockets, cord " << r.oldCordSocket << "; dropped";
    for (const auto& d : r.dropped) {
      std::cout << ' ' << d.socket << letters[static_cast<int>(d.type)];
      const bool driven = std::any_of(d.drives.begin(), d.drives.end(),
                                      [](std::uint8_t v) { return v > 0; });
      if (driven) {
        std::cout << "(drive";
        for (std::uint8_t v : d.drives) std::cout << ' ' << static_cast<int>(v);
        std::cout << ')';
      }
    }
    std::cout << "; PTR";
    for (const auto& p : r.reaimed) {
      std::cout << " #" << p.pc + 1 << ' ' << p.from << "->" << p.to;
    }
    std::cout << '\n';
  }
  std::cout << done << " of " << argc - (strand ? 4 : 3) << " converted\n";
  return 0;
}

int same(const std::string& a, const std::string& b) {
  Organism body[2];
  const std::string path[2] = {a, b};
  for (int i = 0; i < 2; ++i) {
    const Genome g = load(path[i]);
    body[i].id = 1;
    body[i].handedness = g.organism.handedness;
    const build::AsIfBornBuild r =
        build::buildAsIfBorn(body[i], g, 0.0f, 0.0f, 0.0f, false, kEntropyRate);
    if (!r.built) {
      std::cout << "NOT BUILT " << path[i] << ": " << r.why << '\n';
      return 1;
    }
  }
  const Organism& x = body[0];
  const Organism& y = body[1];
  bool cells = x.nodes.size() == y.nodes.size();
  float apart = 0.0f;
  for (std::size_t i = 0; cells && i < x.nodes.size(); ++i) {
    const SkeletonNode& p = x.nodes[i];
    const SkeletonNode& q = y.nodes[i];
    cells = p.id == q.id && p.neuron == q.neuron && p.socketTypes == q.socketTypes &&
            p.storeCeiling == q.storeCeiling && p.senseThresholds == q.senseThresholds &&
            p.socketHand == q.socketHand &&
            p.energyRegister.templates.size() == q.energyRegister.templates.size();
    for (std::size_t t = 0; cells && t < p.energyRegister.templates.size(); ++t) {
      cells = p.energyRegister.templates[t].drive == q.energyRegister.templates[t].drive;
    }
    apart = std::max({apart, std::abs(p.worldX - q.worldX), std::abs(p.worldZ - q.worldZ),
                      std::abs(p.socketFrameTurn - q.socketFrameTurn)});
  }
  bool wires = x.neuralAxons.size() == y.neuralAxons.size();
  for (std::size_t i = 0; wires && i < x.neuralAxons.size(); ++i) {
    const NeuralAxon& p = x.neuralAxons[i];
    const NeuralAxon& q = y.neuralAxons[i];
    wires = p.srcNodeId == q.srcNodeId && p.dstNodeId == q.dstNodeId &&
            p.srcSocket == q.srcSocket && p.dstSocket == q.dstSocket &&
            (p.uncappedNodeId == 0) == (q.uncappedNodeId == 0) &&
            p.boneRestLength == q.boneRestLength && p.boneMuscle == q.boneMuscle;
    apart = std::max(apart, std::abs(p.boneAngle - q.boneAngle));
  }
  std::cout << (cells && wires ? "SAME " : "DIFFERENT ") << x.nodes.size() << " cells "
            << (cells ? "same" : "DIFFER") << ", " << x.neuralAxons.size() << " axons "
            << (wires ? "same" : "DIFFER") << ", largest position or angle difference " << apart
            << "  " << b << '\n';
  return cells && wires ? 0 : 1;
}

int copies(int argc, char** argv) {
  const int n = std::stoi(argv[2]);
  const float rate = std::stof(argv[3]);
  const Rng base(std::stoull(argv[4]));
  std::cout << "file,copies,no_first_cell,share,cord_moved,program_copied_exactly_among_failures,"
               "not_all_cells\n";
  for (int i = 5; i < argc; ++i) {
    const Genome g = load(argv[i]);
    const std::vector<ProgramGrowth> plan = programGrowths(g);
    const std::uint32_t first = plan.empty() ? 0u : plan.front().locusId;
    const std::uint8_t cord = g.fruiting.placenta.cord.srcSocket;
    int none = 0, moved = 0, exact = 0, partial = 0;
    for (int k = 0; k < n; ++k) {
      Rng rng = base.fork(static_cast<std::uint64_t>(k));
      const Genome c = copyGenomeWithEntropy(g, rng, worldCopyRates(rate));
      const std::vector<ProgramGrowth> grown = programGrowths(c);
      const bool has = std::any_of(grown.begin(), grown.end(),
                                   [&](const ProgramGrowth& p) { return p.locusId == first; });
      none += has ? 0 : 1;
      partial += grown.size() < plan.size() ? 1 : 0;
      moved += c.fruiting.placenta.cord.srcSocket != cord ? 1 : 0;
      exact += !has && c.program.size() == g.program.size() &&
                       std::equal(c.program.begin(), c.program.end(), g.program.begin(),
                                  build::sameInstruction)
                   ? 1
                   : 0;
    }
    std::printf("%s,%d,%d,%.4f,%d,%d,%d\n", argv[i], n, none, static_cast<double>(none) / n, moved,
                exact, partial);
    std::fflush(stdout);
  }
  return 0;
}

int wait(int argc, char** argv) {
  Genome g = load(argv[2]);
  const std::uint64_t seed = std::stoull(argv[3]);
  const std::uint64_t ticks = std::stoull(argv[4]);
  if (argc > 5) {
    // An empty pregnancy: the first GROW made a SEP, so no child cell is built and the first WIRE
    // after it leaves the placenta itself.
    for (build::Instruction& in : g.program) {
      if (in.op == build::Op::Grow) {
        in = build::sep();
        break;
      }
    }
  }
  harness::CleanRoom room(seed, 42, kEntropyRate);
  // A dry run cannot build the broken genome as if born: its parent is the whole genome, its cells
  // carrying the broken plan.
  const Genome whole = load(argv[2]);
  const std::uint32_t id = room.seedGenome(whole, seed);
  if (id == 0) {
    std::cerr << "no body\n";
    return 1;
  }
  if (argc > 5) {
    const auto plan = std::make_shared<const Genome>(g);
    for (SkeletonNode& node : room.population.findById(id)->nodes) {
      node.plan = plan;
    }
  }
  room.feedbag.attach(id);
  struct Kept {
    std::uint32_t placenta = 0;
    std::uint64_t start = 0, end = 0, units = 0;
    build::MachineState builder;
    std::size_t store = 0;
    std::uint64_t outcomeBirths = 0;
  } now;
  int births = 0;
  const auto print = [&](const Kept& k, const char* how) {
    const long long waits = static_cast<long long>(k.builder.waits) + k.builder.roomWaits +
                            k.builder.growthWaits;
    std::printf("placenta %u ticks %llu-%llu %s: executed %d, waits %lld (pay %d room %d growth %d)"
                " x %.2f = %.1f units expected, %llu paid; cells built %s; placenta store %zu\n",
                k.placenta, static_cast<unsigned long long>(k.start),
                static_cast<unsigned long long>(k.end), how, k.builder.executed, waits,
                k.builder.waits, k.builder.roomWaits, k.builder.growthWaits,
                build::BuildMachine::instructionPrice(kEntropyRate),
                waits * static_cast<double>(build::BuildMachine::instructionPrice(kEntropyRate)),
                static_cast<unsigned long long>(k.units), k.builder.lengths.size() > 1 ? "yes" : "none",
                k.store);
  };
  for (std::uint64_t t = 1; t <= ticks; ++t) {
    room.step();
    const ReproductionPassReport& rep = room.population.lastReproductionReport();
    births += rep.births;
    const Organism* parent = room.population.findByLineage(id);
    const BudState* bud =
        parent != nullptr && !parent->buds.empty() ? &parent->buds.front() : nullptr;
    if (now.placenta != 0 && (bud == nullptr || bud->placentaNodeId != now.placenta)) {
      now.end = t;
      print(now, rep.births > 0 ? "BORN" : "ended unborn");
      now = Kept{};
    }
    if (bud != nullptr) {
      if (now.placenta == 0) {
        now.placenta = bud->placentaNodeId;
        now.start = t;
      }
      now.end = t;
      now.units += rep.waitUnits;
      now.builder = bud->builder;
      const SkeletonNode* p = parent->findNode(now.placenta);
      now.store = p != nullptr ? p->store.size() : 0;
    }
    if (parent == nullptr || (births > 0 && argc <= 5)) {
      break;
    }
  }
  if (now.placenta != 0) {
    print(now, "still going");
  }
  std::printf("births %d; ledger: %llu ticks, %llu with drift, worst %lld, cell ledgers bad %llu\n",
              births, static_cast<unsigned long long>(room.auditTicks),
              static_cast<unsigned long long>(room.auditBadTicks),
              static_cast<long long>(room.auditWorst),
              static_cast<unsigned long long>(room.ledgerBadCellTicks));
  return 0;
}

// What a strand of N bytes costs and how long it lasts: the simulator's own functions, run.
int strand(int argc, char** argv) {
  const int trials = std::stoi(argv[2]);
  const Genome g = load(argv[3]);
  FruitingGenes factory = g.fruiting;
  factory.placenta.headStrand = 0;
  const std::uint32_t bare = placentaBuildBytes(factory, kEntropyRate);
  std::cout << "N,build_units,upkeep_per_day,mean_timeout_days,sd_days\n";
  for (int i = 4; i < argc; ++i) {
    const std::int32_t n = std::stoi(argv[i]);
    factory.placenta.headStrand = n;
    const std::uint32_t build = placentaBuildBytes(factory, kEntropyRate) - bare;
    Organism o;
    SkeletonNode placenta = placentaCellOf(factory);
    placenta.id = 1;
    placenta.structuralMass = static_cast<std::uint32_t>(n);
    placenta.store.assign(static_cast<std::size_t>(n) * 10u + 1000u, 128);
    o.nodes.push_back(placenta);
    BudState bud;
    bud.placentaNodeId = 1;
    bud.genome.fruiting = factory;
    bud.headStrand = n;
    o.buds.push_back(bud);
    const Rng base(20261224);
    std::uint64_t tick = 0;
    const int days = 10;
    const std::size_t store = o.nodes[0].store.size();
    for (; tick < static_cast<std::uint64_t>(days) * kTicksPerDay; ++tick) {
      build::decayHeadStrand(o, 0, kEntropyRate, base.fork(tick));
      build::restoreHeadStrand(o, 0);
    }
    const double upkeep = static_cast<double>(store - o.nodes[0].store.size()) / days;
    double sum = 0.0, squares = 0.0;
    for (int k = 0; k < trials; ++k) {
      o.buds[0].headStrand = n;
      std::uint64_t lasted = 0;
      while (o.buds[0].headStrand > 0) {
        build::decayHeadStrand(o, 0, kEntropyRate, base.fork(++tick));
        ++lasted;
      }
      const double d = static_cast<double>(lasted) / static_cast<double>(kTicksPerDay);
      sum += d;
      squares += d * d;
    }
    const double mean = sum / trials;
    std::printf("%d,%u,%.0f,%.2f,%.2f\n", n, build, upkeep, mean,
                std::sqrt(std::max(0.0, squares / trials - mean * mean)));
    std::fflush(stdout);
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 4 && std::string(argv[1]) == "strand") return strand(argc, argv);
  const std::string mode = argc > 1 ? argv[1] : "";
  if (mode == "migrate-sockets" && argc > 3) return migrate(argc, argv, std::nullopt);
  if (mode == "migrate" && argc > 4) return migrate(argc, argv, std::stoi(argv[3]));
  if (mode == "same" && argc == 4) return same(argv[2], argv[3]);
  if (mode == "copies" && argc > 5) return copies(argc, argv);
  if (mode == "wait" && argc > 4) return wait(argc, argv);
  std::cerr << "usage: evo-lab-two-socket migrate OUTDIR|- STRAND FILE... | migrate-sockets OUTDIR|- FILE... | same A B | "
               "copies N RATE SEED FILE... | wait FILE ROOM TICKS [break]\n";
  return 2;
}
