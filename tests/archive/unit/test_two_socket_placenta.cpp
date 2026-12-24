// The two-socket placenta and the price of waiting (Paul 2026-12-24):
//   - a new placenta has two sockets, 0 the join and 1 the cord; a genome file keeps its own;
//   - every step the builder head waits pays the instruction price from the placenta;
//   - twoSocketPlacenta converts an evolved genome, or refuses it with a reason.
//   - the read head (Paul 2026-12-24): the placenta's organ, its price, its strand and timeout.
// Built with the placenta tests (EVOLAB_PLACENTA_TESTS, tests/archive/placenta/CMakeLists.txt); the
// fixture is test_placenta_on_mother.cpp's.

#include "sim/AxonGrowth.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/BuildProgram.hpp"
#include "sim/CamperCheckpoint.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace evolab;

constexpr float kCell = kWorldCellSize;
constexpr float kHeight = kTerrainHeightScale;
constexpr float kRate = 0.03f;

TideConfig stillWater() {
  TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

EnergonConfig noSupply() {
  EnergonConfig config;
  config.supply = 0.0f;
  return config;
}

void fill(SkeletonNode& cell, std::size_t bytes) {
  cell.store.insert(cell.store.end(), bytes, std::uint8_t{0x5A});
}

struct Womb {
  BarrenWorld world{42, 128, Tide(stillWater())};
  EnergonField field{42, noSupply()};
  std::vector<Organism> population;
  std::uint32_t nextId = 1000;

  Womb() {
    // The first wet site with a clear 6-cell disc around it.
    const int res = world.heightmap().resolution;
    const float half = static_cast<float>(res - 1) * kCell * 0.5f;
    CellPopulation seeded;
    bool placed = false;
    for (float x = -half + 10.0f; x <= half - 10.0f && !placed; x += kCell * 2.0f) {
      for (float z = -half + 10.0f; z <= half - 10.0f && !placed; z += kCell * 2.0f) {
        bool clear = true;
        for (int i = 0; i < 16 && clear; ++i) {
          const float a = static_cast<float>(i) * 6.2831853f / 16.0f;
          clear = world.isWetWorld(x + std::sin(a) * 6.0f * kCell,
                                   z + std::cos(a) * 6.0f * kCell, kCell);
        }
        if (clear && world.isWetWorld(x, z, kCell)) {
          placed = seeded.seedCamperAt(world, kCell, kHeight, x, z, 42);
        }
      }
    }
    REQUIRE(placed);
    population = seeded.organisms();
    REQUIRE(population.size() == 1);
  }

  Organism& mother() { return population.front(); }

  // The test-only forced start (initiateBud), copied without entropy so the bud is the kite.
  void startBud() {
    Organism& o = mother();
    SkeletonNode* hub = o.findNode(o.computerNodeId);
    REQUIRE(hub != nullptr);
    // Just what the forced start needs: the hub keeps room for the refunds (D236).
    fill(*hub, placentaBuildBytes(o.fruiting, kRate) + 64);
    ParthenogenesisPassOptions options;
    options.copyRates = GenomeCopyRates(0.0f, 0.0f);
    Rng rng(11);
    REQUIRE(initiateBud(o, o.computerNodeId, kCell, 1, kRate, rng, options));
    REQUIRE(o.buds.size() == 1);
    SkeletonNode* placenta = o.findNode(o.buds.front().placentaNodeId);
    REQUIRE(placenta != nullptr);
    fill(*placenta, 300000);  // its store pays the head's instructions
  }
};

Genome oldKite() {
  Genome g;
  std::string error;
  REQUIRE(loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/library/archive/gen0-kite-8socket-placenta.json", g, &error));
  return g;
}

std::size_t firstPtr(const Genome& g) {
  for (std::size_t i = 0; i < g.program.size(); ++i) {
    if (g.program[i].op == build::Op::Ptr) return i;
  }
  FAIL("no PTR");
  return 0;
}

// `n` waiting steps of the bud's head: every one a wait that paid what it says, from the placenta,
// as entropy, and moved nothing else. Returns what they paid.
std::uint64_t waitSteps(Organism& o, int n) {
  SkeletonNode& placenta = *o.findNode(o.buds.front().placentaNodeId);
  const std::size_t store = placenta.store.size();
  const std::uint64_t spent = placenta.ledgerSpent;
  const std::uint64_t entropy = o.ledgerEntropy;
  const std::size_t cells = o.nodes.size();
  const std::size_t axons = o.neuralAxons.size();
  const build::MachineState before = o.buds.front().builder;
  std::uint64_t paid = 0;
  int waited = 0;
  for (int i = 0; i < n; ++i) {
    const build::BudStep s = build::stepBud(o, 0, kRate, Rng(5));
    waited += s.outcome == build::StepOutcome::Waited ? 1 : 0;
    paid += s.waitPaid;
  }
  CHECK(waited == n);
  CHECK(store - placenta.store.size() == paid);
  CHECK(placenta.ledgerSpent - spent == paid);
  CHECK(o.ledgerEntropy - entropy == paid);
  CHECK(placenta.debtBytes == 0);
  CHECK(o.nodes.size() == cells);
  CHECK(o.neuralAxons.size() == axons);
  const build::MachineState& after = o.buds.front().builder;
  CHECK(after.executed == before.executed);
  CHECK(after.head.pc == before.head.pc);
  return paid;
}

// 0.03 a step on average: within five standard deviations of n draws.
void checkPrice(std::uint64_t paid, int n) {
  const double p = build::BuildMachine::instructionPrice(kRate);
  CHECK(std::abs(static_cast<double>(paid) - n * p) < 5.0 * std::sqrt(n * p * (1.0 - p)));
}

}  // namespace

TEST_CASE("two sockets 1: a new placenta has its join and its cord, and the program follows",
          "[twosocket][part][gate1]") {
  const Genome g = gen0SpawnGenome(42, kCell, kRate);
  const LocusGenes& cell = g.fruiting.placenta.cell;
  CHECK(cell.socketTypes == SocketTypes{SocketType::Junction, SocketType::Junction});
  CHECK(g.fruiting.placenta.cord.srcSocket == 1);
  REQUIRE(cell.energyRegister.templates.size() == 2);
  for (const RegisterTemplate& t : cell.energyRegister.templates) {
    CHECK(t.drive.size() == 2);
    CHECK(t.expected.size() == 3);
    CHECK(t.care.size() == 3);
  }
  CHECK(cell.energyRegister.templates[0].drive == SocketLevels{0, 63});
  CHECK(cell.energyRegister.templates[1].drive == SocketLevels{0, 0});
  for (const LocusGenes& locus : g.loci) {
    CHECK(socketCount(locus) == kRegisterSocketCount);  // every other cell keeps its base
  }
  Genome p = g;
  convertToProgramGenome(p);
  CHECK(p.program[firstPtr(p)].a == 1);
  const std::vector<ProgramGrowth> tree = programGrowths(p);
  REQUIRE(tree.size() == 4);
  CHECK(tree.front().parentId == 0);
  CHECK(tree.front().parentSocket == 1);
  // Opposite each other: the cord's socket is where 4 of 8 was.
  CHECK(socketLocalTurn(1, 2) == socketLocalTurn(4, 8));
}

TEST_CASE("two sockets 2: the count and the types stay heritable", "[twosocket][part][gate1]") {
  const Genome g = gen0SpawnGenome(42, kCell, kRate);
  int more = 0, retyped = 0;
  for (int k = 0; k < 400; ++k) {
    Rng rng = Rng(9).fork(static_cast<std::uint64_t>(k));
    const Genome c = copyGenomeWithEntropy(g, rng, worldCopyRates(0.2f));
    const SocketTypes& types = c.fruiting.placenta.cell.socketTypes;
    CHECK(types.size() >= 2);  // the join and the held cord socket are never deleted (D92)
    more += types.size() > 2 ? 1 : 0;
    retyped += std::any_of(types.begin(), types.end(),
                           [](SocketType t) { return t != SocketType::Junction; }) ? 1 : 0;
  }
  CHECK(more > 0);
  CHECK(retyped > 0);
}

TEST_CASE("two sockets 3: a genome file keeps the placenta it carries", "[twosocket][part][gate1]") {
  const Genome g = oldKite();
  CHECK(g.fruiting.placenta.cell.socketTypes.size() == 8);
  CHECK(g.fruiting.placenta.cord.srcSocket == 4);
  CHECK(g.program[firstPtr(g)].a == 4);
}

TEST_CASE("waiting 1: a WIRE's growth wait pays the instruction price", "[twosocket][part][gate1]") {
  Womb w;
  w.startBud();
  Organism& o = w.mother();
  bool held = false;
  for (int i = 0; i < 100 && !held; ++i) {
    held = build::stepBud(o, 0, kRate, Rng(5)).growthWait;  // no push runs: it never grows
  }
  REQUIRE(held);
  const int n = 20000;
  checkPrice(waitSteps(o, n), n);
  CHECK(o.buds.front().builder.growthWaits == n + 1);
}

TEST_CASE("waiting 2: a GROW with no room, and one it cannot afford, pay the same",
          "[twosocket][part][gate1]") {
  Womb w;
  w.startBud();
  Organism& o = w.mother();
  SkeletonNode& placenta = *o.findNode(o.buds.front().placentaNodeId);
  while (o.buds.front().genome.program[static_cast<std::size_t>(o.buds.front().builder.head.pc)].op !=
         build::Op::Grow) {
    REQUIRE(build::stepBud(o, 0, kRate, Rng(5)).outcome == build::StepOutcome::Executed);
  }
  const int n = 20000;
  SECTION("no room") {
    // A cell of the mother on the spot where the mouth would be born.
    const SkeletonNode& hub = *o.findNode(o.buds.front().hubNodeId);
    SkeletonNode* other = nullptr;
    for (SkeletonNode& node : o.nodes) {
      if (node.neuron == NeuronType::Actuator) other = &node;
    }
    REQUIRE(other != nullptr);
    other->worldX = 2.0f * placenta.worldX - hub.worldX;
    other->worldZ = 2.0f * placenta.worldZ - hub.worldZ;
    checkPrice(waitSteps(o, n), n);
    CHECK(o.buds.front().builder.roomWaits == n);
  }
  SECTION("no money: enough for the wait, not for the GROW") {
    placenta.store.resize(2000);
    checkPrice(waitSteps(o, n), n);
    CHECK(o.buds.front().builder.waits == n);
  }
  SECTION("nothing at all: nothing taken, nothing owed, the head waits on") {
    placenta.store.clear();
    CHECK(waitSteps(o, 1000) == 0);
    CHECK(o.buds.front().builder.waits == 1000);
  }
}

TEST_CASE("waiting 3: a halted head takes no step and pays nothing", "[twosocket][part][gate1]") {
  Womb w;
  w.startBud();
  Organism& o = w.mother();
  o.buds.front().genome.program = {build::sep()};
  REQUIRE(build::stepBud(o, 0, kRate, Rng(5)).outcome == build::StepOutcome::Executed);
  REQUIRE(build::stepBud(o, 0, kRate, Rng(5)).outcome == build::StepOutcome::Halted);
  const SkeletonNode& placenta = *o.findNode(o.buds.front().placentaNodeId);
  const std::size_t store = placenta.store.size();
  for (int i = 0; i < 1000; ++i) {
    CHECK(build::stepBud(o, 0, kRate, Rng(5)).outcome == build::StepOutcome::Halted);
  }
  CHECK(placenta.store.size() == store);
}

TEST_CASE("converter 1: join and cord kept, the rest dropped, the PTR re-aimed",
          "[twosocket][part][gate1]") {
  Genome g = oldKite();
  RegisterTemplate& t = g.fruiting.placenta.cell.energyRegister.templates[1];
  t.drive = {7, 1, 2, 3, 40, 5, 15, 0};
  g.fruiting.placenta.cell.socketTypes[6] = SocketType::BudSite;
  const Genome old = g;
  const PlacentaConversion r = twoSocketPlacenta(g);
  INFO(r.why);
  REQUIRE(r.converted);
  CHECK(r.oldSockets == 8);
  CHECK(r.oldCordSocket == 4);
  REQUIRE(r.dropped.size() == 6);
  CHECK(r.dropped[4].socket == 6);
  CHECK(r.dropped[4].type == SocketType::BudSite);
  CHECK(r.dropped[4].drives == std::vector<std::uint8_t>{0, 15});
  REQUIRE(r.reaimed.size() == 1);
  CHECK(r.reaimed[0].from == 4);
  CHECK(r.reaimed[0].to == 1);
  const LocusGenes& cell = g.fruiting.placenta.cell;
  const RegisterTemplate& was = old.fruiting.placenta.cell.energyRegister.templates[1];
  CHECK(cell.socketTypes.size() == 2);
  CHECK(cell.energyRegister.templates[1].drive == SocketLevels{7, 40});
  CHECK(cell.energyRegister.templates[1].expected[2] == was.expected[5]);
  CHECK(cell.energyRegister.templates[1].care[2] == was.care[5]);
  // Nothing else: put the placenta and the one PTR back and it is the old genome, byte for byte.
  Genome back = g;
  back.fruiting.placenta = old.fruiting.placenta;
  back.program[r.reaimed[0].pc].a = 4;
  CHECK(genomeToJson(back) == genomeToJson(old));
  // Converted again: nothing left to do.
  const std::string text = genomeToJson(g);
  const PlacentaConversion twice = twoSocketPlacenta(g);
  CHECK(twice.converted);
  CHECK(twice.dropped.empty());
  CHECK(twice.reaimed.empty());
  CHECK(genomeToJson(g) == text);
}

TEST_CASE("converter 2: refuses what it cannot map, and leaves it alone", "[twosocket][part][gate1]") {
  Genome g = oldKite();
  const std::size_t at = firstPtr(g);
  const auto refused = [](Genome genome, const std::string& word) {
    const std::string text = genomeToJson(genome);
    const PlacentaConversion r = twoSocketPlacenta(genome);
    INFO(r.why);
    CHECK_FALSE(r.converted);
    CHECK(r.why.find(word) != std::string::npos);
    CHECK(genomeToJson(genome) == text);
  };
  SECTION("the program misses the cord") {
    g.program[at].a = 3;
    refused(g, "does not grow the child off the cord");
  }
  SECTION("a PTR that stops on a socket that goes") {
    g.program[at].a = 3;
    g.program.insert(g.program.begin() + static_cast<std::ptrdiff_t>(at) + 1, build::ptr(1));
    refused(g, "neither its join nor its cord");
  }
  SECTION("a SET on a socket that goes") {
    build::GenePath vent;
    vent.kind = build::GeneKind::Drive;
    vent.offset = 2;
    g.program.insert(g.program.begin(), build::set(vent, 9.0f));
    refused(g, "a placenta socket that goes");
  }
  SECTION("no cord socket") {
    g.fruiting.placenta.cord.srcSocket = 0;
    refused(g, "no cord socket");
  }
  SECTION("no program") {
    g.program.clear();
    const PlacentaConversion r = twoSocketPlacenta(g);
    CHECK_FALSE(r.converted);
    CHECK(r.why == "no program");
  }
}

TEST_CASE("converter 3: one PTR on two cells is re-aimed only if one turn fits both",
          "[twosocket][part][gate1]") {
  // LOOP 2 { PTR 4; GROW mouth; TO }: the PTR runs on the placenta (8 sockets, now 2), then on the
  // mouth (its own 8). No turn is odd for the one and 4 of 8 for the other.
  Genome g = oldKite();
  REQUIRE(g.program[0].op == build::Op::Ptr);
  REQUIRE(g.program[1].op == build::Op::Grow);
  REQUIRE(g.program[2].op == build::Op::To);
  build::Program p = {build::loop(2), g.program[0], g.program[1], g.program[2], build::loopEnd()};
  Genome even = g;
  even.program = p;
  even.program.push_back(build::birth());
  const PlacentaConversion r = twoSocketPlacenta(even);
  CHECK_FALSE(r.converted);
  CHECK(r.why.find("no one turn") != std::string::npos);
}

// --- The read head ------------------------------------------------------------------------------

namespace {

// A bud whose placenta's strand has `n` bytes (kNoHeadStrand: none).
void startStrandBud(Womb& w, std::int32_t n) {
  Organism& o = w.mother();
  Genome plan = *o.findNode(o.computerNodeId)->plan;
  plan.fruiting.placenta.headStrand = n;
  const auto shared = std::make_shared<const Genome>(plan);
  for (SkeletonNode& node : o.nodes) {
    node.plan = shared;
  }
  fill(*o.findNode(o.computerNodeId), static_cast<std::size_t>(std::max(0, n)));
  w.startBud();
  REQUIRE(o.buds.front().headStrand == n);
}

std::uint64_t structureOf(const Organism& o) {
  return o.findNode(o.buds.front().placentaNodeId)->structuralMass;
}

}  // namespace

TEST_CASE("read head 1: an organ the size of a seed sense, built and rented", "[readhead][part][gate1]") {
  const Genome g = gen0SpawnGenome(42, kCell, kRate);
  SkeletonNode with = placentaCellOf(g.fruiting);
  REQUIRE(with.readHead);
  SkeletonNode without = with;
  without.readHead = false;
  CHECK(capacity::specialtySize(with, 1, kRate).readHead == 1.0f);
  CHECK(capacity::specialtySize(without, 1, kRate).readHead == 0.0f);
  const float build = capacity::specialtyBuildCost(with, 1, kRate) -
                      capacity::specialtyBuildCost(without, 1, kRate);
  CHECK(std::abs(build - static_cast<float>(kParthenogenesisStepBasalCost)) < 0.01f);
  const float rent =
      stem::cellBasalPerTick(with, kRate) - stem::cellBasalPerTick(without, kRate);
  CHECK(std::abs(rent - static_cast<float>(kStemCellBasalCostPerTick)) < 1.0e-4f);
  // Nothing else has one.
  const Womb w;
  for (const SkeletonNode& node : w.population.front().nodes) {
    CHECK_FALSE(node.readHead);
  }
}

TEST_CASE("read head 2: a genome with no strand has no timeout and never gains one",
          "[readhead][part][gate1]") {
  Genome g = oldKite();
  CHECK(g.fruiting.placenta.headStrand == kNoHeadStrand);
  CHECK(genomeToJson(g).find("headStrand") == std::string::npos);
  for (int k = 0; k < 200; ++k) {
    Rng rng = Rng(3).fork(static_cast<std::uint64_t>(k));
    CHECK(copyGenomeWithEntropy(g, rng, worldCopyRates(0.4f)).fruiting.placenta.headStrand ==
          kNoHeadStrand);
  }
  g.fruiting.placenta.headStrand = 5;
  Genome again;
  std::string error;
  REQUIRE(genomeFromJson(genomeToJson(g), again, &error));
  CHECK(again.fruiting.placenta.headStrand == 5);
  // Step E (Paul 2026-12-24): a factor in [1 - r, 1 + r] at every copy, whole bytes, mean kept.
  for (const int n : {1, 5, 789, 10000}) {
    g.fruiting.placenta.headStrand = n;
    const int copies = 4000;
    double sum = 0.0;
    int up = 0, down = 0;
    for (int k = 0; k < copies; ++k) {
      Rng rng = Rng(3).fork(static_cast<std::uint64_t>(k));
      const int c = copyGenomeWithEntropy(g, rng, worldCopyRates(kRate)).fruiting.placenta.headStrand;
      CHECK(c >= static_cast<int>(std::floor(0.97 * n - 1.0e-3)));
      CHECK(c <= static_cast<int>(std::ceil(1.03 * n + 1.0e-3)));
      sum += c;
      up += c > n ? 1 : 0;
      down += c < n ? 1 : 0;
    }
    INFO("N " << n << " mean " << sum / copies << " up " << up << " down " << down);
    // sd of one copy: the uniform factor's and the rounding's (at most half a byte).
    const double sd = std::sqrt(std::pow(0.06 * n, 2) / 12.0 + 0.25);
    CHECK(std::abs(sum / copies - n) < 5.0 * sd / std::sqrt(copies));
    CHECK(up > 0);
    CHECK(down > 0);
    if (n >= 789) CHECK(up + down > copies * 9 / 10);  // it moves at nearly every copy
  }
  // 0 stays 0.
  g.fruiting.placenta.headStrand = 0;
  for (int k = 0; k < 2000; ++k) {
    Rng rng = Rng(3).fork(static_cast<std::uint64_t>(k));
    CHECK(copyGenomeWithEntropy(g, rng, worldCopyRates(kRate)).fruiting.placenta.headStrand == 0);
  }
  Rng still(1);
  g.fruiting.placenta.headStrand = 789;
  CHECK(copyGenomeWithEntropy(g, still, GenomeCopyRates(0.0f, 0.0f)).fruiting.placenta.headStrand == 789);
}

TEST_CASE("read head 3: the strand rots as food does, its bytes entropy, and is made again",
          "[readhead][part][gate1]") {
  Womb w;
  startStrandBud(w, 64);
  Organism& o = w.mother();
  SkeletonNode& placenta = *o.findNode(o.buds.front().placentaNodeId);
  const std::uint64_t whole = structureOf(o);
  const std::uint64_t entropy = o.ledgerEntropy;
  const std::uint64_t half = kTicksPerDay;  // D242: half-life one day at the default dial
  for (std::uint64_t t = 0; t < half; ++t) {
    build::decayHeadStrand(o, 0, kRate, Rng(100 + t));
  }
  const int left = o.buds.front().headStrand;
  CHECK(left > 16);  // 32 expected, sd 4
  CHECK(left < 48);
  CHECK(structureOf(o) == whole - static_cast<std::uint64_t>(64 - left));
  CHECK(o.ledgerEntropy - entropy == static_cast<std::uint64_t>(64 - left));
  const std::size_t store = placenta.store.size();
  build::restoreHeadStrand(o, 0);
  CHECK(o.buds.front().headStrand == 64);
  CHECK(store - placenta.store.size() == static_cast<std::size_t>(64 - left));
  CHECK(structureOf(o) == whole);
  // A store that holds less makes what it can.
  for (std::uint64_t t = 0; t < half; ++t) {
    build::decayHeadStrand(o, 0, kRate, Rng(9000 + t));
  }
  const int again = o.buds.front().headStrand;
  placenta.store.resize(3);
  build::restoreHeadStrand(o, 0);
  CHECK(o.buds.front().headStrand == again + 3);
  CHECK(placenta.store.empty());
}

TEST_CASE("read head 4: only a command done counts", "[readhead][part][gate1]") {
  Womb w;
  startStrandBud(w, 64);
  Organism& o = w.mother();
  bool held = false;
  int executed = 0, succeeded = 0;
  for (int i = 0; i < 100 && !held; ++i) {
    const build::BudStep s = build::stepBud(o, 0, kRate, Rng(5));
    held = s.growthWait;
    executed += s.outcome == build::StepOutcome::Executed && !s.fizzled ? 1 : 0;
    succeeded += s.succeeded ? 1 : 0;
    CHECK_FALSE((s.outcome == build::StepOutcome::Waited && s.succeeded));
  }
  REQUIRE(held);
  CHECK(succeeded == executed - 1);  // the WIRE laid its cone: not done yet
  // Its axon complete (by hand): the step that finds it so counts.
  for (NeuralAxon& a : o.neuralAxons) {
    if (a.id == o.buds.front().builder.wireHoldAxon) {
      a.uncappedNodeId = 0;
      a.dstNodeId = o.buds.front().placentaNodeId;
      a.growing = false;
      a.boneRestLength = axonReach(a);
    }
  }
  CHECK(build::stepBud(o, 0, kRate, Rng(5)).succeeded);
  // A fizzle does not count.
  o.buds.front().builder.wireHoldAxon = 0;
  o.buds.front().genome.program = {build::jmp(7)};
  o.buds.front().builder.head.pc = 0;
  const build::BudStep fizzle = build::stepBud(o, 0, kRate, Rng(5));
  CHECK(fizzle.fizzled);
  CHECK_FALSE(fizzle.succeeded);
}

TEST_CASE("read head 5: at zero the head snips, by BIRTH's path, and the books balance",
          "[readhead][part][gate1]") {
  Womb w;
  startStrandBud(w, 4);
  // An empty pregnancy: the program is over at once, so nothing is ever done again.
  w.mother().buds.front().genome.program = {build::sep()};
  const std::uint32_t placentaId = w.mother().buds.front().placentaNodeId;
  bool ended = false;
  int ticks = 0;
  for (; ticks < 40000 && !ended; ++ticks) {
    w.world.tick();
    const ReproductionPassReport r = tickParthenogenesisPass(
        w.population, w.field, w.world, kCell, kHeight, static_cast<std::uint64_t>(ticks), w.nextId);
    REQUIRE(r.energyDrift == 0);
    if (r.budsTimedOut > 0) {
      ended = true;
      REQUIRE(r.budEnds.size() == 1);
      CHECK(r.budEnds.front().result.reason == BudEndReason::TimedOut);
      CHECK(std::string(budEndReasonName(BudEndReason::TimedOut)) == "timed_out");
      CHECK_FALSE(r.budEnds.front().result.born);
    }
  }
  REQUIRE(ended);
  CHECK(ticks > 100);
  Organism& o = w.mother();
  CHECK(o.buds.empty());
  REQUIRE(o.findNode(placentaId) != nullptr);
  CHECK(o.findNode(placentaId)->deathStage == CellDeathStage::Dying);  // like any cell
  CHECK_FALSE(o.findNode(placentaId)->readHead);  // no bud, no organ, no rent
}

TEST_CASE("read head 5b: the world's pass makes the strand again when a command is done",
          "[readhead][part][gate1]") {
  Womb w;
  startStrandBud(w, 3);
  // A program that always has a command to do: three bytes would rot in a day or two.
  BudState& bud = w.mother().buds.front();
  bud.genome.program = {build::label(1), build::jmp(14)};
  bud.builder.head.pc = 0;
  for (std::uint64_t tick = 0; tick < 10 * kTicksPerDay; ++tick) {
    w.world.tick();
    const ReproductionPassReport r = tickParthenogenesisPass(
        w.population, w.field, w.world, kCell, kHeight, tick, w.nextId);
    REQUIRE(r.energyDrift == 0);
    REQUIRE(r.budsTimedOut == 0);
    REQUIRE(r.budEnds.empty());
  }
  REQUIRE(w.mother().buds.size() == 1);
  CHECK(w.mother().buds.front().headStrand == 3);
}

TEST_CASE("read head 6: taste comes down in the default plan and can come back",
          "[readhead][part][gate1]") {
  const Genome g = gen0SpawnGenome(42, kCell, kRate);
  const float r = g.fruiting.placenta.cell.tasteRadiusFactor;
  CHECK(r == placentaTasteRadiusSeed());
  CHECK(r > 0.0f);
  // Its price: the entropy rate's share of a seed sense.
  CHECK(std::abs(capacity::tasteCostPerTick(r) / capacity::tasteCostPerTick(kStemTasteRadiusSeedFactor) -
                 kEntropyRate) < 1.0e-4f);
  for (const LocusGenes& locus : g.loci) {
    CHECK(locus.tasteRadiusFactor > 2.0f * r);
  }
  Genome evolved = oldKite();
  giveReadHeadDefaults(evolved, 64);
  CHECK(evolved.fruiting.placenta.headStrand == 64);
  CHECK(evolved.fruiting.placenta.cell.tasteRadiusFactor == r);
  evolved.fruiting.placenta.cell.tasteRadiusFactor = 0.5f * r;  // a smaller one is kept
  giveReadHeadDefaults(evolved, 9);
  CHECK(evolved.fruiting.placenta.headStrand == 64);
  CHECK(evolved.fruiting.placenta.cell.tasteRadiusFactor == 0.5f * r);
}

// --- The placenta is a cell type ----------------------------------------------------------------

TEST_CASE("placenta type 1: a placenta is one from being built until it is gone",
          "[placentatype][part][gate1]") {
  CHECK(static_cast<int>(NeuronType::Placenta) == 5);
  CHECK(static_cast<int>(NeuronType::Actuator) == 4);  // the saved numbers of the others stand
  CHECK_FALSE(isBodyCellType(NeuronType::Placenta));
  CHECK_FALSE(isBodyCellType(NeuronType::None));
  Womb w;
  w.startBud();
  Organism& o = w.mother();
  const std::uint32_t id = o.buds.front().placentaNodeId;
  REQUIRE(isPlacenta(*o.findNode(id)));
  Rng rng(3);
  stem::killCell(o, *o.findNode(id), w.field, kRate, rng);
  CHECK_FALSE(o.findNode(id)->alive);
  CHECK(isPlacenta(*o.findNode(id)));
  // A body plan never holds one.
  std::string error;
  Genome g;
  std::string text = genomeToJson(gen0SpawnGenome(42, kCell, kRate));
  const std::size_t at = text.find("\"type\": \"mouth\"");
  REQUIRE(at != std::string::npos);
  text.replace(at, 15, "\"type\": \"placenta\"");
  CHECK_FALSE(genomeFromJson(text, g, &error));
  CHECK(error.find("unknown cell type") != std::string::npos);
}

TEST_CASE("placenta type 2: KIND can ask for the placenta; no body can be one",
          "[placentatype][part][gate1]") {
  Womb w;
  w.startBud();
  Organism& o = w.mother();
  const auto reads = [&](NeuronType k) {
    BudState& bud = o.buds.front();
    bud.genome.program = {build::kind(build::TestMode::If, k), build::sep()};
    bud.builder = build::MachineState{};
    REQUIRE(build::stepBud(o, 0, kRate, Rng(5)).outcome == build::StepOutcome::Executed);
    return o.buds.front().builder.head.flag;
  };
  CHECK(reads(NeuronType::Placenta));
  CHECK_FALSE(reads(NeuronType::None));
  CHECK_FALSE(reads(NeuronType::Computer));
  // Its text, both ways, and the dry run.
  Genome g = gen0SpawnGenome(42, kCell, kRate);
  convertToProgramGenome(g);
  build::Program guarded = {build::kind(build::TestMode::If, NeuronType::Placenta), build::doNext(),
                            build::ptr(1), build::ptr(1), build::ptr(-1)};
  g.program.insert(g.program.begin(), guarded.begin(), guarded.end());
  g.program.erase(g.program.begin() + 5);  // the program's own first PTR: the guarded one is it
  const std::string text = genomeToJson(g);
  CHECK(text.find("KIND placenta") != std::string::npos);
  Genome again;
  std::string error;
  REQUIRE(genomeFromJson(text, again, &error));
  CHECK(genomeToJson(again) == text);
  CHECK(programGrowths(again).size() == 4);  // it only grows if KIND read true on the placenta
  // GROW never builds the placenta's recipe, and no copy makes a locus one.
  w.mother().buds.front().genome.program = {
      build::grow(static_cast<int>(placentaRecipeIndex(o.buds.front().genome)), 0), build::sep()};
  w.mother().buds.front().builder = build::MachineState{};
  const std::size_t cells = o.nodes.size();
  CHECK(build::stepBud(o, 0, kRate, Rng(5)).fizzled);
  CHECK(o.nodes.size() == cells);
  for (int k = 0; k < 300; ++k) {
    Rng rng = Rng(21).fork(static_cast<std::uint64_t>(k));
    for (const StemLocusSpec& s : copyGenomeWithEntropy(g, rng, worldCopyRates(0.3f)).morphology.loci) {
      CHECK(isBodyCellType(s.type));
    }
  }
}

TEST_CASE("placenta type 3: a checkpoint from before the type loads with it",
          "[placentatype][part][gate1]") {
  Womb w;
  CellPopulation population;
  REQUIRE(population.seedCamperAt(w.world, kCell, kHeight, w.mother().rootWorldX(),
                                  w.mother().rootWorldZ(), 42));
  {
    Organism& o = *population.findById(population.organisms().front().id);
    fill(*o.findNode(o.computerNodeId), placentaBuildBytes(o.fruiting, kRate) + 64);
    ParthenogenesisPassOptions options;
    options.copyRates = GenomeCopyRates(0.0f, 0.0f);
    options.forceBudStart = true;
    Rng rng(11);
    REQUIRE(initiateBud(o, o.computerNodeId, kCell, 1, kRate, rng, options));
  }
  std::string text = campersToJson(population, w.world, nullptr, "{}", nullptr);
  const std::size_t at = text.find("\"neuron\":5");
  REQUIRE(at != std::string::npos);
  text.replace(at, 10, "\"neuron\":0");
  REQUIRE(text.find("\"neuron\":5") == std::string::npos);
  CellPopulation loaded;
  std::string error;
  const bool ok = campersFromJson(text, loaded, nullptr, &error);
  INFO(error);
  REQUIRE(ok);
  const Organism& o = loaded.organisms().front();
  const std::uint32_t id = o.buds.front().placentaNodeId;
  CHECK(isPlacenta(*o.findNode(id)));
  // One that was being withdrawn into its mother (D236, retired): it dies like any cell.
  // (The bud's placenta is the one blank cell in the text.)
  std::size_t node = text.find("\"neuron\":0,");
  REQUIRE(node != std::string::npos);
  node = text.find("\"alive\":true", node);
  text.replace(node, 12, "\"alive\":false");
  node = text.find("\"deathStage\":0", node);
  text.replace(node, 14, "\"deathStage\":3");
  CellPopulation old;
  const bool read = campersFromJson(text, old, nullptr, &error);
  INFO(error);
  REQUIRE(read);
  const Organism& was = old.organisms().front();
  CHECK(was.findNode(id)->deathStage == CellDeathStage::Dying);
  const NeuralAxon* join = was.findNeuralAxonById(was.buds.front().joinAxonId);
  REQUIRE(join != nullptr);
  CHECK(join->uncappedNodeId == id);
}

TEST_CASE("read head 7: a longer strand costs more to build and to keep, and lasts longer",
          "[readhead][part][gate1]") {
  FruitingGenes factory = gen0SpawnGenome(42, kCell, kRate).fruiting;
  factory.placenta.headStrand = 0;
  const std::uint32_t bare = placentaBuildBytes(factory, kRate);
  double lastDay = 0.0;
  for (const std::int32_t n : {100, 789, 3000}) {
    factory.placenta.headStrand = n;
    CHECK(placentaBuildBytes(factory, kRate) - bare == static_cast<std::uint32_t>(n));  // a unit a byte
    Womb w;
    startStrandBud(w, n);
    Organism& o = w.mother();
    const SkeletonNode& placenta = *o.findNode(o.buds.front().placentaNodeId);
    // A day of commands done at every tick: every rotted byte made again.
    const std::size_t store = placenta.store.size();
    for (std::uint64_t t = 0; t < kTicksPerDay; ++t) {
      build::decayHeadStrand(o, 0, kRate, Rng(100 + t));
      build::restoreHeadStrand(o, 0);
    }
    const double day = static_cast<double>(store - placenta.store.size());
    const double expected = n * 0.69314718;  // N x ln 2 a day: free energon's half-life (D242)
    INFO("N " << n << " paid " << day << " expected " << expected);
    CHECK(std::abs(day - expected) < 5.0 * std::sqrt(expected));
    CHECK(day > lastDay);
    lastDay = day;
  }
}

TEST_CASE("placenta type 4: a dying placenta, its join and its strand survive a checkpoint",
          "[placentatype][part][gate1]") {
  Womb w;
  CellPopulation population;
  REQUIRE(population.seedCamperAt(w.world, kCell, kHeight, w.mother().rootWorldX(),
                                  w.mother().rootWorldZ(), 42));
  Organism& o = *population.findById(population.organisms().front().id);
  fill(*o.findNode(o.computerNodeId), placentaBuildBytes(o.fruiting, kRate) + 64);
  ParthenogenesisPassOptions options;
  options.copyRates = GenomeCopyRates(0.0f, 0.0f);
  options.forceBudStart = true;
  Rng rng(11);
  REQUIRE(initiateBud(o, o.computerNodeId, kCell, 1, kRate, rng, options));
  const std::uint32_t id = o.buds.front().placentaNodeId;
  const std::uint32_t joinId = o.buds.front().joinAxonId;
  o.buds.front().headStrand = 777;
  fill(*o.findNode(id), 500);
  stem::killCell(o, *o.findNode(id), w.field, kRate, rng);
  const std::string text = campersToJson(population, w.world, nullptr, "{}", nullptr);
  CellPopulation loaded;
  std::string error;
  const bool ok = campersFromJson(text, loaded, nullptr, &error);
  INFO(error);
  REQUIRE(ok);
  CHECK(campersToJson(loaded, w.world, nullptr, "{}", nullptr) == text);
  const Organism& back = loaded.organisms().front();
  CHECK(back.findNode(id)->deathStage == CellDeathStage::Dying);
  CHECK(back.findNeuralAxonById(joinId)->placentaJoin);
  CHECK(back.findNeuralAxonById(joinId)->uncappedNodeId == id);
  CHECK(back.buds.front().headStrand == 777);
}

TEST_CASE("checkpoint 6: writes /6, reads /5 from before and after the read head, refuses the rest",
          "[placentatype][part][gate1]") {
  Womb w;
  CellPopulation population;
  REQUIRE(population.seedCamperAt(w.world, kCell, kHeight, w.mother().rootWorldX(),
                                  w.mother().rootWorldZ(), 42));
  Organism& o = *population.findById(population.organisms().front().id);
  fill(*o.findNode(o.computerNodeId), placentaBuildBytes(o.fruiting, kRate) + 64);
  ParthenogenesisPassOptions options;
  options.copyRates = GenomeCopyRates(0.0f, 0.0f);
  options.forceBudStart = true;
  Rng rng(11);
  REQUIRE(initiateBud(o, o.computerNodeId, kCell, 1, kRate, rng, options));
  const std::string text = campersToJson(population, w.world, nullptr, "{}", nullptr);
  const std::string six = "\"evolab.campers/6\"";
  REQUIRE(text.find(six) != std::string::npos);
  const auto as = [&](std::string from, const std::string& format) {
    from.replace(from.find(six), six.size(), format);
    return from;
  };
  // The file without one member (",\"key\":value"), wherever it stands.
  const auto without = [](std::string from, const std::string& key) {
    int cut = 0;
    for (std::size_t at; (at = from.find("\"" + key + "\":")) != std::string::npos; ++cut) {
      const std::size_t end = from.find_first_of(",}", at);
      if (from[end] == ',') {
        from.erase(at, end + 1 - at);
      } else {
        const std::size_t comma = from.rfind(',', at);
        from.erase(comma, end - comma);
      }
    }
    REQUIRE(cut > 0);
    return from;
  };
  std::string error;
  // /5, written while the read head was being built: every member there.
  CellPopulation late;
  bool ok = campersFromJson(as(text, "\"evolab.campers/5\""), late, nullptr, &error);
  INFO(error);
  REQUIRE(ok);
  CHECK(campersToJson(late, w.world, nullptr, "{}", nullptr) == text);
  // /5, from before it: no such member; no organ, no strand.
  const std::string bare = without(without(text, "readHead"), "headStrand");
  CellPopulation early;
  ok = campersFromJson(as(bare, "\"evolab.campers/5\""), early, nullptr, &error);
  INFO(error);
  REQUIRE(ok);
  const Organism& back = early.organisms().front();
  CHECK(back.buds.front().headStrand == kNoHeadStrand);
  CHECK(back.buds.front().genome.fruiting.placenta.headStrand == kNoHeadStrand);
  CHECK_FALSE(back.findNode(back.buds.front().placentaNodeId)->readHead);
  // /6 must have them.
  CellPopulation refused;
  CHECK_FALSE(campersFromJson(bare, refused, nullptr, &error));
  CHECK_FALSE(campersFromJson(without(text, "headStrand"), refused, nullptr, &error));
  // Any other format is refused, by its name and with the two it reads.
  for (const char* other : {"\"evolab.campers/4\"", "\"evolab.campers/7\"", "\"nonsense\""}) {
    CHECK_FALSE(campersFromJson(as(text, other), refused, nullptr, &error));
    INFO(error);
    CHECK(error.find(other) != std::string::npos);
    CHECK(error.find(six) != std::string::npos);
    CHECK(error.find("\"evolab.campers/5\"") != std::string::npos);
  }
  CHECK_FALSE(campersFromJson(as(text, "3"), refused, nullptr, &error));
}
