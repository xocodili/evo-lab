// Storage is structure (D157, Paul 2026-11-30): every cell has a tank, the bytes of storage built
// so far. Its store never holds more. Bytes that land beyond it (a bite, a push, a death's
// recycling, a placenta's starting store) grow it byte for byte up to the cell's capacity and pay
// its price from themselves: one byte of tank is its share of a cell's volume (one cell of storage
// = kStemCellStorageMaxBytes), priced by DEB (D143), kParthenogenesisStepBasalCost /
// kStemCellStorageMaxBytes a byte, held as the cell's structure (D55). It rents by the structure
// rule (D147), the entropy rate x basal x tank / kStemCellStorageMaxBytes a tick, paid first from
// the store; what the store cannot pay digests the tank (entropy), never debt. An empty tank
// persists. Gen-0 and a newborn arrive with their tank built (D117, D33).

#include "support/BudProgram.hpp"
#include "harness/FeedbagHarness.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {

using evolab::NeuronType;
namespace stem = evolab::stem;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr std::uint32_t C = evolab::kCampComputerId;
constexpr double kPerByte = static_cast<double>(evolab::kParthenogenesisStepBasalCost) /
                            static_cast<double>(evolab::kStemCellStorageMaxBytes);

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

evolab::EnergonConfig noSunfall() {
  evolab::EnergonConfig config;
  config.supply = 0.0f;
  return config;
}

// An undifferentiated cell that neither tastes nor holds a register, with capacity `capacity`.
evolab::SkeletonNode plainCell(std::uint32_t id, float x, std::uint32_t capacity) {
  evolab::SkeletonNode node;
  node.id = id;
  node.neuron = NeuronType::None;
  node.alive = true;
  node.worldX = x;
  node.tasteRadiusFactor = 0.0f;
  node.stemStoreCapacity = capacity;
  return node;
}

// Endow a cell with `store` bytes in a tank of `tank` bytes, both given by the world (booked as
// endowment, as gen-0's are, D117), so the body's drift stays 0.
void endowCell(evolab::Organism& o, evolab::SkeletonNode& node, std::size_t store,
               std::uint64_t tank) {
  node.store.assign(store, evolab::kNeuronConfidenceNeutral);
  node.ledgerBirthIn += store;
  o.ledgerEndowment += store + stem::growTankTo(node, std::max<std::uint64_t>(tank, store));
}

bool tanksHold(const evolab::Organism& o) {
  for (const evolab::SkeletonNode& n : o.nodes) {
    if (n.alive && (n.store.size() > n.tankBytes ||
                    n.structuralMass < stem::tankStructure(n.tankBytes))) {
      return false;
    }
  }
  return true;
}

// One fed gen-0 kite in still water, no sunfall, at the wettest open spot (as rent 2).
struct Room {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
  evolab::harness::FeedbagHarness feedbag;
  std::uint32_t camperId = 0;
  Room() : world(config.seed, config.resolution, evolab::Tide(stillWater())), energon(42, noSunfall()) {
    const int res = world.heightmap().resolution;
    const float half = static_cast<float>(res - 1) * kCell * 0.5f;
    float bestClear = 0.0f;
    float bestX = 0.0f;
    float bestZ = 0.0f;
    for (float x = -half; x <= half; x += 2.0f * kCell) {
      for (float z = -half; z <= half; z += 2.0f * kCell) {
        if (!world.isWetWorld(x, z, kCell)) {
          continue;
        }
        float clear = 1.0e9f;
        for (int i = 0; i < 16; ++i) {
          const float angle = static_cast<float>(i) * 6.2831853f / 16.0f;
          for (float r = kCell; r < 20.0f; r += kCell) {
            const float px = x + std::sin(angle) * r;
            const float pz = z + std::cos(angle) * r;
            if (std::abs(px) > half || std::abs(pz) > half || !world.isWetWorld(px, pz, kCell)) {
              clear = std::min(clear, r);
              break;
            }
          }
        }
        if (clear > bestClear) {
          bestClear = clear;
          bestX = x;
          bestZ = z;
        }
      }
    }
    REQUIRE(population.seedCamperAt(world, kCell, kHeight, bestX, bestZ, 42));
    camperId = population.organisms().front().id;
    population.findById(camperId)->disableTideAdvection = true;
    feedbag.attach(camperId);
  }
  evolab::Organism* camper() { return population.findByLineage(camperId); }
  void step() {
    world.tick();
    energon.tick(world, 1.0f, kCell, kHeight);
    feedbag.supply(population, energon, kCell, world.tickCount());
    population.tick(world, energon, kCell, kHeight, 1.0f);
  }
};

}  // namespace

TEST_CASE("tank 1: arrivals beyond the tank grow it at the DEB price, never past capacity (D157)",
          "[tank][part][gate1]") {
  // The price of one byte: a cell's build x its share of a cell's volume (D143).
  CHECK(stem::tankVolumeShare(evolab::kStemCellStorageMaxBytes) == Catch::Approx(1.0f));
  CHECK(stem::tankBuildCost(1) == Catch::Approx(kPerByte));
  CHECK(stem::tankBuildCost(evolab::kStemCellStorageMaxBytes) ==
        Catch::Approx(static_cast<float>(evolab::kParthenogenesisStepBasalCost)));
  for (const std::uint64_t bytes : {0ULL, 1ULL, 52ULL, 5000ULL, 134969ULL, 345600ULL}) {
    // Held in whole units: the price rounded UP to the next unit (2026-12-02; was the nearest,
    // which left a tank's first ~26 bytes free): never less than the price, less than a unit
    // more.
    const double over =
        static_cast<double>(stem::tankStructure(bytes)) - static_cast<double>(bytes) * kPerByte;
    CHECK(over >= -1e-9);
    CHECK(over < 1.0);
  }

  constexpr std::uint32_t kCap = 10000;
  evolab::Organism o;
  o.id = 1;
  o.alive = true;
  o.nodes.push_back(plainCell(1, 0.0f, kCap));
  o.rootNodeId = 1;
  evolab::SkeletonNode& cell = o.nodes.front();
  REQUIRE(stem::cellCapacity(o, cell) == kCap);
  REQUIRE(cell.tankBytes == 0);

  // 5,000 units land in an empty tank: it grows to 5,000 and its price comes out of them.
  stem::creditIngested(o, cell, evolab::kNeuronConfidenceNeutral, 5000);
  o.ledgerFromField += 5000;  // the bite's booking (Capacities.cpp), done by hand here
  const std::uint32_t first = stem::tankStructure(5000);
  CHECK(first > 0);
  CHECK(cell.tankBytes == 5000);
  CHECK(cell.store.size() == 5000 - first);
  CHECK(cell.structuralMass == first);
  CHECK(cell.ledgerBuiltOut == first);
  CHECK(stem::ledgerImbalancedNodes(o) == 0);
  CHECK(stem::organismLedgerDrift(o) == 0);

  // Spending empties the store, not the tank (an empty tank persists).
  stem::spendFromCell(o, cell, 3000);
  CHECK(cell.tankBytes == 5000);
  // Bytes into the tank's empty room cost nothing.
  const std::size_t held = cell.store.size();
  stem::creditIngested(o, cell, evolab::kNeuronConfidenceNeutral, 2000);
  o.ledgerFromField += 2000;
  CHECK(cell.tankBytes == 5000);
  CHECK(cell.store.size() == held + 2000);
  CHECK(cell.structuralMass == first);

  // A flood past capacity: the tank grows to the capacity and no further; the overflow is
  // discarded as before; the store fits its tank.
  const std::size_t before = cell.store.size();
  const std::uint64_t discardedBefore = cell.ledgerDiscarded;
  stem::creditIngested(o, cell, evolab::kNeuronConfidenceNeutral, 20000);
  o.ledgerFromField += 20000;
  CHECK(cell.tankBytes == kCap);
  const std::uint32_t second = stem::tankStructure(kCap) - stem::tankStructure(5000);
  CHECK(cell.store.size() == kCap - second);
  CHECK(cell.store.size() <= cell.tankBytes);
  CHECK(cell.ledgerDiscarded - discardedBefore == 20000 - (kCap - before));
  CHECK(cell.structuralMass == stem::tankStructure(kCap));
  CHECK(stem::ledgerImbalancedNodes(o) == 0);
  CHECK(stem::organismLedgerDrift(o) == 0);
  // At capacity it grows no more.
  stem::spendFromCell(o, cell, 100);
  stem::creditIngested(o, cell, evolab::kNeuronConfidenceNeutral, 1000);
  o.ledgerFromField += 1000;
  CHECK(cell.tankBytes == kCap);
  CHECK(cell.store.size() == kCap);
  CHECK(stem::organismLedgerDrift(o) == 0);
}

// QA 2026-12-02: a store set above its tank (store 1,000, tank 0) took 5,000 more and its tank
// grew only by target - store (to 5,000, store 5,905): free storage. Now the tank grows to hold
// the store as it will stand, priced as D157, so the store never exceeds its tank after a landing.
// And every byte of tank is priced (structure rounded up): no tank is free.
TEST_CASE("tank 6: a store above its tank grows the tank to cover it; no byte of tank is free",
          "[tank][part][gate1]") {
  CHECK(stem::tankStructure(0) == 0);
  CHECK(stem::tankStructure(1) == 1);  // rounded to the nearest unit, the first ~26 bytes were free
  constexpr std::uint32_t kCap = 10000;
  evolab::Organism o;
  o.id = 1;
  o.alive = true;
  o.nodes.push_back(plainCell(1, 0.0f, kCap));
  o.rootNodeId = 1;
  evolab::SkeletonNode& cell = o.nodes.front();
  // A hand-set store with no tank under it (booked as an endowment).
  cell.store.assign(1000, evolab::kNeuronConfidenceNeutral);
  cell.ledgerBirthIn += 1000;
  o.ledgerEndowment += 1000;
  REQUIRE(cell.tankBytes == 0);
  stem::creditIngested(o, cell, evolab::kNeuronConfidenceNeutral, 5000);
  o.ledgerFromField += 5000;
  const std::uint32_t price = stem::tankStructure(6000);
  CHECK(cell.tankBytes == 6000);  // the whole store as it stood with the arrival
  CHECK(cell.store.size() == 6000 - price);
  CHECK(cell.store.size() <= cell.tankBytes);
  CHECK(cell.structuralMass == price);
  CHECK(cell.ledgerBuiltOut == price);
  CHECK(stem::ledgerImbalancedNodes(o) == 0);
  CHECK(stem::organismLedgerDrift(o) == 0);

  // Fewer arriving bytes than the price of covering the store: the store pays the rest.
  evolab::Organism p;
  p.id = 2;
  p.alive = true;
  p.nodes.push_back(plainCell(1, 0.0f, kCap));
  p.rootNodeId = 1;
  evolab::SkeletonNode& c2 = p.nodes.front();
  c2.store.assign(8000, evolab::kNeuronConfidenceNeutral);
  c2.ledgerBirthIn += 8000;
  p.ledgerEndowment += 8000;
  stem::creditIngested(p, c2, evolab::kNeuronConfidenceNeutral, 10);
  p.ledgerFromField += 10;
  const std::uint32_t price2 = stem::tankStructure(8010);
  REQUIRE(price2 > 10);
  CHECK(c2.tankBytes == 8010);
  CHECK(c2.store.size() == 8010 - price2);
  CHECK(c2.structuralMass == price2);
  CHECK(stem::ledgerImbalancedNodes(p) == 0);
  CHECK(stem::organismLedgerDrift(p) == 0);
}

TEST_CASE("tank 2: a fed kite's stores never exceed their tanks, the ledger exact every tick",
          "[tank][part][gate1]") {
  Room room;
  const evolab::Organism& spawned = *room.camper();
  std::vector<std::uint32_t> spawnTank;
  for (const evolab::SkeletonNode& n : spawned.nodes) {
    spawnTank.push_back(n.tankBytes);
  }
  bool held = true;
  bool exact = true;
  bool grew = false;
  bool capped = true;
  for (int t = 0; t < 600 && room.camper() != nullptr; ++t) {
    room.step();
    const evolab::Organism& o = *room.camper();
    held = held && tanksHold(o);
    exact = exact && stem::ledgerImbalancedNodes(o) == 0 && stem::organismLedgerDrift(o) == 0;
    for (std::size_t i = 0; i < o.nodes.size() && i < spawnTank.size(); ++i) {
      const evolab::SkeletonNode& n = o.nodes[i];
      if (!n.alive) {
        continue;
      }
      // A tank grows only by arrivals, which never take it past the cell's capacity (it can
      // stand above a capacity that shrank since, a mouth's drain, D13: then it has not grown,
      // and an unchanged tank passes). Every cell, the mouth included (until 2026-12-02 the mouth
      // was exempt, so the check could not fail for it).
      grew = grew || n.tankBytes > spawnTank[i];
      capped = capped && (n.tankBytes <= spawnTank[i] ||
                          n.tankBytes <= stem::cellCapacity(o, n));
      spawnTank[i] = std::max(spawnTank[i], n.tankBytes);
    }
  }
  REQUIRE(room.camper() != nullptr);
  CHECK(held);
  CHECK(exact);
  CHECK(grew);  // the feed bag's bytes grew some cell's tank (the bite and the push)
  CHECK(capped);
}

TEST_CASE("tank 3: an empty tank persists while its rent is paid; an unpaid rent digests the "
          "tank, not debt",
          "[tank][part][gate1]") {
  // A tank of 40 cells of storage rents 40 x the entropy rate x basal (1.2 a tick at 3%), so
  // every tick charges whole bytes. Twin bodies, the same but for the tank: the rent draws on its
  // own forked stream, so every other draw of payUpkeep is the same in both.
  const std::uint64_t bigTank = 40ULL * evolab::kStemCellStorageMaxBytes;
  const auto twins = [&](std::size_t store, evolab::Organism& tanked, evolab::Organism& bare) {
    for (evolab::Organism* o : {&tanked, &bare}) {
      o->id = 1;
      o->alive = true;
      o->nodes.push_back(plainCell(1, 0.0f, static_cast<std::uint32_t>(bigTank)));
      o->rootNodeId = 1;
      endowCell(*o, o->nodes.front(), store, o == &tanked ? bigTank : store);
    }
    REQUIRE(tanked.nodes.front().tankBytes == bigTank);
    REQUIRE(stem::tankRentPerTick(tanked.nodes.front(), evolab::kEntropyRate) ==
            Catch::Approx(40.0 * evolab::kEntropyRate *
                          static_cast<double>(evolab::kStemCellBasalCostPerTick)));
  };
  evolab::EnergonField field(42, noSunfall());

  SECTION("paid: the tank stands, its rent is spent from the store first") {
    evolab::Organism tanked;
    evolab::Organism bare;
    twins(200000, tanked, bare);
    evolab::Rng a(9);
    evolab::Rng b(9);
    constexpr int kTicks = 200;
    for (int t = 0; t < kTicks; ++t) {
      stem::payUpkeep(tanked, field, evolab::kEntropyRate, a);
      stem::payUpkeep(bare, field, evolab::kEntropyRate, b);
    }
    const evolab::SkeletonNode& x = tanked.nodes.front();
    const evolab::SkeletonNode& y = bare.nodes.front();
    CHECK(x.tankBytes == bigTank);
    CHECK(x.debtBytes == 0);
    CHECK(x.structuralMass == stem::tankStructure(bigTank));
    const double rent = static_cast<double>(x.ledgerSpent - y.ledgerSpent);
    const double expected =
        kTicks * static_cast<double>(stem::tankRentPerTick(x, evolab::kEntropyRate));
    CHECK(rent == Catch::Approx(expected).epsilon(0.1));
    CHECK(stem::ledgerImbalancedNodes(tanked) == 0);
    CHECK(stem::organismLedgerDrift(tanked) == 0);
  }

  SECTION("unpaid: an empty store; the rent digests the tank as entropy, the debt is the twin's") {
    evolab::Organism tanked;
    evolab::Organism bare;
    twins(0, tanked, bare);
    evolab::Rng a(5);
    evolab::Rng b(5);
    const std::uint64_t entropyBefore = tanked.ledgerEntropy;
    stem::payUpkeep(tanked, field, evolab::kEntropyRate, a);
    stem::payUpkeep(bare, field, evolab::kEntropyRate, b);
    const evolab::SkeletonNode& x = tanked.nodes.front();
    const evolab::SkeletonNode& y = bare.nodes.front();
    REQUIRE(x.alive);
    CHECK(x.debtBytes == y.debtBytes);  // the rent is never debt
    const std::uint32_t digested = x.ledgerStructureOut;
    CHECK(digested >= 1);
    CHECK(tanked.ledgerEntropy - entropyBefore == digested);
    CHECK(x.tankBytes < bigTank);
    // The tank is the largest whose structure is what is left.
    CHECK(stem::tankStructure(x.tankBytes) == x.structuralMass);
    CHECK(stem::tankStructure(x.tankBytes + 1) > x.structuralMass);
    CHECK(x.structuralMass == stem::tankStructure(bigTank) - digested);
    CHECK(stem::ledgerImbalancedNodes(tanked) == 0);
    CHECK(stem::organismLedgerDrift(tanked) == 0);
  }
}

TEST_CASE("tank 4: the ledger is exact through growth, rent, digestion and death",
          "[tank][part][gate1]") {
  // Two cells wired both ways; the first holds a full tank and dies: while it dies it pushes its
  // store out (D236, 2026-12-11; was D35's one-tick recycling), some of it into the second, whose
  // tank grows and pays for itself; then the shell, tank included, and what is left goes into the
  // water (D55). The survivor starves: its rent goes unpaid and digests its tank.
  evolab::Organism o;
  o.id = 1;
  o.alive = true;
  o.nodes.push_back(plainCell(1, 0.0f, 300000));
  o.nodes.push_back(plainCell(2, evolab::nominalBoneLength(kCell), 300000));
  // The survivor is a computer, so the body outlives the first cell (a body of undifferentiated
  // cells alone is dead, settleOrganismDeath).
  o.nodes[1].neuron = NeuronType::Computer;
  o.rootNodeId = 1;
  o.addNeuralAxon(evolab::makeDevelopmentalAxon(1, 2));
  o.addNeuralAxon(evolab::makeDevelopmentalAxon(2, 1));
  endowCell(o, o.nodes[0], 200000, 200000);
  endowCell(o, o.nodes[1], 100, 100);
  REQUIRE(stem::organismLedgerDrift(o) == 0);
  evolab::EnergonField field(42, noSunfall());
  evolab::Rng rng(17);
  for (int t = 0; t < 20; ++t) {
    stem::payUpkeep(o, field, evolab::kEntropyRate, rng);
    REQUIRE(stem::organismLedgerDrift(o) == 0);
  }
  const std::uint32_t receiverTank = o.nodes[1].tankBytes;
  const std::uint32_t dyingStructure = o.nodes[0].structuralMass;
  REQUIRE(dyingStructure == stem::tankStructure(o.nodes[0].tankBytes));
  // Its valves all open when it dies (the template that won its last push).
  {
    evolab::RegisterTemplate t;
    t.drive.assign(o.nodes[0].socketTypes.size(), evolab::valveLevel(1.0f));
    o.nodes[0].energyRegister.templates = {t};
    o.nodes[0].lastTemplate = 0;
  }
  stem::killCell(o, o.nodes[0], field, evolab::kEntropyRate, rng);
  for (std::uint64_t t = 1; t < 100000 && o.nodes[0].deathStage == evolab::CellDeathStage::Dying;
       ++t) {
    stem::push(o, t, evolab::kEntropyRate, rng);  // its vents' tape waits in o.emissions
  }
  REQUIRE(o.nodes[0].deathStage == evolab::CellDeathStage::Dead);
  CHECK(o.nodes[1].tankBytes > receiverTank);  // the pushed bytes grew the receiver's tank
  CHECK(o.nodes[1].store.size() <= o.nodes[1].tankBytes);
  CHECK(stem::ledgerImbalancedNodes(o) == 0);
  CHECK(stem::organismLedgerDrift(o) == 0);
  const stem::DisposalReport report = stem::disposeDeadCells(o, field, evolab::kEntropyRate, rng);
  CHECK(report.cellsRemoved == 1);
  CHECK(report.structureReleased >= dyingStructure);
  CHECK(stem::organismLedgerDrift(o) == 0);
  // Starve the survivor to death: its store spent each tick, its rent unpaid (digesting its
  // tank), its basal debt killing it; the body's death releases every structure, tank included.
  REQUIRE(o.alive);
  REQUIRE(o.nodes.size() == 1);
  for (int t = 0; t < 50 && o.alive; ++t) {
    stem::spendFromCell(o, o.nodes.front(), static_cast<std::uint32_t>(o.nodes.front().store.size()));
    stem::payUpkeep(o, field, evolab::kEntropyRate, rng);
    CHECK(stem::ledgerImbalancedNodes(o) == 0);
    CHECK(stem::organismLedgerDrift(o) == 0);
  }
  CHECK_FALSE(o.alive);
  CHECK(stem::organismStructuralMass(o) == 0);
  CHECK(stem::organismLedgerDrift(o) == 0);
}

TEST_CASE("tank 5: gen-0 and a newborn arrive with the tank that holds their store (D117, D33)",
          "[tank][budding][part][gate1]") {
  Room room;
  evolab::Organism mother = *room.camper();
  // Gen-0: each cell's tank holds its store, and the world gave it (endowment): drift 0.
  for (const evolab::SkeletonNode& n : mother.nodes) {
    if (n.alive) {
      CHECK(n.tankBytes == n.store.size());
      CHECK(n.structuralMass >= stem::tankStructure(n.tankBytes));
    }
  }
  CHECK(tanksHold(mother));
  CHECK(stem::organismLedgerDrift(mother) == 0);

  // A newborn cell (forced bud start, exact copy, as rent 2): the placenta pays its tank.
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(mother, C, kCell, 0, evolab::kEntropyRate, rng, options));
  {
    evolab::SkeletonNode* placenta = mother.findNode(mother.buds.front().placentaNodeId);
    REQUIRE(placenta != nullptr);
    // A hand-set store at the placenta's own capacity (a reachable size; until 2026-12-02 it was
    // 2,000,000, past any real capacity); its tank grows to hold it.
    const std::size_t full = stem::cellCapacity(mother, *placenta);
    endowCell(mother, *placenta, full, 0);
    CHECK(placenta->tankBytes == full);
  }
  const std::int64_t drift = stem::organismLedgerDrift(mother);
  const evolab::BudState& bud = mother.buds.front();
  const std::size_t index = bud.nextStep;
  const std::uint32_t locusId = bud.genome.fruiting.buildOrder[index];
  const evolab::LocusGenes* genes = evolab::genomeLocusGenes(bud.genome, locusId);
  REQUIRE(genes != nullptr);
  const auto share = static_cast<std::uint32_t>(std::lround(std::max(0.0f, genes->startingStore)));
  REQUIRE(share > 0);
  // The bud's program (D177): its head runs up to the GROW of its first cell (on the kite, PTR to
  // the feed socket), whose ceiling is the step's need (BuildMachine::nextCeiling; was the old
  // builder's nextBuildStepNeed).
  for (int i = 0; i < 10 && mother.buds.front().genome.program[mother.buds.front().builder.head.pc]
                                    .op != evolab::build::Op::Grow;
       ++i) {
    evolab::build::stepBud(mother, 0, evolab::kEntropyRate, rng);
  }
  REQUIRE(mother.buds.front().genome.program[mother.buds.front().builder.head.pc].op ==
          evolab::build::Op::Grow);
  const auto need = static_cast<std::uint32_t>(
      evolab::build::budNextNeed(mother, 0, evolab::kEntropyRate));
  const std::uint32_t tankMass = stem::tankStructure(share);
  CHECK(tankMass > 0);
  const std::uint64_t builtBefore =
      mother.findNode(mother.buds.front().placentaNodeId)->ledgerBuiltOut;
  const std::size_t axonsBefore = mother.neuralAxons.size();
  // D206: the world's rule (its joining axon is not paid by the GROW; budNextNeed prices it so).
  REQUIRE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, rng, nullptr,
                                               10000, false));
  const evolab::SkeletonNode& cell = mother.nodes.back();
  // It launches with only the tank that holds what arrived (Paul 2026-11-30: nothing is built for
  // the empty part): its starting store less the feed's hop loss, never more than the gene.
  CHECK(cell.tankBytes == cell.store.size());
  CHECK(cell.tankBytes <= share);
  CHECK(cell.store.size() == cell.ledgerBirthIn);
  // Its structure: the cell, its capacities and its tank; the step's price (need) is the most it
  // can cost, the whole share's tank included.
  CHECK(cell.structuralMass >=
        evolab::kParthenogenesisStepBasalCost + stem::tankStructure(cell.tankBytes));
  CHECK(stem::tankStructure(cell.tankBytes) <= tankMass);
  const std::uint64_t paid =
      mother.findNode(mother.buds.front().placentaNodeId)->ledgerBuiltOut - builtBefore;
  std::uint64_t heldMass = cell.structuralMass;
  for (std::size_t k = axonsBefore; k < mother.neuralAxons.size(); ++k) {
    heldMass += mother.neuralAxons[k].structuralMass;
  }
  CHECK(heldMass == paid);
  CHECK(paid + share <= need);
  CHECK(stem::ledgerImbalancedNodes(mother) == 0);
  CHECK(stem::organismLedgerDrift(mother) == drift);
}
