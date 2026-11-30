// Axons grow by ray cast at placement (D99) and unended axons are heritable (D102), 2026-11-28,
// settled by Paul.
//
// An axon placed in a build step (or in gen-0 assembly) grows from its source along its planned
// direction up to its bone length gene (its reach); the first cell it hits decides: its target
// (a bond as planned), another cell (a bond there if a junction faces it with room, else a loose
// axon stopped at that cell's surface), or nothing (a loose axon of its reach). The length grown
// is what it costs (D84); a loose axon pays rent by length (D86) and is pruned past its grace
// (D95), its structure released into the water (D55). An axon gene may have no target (dst 0):
// it grows to its reach and stays an open pipe if it meets nothing, and it is read back off the
// body and inherited like any axon gene.

#include "engine/core/random/Random.hpp"
#include "harness/FeedbagHarness.hpp"
#include "sim/AxonBones.hpp"
#include "sim/AxonGrowth.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemBinding.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"
#include "support/GenomeDerived.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <vector>

namespace {

using evolab::AxonGrowthOutcome;
using evolab::NeuronType;
using evolab::SocketType;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr std::uint32_t M = evolab::kCampMouthId;
constexpr std::uint32_t C = evolab::kCampComputerId;

float side() { return evolab::nominalBoneLength(kCell); }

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

// A cell at (x, z), counting from north (frame turn 0, right-handed), every socket a vent.
evolab::SkeletonNode cellAt(std::uint32_t id, float x, float z, std::size_t store = 0) {
  evolab::SkeletonNode node;
  node.id = id;
  node.neuron = NeuronType::Computer;
  node.alive = true;
  node.worldX = x;
  node.worldZ = z;
  node.tasteRadiusFactor = 0.0f;
  node.socketTypes = evolab::allVents();
  node.store.assign(store, evolab::kNeuronConfidenceNeutral);
  node.ledgerBirthIn = store;
  return node;
}

evolab::Organism bodyOf(const std::vector<evolab::SkeletonNode>& cells) {
  evolab::Organism o;
  o.id = 1;
  o.alive = true;
  o.nodes = cells;
  o.rootNodeId = cells.front().id;
  for (const evolab::SkeletonNode& n : o.nodes) {
    o.ledgerEndowment += n.store.size();
  }
  return o;
}

// An axon from `src` along the link-frame turn `turn` (its source counts from north, right-handed,
// so the local turn is the link turn), of rest length `reach`, out of socket `socket`.
evolab::NeuralAxon rayAxon(std::uint32_t src, std::uint32_t dst, float turn, float reach,
                           std::uint8_t socket) {
  evolab::AxonGenes genes = evolab::axonGenesAtSeed();
  genes.boneRestLength = reach;
  genes.boneAngle = turn;
  genes.srcSocket = socket;
  return evolab::buildAxon(genes, src, dst);
}

// S (1) at the origin, X (2) one side north of it, T (3) two sides north; an axon S -> T along
// north, of reach two sides: X is in its way.
struct Line {
  evolab::Organism body = bodyOf({cellAt(1, 0.0f, 0.0f, 5000), cellAt(2, 0.0f, side(), 5000),
                                  cellAt(3, 0.0f, 2.0f * side(), 5000)});
  evolab::NeuralAxon axon = rayAxon(1, 3, 0.0f, 2.0f * side(), 0);
};

// X's socket facing back down the ray (south): the socket nearest the turn pi in X's count.
std::uint8_t facingSocket() { return evolab::nearestFreeSocket(3.14159265f, evolab::kRegisterSocketCount, nullptr); }

struct Room {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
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
  }
  evolab::Organism* camper() { return population.findByLineage(camperId); }
};

void endowPlacenta(evolab::Organism& o, std::size_t units) {
  evolab::SkeletonNode* placenta = o.findNode(o.buds.front().placentaNodeId);
  REQUIRE(placenta != nullptr);
  placenta->store.insert(placenta->store.end(), units, evolab::kNeuronConfidenceNeutral);
  placenta->ledgerBirthIn += units;
  o.ledgerEndowment += units;
}

// An unended axon gene (D102) of `source`: out of `socket` along that socket, of reach `reach`.
evolab::AxonGenes unendedGene(std::uint32_t source, std::uint8_t socket, float reach) {
  evolab::AxonGenes genes = evolab::axonGenesAtSeed();
  genes.srcLocusId = source;
  genes.dstLocusId = 0;
  genes.srcSocket = socket;
  genes.dstSocket = evolab::kNoSocket;
  genes.boneAngle = evolab::socketLocalTurn(socket, evolab::kRegisterSocketCount);
  genes.boneRestLength = reach;
  return genes;
}

// The socket of `cell` in the genome that no axon end holds and that points furthest from every
// other cell of the planned layout, the placenta included (it sits off the first cell's socket 0
// in gestation): an open direction for an unended gene.
std::uint8_t openSocket(const evolab::Genome& g, std::uint32_t cell) {
  evolab::Organism lay;
  REQUIRE(evolab::plannedLayout(g, g.fruiting.buildOrder.front(), lay,
                                evolab::PlacentaPlan{true, 0}));
  const evolab::SkeletonNode* c = lay.findNode(cell);
  REQUIRE(c != nullptr);
  std::uint8_t best = evolab::kNoSocket;
  float bestClear = -1.0f;
  for (std::uint8_t s = 0; s < evolab::kWorldHubSocketCount; ++s) {
    if (!evolab::socketEmpty(lay, cell, s)) {
      continue;
    }
    const float a = evolab::socketLinkTurn(evolab::cellSocketFrame(*c), s);
    float clear = 10.0f;
    for (const evolab::SkeletonNode& n : lay.nodes) {
      if (n.id == cell) {
        continue;
      }
      const float d = std::atan2(n.worldX - c->worldX, n.worldZ - c->worldZ);
      clear = std::min(clear, std::fabs(engine::core::kinematics::normalizeAngle(d - a)));
    }
    if (clear > bestClear) {
      bestClear = clear;
      best = s;
    }
  }
  return best;
}

}  // namespace

TEST_CASE("grow 1: a ray that reaches its target bonds as planned; the gen-0 kite's every axon "
          "reaches its target",
          "[growth][axon-growth][part][gate1]") {
  SECTION("two cells") {
    evolab::Organism o = bodyOf({cellAt(1, 0.0f, 0.0f), cellAt(3, 0.0f, side())});
    evolab::NeuralAxon axon = rayAxon(1, 3, 0.0f, side(), 0);
    const evolab::NeuralAxon before = axon;
    const evolab::AxonGrowthResult r = evolab::growAxon(o, axon, kCell);
    CHECK(r.outcome == AxonGrowthOutcome::Target);
    CHECK(r.hitNodeId == 3u);
    CHECK(axon.dstNodeId == 3u);
    CHECK(axon.uncappedNodeId == 0u);
    CHECK(axon.boneRestLength == before.boneRestLength);  // as planned: its genes
    CHECK(axon.boneAngle == before.boneAngle);
    // A target off the planned line by less than the two radii is still reached.
    evolab::Organism off = bodyOf({cellAt(1, 0.0f, 0.0f), cellAt(3, 0.5f, side() * 1.02f)});
    evolab::NeuralAxon skew = rayAxon(1, 3, 0.0f, side(), 0);
    CHECK(evolab::growAxon(off, skew, kCell).outcome == AxonGrowthOutcome::Target);
  }
  SECTION("the gen-0 kite: unchanged (every planned axon reaches its target unobstructed)") {
    for (const evolab::Handedness hand : {evolab::Handedness::Right, evolab::Handedness::Left}) {
      evolab::Genome kite = evolab::gen0KiteGenome();
      kite.organism.handedness = hand;
      std::vector<evolab::AxonGrowthResult> growth;
      evolab::growGenomeAtPlan(kite, &growth);
      REQUIRE(growth.size() == 12);
      for (std::size_t i = 0; i < growth.size(); ++i) {
        CAPTURE(i);
        CHECK(growth[i].grown);
        CHECK(growth[i].outcome == AxonGrowthOutcome::Target);
        CHECK(growth[i].hitNodeId == kite.axons[i].dstLocusId);
      }
    }
  }
}

TEST_CASE("grow 2: a ray blocked by another cell bonds into it when a junction faces it, else "
          "stays loose at its surface (where a re-dock may later take it)",
          "[growth][axon-growth][redock][part][gate1]") {
  SECTION("a free junction faces it: a bond to the blocker, seated where the cells are") {
    Line f;
    f.body.findNode(2)->socketTypes[facingSocket()] = SocketType::Junction;
    const evolab::AxonGrowthResult r = evolab::growAxon(f.body, f.axon, kCell);
    CHECK(r.outcome == AxonGrowthOutcome::OtherCell);
    CHECK(r.hitNodeId == 2u);
    CHECK(f.axon.dstNodeId == 2u);
    CHECK(f.axon.uncappedNodeId == 0u);
    CHECK(f.axon.dstSocket == facingSocket());
    CHECK(f.axon.srcSocket == 0);
    CHECK(f.axon.boneRestLength == Catch::Approx(side()).margin(1.0e-5));
    CHECK(f.axon.boneMuscle == false);
  }
  SECTION("the facing socket is a vent, or a junction already held: loose, its tip at the surface") {
    for (int k = 0; k < 2; ++k) {
      CAPTURE(k);
      Line f;
      if (k == 1) {
        f.body.findNode(2)->socketTypes[facingSocket()] = SocketType::Junction;
        evolab::NeuralAxon held = rayAxon(2, 1, 3.14159265f, side(), facingSocket());
        held.dstSocket = 0;
        f.body.addNeuralAxon(held);  // X -> S holds X's facing junction
      }
      // A free junction elsewhere on X does not count: only the facing one.
      f.body.findNode(2)->socketTypes[evolab::socketAlongCount(facingSocket(), 1, evolab::kRegisterSocketCount)] =
          SocketType::Junction;
      const evolab::AxonGrowthResult r = evolab::growAxon(f.body, f.axon, kCell);
      CHECK(r.outcome == AxonGrowthOutcome::Surface);
      CHECK(r.hitNodeId == 2u);
      // It stops where its tip touches X: one side less X's radius and its own.
      const float expected = side() - evolab::cellColliderRadius(kCell) - evolab::kBoneColliderRadius;
      CHECK(f.axon.boneRestLength == Catch::Approx(expected).margin(2.0e-3));
      CHECK(f.axon.uncappedNodeId != 0u);
      CHECK(f.axon.uncappedNodeId == f.axon.dstNodeId);
      CHECK(f.body.findNode(f.axon.dstNodeId) == nullptr);
      CHECK(f.axon.dstSocket == evolab::kNoSocket);
      f.body.addNeuralAxon(f.axon);
      const evolab::NeuralAxon& placed = f.body.neuralAxons.back();
      REQUIRE(evolab::axonHasFreeTip(f.body, placed));
      float x = 0.0f;
      float z = 0.0f;
      REQUIRE(evolab::freeBoneTipPose(f.body, placed, x, z));
      CHECK(std::fabs(x) < 1.0e-4f);
      CHECK(z == Catch::Approx(expected).margin(2.0e-3));
    }
  }
  SECTION("loose at the surface, a re-dock (D76) can take it into X's free junction") {
    Line f;
    const std::uint8_t spare = evolab::socketAlongCount(facingSocket(), 1, evolab::kRegisterSocketCount);
    f.body.findNode(2)->socketTypes[spare] = SocketType::Junction;
    REQUIRE(evolab::growAxon(f.body, f.axon, kCell).outcome == AxonGrowthOutcome::Surface);
    f.body.addNeuralAxon(f.axon);
    const std::uint32_t id = f.body.neuralAxons.back().id;
    std::vector<evolab::Organism> population{f.body};
    evolab::EnergonField field(5, noSunfall());
    engine::core::random::WorldRandom random(7);
    random.beginTick(1);
    evolab::HgtDockPassOptions options;
    options.dockRateOverride = 1.0f;
    options.autapseRateOverride = 0.0f;
    const evolab::HgtDockPassReport report =
        evolab::tickHgtDockPass(population, field, kCell, evolab::kEntropyRate, random, options);
    CHECK(report.internalCandidates == 1);
    CHECK(report.internalDocks == 1);
    const evolab::NeuralAxon* docked = population.front().findNeuralAxonById(id);
    REQUIRE(docked != nullptr);
    CHECK(docked->uncappedNodeId == 0u);
    CHECK(docked->dstNodeId == 2u);
    CHECK(docked->dstSocket == spare);
  }
  SECTION("the first cell in the way decides, not the target behind it") {
    Line f;
    f.body.findNode(3)->socketTypes[facingSocket()] = SocketType::Junction;  // T would take it
    CHECK(evolab::growAxon(f.body, f.axon, kCell).hitNodeId == 2u);
    // A dead cell in the way does not stop it.
    Line g;
    g.body.findNode(2)->alive = false;
    CHECK(evolab::growAxon(g.body, g.axon, kCell).outcome == AxonGrowthOutcome::Target);
  }
}

TEST_CASE("grow 3: a ray that meets nothing leaves a loose axon of its full reach",
          "[growth][axon-growth][part][gate1]") {
  for (const std::uint32_t target : {0u, 3u}) {
    CAPTURE(target);
    // The target (if any) out of reach to the east; the ray runs north.
    evolab::Organism o = bodyOf({cellAt(1, 0.0f, 0.0f), cellAt(3, 3.0f * side(), 0.0f)});
    const float reach = 1.5f * side();
    evolab::NeuralAxon axon = rayAxon(1, target, 0.0f, reach, 0);
    const evolab::AxonGrowthResult r = evolab::growAxon(o, axon, kCell);
    CHECK(r.outcome == AxonGrowthOutcome::Nothing);
    CHECK(r.loose());
    CHECK(axon.boneRestLength == Catch::Approx(reach));
    CHECK(axon.uncappedNodeId == axon.dstNodeId);
    CHECK(o.findNode(axon.dstNodeId) == nullptr);
    o.addNeuralAxon(axon);
    float x = 0.0f;
    float z = 0.0f;
    REQUIRE(evolab::freeBoneTipPose(o, o.neuralAxons.back(), x, z));
    CHECK(std::fabs(x) < 1.0e-5f);
    CHECK(z == Catch::Approx(reach).margin(1.0e-5));
    // It pays rent by its volume (D147: the structure rule, the entropy rate x a cell's basal x
    // its capsule's share of a cell) from its one live cell.
    CHECK(evolab::stem::axonRentPerTick(o.neuralAxons.back(), evolab::kEntropyRate) ==
          Catch::Approx(evolab::kEntropyRate * evolab::kStemCellBasalCostPerTick *
                        evolab::stem::frameVolumeShare(reach)));
  }
}

TEST_CASE("grow 4: a build step pays the D84 price on the length each axon actually grew",
          "[growth][axon-growth][rent][cost][budding][part][gate1]") {
  // The kite's bud (exact copy, forced start at the computer's bud site, as rent 2); its first
  // cell M is given an unended axon gene (D102) out of its most open socket (away from the
  // placenta and the planned kite), of reach 1.7 sides: at step 1 nothing else is built round M,
  // so it grows its full reach. (The surface case's length is checked in grow 2.)
  Room room;
  evolab::Organism mother = *room.camper();
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(mother, C, kCell, 0, evolab::kEntropyRate, rng, options));
  evolab::Genome& genome = mother.buds.front().genome;
  // 1.7 sides: a price of 13.6 bytes, so the stochastic rounding's fraction is tested too.
  const float reach = 1.7f * side();
  const std::uint8_t socket = openSocket(genome, M);
  REQUIRE(socket < evolab::kWorldHubSocketCount);
  genome.axons.push_back(unendedGene(M, socket, reach));
  endowPlacenta(mother, 2000000);
  const std::int64_t driftBefore = evolab::stem::organismLedgerDrift(mother);
  constexpr int kRuns = 2000;
  double massSum = 0.0;
  for (int run = 0; run < kRuns; ++run) {
    evolab::Organism o = mother;
    evolab::Rng r(static_cast<std::uint64_t>(run) + 101);
    const std::size_t before = o.neuralAxons.size();
    REQUIRE(evolab::tryBuildStep(o, 0, evolab::kEntropyRate, r));
    REQUIRE(o.nodes.back().neuron == NeuronType::Mouth);
    REQUIRE(o.neuralAxons.size() == before + 2);  // the feed axon and the unended axon
    const evolab::NeuralAxon* loose = nullptr;
    for (std::size_t k = before; k < o.neuralAxons.size(); ++k) {
      if (o.neuralAxons[k].uncappedNodeId != 0) {
        loose = &o.neuralAxons[k];
      }
    }
    REQUIRE(loose != nullptr);
    CHECK(loose->srcNodeId == o.nodes.back().id);
    CHECK(loose->srcSocket == socket);
    CHECK(loose->boneRestLength == Catch::Approx(reach));
    CHECK(evolab::axonHasFreeTip(o, *loose));
    const double cost = evolab::stem::lengthBuildCost(loose->boneRestLength);
    CHECK(static_cast<double>(loose->structuralMass) >= std::floor(cost));
    CHECK(static_cast<double>(loose->structuralMass) <= std::ceil(cost));
    massSum += loose->structuralMass;
    if (run == 0) {
      CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
      CHECK(evolab::stem::organismLedgerDrift(o) == driftBefore);
    }
  }
  const double mean = massSum / kRuns;
  const double cost = evolab::stem::lengthBuildCost(reach);
  std::cout << "[grow 4] loose axon of " << reach << ": mean mass " << mean << " (price " << cost
            << ")\n";
  // The stochastic rounding's fraction: sd of the mean <= 0.5 / sqrt(N).
  CHECK(std::fabs(mean - cost) < 5.0 * 0.5 / std::sqrt(static_cast<double>(kRuns)));
}

TEST_CASE("grow 5: a loose axon past its grace is pruned: it held no content, so its cell's store "
          "is untouched; its structure goes into the water at its booked mass; the ledger is exact",
          "[growth][axon-growth][rent][part][gate1]") {
  // A cell with an empty store and a loose axon of reach 1.26 with grace gene 0.5 (D133: 0.5 x
  // its cell's upkeep a tick, 1.27 = basal 1 + sockets 0.24 + the axon's rent 0.03: 0.64 bytes of
  // debt tolerated; the cell dies only past 3 x 1.27 = 3.81 of debt, D134). The axon already
  // carries 1 unpaid byte (at 0.03 a tick, D132, its first whole byte falls due after about 33
  // ticks, later than its empty cell's own death). The axon was built: it holds 10 bytes of structural mass,
  // booked as endowment.
  evolab::Organism o = bodyOf({cellAt(1, 0.0f, 0.0f)});
  evolab::NeuralAxon axon = rayAxon(1, 0, 0.0f, side(), 0);
  REQUIRE(evolab::growAxon(o, axon, kCell).outcome == AxonGrowthOutcome::Nothing);
  axon.upkeepGraceGene = 0.5f;
  axon.upkeepDebtBytes = 1;
  axon.structuralMass = 10;
  o.ledgerEndowment += 10;
  o.addNeuralAxon(axon);
  evolab::EnergonField field(5, noSunfall());
  evolab::Rng rng(9);
  REQUIRE(evolab::stem::organismLedgerDrift(o) == 0);
  int ticks = 0;
  int pruned = 0;
  while (pruned == 0 && ticks < 20) {
    ++ticks;
    evolab::stem::payUpkeep(o, field, evolab::kEntropyRate, rng);
    REQUIRE(o.findNode(1)->alive);
    const std::size_t store = o.findNode(1)->store.size();
    const std::uint64_t toField = o.ledgerReleasedToField;
    const std::uint64_t heat = o.ledgerEntropy;
    pruned = evolab::stem::pruneAxons(o, field, evolab::kEntropyRate, rng);
    if (pruned > 0) {
      CHECK(o.neuralAxons.empty());
      CHECK(o.findNode(1)->store.size() == store);  // no content to drain back
      // Its structure: the booked 10, into the water less the world entropy rate as heat (D55).
      CHECK((o.ledgerReleasedToField - toField) + (o.ledgerEntropy - heat) == 10u);
    }
    CHECK(evolab::stem::organismLedgerDrift(o) == 0);
    CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  }
  CHECK(pruned == 1);
  // Pruned once its debt passed the grace (0.64 bytes; it carries 1): on the first tick.
  CHECK(ticks == 1);
}

TEST_CASE("grow 6: an unended axon gene (D102) is read off the body, copied, built and regrows to "
          "its reach",
          "[growth][axon-growth][genome][part][gate1]") {
  // The gen-0 kite with an unended gene on M out of its most open socket.
  evolab::Genome kite = evolab::gen0KiteGenome();
  const std::uint8_t socket = openSocket(kite, M);
  const float reach = 1.5f * side();
  kite.axons.push_back(unendedGene(M, socket, reach));
  // Grown at the plan: the kite's 12 bonds as before, the unended axon open at its reach.
  std::vector<evolab::AxonGrowthResult> growth;
  evolab::growGenomeAtPlan(kite, &growth);
  REQUIRE(growth.size() == 13);
  CHECK(growth[12].outcome == AxonGrowthOutcome::Nothing);
  CHECK(growth[12].grownLength == Catch::Approx(reach));
  // Assembled (gen-0 assembly) and read back: the same gene.
  evolab::Organism body =
      evolab::assembleOrganismFromGenome(kite, 1, 0.0f, 0.0f, 1.0f, 100000, 0, 0.0f);
  int open = 0;
  for (const evolab::NeuralAxon& a : body.neuralAxons) {
    if (a.uncappedNodeId != 0) {
      ++open;
      CHECK(a.srcNodeId == M);
      CHECK(a.srcSocket == socket);
      CHECK(a.boneRestLength == Catch::Approx(reach));
      CHECK(evolab::axonHasFreeTip(body, a));
    }
  }
  CHECK(open == 1);
  body.fruiting = kite.fruiting;
  const evolab::Genome read = evolab::extractGenome(body);
  REQUIRE(read.axons.size() == 13);
  int unended = 0;
  for (const evolab::AxonGenes& g : read.axons) {
    if (g.dstLocusId == 0) {
      ++unended;
      CHECK(g.srcLocusId == M);
      CHECK(g.srcSocket == socket);
      CHECK(g.dstSocket == evolab::kNoSocket);
      CHECK(g.boneRestLength == Catch::Approx(reach));
      CHECK(std::fabs(engine::core::kinematics::normalizeAngle(
                g.boneAngle - evolab::socketLocalTurn(socket, evolab::kRegisterSocketCount))) < 1.0e-5f);
    }
  }
  CHECK(unended == 1);
  // Copied exactly with the entropy off; its reach jittered like any bone with it on.
  evolab::Rng rng(4);
  const evolab::Genome exact = evolab::copyGenomeWithEntropy(kite, rng, {0.0f, 0.0f});
  REQUIRE(exact.axons.size() == 13);
  CHECK(exact.axons[12].dstLocusId == 0u);
  CHECK(exact.axons[12].boneRestLength == reach);
  int jittered = 0;
  for (int k = 0; k < 200; ++k) {
    evolab::Rng r(static_cast<std::uint64_t>(k) + 900);
    const evolab::Genome c = evolab::copyGenomeWithEntropy(
        kite, r, {evolab::chaosJitterRate(evolab::kEntropyRate), 0.0f});
    REQUIRE(c.axons.size() == 13);
    CHECK(c.axons[12].dstLocusId == 0u);
    CHECK(std::fabs(c.axons[12].boneRestLength / reach - 1.0f) <=
          evolab::chaosJitterRate(evolab::kEntropyRate) * 1.0001f);
    jittered += c.axons[12].boneRestLength != reach ? 1 : 0;
  }
  CHECK(jittered > 190);
  // Built into a body (buildBodyFromGenome): an open axon of its reach.
  const evolab::Organism built = evolab::buildBodyFromGenome(kite);
  CHECK(std::count_if(built.neuralAxons.begin(), built.neuralAxons.end(),
                      [](const evolab::NeuralAxon& a) { return a.uncappedNodeId != 0; }) == 1);
  // A reversal has no other end to run back from: never made (structural dial 1 on the gene).
  for (int k = 0; k < 50; ++k) {
    evolab::Rng r(static_cast<std::uint64_t>(k) + 50);
    const evolab::Genome c = evolab::copyGenomeWithEntropy(kite, r, {0.0f, 0.5f});
    for (const evolab::AxonGenes& g : c.axons) {
      CHECK(g.srcLocusId != 0u);
    }
  }
}

TEST_CASE("grow 7: an unended gene regrows through gestation and the child is born with it",
          "[growth][axon-growth][budding][part][gate1]") {
  Room room;
  evolab::Organism parent = *room.camper();
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(parent, C, kCell, 0, evolab::kEntropyRate, rng, options));
  evolab::Genome& genome = parent.buds.front().genome;
  const float reach = 1.5f * side();
  const std::uint8_t socket = openSocket(genome, M);
  genome.axons.push_back(unendedGene(M, socket, reach));
  endowPlacenta(parent, 2000000);
  int steps = 0;
  while (evolab::tryBuildStep(parent, 0, evolab::kEntropyRate, rng) && steps < 10) {
    ++steps;
  }
  REQUIRE(steps == 4);
  bool born = false;
  for (int attempt = 0; attempt < 20 && !born; ++attempt) {
    evolab::Organism mother = parent;
    evolab::Rng r(static_cast<std::uint64_t>(attempt) + 77);
    std::vector<evolab::Organism> newborns;
    std::uint32_t nextId = 500;
    const evolab::BudReleaseResult result = evolab::releaseBud(
        mother, 0, newborns, room.energon, room.world, kCell, kHeight, 10, nextId, r);
    if (!result.born) {
      continue;
    }
    born = true;
    REQUIRE(newborns.size() == 1);
    const evolab::Organism& child = newborns.front();
    int open = 0;
    for (const evolab::NeuralAxon& a : child.neuralAxons) {
      if (a.uncappedNodeId != 0) {
        ++open;
        CHECK(a.srcNodeId == M);
        CHECK(a.boneRestLength == Catch::Approx(reach));
        CHECK(child.findNode(a.dstNodeId) == nullptr);
        CHECK(a.structuralMass > 0u);
      }
    }
    CHECK(open == 1);
    // No loose axon is left on the mother.
    for (const evolab::NeuralAxon& a : mother.neuralAxons) {
      CHECK(a.uncappedNodeId == 0u);
    }
    // The child's genome carries it again.
    const evolab::Genome read = evolab::extractGenome(child);
    CHECK(std::count_if(read.axons.begin(), read.axons.end(),
                        [](const evolab::AxonGenes& g) { return g.dstLocusId == 0; }) == 1);
    CHECK(evolab::stem::ledgerImbalancedNodes(child) == 0);
    CHECK(evolab::stem::ledgerImbalancedNodes(mother) == 0);
    // Energy is conserved across the birth (a birth moves energy between bodies).
    CHECK(evolab::stem::organismLedgerDrift(mother) + evolab::stem::organismLedgerDrift(child) ==
          evolab::stem::organismLedgerDrift(parent));
  }
  CHECK(born);
}

TEST_CASE("grow 8: 2,000 gen-0 bud copies: duplicates are seated by the cell alone, and the axons "
          "their original blocks end at it",
          "[growth][axon-growth][genome][part][gate1]") {
  // D67 stands for the cell (D99): a duplicate needs a socket with room for itself and its seat
  // bone; its other axons grow by ray cast. Until 2026-11-28 a duplicate of a kite cell had a
  // straight bone across the diamond from every socket, so none was seated (0 of 800 copies).
  const evolab::Genome germ = evolab::gen0KiteGenome();
  // The placenta where gestation puts it: off the computer's bud site (read off the genome).
  const evolab::SocketTypes& computer = evolab::genomeLocusGenes(germ, C)->socketTypes;
  const auto site = std::find(computer.begin(), computer.end(), SocketType::BudSite);
  REQUIRE(site != computer.end());
  const evolab::PlacentaPlan placenta{true, static_cast<std::uint8_t>(site - computer.begin())};
  constexpr int kCopies = 2000;
  int copiesWithDuplicate = 0;
  std::map<AxonGrowthOutcome, int> outcomes;
  int blockedByOriginal = 0;
  int duplicateAxons = 0;
  int copiesUnseated = 0;  // a new cell with no socket with room: the bud dies (grow 9)
  for (int k = 0; k < kCopies; ++k) {
    evolab::Rng rng(static_cast<std::uint64_t>(30000 + k));
    evolab::GenomeCopyReport report;
    const evolab::Genome c = evolab::copyGenomeWithEntropy(
        germ, rng, evolab::worldCopyRates(evolab::kEntropyRate), placenta, &report);
    copiesUnseated += report.lociUnseated > 0 ? 1 : 0;
    // A duplicate: a new locus whose wiring copies a kite cell's (more than one axon).
    for (const evolab::StemLocusSpec& locus : c.morphology.loci) {
      if (locus.nodeId <= 4) {
        continue;
      }
      int wires = 0;
      for (const evolab::AxonGenes& a : c.axons) {
        wires += a.srcLocusId == locus.nodeId || a.dstLocusId == locus.nodeId ? 1 : 0;
      }
      if (wires <= 1) {
        continue;  // an insertion (one bone)
      }
      ++copiesWithDuplicate;
      // Its original: the kite cell of its type.
      std::uint32_t original = 0;
      for (const evolab::StemLocusSpec& l : germ.morphology.loci) {
        original = l.type == locus.type ? l.nodeId : original;
      }
      std::vector<evolab::AxonGrowthResult> growth;
      evolab::growGenomeAtPlan(c, &growth);
      for (std::size_t i = 0; i < c.axons.size(); ++i) {
        const evolab::AxonGenes& a = c.axons[i];
        if (a.srcLocusId != locus.nodeId && a.dstLocusId != locus.nodeId) {
          continue;
        }
        if (!growth[i].grown) {
          continue;
        }
        ++duplicateAxons;
        ++outcomes[growth[i].outcome];
        if (growth[i].outcome != AxonGrowthOutcome::Target &&
            growth[i].outcome != AxonGrowthOutcome::Nothing && growth[i].hitNodeId == original) {
          ++blockedByOriginal;
        }
      }
    }
  }
  std::cout << "[grow 8] " << kCopies << " copies: " << copiesWithDuplicate
            << " with a seated duplicate; its " << duplicateAxons << " axons: target "
            << outcomes[AxonGrowthOutcome::Target] << ", bonded into another cell "
            << outcomes[AxonGrowthOutcome::OtherCell] << ", loose at a surface "
            << outcomes[AxonGrowthOutcome::Surface] << ", loose at full reach "
            << outcomes[AxonGrowthOutcome::Nothing] << "; stopped by the original "
            << blockedByOriginal << "; copies with a new cell without room (bud dies) "
            << copiesUnseated << '\n';
  // Duplications are about 0.35 x 3% of 4 loci per copy: expect ~84; at least a few dozen seated.
  CHECK(copiesWithDuplicate >= 30);
  CHECK(outcomes[AxonGrowthOutcome::Surface] + outcomes[AxonGrowthOutcome::OtherCell] > 0);
  CHECK(blockedByOriginal > 0);
  // Some duplications still find no socket with room for the cell itself (D67).
  CHECK(copiesUnseated > 0);
}

TEST_CASE("grow 9: a copy that cannot seat a new cell (no socket with room, D67) dooms its bud: "
          "the bud dies in the next reproduction pass, its placenta recycled, the ledger exact",
          "[growth][axon-growth][budding][genome][part][gate1]") {
  // D99 (Q24, Paul 2026-11-28): "D67 stands for the cell itself (no socket with room: the
  // duplication fails and the bud dies)". The first forced start, at the world's rates, whose copy
  // reports a new cell without room; then one reproduction pass.
  Room room;
  const evolab::Organism parent = *room.camper();
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  const evolab::Genome germ = evolab::extractGenome(parent);
  const evolab::PlacentaPlan placenta{
      true, evolab::testsupport::budSiteSocket(parent, parent.computerNodeId)};
  int seed = 0;
  evolab::Organism mother;
  for (int s = 1; s <= 2000 && seed == 0; ++s) {
    evolab::GenomeCopyReport report;
    {
      evolab::Rng same(static_cast<std::uint64_t>(s));  // the copy is the start's first draw
      evolab::copyGenomeWithEntropy(germ, same, evolab::worldCopyRates(evolab::kEntropyRate),
                                    placenta, &report);
    }
    evolab::Organism m = parent;
    evolab::Rng rng(static_cast<std::uint64_t>(s));
    REQUIRE(evolab::initiateBud(m, C, kCell, 0, evolab::kEntropyRate, rng, options));
    // The flag follows the copy's report exactly.
    REQUIRE(m.buds.front().unseatedCell == (report.lociUnseated > 0));
    if (report.lociUnseated > 0) {
      seed = s;
      mother = m;
    }
  }
  REQUIRE(seed != 0);
  CAPTURE(seed);
  const std::uint32_t placentaId = mother.buds.front().placentaNodeId;
  const std::size_t hubStoreBefore = mother.findNode(C)->store.size();
  const std::int64_t driftBefore = evolab::stem::organismLedgerDrift(mother);
  std::vector<evolab::Organism> population{mother};
  std::uint32_t nextId = 900;
  evolab::ParthenogenesisPassOptions passOptions;  // no forced start: only the bud is in play
  const evolab::ReproductionPassReport report = evolab::tickParthenogenesisPass(
      population, room.energon, room.world, kCell, kHeight, 1, nextId, passOptions);
  const evolab::Organism& after = population.front();
  CHECK(report.budsReleased == 1);
  CHECK(report.buildSteps == 0);  // it builds nothing
  CHECK(report.births == 0);
  CHECK(after.buds.empty());
  CHECK(after.findNode(placentaId) == nullptr);
  for (const evolab::NeuralAxon& a : after.neuralAxons) {
    CHECK_FALSE(a.cord);
  }
  // The placenta's store went back up its cord to the hub (D35: a dying cell's last act).
  CHECK(after.findNode(C)->store.size() >= hubStoreBefore);
  CHECK(report.energyDrift == 0);
  CHECK(evolab::stem::ledgerImbalancedNodes(after) == 0);
  CHECK(evolab::stem::organismLedgerDrift(after) == driftBefore);
  // The same start with the copy exact builds its first step instead.
  {
    evolab::Organism m = parent;
    evolab::Rng rng(static_cast<std::uint64_t>(seed));
    evolab::ParthenogenesisPassOptions exact = options;
    exact.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
    REQUIRE(evolab::initiateBud(m, C, kCell, 0, evolab::kEntropyRate, rng, exact));
    CHECK_FALSE(m.buds.front().unseatedCell);
  }
}
