// Staged death, withering and withdrawal (D236, Paul 2026-12-11). Decay is the reverse of the
// build: a cell that could make an axon, a cord or a placenta can take it apart.
//
// Until D236 every death worked like necrosis (D35, 2026-11-25): one tick of recycling over the
// dying cell's axons, then the rest burst into the field. The D35 tests (recycle a, b, c) pinned
// that and were replaced by these:
//   - a withering axon (its rent unpaid past grace) detaches its far end and refunds its structure
//     to its maker at up to kAxonRetractSpeedup x its bandwidth a tick, shrinking; re-judged every
//     tick, so it stops when its maker pays again; with its maker dead the rest goes to the water;
//   - a dying cell pushes its store out by its frozen drives over ticks, then is deleted;
//   - a clean birth, or the placenta's death mid-build, releases the child at once and withdraws
//     the placenta and the cord into the parent's hub.
// Gates are physics: every ledger balances and the organism's energy (stores + structure + heat +
// releases + emissions on their way) is exactly conserved in every case.

#include "support/BudProgram.hpp"
#include "support/BuildProvision.hpp"
#include "sim/AxonBones.hpp"
#include "sim/AxonGrowth.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

using evolab::CellDeathStage;
using evolab::NeuronType;

constexpr float kRate = evolab::kEntropyRate;
constexpr std::uint32_t P = evolab::kCampPerceptorId;
constexpr std::uint32_t M = evolab::kCampMouthId;
constexpr std::uint32_t C = evolab::kCampComputerId;
constexpr std::uint32_t A = evolab::kCampActuatorId;

evolab::EnergonConfig noSunfall() {
  evolab::EnergonConfig config;
  config.supply = 0.0f;
  return config;
}

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

// A gen-0 camper (the kite: all twelve axons, seeded genes, gen-0 structure) laid out at rest.
evolab::Organism makeCamper(std::uint32_t id, std::uint64_t seed) {
  evolab::Organism organism = evolab::makeCamperOrganism(
      id, 0.0f, 0.0f, 1.0f, 0, 0, evolab::nominalBoneLength(evolab::kWorldCellSize));
  evolab::Rng rng(seed);
  organism.finalizeSpawn(kRate, rng);
  organism.alive = true;
  evolab::layoutNodesFromSkeletonLinks(organism);
  return organism;
}

// Give a cell exactly `units` of store, its ledger reset and booked as a birth credit, with the
// tank that holds it (D157).
void setStore(evolab::SkeletonNode& node, std::size_t units) {
  node.ledgerIngested = 0;
  node.ledgerAxonIn = 0;
  node.ledgerAxonOut = 0;
  node.ledgerSpent = 0;
  node.ledgerReleased = 0;
  node.ledgerBirthIn = 0;
  node.ledgerBirthOut = 0;
  node.ledgerGraftIn = 0;
  node.ledgerGraftOut = 0;
  node.ledgerDiscarded = 0;
  node.ledgerBuiltOut = 0;
  node.store.assign(units, evolab::kNeuronConfidenceNeutral);
  node.ledgerBirthIn = units;
  node.ledgerStructureIn = node.structuralMass;
  node.ledgerStructureOut = 0;
  evolab::stem::growTankTo(node, units);
}

std::int64_t energyOf(const evolab::Organism& organism) {
  return evolab::stem::organismEnergy(organism);
}

std::int64_t energyOf(const std::vector<evolab::Organism>& population) {
  std::int64_t total = 0;
  for (const evolab::Organism& organism : population) {
    total += energyOf(organism);
  }
  return total;
}

std::uint32_t axonId(const evolab::Organism& organism, std::uint32_t src, std::uint32_t dst) {
  const evolab::NeuralAxon* axon = organism.findNeuralAxon(src, dst);
  REQUIRE(axon != nullptr);
  return axon->id;
}

// As payUpkeep marks an axon whose rent went unpaid past grace this tick.
void markUnpaid(evolab::NeuralAxon& axon) {
  axon.transitArrearsTicks = static_cast<std::uint16_t>(evolab::kNeuronBasalGraceTicks);
}

// A camper with a bud on its computer, its placenta provisioned (booked), built by its program
// to its launch (`complete`) or for `cells` cells only.
struct Budded {
  evolab::Organism parent;
  std::uint32_t hubId = 0;
  std::uint32_t placentaId = 0;
  std::uint32_t cordId = 0;
};

Budded makeBudded(std::uint64_t seed, bool complete, int cells) {
  Budded b;
  b.parent = makeCamper(3, seed);
  for (evolab::SkeletonNode& node : b.parent.nodes) {
    setStore(node, evolab::capacity::storeCapacity(b.parent, node) / 2);
  }
  evolab::Rng rng(seed + 1);
  evolab::ParthenogenesisPassOptions options;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(b.parent, b.parent.computerNodeId, 1.0f, 0, kRate, rng, options));
  evolab::BudState& bud = b.parent.buds.front();
  b.hubId = bud.hubNodeId;
  b.placentaId = bud.placentaNodeId;
  b.cordId = bud.cordAxonId;
  evolab::SkeletonNode* placenta = b.parent.findNode(b.placentaId);
  REQUIRE(placenta != nullptr);
  const std::size_t add = evolab::kParthenogenesisChildEndowmentBytes +
                          evolab::testsupport::provisionForBuild(b.parent);
  placenta->store.insert(placenta->store.end(), add, evolab::kNeuronConfidenceNeutral);
  placenta->ledgerBirthIn += add;
  if (complete) {
    REQUIRE(evolab::testsupport::buildBudToLaunch(b.parent, 0, kRate, rng));
    REQUIRE(evolab::budPlanComplete(b.parent.buds.front()));
  } else {
    for (int i = 0; i < cells; ++i) {
      REQUIRE(evolab::testsupport::growNextBudCell(b.parent, 0, kRate, rng));
    }
    REQUIRE_FALSE(evolab::budPlanComplete(b.parent.buds.front()));
  }
  REQUIRE(evolab::stem::ledgerImbalancedNodes(b.parent) == 0);
  return b;
}

// Run the parent's withdrawals to their end (the hub's store drained each tick, as if spent, so
// its room never stops them). Checks every tick: at most kAxonRetractSpeedup x the cord's
// bandwidth units leave the placenta's side, energy conserved, ledgers balanced. Returns the ticks.
int withdrawToEnd(evolab::Organism& parent, const Budded& b, evolab::EnergonField& field,
                  evolab::Rng& rng, int& bad) {
  int ticks = 0;
  const std::int64_t energy = energyOf(parent);
  while (!parent.withdrawals.empty() && ticks < 200000) {
    const evolab::NeuralAxon* cord = parent.findNeuralAxonById(b.cordId);
    REQUIRE(cord != nullptr);
    const std::uint32_t budget = static_cast<std::uint32_t>(
        std::floor(evolab::kAxonRetractSpeedup *
                   static_cast<float>(evolab::stem::axonFeedBandwidth(*cord))));
    const auto held = [&]() {
      std::uint64_t h = 0;
      if (const evolab::SkeletonNode* p = parent.findNode(b.placentaId)) {
        h += p->store.size() + p->structuralMass;
      }
      if (const evolab::NeuralAxon* c = parent.findNeuralAxonById(b.cordId)) {
        h += c->structuralMass;
      }
      return h;
    };
    const std::uint64_t before = held();
    evolab::stem::withdrawPlacentas(parent, field, kRate, rng);
    const std::uint64_t after = held();
    bad += before - after <= budget ? 0 : 1;
    bad += evolab::stem::ledgerImbalancedNodes(parent) == 0 ? 0 : 1;
    bad += energyOf(parent) == energy ? 0 : 1;
    evolab::SkeletonNode* hub = parent.findNode(b.hubId);
    evolab::stem::spendFromCell(parent, *hub, static_cast<std::uint32_t>(hub->store.size()));
    ++ticks;
  }
  return ticks;
}

}  // namespace

TEST_CASE("death 1: a withering axon refunds its structure to its maker at most 3 x its bandwidth "
          "a tick, and shrinks",
          "[death][wither][part][gate1]") {
  evolab::EnergonField field(42, noSunfall());
  evolab::Organism camper = makeCamper(1, 7);
  for (evolab::SkeletonNode& node : camper.nodes) {
    setStore(node, node.id == M ? 0 : 100);
  }
  const std::uint32_t id = axonId(camper, M, C);
  evolab::NeuralAxon* axon = camper.findNeuralAxonById(id);
  // Its structure, 400 units (all of it refunds, a share lost on each hop).
  axon->structuralMass = 400;
  const float restBefore = axon->boneRestLength;
  const std::uint32_t massBefore = axon->structuralMass;
  const std::int64_t energyBefore = energyOf(camper);
  const std::uint64_t heatBefore = camper.ledgerEntropy;
  const std::uint64_t fieldBefore = camper.ledgerReleasedToField;
  const std::uint64_t makerInBefore = camper.findNode(M)->ledgerAxonIn;
  const std::uint64_t makerSpentBefore = camper.findNode(M)->ledgerSpent;
  const std::uint32_t budget = static_cast<std::uint32_t>(
      std::floor(evolab::kAxonRetractSpeedup *
                 static_cast<float>(evolab::stem::axonFeedBandwidth(*axon))));
  REQUIRE(budget > 0);

  evolab::Rng rng(3);
  int ticks = 0;
  int shrinks = 0;
  std::uint64_t retracted = 0;
  float rest = restBefore;
  while (camper.findNeuralAxonById(id) != nullptr && ticks < 10000) {
    markUnpaid(*camper.findNeuralAxonById(id));
    const std::uint64_t makerIn = camper.findNode(M)->ledgerAxonIn;
    const std::uint32_t massTick = camper.findNeuralAxonById(id)->structuralMass;
    evolab::stem::pruneAxons(camper, field, kRate, rng);
    ++ticks;
    // The refund lands only where the maker has room (a mouth's store is small): it uses it.
    evolab::SkeletonNode* m = camper.findNode(M);
    evolab::stem::spendFromCell(camper, *m, static_cast<std::uint32_t>(m->store.size()));
    const evolab::NeuralAxon* now = camper.findNeuralAxonById(id);
    const std::uint32_t took = now != nullptr ? massTick - now->structuralMass : massTick;
    const std::uint64_t landed = camper.findNode(M)->ledgerAxonIn - makerIn;
    INFO("tick " << ticks << " took " << took << " landed " << landed << " budget " << budget);
    CHECK(took <= budget);
    CHECK(landed <= took);
    retracted += took;
    if (now != nullptr) {
      // Its far end is detached: a free stick on its maker, open at an id no cell has.
      CHECK(now->uncappedNodeId != 0);
      CHECK(now->uncappedNodeId == now->dstNodeId);
      CHECK(camper.findNode(now->dstNodeId) == nullptr);
      CHECK(evolab::axonHasFreeTip(camper, *now));
      CHECK(now->everJoined);
      CHECK(now->boneRestLength <= rest);  // never lengthens while it withers
      shrinks += now->boneRestLength < rest ? 1 : 0;
      rest = now->boneRestLength;
      CHECK(now->lastRetractedBytes == took);
    }
    CHECK(evolab::stem::ledgerImbalancedNodes(camper) == 0);
    CHECK(energyOf(camper) == energyBefore);
  }
  const std::uint64_t refunded = camper.findNode(M)->ledgerAxonIn - makerInBefore;
  const std::uint64_t used = camper.findNode(M)->ledgerSpent - makerSpentBefore;
  const std::uint64_t hopLoss = camper.ledgerEntropy - heatBefore - used;
  std::cout << "[death 1] mass=" << massBefore << " budget=" << budget << " ticks=" << ticks
            << " shrinks=" << shrinks << " refunded=" << refunded << " hopLoss=" << hopLoss
            << " rest " << restBefore << "->" << rest << '\n';
  // Gone at 0 structure; every unit went to the maker or was the hop loss; none to the water.
  CHECK(camper.findNeuralAxonById(id) == nullptr);
  CHECK(retracted == massBefore);
  CHECK(ticks >= static_cast<int>((massBefore + budget - 1) / budget));
  CHECK(shrinks > 0);
  CHECK(camper.ledgerReleasedToField == fieldBefore);
  CHECK(refunded + hopLoss == massBefore);
  CHECK(refunded == camper.retractRefundTotal);
  CHECK(refunded > 0u);
  CHECK(energyOf(camper) == energyBefore);
}

TEST_CASE("death 2: a withering axon whose maker dies sends the rest to the water",
          "[death][wither][part][gate1]") {
  evolab::EnergonField field(42, noSunfall());
  evolab::Organism camper = makeCamper(1, 8);
  for (evolab::SkeletonNode& node : camper.nodes) {
    setStore(node, node.id == M ? 0 : 100);
  }
  const std::uint32_t id = axonId(camper, M, C);
  camper.findNeuralAxonById(id)->structuralMass = 400;
  const std::int64_t energyBefore = energyOf(camper);
  evolab::Rng rng(4);
  for (int t = 0; t < 2; ++t) {
    markUnpaid(*camper.findNeuralAxonById(id));
    evolab::stem::pruneAxons(camper, field, kRate, rng);
  }
  evolab::NeuralAxon* axon = camper.findNeuralAxonById(id);
  REQUIRE(axon != nullptr);
  const std::uint32_t rest = axon->structuralMass;
  REQUIRE(rest > 0u);
  REQUIRE(rest < 400u);
  // Its maker dies (staged death: it is no longer a live cell, so it cannot take the refund).
  evolab::stem::killCell(camper, *camper.findNode(M), field, kRate, rng);
  REQUIRE(camper.alive);
  REQUIRE(camper.findNode(M)->deathStage == CellDeathStage::Dying);
  const std::uint64_t makerIn = camper.findNode(M)->ledgerAxonIn;
  const std::uint64_t heat = camper.ledgerEntropy;
  const std::uint64_t toField = camper.ledgerReleasedToField;
  markUnpaid(*camper.findNeuralAxonById(id));
  evolab::stem::pruneAxons(camper, field, kRate, rng);
  std::cout << "[death 2] rest=" << rest << " toField=" << camper.ledgerReleasedToField - toField
            << " heat=" << camper.ledgerEntropy - heat << '\n';
  CHECK(camper.findNeuralAxonById(id) == nullptr);
  CHECK(camper.findNode(M)->ledgerAxonIn == makerIn);  // nothing refunded
  CHECK((camper.ledgerReleasedToField - toField) + (camper.ledgerEntropy - heat) == rest);
  CHECK(camper.ledgerReleasedToField > toField);
  CHECK(evolab::stem::ledgerImbalancedNodes(camper) == 0);
  CHECK(energyOf(camper) == energyBefore);
}

TEST_CASE("death 3: a dying cell pushes its store out by its frozen drives over ticks, then is "
          "deleted",
          "[death][dying][part][gate1]") {
  evolab::EnergonField field(42, noSunfall());
  evolab::Organism camper = makeCamper(1, 9);
  for (evolab::SkeletonNode& node : camper.nodes) {
    setStore(node, node.id == P ? 3000 : evolab::capacity::storeCapacity(camper, node) / 2);
  }
  // P's register: one template, every valve at 40/63. It won P's last push.
  evolab::SkeletonNode* p = camper.findNode(P);
  evolab::RegisterTemplate t;
  t.drive.assign(evolab::socketCount(*p), 40);
  p->energyRegister.templates = {t};
  p->lastTemplate = 0;
  const std::int64_t energyBefore = energyOf(camper);
  evolab::Rng rng(5);
  evolab::stem::killCell(camper, *p, field, kRate, rng);
  p = camper.findNode(P);
  REQUIRE(camper.alive);
  CHECK_FALSE(p->alive);
  CHECK(p->deathStage == CellDeathStage::Dying);
  CHECK(p->dyingTemplate == 0);
  CHECK(p->store.size() == 3000u);  // nothing burst at the death
  CHECK(p->ledgerReleased == 0u);
  CHECK(camper.findNode(M)->alive);
  // Its own capped axons stay (it pushes along them); the axons into it open at it.
  int outCapped = 0;
  int inOpen = 0;
  for (const evolab::NeuralAxon& axon : camper.neuralAxons) {
    outCapped += axon.srcNodeId == P && axon.uncappedNodeId == 0 ? 1 : 0;
    inOpen += axon.dstNodeId == P && axon.uncappedNodeId == P ? 1 : 0;
  }
  CHECK(outCapped == 3);
  CHECK(inOpen == 3);

  const std::uint64_t spentBefore = p->ledgerSpent;
  const float drive = evolab::valveDrive(40);
  std::uint64_t tick = 1;
  int pushes = 0;
  std::size_t last = p->store.size();
  int bad = 0;
  while (camper.findNode(P)->deathStage == CellDeathStage::Dying && pushes < 20000) {
    evolab::stem::push(camper, ++tick, kRate, rng);
    evolab::stem::payUpkeep(camper, field, kRate, rng);
    ++pushes;
    p = camper.findNode(P);
    // By its frozen template, whatever it reads; never more than each axon's bandwidth.
    bad += p->lastTemplate == 0 ? 0 : 1;
    for (const evolab::NeuralAxon& axon : camper.neuralAxons) {
      if (axon.srcNodeId == P && axon.uncappedNodeId == 0) {
        bad += axon.lastDrive == drive ? 0 : 1;
        bad += axon.lastCarriedBytes <= axon.lastBandwidthBytes ? 0 : 1;
      }
    }
    bad += p->store.size() <= last ? 0 : 1;
    if (p->deathStage == CellDeathStage::Dying) {
      bad += p->dyingMovedBytes > 0 ? 0 : 1;
      bad += last - p->store.size() == p->dyingMovedBytes ? 0 : 1;
    }
    last = p->store.size();
    bad += evolab::stem::ledgerImbalancedNodes(camper) == 0 ? 0 : 1;
    bad += energyOf(camper) == energyBefore ? 0 : 1;
  }
  p = camper.findNode(P);
  std::cout << "[death 3] pushes while dying=" << pushes << " moved out (axons, vents)="
            << p->ledgerAxonOut << " left=" << p->store.size() << " bad=" << bad << '\n';
  CHECK(bad == 0);
  CHECK(pushes > 1);  // over ticks, not at once
  REQUIRE(p->deathStage == CellDeathStage::Dead);
  CHECK(p->dyingMovedBytes == 0u);
  CHECK(p->ledgerSpent == spentBefore);  // it paid no upkeep while dying
  CHECK(p->ledgerAxonOut > 0u);

  // Deleted by the deletion pass: its own axons go into the water with it; the axons into it
  // dangle from their live makers as free sticks.
  const std::uint64_t left = p->store.size();
  std::uint64_t ownAxons = 0;
  for (const evolab::NeuralAxon& axon : camper.neuralAxons) {
    ownAxons += axon.srcNodeId == P ? axon.structuralMass : 0u;
  }
  const std::uint64_t shell = p->structuralMass;
  const std::uint64_t heat = camper.ledgerEntropy;
  const std::uint64_t toField = camper.ledgerReleasedToField;
  const evolab::stem::DisposalReport report =
      evolab::stem::disposeDeadCells(camper, field, kRate, rng);
  CHECK(report.cellsRemoved == 1);
  CHECK(report.axonsRemoved == 3);
  CHECK(report.axonsFreed == 3);
  CHECK(camper.findNode(P) == nullptr);
  CHECK((camper.ledgerReleasedToField - toField) + (camper.ledgerEntropy - heat) ==
        left + shell + ownAxons);
  CHECK(evolab::stem::ledgerImbalancedNodes(camper) == 0);
  CHECK(energyOf(camper) == energyBefore);
}

TEST_CASE("death 4: a clean birth refunds the placenta and the cord to the parent",
          "[death][withdrawal][budding][part][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  evolab::EnergonField field(42, noSunfall());
  const Budded b = makeBudded(11, true, 0);
  // A seed whose cut is clean (the cut fails at the world entropy rate).
  evolab::Organism parent;
  std::vector<evolab::Organism> newborns;
  evolab::BudReleaseResult result;
  std::uint32_t nextId = 100;
  std::int64_t energyBefore = 0;
  std::uint64_t held = 0;
  for (std::uint64_t seed = 1; seed < 50; ++seed) {
    parent = b.parent;
    newborns.clear();
    nextId = 100;
    // What goes back up the cord: the placenta's store and structure, its joins to the bud (their
    // structure folds into it) and the cord's own structure.
    held = parent.findNode(b.placentaId)->store.size() +
           parent.findNode(b.placentaId)->structuralMass;
    for (const evolab::NeuralAxon& axon : parent.neuralAxons) {
      const bool budCell =
          std::find(parent.buds.front().builtNodeIds.begin(),
                    parent.buds.front().builtNodeIds.end(),
                    axon.dstNodeId) != parent.buds.front().builtNodeIds.end();
      if (axon.id == b.cordId || (axon.srcNodeId == b.placentaId && budCell)) {
        held += axon.structuralMass;
      }
    }
    energyBefore = energyOf(parent);
    evolab::Rng rng(seed);
    result = evolab::releaseBud(parent, 0, newborns, field, world, 1.0f,
                                evolab::kTerrainHeightScale, 1, nextId, rng);
    if (result.born) {
      break;
    }
  }
  REQUIRE(result.born);
  REQUIRE(newborns.size() == 1);
  CHECK(energyOf(parent) + energyOf(newborns.front()) == energyBefore);
  CHECK(evolab::stem::ledgerImbalancedNodes(parent) == 0);
  CHECK(evolab::stem::ledgerImbalancedNodes(newborns.front()) == 0);
  // The placenta is the parent's again: withdrawn, not dead, still on its cord.
  const evolab::SkeletonNode* placenta = parent.findNode(b.placentaId);
  REQUIRE(placenta != nullptr);
  CHECK_FALSE(placenta->alive);
  CHECK(placenta->deathStage == CellDeathStage::Withdrawn);
  const evolab::NeuralAxon* cord = parent.findNeuralAxonById(b.cordId);
  REQUIRE(cord != nullptr);
  CHECK(cord->withdrawing);
  CHECK(cord->uncappedNodeId == 0u);
  REQUIRE(parent.withdrawals.size() == 1);
  CHECK(parent.buds.empty());
  // Nothing of the placenta went into the water at the cut.
  CHECK(placenta->ledgerReleased == 0u);

  const std::uint64_t hubIn = parent.findNode(b.hubId)->ledgerAxonIn;
  const std::uint64_t heat = parent.ledgerEntropy;
  const std::uint64_t toField = parent.ledgerReleasedToField;
  const std::uint64_t spentBefore = parent.findNode(b.hubId)->ledgerSpent;
  evolab::Rng rng(77);
  int bad = 0;
  const int ticks = withdrawToEnd(parent, b, field, rng, bad);
  const std::uint64_t got = parent.findNode(b.hubId)->ledgerAxonIn - hubIn;
  const std::uint64_t drained = parent.findNode(b.hubId)->ledgerSpent - spentBefore;
  const std::uint64_t lost = parent.ledgerEntropy - heat - drained;
  std::cout << "[death 4] held=" << held << " ticks=" << ticks << " hubGot=" << got
            << " hopLoss=" << lost << " bad=" << bad << '\n';
  CHECK(bad == 0);
  CHECK(parent.withdrawals.empty());
  CHECK(parent.findNode(b.placentaId) == nullptr);
  CHECK(parent.findNeuralAxonById(b.cordId) == nullptr);
  CHECK(parent.ledgerReleasedToField == toField);  // none of it into the water
  CHECK(got + lost == held);
  CHECK(got == parent.withdrawRefundTotal);
  CHECK(static_cast<double>(got) > 0.9 * static_cast<double>(held));
  // The parent is the body it was before it fruited.
  CHECK(parent.nodes.size() == 4u);
  CHECK(parent.neuralAxons.size() == 12u);
  CHECK(evolab::countDanglingAxons(parent) == 0);
  CHECK(evolab::stem::ledgerImbalancedNodes(parent) == 0);
}

TEST_CASE("death 5: a placenta death mid-build releases the bud, and the placenta is withdrawn",
          "[death][withdrawal][budding][part][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  evolab::EnergonField field(42, noSunfall());
  Budded b = makeBudded(21, false, 2);
  std::vector<std::uint32_t> budCells;
  for (std::uint32_t id : b.parent.buds.front().builtNodeIds) {
    if (id != 0) {
      budCells.push_back(id);
    }
  }
  REQUIRE(budCells.size() == 2);
  bool placentaWasAlive = false;

  SECTION("the placenta starves (staged death)") {
    evolab::Rng rng(5);
    evolab::stem::killCell(b.parent, *b.parent.findNode(b.placentaId), field, kRate, rng);
    REQUIRE(b.parent.findNode(b.placentaId)->deathStage == CellDeathStage::Dying);
  }
  SECTION("the hub cannot pay the cord (its rent unpaid past grace this tick)") {
    markUnpaid(*b.parent.findNeuralAxonById(b.cordId));
    placentaWasAlive = true;
  }
  const std::size_t placentaStore = b.parent.findNode(b.placentaId)->store.size();
  std::vector<evolab::Organism> population{b.parent};
  const std::int64_t energyBefore = energyOf(population);
  std::uint32_t nextId = 100;
  const evolab::ReproductionPassReport report = evolab::tickParthenogenesisPass(
      population, field, world, 1.0f, evolab::kTerrainHeightScale, 1, nextId);
  CHECK(report.energyDrift == 0);
  CHECK(report.budsReleased == 1);
  CHECK(report.births == 0);  // two of four cells: not viable
  REQUIRE(population.size() == 2);
  evolab::Organism& parent = population[0];
  const evolab::Organism& child = population[1];
  CHECK(energyOf(population) == energyBefore);
  // Released at once as its own body: not viable, so it died there and went into the water.
  CHECK(child.parentOrganismId == parent.id);
  CHECK_FALSE(child.alive);
  CHECK(child.nodes.size() == budCells.size());
  for (const evolab::SkeletonNode& node : child.nodes) {
    CHECK(node.store.empty());
  }
  CHECK(child.ledgerReleasedToField > 0u);
  // The bud's cells left the parent; the placenta stays, withdrawn up its cord.
  CHECK(parent.buds.empty());
  for (std::uint32_t id : budCells) {
    CHECK(parent.findNode(id) == nullptr);
  }
  const evolab::SkeletonNode* placenta = parent.findNode(b.placentaId);
  REQUIRE(placenta != nullptr);
  CHECK(placenta->deathStage == CellDeathStage::Withdrawn);
  CHECK(placenta->store.size() == placentaStore);  // nothing burst or pushed
  REQUIRE(parent.withdrawals.size() == 1);
  REQUIRE(parent.findNeuralAxonById(b.cordId) != nullptr);
  CHECK(parent.findNeuralAxonById(b.cordId)->withdrawing);
  CHECK(evolab::stem::ledgerImbalancedNodes(parent) == 0);

  // The deletion pass withdraws it: the hub gets it back, tick by tick.
  const std::uint64_t hubIn = parent.findNode(b.hubId)->ledgerAxonIn;
  int passes = 0;
  int bad = 0;
  while (!population[0].withdrawals.empty() && passes < 200000) {
    const std::int64_t e = energyOf(population);
    const evolab::TissueDisposalPassReport d = evolab::disposeDeadTissuePass(
        population, field, world, 1.0f, evolab::kTerrainHeightScale, 2, nextId);
    bad += d.energyDrift == 0 ? 0 : 1;
    bad += energyOf(population) == e ? 0 : 1;
    evolab::SkeletonNode* hub = population[0].findNode(b.hubId);
    evolab::stem::spendFromCell(population[0], *hub, static_cast<std::uint32_t>(hub->store.size()));
    ++passes;
  }
  const std::uint64_t got = population[0].findNode(b.hubId)->ledgerAxonIn - hubIn;
  std::cout << "[death 5] placentaAlive=" << placentaWasAlive << " placentaStore=" << placentaStore
            << " passes=" << passes << " hubGot=" << got << " bad=" << bad << '\n';
  CHECK(bad == 0);
  CHECK(population[0].withdrawals.empty());
  CHECK(population[0].findNode(b.placentaId) == nullptr);
  CHECK(got > placentaStore / 2);
  CHECK(population[0].nodes.size() == 4u);
  CHECK(evolab::countDanglingAxons(population[0]) == 0);
  CHECK(evolab::stem::ledgerImbalancedNodes(population[0]) == 0);
}

TEST_CASE("death 6: a withering axon whose maker pays again stops shrinking, and may grow again",
          "[death][wither][part][gate1]") {
  evolab::EnergonField field(42, noSunfall());
  evolab::Organism camper = makeCamper(1, 12);
  for (evolab::SkeletonNode& node : camper.nodes) {
    setStore(node, evolab::capacity::storeCapacity(camper, node) / 2);
  }
  evolab::SkeletonNode* maker = camper.findNode(M);
  maker->cellGraceGene = 1.0e9f;  // its own debt does not kill it in this test
  const std::uint32_t id = axonId(camper, M, C);
  {
    evolab::NeuralAxon* axon = camper.findNeuralAxonById(id);
    // Exactly the price of its length, so every unit refunded shortens it.
    axon->structuralMass = static_cast<std::uint32_t>(
        std::ceil(evolab::stem::axonBuildCost(*axon, axon->boneRestLength)));
    axon->upkeepDebtBytes = static_cast<std::uint32_t>(
        std::ceil(evolab::stem::axonGraceBytes(camper, *axon, kRate))) + 3u;
  }
  const float restBefore = camper.findNeuralAxonById(id)->boneRestLength;
  const std::int64_t energyBefore = energyOf(camper);
  evolab::Rng rng(6);

  // Its maker cannot pay (its store spent every tick): it withers.
  for (int t = 0; t < 3; ++t) {
    evolab::SkeletonNode* m = camper.findNode(M);
    evolab::stem::spendFromCell(camper, *m, static_cast<std::uint32_t>(m->store.size()));
    evolab::stem::payUpkeep(camper, field, kRate, rng);
    REQUIRE(evolab::axonMarkedForPruning(*camper.findNeuralAxonById(id)));
    evolab::stem::pruneAxons(camper, field, kRate, rng);
    REQUIRE(camper.findNeuralAxonById(id) != nullptr);
  }
  const evolab::NeuralAxon* withered = camper.findNeuralAxonById(id);
  const float restWithered = withered->boneRestLength;
  const std::uint32_t massWithered = withered->structuralMass;
  CHECK(restWithered < restBefore);
  CHECK(withered->growing);  // growing toward its reach again
  CHECK(withered->boneReach >= restBefore);
  REQUIRE(massWithered > 0u);

  // Its maker is fed and pays: re-judged every tick, it withers no more.
  setStore(*camper.findNode(M), evolab::capacity::storeCapacity(camper, *camper.findNode(M)));
  const std::int64_t energyFed = energyOf(camper);
  int bad = 0;
  for (int t = 0; t < 20; ++t) {
    evolab::stem::payUpkeep(camper, field, kRate, rng);
    const evolab::NeuralAxon* axon = camper.findNeuralAxonById(id);
    REQUIRE(axon != nullptr);
    bad += evolab::axonMarkedForPruning(*axon) ? 1 : 0;
    evolab::stem::pruneAxons(camper, field, kRate, rng);
    axon = camper.findNeuralAxonById(id);
    REQUIRE(axon != nullptr);
    bad += axon->boneRestLength == restWithered ? 0 : 1;
    bad += axon->structuralMass == massWithered ? 0 : 1;
    bad += axon->lastRetractedBytes == 0u ? 0 : 1;
    bad += axon->upkeepDebtBytes == 0u ? 0 : 1;
    bad += evolab::stem::ledgerImbalancedNodes(camper) == 0 ? 0 : 1;
    bad += energyOf(camper) == energyFed ? 0 : 1;
  }
  std::cout << "[death 6] rest " << restBefore << " -> " << restWithered << " (mass "
            << massWithered << "), then held for 20 paid ticks, bad=" << bad << '\n';
  CHECK(bad == 0);
  CHECK(camper.findNeuralAxonById(id)->growing);
  CHECK(energyOf(camper) == energyFed);
  (void)energyBefore;
}
