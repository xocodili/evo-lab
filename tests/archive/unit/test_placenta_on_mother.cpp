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

#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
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
  // (the cord's socket, 1 of 2, is opposite the join's socket 0).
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
  // The same body with that one axon's rent waived (a bone of no length pays almost none), so only
  // its rent moves: every register slot and socket stays as it is.
  Organism noCord = o;
  noCord.findNeuralAxonById(cord.id)->boneRestLength = 0.0f;
  Organism noJoin = o;
  noJoin.findNeuralAxonById(join.id)->boneRestLength = 0.0f;
  const float cordRent = stem::axonRentPerTick(cord, kRate) -
                         stem::axonRentPerTick(*noCord.findNeuralAxonById(cord.id), kRate);
  const float joinRent = stem::axonRentPerTick(join, kRate) -
                         stem::axonRentPerTick(*noJoin.findNeuralAxonById(join.id), kRate);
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

TEST_CASE("placenta 3: BIRTH cuts at the mouth; the placenta dies like any cell",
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
    // The template that won its last push: the fed drive on the cord, as in a pregnancy.
    o.findNode(bud.placentaNodeId)->lastTemplate = 0;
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
    // The cord stays the placenta's own axon, open where the mouth let go.
    const NeuralAxon* left = o.findNeuralAxonById(cord.id);
    REQUIRE(left != nullptr);
    CHECK(left->srcNodeId == bud.placentaNodeId);
    CHECK(left->uncappedNodeId != 0);
    CHECK(left->everJoined);
    CHECK(o.findNode(mouthId) == nullptr);  // the bud's cells left with the child
    const SkeletonNode* placenta = o.findNode(bud.placentaNodeId);
    REQUIRE(placenta != nullptr);
    CHECK(placenta->structuralMass == placentaMassBefore);
    CHECK_FALSE(placenta->alive);
    CHECK(placenta->deathStage == CellDeathStage::Dying);  // the generic death (Paul 2026-12-24)
    // The join is part of the placenta, open at the dying cell.
    const NeuralAxon* join = o.findNeuralAxonById(bud.joinAxonId);
    REQUIRE(join != nullptr);
    CHECK(join->placentaJoin);
    const std::uint8_t budSite = join->srcSocket;
    CHECK(join->uncappedNodeId == bud.placentaNodeId);
    const std::uint64_t sentBefore = placenta->ledgerAxonOut;
    const std::size_t storeBefore = placenta->store.size();
    REQUIRE(storeBefore > 0);
    const std::uint32_t joinId = bud.joinAxonId;
    Rng pushRng(3);
    int ticks = 0;
    std::uint64_t toChild = 0, delivered = 0, sent = 0;
    w.population.push_back(child);
    while (const SkeletonNode* dying = w.population.front().findNode(bud.placentaNodeId)) {
      REQUIRE(ticks < 100000);
      // What it pushes down its open cord bleeds into the water: no cell gets it.
      const NeuralAxon* open = w.population.front().findNeuralAxonById(cord.id);
      delivered += open != nullptr ? open->lastDeliveredBytes : 0u;
      sent = dying->ledgerAxonOut - sentBefore + dying->ledgerReleased;
      stem::push(w.population.front(), 10 + static_cast<std::uint64_t>(ticks), kRate, pushRng);
      const TissueDisposalPassReport d = disposeDeadTissuePass(
          w.population, w.field, w.world, kCell, kHeight, 10 + static_cast<std::uint64_t>(ticks),
          w.nextId);
      REQUIRE(d.energyDrift == 0);
      ++ticks;
    }
    INFO("ticks to go " << ticks);
    const Organism& after = w.population.front();
    CHECK(after.findNode(bud.placentaNodeId) == nullptr);
    CHECK(after.findNeuralAxonById(cord.id) == nullptr);  // its own axons went with it
    std::uint64_t bled = 0;  // on its way to the water (this loop never releases emissions)
    for (const EmissionParcel& p : after.emissions) {
      bled += p.kind == EmissionKind::Bleed && p.axonId == cord.id ? p.units : 0u;
    }
    CHECK(bled <= delivered);
    CHECK(static_cast<double>(bled) > 0.95 * static_cast<double>(delivered));  // less the dial's 3%
    CHECK(sent > 0);
    CHECK(ticks > 10);  // it bled its store out of the open cord, drive by drive
    for (const SkeletonNode& n : w.population.back().nodes) {
      toChild += n.ledgerAxonIn;
    }
    CHECK(toChild == 0);  // nor to the child: it had let go
    // The join went with it (Paul 2026-12-24): nothing left on the mother, her bud site free.
    CHECK(after.findNeuralAxonById(joinId) == nullptr);
    CHECK(socketEmpty(after, bud.hubNodeId, budSite));
    CHECK(stem::organismEnergy(after) + stem::organismEnergy(w.population.back()) == energyBefore);
  }
  CHECK(tested);
}

TEST_CASE("placenta 3b: a dying placenta's join neither docks nor withers into the mother",
          "[placenta][part][gate1]") {
  Womb w;
  w.startBud();
  Organism& o = w.mother();
  const BudState bud = o.buds.front();
  fill(*o.findNode(bud.placentaNodeId), 1000);
  Rng rng(3);
  stem::killCell(o, *o.findNode(bud.placentaNodeId), w.field, kRate, rng);
  NeuralAxon* join = o.findNeuralAxonById(bud.joinAxonId);
  REQUIRE(axonIsDangling(*join));
  // Unpaid past grace, as payUpkeep marks it.
  join->transitArrearsTicks = static_cast<std::uint16_t>(kNeuronBasalGraceTicks);
  const std::uint32_t mass = join->structuralMass;
  const std::size_t hubStore = o.findNode(bud.hubNodeId)->store.size();
  CHECK(stem::pruneAxons(o, w.field, kRate, rng) == 0);
  REQUIRE(o.findNeuralAxonById(bud.joinAxonId) != nullptr);
  CHECK(o.findNeuralAxonById(bud.joinAxonId)->structuralMass == mass);
  CHECK(o.findNode(bud.hubNodeId)->store.size() == hubStore);
  HgtDockPassOptions options;
  options.dockRateOverride = 1.0f;
  const HgtDockPassReport docks =
      tickHgtDockPass(w.population, w.field, w.world, kCell, kHeight, 1, w.nextId, options);
  CHECK(docks.candidates == 0);
  CHECK(w.mother().findNeuralAxonById(bud.joinAxonId)->uncappedNodeId == bud.placentaNodeId);
}

namespace {

// A womb whose BIRTH failed its cut: the first stream seed that makes a colony. Returns the bud as
// it was.
BudState makeColony(Womb& w) {
  for (std::uint64_t seed = 1; seed < 500; ++seed) {
    Womb t;
    t.startBud();
    Organism& o = t.mother();
    REQUIRE(testsupport::buildBudToLaunch(o, 0, kRate, Rng(5)));
    const BudState bud = o.buds.front();
    std::vector<Organism> newborns;
    Rng rng(seed);
    const BudReleaseResult r = releaseBud(o, 0, newborns, t.field, t.world, kCell, kHeight, 9,
                                          t.nextId, rng, nullptr, BudEndReason::Birth);
    if (r.colony) {
      REQUIRE(newborns.empty());
      REQUIRE(o.buds.empty());
      w.population = t.population;
      w.nextId = t.nextId;
      return bud;
    }
  }
  FAIL("no cut failed");
  return {};
}

}  // namespace

TEST_CASE("placenta 3c: a colony's unpaid join withers into the water, not into the mother",
          "[placenta][part][gate1]") {
  Womb w;
  const BudState bud = makeColony(w);
  Organism& o = w.mother();
  REQUIRE(o.findNode(bud.placentaNodeId)->alive);
  NeuralAxon* join = o.findNeuralAxonById(bud.joinAxonId);
  REQUIRE(join != nullptr);
  REQUIRE(join->placentaJoin);
  REQUIRE(join->uncappedNodeId == 0);
  // Unpaid past grace, as payUpkeep marks it.
  join->transitArrearsTicks = static_cast<std::uint16_t>(kNeuronBasalGraceTicks);
  REQUIRE(join->structuralMass > 0);
  const std::size_t hubStore = o.findNode(bud.hubNodeId)->store.size();
  const std::uint64_t hubIn = o.findNode(bud.hubNodeId)->ledgerAxonIn;
  const std::size_t placentaStore = o.findNode(bud.placentaNodeId)->store.size();
  const std::int64_t energyBefore = stem::organismEnergy(o);
  Rng rng(3);
  CHECK(stem::pruneAxons(o, w.field, kRate, rng) == 1);  // gone at once
  CHECK(o.findNeuralAxonById(bud.joinAxonId) == nullptr);
  CHECK(o.findNode(bud.hubNodeId)->store.size() == hubStore);
  CHECK(o.findNode(bud.hubNodeId)->ledgerAxonIn == hubIn);
  CHECK(o.findNode(bud.placentaNodeId)->store.size() == placentaStore);
  CHECK(stem::organismEnergy(o) == energyBefore);  // its structure is on its way to the water
}

TEST_CASE("placenta 3d: the pieces of a colony whose placenta died are called so",
          "[placenta][part][gate1]") {
  Womb w;
  const BudState bud = makeColony(w);
  SkeletonNode* placenta = w.mother().findNode(bud.placentaNodeId);
  placenta->store.resize(0);
  Rng rng(3);
  stem::killCell(w.mother(), *placenta, w.field, kRate, rng);
  int split = 0;
  for (std::uint64_t t = 10; t < 5000 && split == 0; ++t) {
    stem::push(w.population.front(), t, kRate, rng);
    const TissueDisposalPassReport d =
        disposeDeadTissuePass(w.population, w.field, w.world, kCell, kHeight, t, w.nextId);
    REQUIRE(d.energyDrift == 0);
    split += d.piecesSplit;
  }
  REQUIRE(split > 0);
  int pieces = 0;
  for (const Organism& o : w.population) {
    if (o.alive) {
      ++pieces;
      CHECK(o.origin == OrganismOrigin::ColonySeparation);
    }
  }
  CHECK(pieces == 2);  // the mother and her child
}

TEST_CASE("placenta 3e: a budding cell's death is called that, not a torn cord",
          "[placenta][part][gate1]") {
  Womb w;
  w.startBud();
  REQUIRE(w.growCell());
  REQUIRE(w.growCell());
  const BudState bud = w.mother().buds.front();
  // The hub dies; the rest of the mother lives. An empty store: its death is short.
  SkeletonNode* hub = w.mother().findNode(bud.hubNodeId);
  hub->store.clear();
  Rng rng(9);
  stem::killCell(w.mother(), *hub, w.field, kRate, rng);
  std::vector<BudEnd> ends;
  for (std::uint64_t t = 20; t < 5000 && ends.empty(); ++t) {
    for (Organism& o : w.population) {
      if (o.alive) stem::push(o, t, kRate, rng);
    }
    const TissueDisposalPassReport d =
        disposeDeadTissuePass(w.population, w.field, w.world, kCell, kHeight, t, w.nextId);
    REQUIRE(d.energyDrift == 0);
    const ReproductionPassReport r = tickParthenogenesisPass(
        w.population, w.field, w.world, kCell, kHeight, t, w.nextId, ParthenogenesisPassOptions{});
    REQUIRE(r.energyDrift == 0);
    ends = r.budEnds;
  }
  REQUIRE(ends.size() == 1);
  CHECK(ends.front().result.reason == BudEndReason::HubDied);
  CHECK(ends.front().tear == CordTear::None);
  CHECK(std::string(budEndReasonName(ends.front().result.reason)) == "hub_died");
}

TEST_CASE("placenta 3f: the birth burst is only for a birth the program finished",
          "[placenta][part][gate1]") {
  // Paul 2026-12-24: a complete child let go by a timeout or its placenta's death is born, but
  // the viewer's fireworks are for BIRTH alone.
  for (const BudEndReason reason :
       {BudEndReason::Birth, BudEndReason::TimedOut, BudEndReason::PlacentaDied}) {
    bool tested = false;
    for (std::uint64_t seed = 1; seed < 20 && !tested; ++seed) {
      Womb w;
      w.startBud();
      Organism& o = w.mother();
      REQUIRE(testsupport::buildBudToLaunch(o, 0, kRate, Rng(5)));
      std::vector<Organism> newborns;
      Rng rng(seed);
      const BudReleaseResult r = releaseBud(o, 0, newborns, w.field, w.world, kCell, kHeight, 9,
                                            w.nextId, rng, nullptr, reason);
      if (r.cutFailed) {
        continue;
      }
      tested = true;
      CHECK(r.born);
      CHECK(o.offspringSpawnedCount == 1);
      CHECK(o.parthenogenesisCelebrationStartTick == (reason == BudEndReason::Birth ? 9u : 0u));
    }
    REQUIRE(tested);
  }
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
  // The placenta is dying, on nothing now: the deletion pass sends it into the water.
  REQUIRE(mother.findNode(bud.placentaNodeId) != nullptr);
  CHECK(mother.findNode(bud.placentaNodeId)->deathStage == CellDeathStage::Dying);
  const TissueDisposalPassReport disposed = disposeDeadTissuePass(
      w.population, w.field, w.world, kCell, kHeight, 20, w.nextId);
  CHECK(disposed.energyDrift == 0);
  for (const Organism& org : w.population) {
    int live = 0, liveNone = 0;
    for (const SkeletonNode& n : org.nodes) {
      live += n.alive ? 1 : 0;
      liveNone += n.alive && isPlacenta(n) ? 1 : 0;
      CHECK_FALSE(isPlacenta(n));  // gone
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
    // The placenta dies like any cell.
    const SkeletonNode* placenta = w.population.front().findNode(bud.placentaNodeId);
    REQUIRE(placenta != nullptr);
    CHECK(placenta->deathStage == CellDeathStage::Dying);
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
  // An older file (the gen-0 kite as it was checked in until 2026-12-24, evolab.genome/7): its cord's restLength is read and
  // dropped, its cord's axon genes are the join's and its placenta's cordAxon the cord's.
  Genome old;
  std::string error;
  REQUIRE(loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/library/archive/gen0-kite-8socket-placenta.json", old,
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
