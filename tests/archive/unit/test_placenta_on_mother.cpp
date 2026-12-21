// Placenta on the mother, cord to the baby (Paul 2026-12-19; spec SEP-placenta-on-mother):
//
//     mother's computer ─ join ─ placenta ══ cord ══ child's first cell (its mouth)
//
// One gen-0 kite in a still, unfed world (supply 0); the bud is started by the test-only forced
// start (the hub pays the placenta) and built by its placenta's head with growth complete
// (testsupport::growNextBudCell), so no push runs. Built by the opt-in target
// evo-lab-placenta-tests (EVOLAB_PLACENTA_TESTS, tests/archive/placenta/CMakeLists.txt); the rest of
// the archived suite is not built (Paul 2026-12-14).

#include "support/BudProgram.hpp"

#include "sim/BarrenWorld.hpp"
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

float dist(const SkeletonNode& a, const SkeletonNode& b) {
  return std::hypot(a.worldX - b.worldX, a.worldZ - b.worldZ);
}

void fill(SkeletonNode& cell, std::size_t bytes) {
  cell.store.insert(cell.store.end(), bytes, std::uint8_t{0x5A});
}

void removeAxon(Organism& o, std::uint32_t id, EnergonField& field) {
  // As a shear removes a broken axon (D124): its structure into the water, the axon deleted.
  Rng rng(7);
  for (NeuralAxon& a : o.neuralAxons) {
    if (a.id == id) {
      stem::releaseAxonStructure(o, a, field, kRate, rng);
    }
  }
  o.neuralAxons.erase(std::remove_if(o.neuralAxons.begin(), o.neuralAxons.end(),
                                     [&](const NeuralAxon& a) { return a.id == id; }),
                      o.neuralAxons.end());
  o.kinematicsSkeletonScratchValid_ = false;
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

  bool growCell() {
    return testsupport::growNextBudCell(mother(), 0, kRate, Rng(5));
  }
};

}  // namespace

TEST_CASE("placenta 1: the bud is laid out hub - join - placenta = cord = mouth",
          "[placenta][part][gate1]") {
  Womb w;
  w.startBud();
  Organism& o = w.mother();
  const BudState& bud = o.buds.front();
  const SkeletonNode& hub = *o.findNode(bud.hubNodeId);
  const SkeletonNode& placenta = *o.findNode(bud.placentaNodeId);

  // The join: hub -> placenta, one cell width (touching), a complete bone, never a muscle.
  const NeuralAxon* join = o.findNeuralAxonById(bud.joinAxonId);
  REQUIRE(join != nullptr);
  CHECK(join->placentaJoin);
  CHECK(join->srcNodeId == hub.id);
  CHECK(join->dstNodeId == placenta.id);
  CHECK(join->uncappedNodeId == 0);
  CHECK(join->boneRestLength == kWorldCellSize);
  CHECK_FALSE(join->growing);
  CHECK_FALSE(join->boneMuscle);
  CHECK(std::abs(dist(hub, placenta) - kWorldCellSize) < 1.0e-3f);
  CHECK(placentaJoinLength() == kWorldCellSize);
  // No cord until the child's first cell exists.
  CHECK(bud.cordAxonId == 0);

  // The first GROW off the placenta builds the mouth and its joining axon: the cord.
  REQUIRE(w.growCell());
  const BudState& grown = o.buds.front();
  REQUIRE(grown.cordAxonId != 0);
  const NeuralAxon* cord = o.findNeuralAxonById(grown.cordAxonId);
  REQUIRE(cord != nullptr);
  CHECK_FALSE(cord->placentaJoin);
  CHECK(cord->srcNodeId == placenta.id);
  CHECK(cord->uncappedNodeId == 0);
  CHECK(cord->dstSocket == 0);  // the mouth's socket 0 faces the placenta (D88, D98)
  CHECK(cord->boneRestLength == placentaFeedLength(grown.genome));
  CHECK_FALSE(cord->boneMuscle);
  const SkeletonNode* mouth = o.findNode(cord->dstNodeId);
  REQUIRE(mouth != nullptr);
  CHECK(mouth->neuron == NeuronType::Mouth);
  CHECK(std::find(grown.builtNodeIds.begin(), grown.builtNodeIds.end(), mouth->id) !=
        grown.builtNodeIds.end());
  // The mouth hangs on along the line out of the mother: hub -> placenta -> mouth run one way
  // (the feed socket 4 of 8 is opposite the join's socket 0).
  const SkeletonNode& h = *o.findNode(bud.hubNodeId);
  const SkeletonNode& p = *o.findNode(bud.placentaNodeId);
  const float ax = p.worldX - h.worldX, az = p.worldZ - h.worldZ;
  const float bx = mouth->worldX - p.worldX, bz = mouth->worldZ - p.worldZ;
  const float cosine = (ax * bx + az * bz) / (std::hypot(ax, az) * std::hypot(bx, bz));
  CHECK(cosine > 0.99f);
  CHECK(std::abs(dist(p, *mouth) - placentaFeedLength(grown.genome)) < 1.0e-3f);
  // One axon only between the hub and the placenta, and one between the placenta and the mouth.
  int hubPlacenta = 0, placentaMouth = 0;
  for (const NeuralAxon& a : o.neuralAxons) {
    hubPlacenta += (a.srcNodeId == h.id && a.dstNodeId == p.id) ? 1 : 0;
    placentaMouth += (a.srcNodeId == p.id && a.dstNodeId == mouth->id) ? 1 : 0;
  }
  CHECK(hubPlacenta == 1);
  CHECK(placentaMouth == 1);
}

TEST_CASE("placenta 2: the placenta pays the cord's rent, the hub the join's",
          "[placenta][part][gate1]") {
  Womb w;
  w.startBud();
  REQUIRE(w.growCell());
  Organism& o = w.mother();
  const BudState bud = o.buds.front();
  const NeuralAxon cord = *o.findNeuralAxonById(bud.cordAxonId);
  const NeuralAxon join = *o.findNeuralAxonById(bud.joinAxonId);
  const auto upkeep = [&](const Organism& body, std::uint32_t id) {
    return stem::cellUpkeepPerTick(body, *body.findNode(id), kRate);
  };
  // The same body with that one axon's rent waived (a withdrawing axon pays none, D236), so only
  // its rent moves: every register slot and socket stays as it is.
  Organism noCord = o;
  noCord.findNeuralAxonById(cord.id)->withdrawing = true;
  Organism noJoin = o;
  noJoin.findNeuralAxonById(join.id)->withdrawing = true;
  const float cordRent = stem::axonRentPerTick(cord, kRate);
  const float joinRent = stem::axonRentPerTick(join, kRate);
  REQUIRE(cordRent > 0.0f);
  REQUIRE(joinRent > 0.0f);
  const std::uint32_t mouthId = cord.dstNodeId;
  // The cord: on the placenta (the sender, D86), on neither the hub nor the mouth.
  CHECK(std::abs(upkeep(o, bud.placentaNodeId) - upkeep(noCord, bud.placentaNodeId) - cordRent) <
        1.0e-4f);
  CHECK(upkeep(o, bud.hubNodeId) == upkeep(noCord, bud.hubNodeId));
  CHECK(upkeep(o, mouthId) == upkeep(noCord, mouthId));
  // The join: on the hub, not on the placenta.
  CHECK(std::abs(upkeep(o, bud.hubNodeId) - upkeep(noJoin, bud.hubNodeId) - joinRent) < 1.0e-4f);
  CHECK(upkeep(o, bud.placentaNodeId) == upkeep(noJoin, bud.placentaNodeId));
}

TEST_CASE("placenta 3: BIRTH cuts at the mouth; cord and placenta go back through the join",
          "[placenta][part][gate1]") {
  // A clean cut needs the passive cut to hold (it fails at the world rate): the first stream seed
  // whose cut holds.
  bool tested = false;
  for (std::uint64_t seed = 1; seed < 20 && !tested; ++seed) {
    Womb w;
    w.startBud();
    Organism& o = w.mother();
    REQUIRE(testsupport::buildBudToLaunch(o, 0, kRate, Rng(5)));
    const BudState bud = o.buds.front();
    const NeuralAxon cord = *o.findNeuralAxonById(bud.cordAxonId);
    const std::uint32_t mouthId = cord.dstNodeId;
    const std::uint64_t placentaMassBefore = o.findNode(bud.placentaNodeId)->structuralMass;
    const std::int64_t energyBefore = stem::organismEnergy(o);
    std::vector<Organism> newborns;
    Rng rng(seed);
    const BudReleaseResult r = releaseBud(o, 0, newborns, w.field, w.world, kCell, kHeight, 9,
                                          w.nextId, rng, nullptr, BudEndReason::Birth);
    if (r.cutFailed) {
      continue;  // a colony: not this test
    }
    tested = true;
    REQUIRE(r.born);
    CHECK_FALSE(r.killed);
    CHECK_FALSE(r.releasedEarly);
    REQUIRE(newborns.size() == 1);
    const Organism& child = newborns.front();
    std::int64_t childEnergy = stem::organismEnergy(child);
    CHECK(stem::organismEnergy(o) + childEnergy == energyBefore);  // nothing made or lost
    // The child let go of the cord: no axon of the child reaches back to the placenta, and the
    // mouth (its locus id in the child) has no open axon left from the cord.
    for (const NeuralAxon& a : child.neuralAxons) {
      CHECK(a.id != cord.id);
    }
    // The cord is no longer an axon of the mother: its structure is in the placenta.
    CHECK(o.findNeuralAxonById(cord.id) == nullptr);
    const SkeletonNode* placenta = o.findNode(bud.placentaNodeId);
    REQUIRE(placenta != nullptr);
    CHECK(placenta->structuralMass >= placentaMassBefore + cord.structuralMass);
    CHECK(placenta->deathStage == CellDeathStage::Withdrawn);
    CHECK(o.findNode(mouthId) == nullptr);  // the bud's cells left with the child
    // Withdrawn through the join.
    REQUIRE(o.withdrawals.size() == 1);
    CHECK(o.withdrawals.front().joinAxonId == bud.joinAxonId);
    CHECK(o.withdrawals.front().placentaNodeId == bud.placentaNodeId);
    const NeuralAxon* join = o.findNeuralAxonById(bud.joinAxonId);
    REQUIRE(join != nullptr);
    CHECK(join->withdrawing);
    const std::uint64_t hubInBefore = o.findNode(bud.hubNodeId)->ledgerAxonIn;
    Rng withdrawRng(3);
    int ticks = 0;
    while (!o.withdrawals.empty() && ticks < 100000) {
      stem::withdrawPlacentas(o, w.field, kRate, withdrawRng);
      ++ticks;
    }
    CHECK(o.withdrawals.empty());
    CHECK(o.findNode(bud.placentaNodeId) == nullptr);
    CHECK(o.findNeuralAxonById(bud.joinAxonId) == nullptr);
    CHECK(o.findNode(bud.hubNodeId)->ledgerAxonIn > hubInBefore);  // refunded to the computer
    CHECK(o.withdrawRefundTotal > 0);
    CHECK(stem::organismEnergy(o) + childEnergy == energyBefore);
  }
  CHECK(tested);
}

TEST_CASE("placenta 4: a sheared join ends the pregnancy (D257)", "[placenta][part][gate1]") {
  Womb w;
  w.startBud();
  REQUIRE(w.growCell());
  REQUIRE(w.growCell());
  Organism& o = w.mother();
  const BudState bud = o.buds.front();
  removeAxon(o, bud.joinAxonId, w.field);
  const ReproductionPassReport report = tickParthenogenesisPass(
      w.population, w.field, w.world, kCell, kHeight, 20, w.nextId, ParthenogenesisPassOptions{});
  CHECK(report.energyDrift == 0);
  REQUIRE(report.budEnds.size() == 1);
  CHECK(report.budEnds.front().result.reason == BudEndReason::JoinSheared);
  Organism& mother = w.population.front();
  CHECK(mother.buds.empty());
  // The placenta went into the water: not on the mother, not withdrawn, no organism of its own.
  CHECK(mother.findNode(bud.placentaNodeId) == nullptr);
  CHECK(mother.withdrawals.empty());
  const TissueDisposalPassReport disposed = disposeDeadTissuePass(
      w.population, w.field, w.world, kCell, kHeight, 20, w.nextId);
  CHECK(disposed.energyDrift == 0);
  for (const Organism& org : w.population) {
    int live = 0, liveNone = 0;
    for (const SkeletonNode& n : org.nodes) {
      live += n.alive ? 1 : 0;
      liveNone += n.alive && n.neuron == NeuronType::None ? 1 : 0;
    }
    CHECK_FALSE((live == 1 && liveNone == 1));  // no orphan placenta
  }
}

TEST_CASE("placenta 5: a torn cord releases the incomplete child alive (ruling 2)",
          "[placenta][part][gate1]") {
  SECTION("the cord shears") {
    Womb w;
    w.startBud();
    REQUIRE(w.growCell());
    REQUIRE(w.growCell());
    Organism& o = w.mother();
    const BudState bud = o.buds.front();
    std::vector<std::uint32_t> budCells;
    for (std::uint32_t id : bud.builtNodeIds) {
      if (id != 0) budCells.push_back(id);
    }
    REQUIRE(budCells.size() == 2);
    removeAxon(o, bud.cordAxonId, w.field);
    const std::size_t before = w.population.size();
    const ReproductionPassReport report = tickParthenogenesisPass(
        w.population, w.field, w.world, kCell, kHeight, 20, w.nextId,
        ParthenogenesisPassOptions{});
    CHECK(report.energyDrift == 0);
    REQUIRE(report.budEnds.size() == 1);
    const BudReleaseResult& r = report.budEnds.front().result;
    CHECK(r.reason == BudEndReason::CordTorn);
    CHECK(report.budEnds.front().tear == CordTear::Gone);
    CHECK_FALSE(r.born);  // two cells: not viable, released anyway
    CHECK(r.releasedEarly);
    CHECK_FALSE(r.killed);
    CHECK(report.budsReleasedEarly == 1);
    REQUIRE(w.population.size() == before + 1);
    const Organism& child = w.population.back();
    CHECK(child.alive);
    CHECK(child.origin == OrganismOrigin::Birth);
    CHECK(child.id == r.childId);
    int live = 0;
    for (const SkeletonNode& n : child.nodes) {
      live += n.alive ? 1 : 0;
      CHECK(n.deathStage == CellDeathStage::None);  // not killed: no cell set dying
    }
    CHECK(live == 2);
    // The placenta goes back into the mother through its join.
    const Organism& mother = w.population.front();
    REQUIRE(mother.withdrawals.size() == 1);
    CHECK(mother.withdrawals.front().joinAxonId == bud.joinAxonId);
  }
  SECTION("the mouth dies: the cord opens at it") {
    Womb w;
    w.startBud();
    REQUIRE(w.growCell());
    REQUIRE(w.growCell());
    Organism& o = w.mother();
    const BudState bud = o.buds.front();
    const std::uint32_t mouthId = o.findNeuralAxonById(bud.cordAxonId)->dstNodeId;
    Rng rng(9);
    stem::killCells(o, {mouthId}, w.field, kRate, rng);
    REQUIRE(o.findNeuralAxonById(bud.cordAxonId)->uncappedNodeId == mouthId);
    const ReproductionPassReport report = tickParthenogenesisPass(
        w.population, w.field, w.world, kCell, kHeight, 20, w.nextId,
        ParthenogenesisPassOptions{});
    CHECK(report.energyDrift == 0);
    REQUIRE(report.budEnds.size() == 1);
    CHECK(report.budEnds.front().result.reason == BudEndReason::CordTorn);
    CHECK(report.budEnds.front().tear == CordTear::CellDied);
    CHECK(report.budEnds.front().result.releasedEarly);
    const Organism& child = w.population.back();
    CHECK(child.alive);  // its second cell lives; the dying mouth goes on dying there
    int live = 0, dying = 0;
    for (const SkeletonNode& n : child.nodes) {
      live += n.alive ? 1 : 0;
      dying += n.deathStage == CellDeathStage::Dying ? 1 : 0;
    }
    CHECK(live == 1);
    CHECK(dying == 1);
  }
}

TEST_CASE("placenta 6: genomes: the join has no length gene; an older file loads by the mapping",
          "[placenta][part][gate1]") {
  // An older file (the checked-in gen-0 kite, evolab.genome/7): its cord's restLength is read and
  // dropped, its cord's axon genes are the join's and its placenta's cordAxon the cord's.
  Genome old;
  std::string error;
  REQUIRE(loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json", old,
                         &error));
  const std::string text = genomeToJson(old);
  CHECK(text.find("\"evolab.genome/10\"") != std::string::npos);
  CHECK(text.find("\"restLength\"") == std::string::npos);
  Genome again;
  REQUIRE(genomeFromJson(text, again, &error));
  CHECK(genomeToJson(again) == text);
  CHECK(again.fruiting.join.exitSocket == old.fruiting.join.exitSocket);
  CHECK(again.fruiting.join.axon.feedWeightGene == old.fruiting.join.axon.feedWeightGene);
  CHECK(again.fruiting.placenta.cord.boneRestLength ==
        old.fruiting.placenta.cord.boneRestLength);
  CHECK(again.fruiting.placenta.cord.srcSocket == old.fruiting.placenta.cord.srcSocket);
  // A /9 file carrying a restLength is refused (strict reader): the gene is gone.
  std::string withLength = text;
  const std::size_t at = withLength.find("\"exitSocket\"");
  REQUIRE(at != std::string::npos);
  withLength.insert(at, "\"restLength\": 1.26, ");
  Genome refused;
  CHECK_FALSE(genomeFromJson(withLength, refused, &error));
}
