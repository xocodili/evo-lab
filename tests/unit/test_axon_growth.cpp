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

#include "support/BudProgram.hpp"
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
#include "sim/GenomeIO.hpp"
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
  genes.srcSocket = socket;
  evolab::NeuralAxon axon = evolab::buildAxon(genes, src, dst);
  axon.boneAngle = turn;  // a body axon laid at the ray's turn (D185: no angle gene to carry it)
  return axon;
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
  genes.dstSocket = evolab::kNoSocket;  // its bone along that socket (D185)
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

// D177 (2026-12-04): an axon is built only by an instruction of the program. Add an unended gene
// `genes` off the first cell to the genome AND to its program: a WIRE of that gene's recipe from
// the first cell's `socket`, right after the head steps onto the first cell (PTR to the socket,
// WIRE, PTR back). The placenta's feed recipe is the last axon recipe (Genome.hpp), so it moves
// up by one: the program's references to it follow. Returns the gene's recipe index.
int addWiredUnendedGene(evolab::Genome& genome, const evolab::AxonGenes& genes,
                        std::uint8_t socket) {
  namespace b = evolab::build;
  const int recipe = static_cast<int>(evolab::feedRecipeIndex(genome));
  genome.axons.push_back(genes);
  for (b::Instruction& in : genome.program) {
    if (in.op == b::Op::Grow && in.b == recipe) in.b = recipe + 1;
    if ((in.op == b::Op::Wire || in.op == b::Op::Has) && in.a == recipe) in.a = recipe + 1;
  }
  // On the first cell, after the program's first GROW and the TO onto it (D187: the whole
  // program runs, from the placenta; this is only where the WIRE is inserted).
  int entry = -1;
  for (int i = 0, grown = -1; i < static_cast<int>(genome.program.size()) && entry < 0; ++i) {
    if (grown < 0 && genome.program[i].op == b::Op::Grow) {
      grown = i;
    } else if (grown >= 0 && genome.program[i].op == b::Op::To) {
      entry = i + 1;
    }
  }
  REQUIRE(entry > 0);
  const b::Program wire = {b::ptr(socket), b::wire(recipe), b::ptr(-static_cast<int>(socket))};
  genome.program.insert(genome.program.begin() + entry, wire.begin(), wire.end());
  return recipe;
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
    CHECK(axon.boneRestLength == before.boneRestLength);  // its target one reach away: it spans it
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

TEST_CASE("grow 8: grow until touch (D205): a bond's rest length is the distance it spans, its "
          "reach stays its gene; a reach that runs out first is a loose axon",
          "[growth][axon-growth][part][gate1]") {
  // The target 1.4 sides away, the reach one side: the ray's tip touches the target's edge (a
  // cell radius short of its centre) before the reach runs out.
  const float gap = 1.4f * side();
  REQUIRE(gap - evolab::cellColliderRadius(kCell) < side());
  evolab::Organism o = bodyOf({cellAt(1, 0.0f, 0.0f), cellAt(3, 0.0f, gap)});
  evolab::NeuralAxon axon = rayAxon(1, 3, 0.0f, side(), 0);
  const evolab::AxonGrowthResult r = evolab::growAxon(o, axon, kCell);
  CHECK(r.outcome == AxonGrowthOutcome::Target);
  CHECK(axon.dstNodeId == 3u);
  CHECK(axon.boneRestLength == evolab::spannedRestLength(o, 1, 3, -1.0f));
  CHECK(axon.boneRestLength == Catch::Approx(gap).margin(1.0e-6));
  CHECK(axon.boneReach == side());
  o.addNeuralAxon(axon);
  CHECK(evolab::stem::axonBoneStrain(o, o.neuralAxons.back()) == 0.0f);  // born at rest
  // Read back: the gene is the reach.
  const evolab::Genome read = evolab::extractGenome(o);
  REQUIRE(read.axons.size() == 1);
  CHECK(read.axons.front().boneRestLength == side());
  // Priced on the length it spans (D84, D143): the price of its rest length.
  CHECK(evolab::stem::axonBoneLength(axon) == axon.boneRestLength);

  // The same target beyond the reach plus a cell radius: the reach runs out first, a loose axon of
  // its reach (D99, D102), its gene untouched (no reach recorded apart).
  const float far = side() + evolab::cellColliderRadius(kCell) + 0.2f;
  evolab::Organism f = bodyOf({cellAt(1, 0.0f, 0.0f), cellAt(3, 0.0f, far)});
  evolab::NeuralAxon shortAxon = rayAxon(1, 3, 0.0f, side(), 0);
  CHECK(evolab::growAxon(f, shortAxon, kCell).outcome == AxonGrowthOutcome::Nothing);
  CHECK(shortAxon.uncappedNodeId != 0u);
  CHECK(shortAxon.boneRestLength == side());
  CHECK(shortAxon.boneReach < 0.0f);

  // Another cell with a facing junction: a bond there, at the distance it spans.
  Line l;
  l.body.findNode(2)->socketTypes[facingSocket()] = SocketType::Junction;
  REQUIRE(evolab::growAxon(l.body, l.axon, kCell).outcome == AxonGrowthOutcome::OtherCell);
  CHECK(l.axon.boneRestLength == evolab::spannedRestLength(l.body, 1, 2, -1.0f));
  CHECK(l.axon.boneReach == 2.0f * side());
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

TEST_CASE("grow 4: a WIRE pays only its instruction price and starts a growth cone (D206)",
          "[growth][axon-growth][rent][cost][budding][part][gate1]") {
  // The kite's bud (exact copy, forced start at the computer's bud site, as rent 2); its first
  // cell M is given an unended axon gene (D102) out of its most open socket. Under D206 the WIRE
  // places a loose axon of length 0 (its reach the gene) and pays nothing beyond the instruction
  // price; its growth is paid in the push by M (grow 10, grow 11). Was (D99, D84): the WIRE grew it
  // at once to its reach and paid the length price, exact in the mean over 2000 streams.
  Room room;
  evolab::Organism mother = *room.camper();
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(mother, C, kCell, 0, evolab::kEntropyRate, rng, options));
  evolab::Genome& genome = mother.buds.front().genome;
  const float reach = 1.7f * side();
  const std::uint8_t socket = openSocket(genome, M);
  REQUIRE(socket < evolab::kWorldHubSocketCount);
  addWiredUnendedGene(genome, unendedGene(M, socket, reach), socket);  // D177: and its WIRE
  endowPlacenta(mother, 2000000);
  const std::int64_t driftBefore = evolab::stem::organismLedgerDrift(mother);
  evolab::Organism o = mother;
  evolab::Rng r(101);
  const std::size_t before = o.neuralAxons.size();
  // The world's rule (growthComplete false): M is grown touching the placenta (grow 12).
  REQUIRE(evolab::testsupport::growNextBudCell(o, 0, evolab::kEntropyRate, r, nullptr, 10000,
                                               false));
  REQUIRE(o.nodes.back().neuron == NeuronType::Mouth);
  const evolab::SkeletonNode* placenta = o.findNode(o.buds.front().placentaNodeId);
  REQUIRE(placenta != nullptr);
  const std::uint64_t builtBefore = placenta->ledgerBuiltOut;
  const std::uint64_t spentBefore = placenta->ledgerSpent;
  // The program's TO, PTR, WIRE (the cone). D213: the head then stays on the WIRE until the cone
  // is fully grown: the next step is a growth wait (nothing paid, the head kept). Was (D206): the
  // fourth step executed the PTR back.
  for (int k = 0; k < 3; ++k) {
    REQUIRE(evolab::build::stepBud(o, 0, evolab::kEntropyRate, r).outcome ==
            evolab::build::StepOutcome::Executed);
  }
  const int wirePc = o.buds.front().builder.head.pc;
  const std::uint32_t held = o.buds.front().builder.wireHoldAxon;
  REQUIRE(held != 0u);
  REQUIRE(o.buds.front().genome.program[static_cast<std::size_t>(wirePc)].op ==
          evolab::build::Op::Wire);
  const evolab::build::BudStep waited = evolab::build::stepBud(o, 0, evolab::kEntropyRate, r);
  CHECK(waited.outcome == evolab::build::StepOutcome::Waited);
  CHECK(waited.growthWait);
  CHECK_FALSE(waited.noRoom);
  CHECK(waited.op == evolab::build::Op::Wire);
  CHECK(o.buds.front().builder.head.pc == wirePc);
  CHECK(o.buds.front().builder.growthWaits == 1);
  CHECK(o.buds.front().builder.waits == 0);
  CHECK(o.buds.front().builder.wireHoldAxon == held);
  placenta = o.findNode(o.buds.front().placentaNodeId);
  CHECK(placenta->ledgerBuiltOut == builtBefore);  // no structure paid: only instruction prices
  CHECK(placenta->ledgerSpent - spentBefore <= 3u);  // three instruction prices of 0.03, rounded
  REQUIRE(o.neuralAxons.size() == before + 2);  // the feed axon and the cone
  const evolab::NeuralAxon* cone = nullptr;
  for (std::size_t k = before; k < o.neuralAxons.size(); ++k) {
    if (o.neuralAxons[k].uncappedNodeId != 0) {
      cone = &o.neuralAxons[k];
    }
  }
  REQUIRE(cone != nullptr);
  CHECK(cone->id == held);  // D213: the cone holds the head
  CHECK(cone->srcNodeId == o.nodes.back().id);
  CHECK(cone->srcSocket == socket);
  CHECK(cone->boneRestLength == 0.0f);
  CHECK(cone->boneReach == Catch::Approx(reach));
  CHECK(cone->structuralMass == 0u);
  CHECK(evolab::axonGrowing(*cone));
  CHECK(evolab::axonHasFreeTip(o, *cone));
  // Read back, its gene is its reach, as an unended gene (D102).
  const evolab::Genome read = evolab::extractGenome(o);
  bool found = false;
  for (const evolab::AxonGenes& g : read.axons) {
    found = found || (g.dstLocusId == 0 && g.boneRestLength == Catch::Approx(reach));
  }
  CHECK(found);
  CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  CHECK(evolab::stem::organismLedgerDrift(o) == driftBefore);
}

TEST_CASE("grow 15: a WIRE holds the read head until its axon is fully grown: bonded, at its reach "
          "and paid (D213)",
          "[growth][axon-growth][budding][part][gate1]") {
  // grow 4's bud: M grown in the world, then the program's TO, PTR and WIRE (M's cone). The head
  // stays on the WIRE; each step re-checks the cone (growth waits, nothing paid). The cone is set by
  // hand to each state the rule names (the push that grows it is grow 10, grow 11).
  Room room;
  evolab::Organism mother = *room.camper();
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(mother, C, kCell, 0, evolab::kEntropyRate, rng, options));
  evolab::Genome& genome = mother.buds.front().genome;
  const float reach = 1.7f * side();
  const std::uint8_t socket = openSocket(genome, M);
  REQUIRE(socket < evolab::kWorldHubSocketCount);
  addWiredUnendedGene(genome, unendedGene(M, socket, reach), socket);
  endowPlacenta(mother, 2000000);
  evolab::Rng r(101);
  REQUIRE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, r, nullptr, 10000,
                                               false));
  const evolab::Organism grown = mother;
  const evolab::Rng rAfterGrow = r;

  const auto toWire = [&](evolab::Organism& o, evolab::Rng& rr) {
    for (int k = 0; k < 3; ++k) {
      REQUIRE(evolab::build::stepBud(o, 0, evolab::kEntropyRate, rr).outcome ==
              evolab::build::StepOutcome::Executed);
    }
    REQUIRE(o.buds.front().builder.wireHoldAxon != 0u);
    return o.buds.front().builder.head.pc;
  };
  const auto coneOf = [](evolab::Organism& o) -> evolab::NeuralAxon& {
    for (evolab::NeuralAxon& a : o.neuralAxons) {
      if (a.id == o.buds.front().builder.wireHoldAxon) {
        return a;
      }
    }
    FAIL("no held cone");
    return o.neuralAxons.front();
  };
  const auto expectWait = [&](evolab::Organism& o, evolab::Rng& rr, int pc, int n) {
    const evolab::SkeletonNode* placenta = o.findNode(o.buds.front().placentaNodeId);
    const std::size_t store = placenta->store.size();
    const int before = o.buds.front().builder.growthWaits;
    for (int k = 0; k < n; ++k) {
      const evolab::build::BudStep step = evolab::build::stepBud(o, 0, evolab::kEntropyRate, rr);
      CHECK(step.outcome == evolab::build::StepOutcome::Waited);
      CHECK(step.growthWait);
      CHECK(step.op == evolab::build::Op::Wire);
    }
    CHECK(o.buds.front().builder.head.pc == pc);
    CHECK(o.buds.front().builder.growthWaits == before + n);
    CHECK(o.buds.front().builder.waits == 0);
    CHECK(o.findNode(o.buds.front().placentaNodeId)->store.size() == store);  // nothing paid
  };

  SECTION("growing, or loose though no longer growing, or pruned: it waits") {
    evolab::Organism o = grown;
    evolab::Rng rr = rAfterGrow;
    const int pc = toWire(o, rr);
    expectWait(o, rr, pc, 3);  // a fresh cone: growing
    evolab::NeuralAxon& cone = coneOf(o);
    // Its reach ran out loose (complete as a loose axon, D207: growing cleared): never connected.
    cone.boneRestLength = cone.boneReach;
    cone.growing = false;
    expectWait(o, rr, pc, 2);
    // Bonded and at its reach but still owing (growing): waits.
    cone.dstNodeId = o.buds.front().placentaNodeId;
    cone.uncappedNodeId = 0;
    cone.growing = true;
    expectWait(o, rr, pc, 2);
    // Bonded and complete, but its target cell dead: waits.
    cone.growing = false;
    o.findNode(cone.dstNodeId)->alive = false;
    expectWait(o, rr, pc, 1);
    o.findNode(cone.dstNodeId)->alive = true;
    // Pruned: gone, it can never complete; the head keeps waiting (no timeout).
    const std::uint32_t id = cone.id;
    o.neuralAxons.erase(std::remove_if(o.neuralAxons.begin(), o.neuralAxons.end(),
                                       [&](const evolab::NeuralAxon& a) { return a.id == id; }),
                        o.neuralAxons.end());
    expectWait(o, rr, pc, 5);
    CHECK(o.buds.front().builder.wireHoldAxon == id);
  }

  SECTION("bonded to a live cell, at its reach, growing cleared: the head moves on, this step") {
    evolab::Organism o = grown;
    evolab::Rng rr = rAfterGrow;
    const int pc = toWire(o, rr);
    expectWait(o, rr, pc, 2);
    evolab::NeuralAxon& cone = coneOf(o);
    cone.dstNodeId = o.buds.front().placentaNodeId;
    cone.uncappedNodeId = 0;
    cone.boneRestLength = cone.boneReach;
    cone.growing = false;
    const int executed = o.buds.front().builder.executed;
    const evolab::build::Op next = o.buds.front().genome.program[static_cast<std::size_t>(pc) + 1].op;
    const evolab::build::BudStep step = evolab::build::stepBud(o, 0, evolab::kEntropyRate, rr);
    CHECK(step.outcome == evolab::build::StepOutcome::Executed);
    CHECK_FALSE(step.growthWait);
    CHECK(step.op == next);  // the instruction executed
    CHECK(o.buds.front().builder.wireHoldAxon == 0u);
    CHECK(o.buds.front().builder.executed == executed + 1);
    CHECK(o.buds.front().builder.lastPc == pc + 1);  // the instruction after the WIRE ran
    CHECK(o.buds.front().genome.program[static_cast<std::size_t>(o.buds.front().builder.lastPc)].op ==
          next);
    CHECK(o.buds.front().builder.growthWaits == 2);
  }

  SECTION("built with growth complete (as a build as if born): no WIRE holds") {
    evolab::Organism o = grown;
    evolab::Rng rr = rAfterGrow;
    for (int k = 0; k < 4; ++k) {
      REQUIRE(evolab::build::stepBud(o, 0, evolab::kEntropyRate, rr, nullptr, true).outcome ==
              evolab::build::StepOutcome::Executed);
      CHECK(o.buds.front().builder.wireHoldAxon == 0u);
    }
    CHECK(o.buds.front().builder.growthWaits == 0);
  }
}

namespace {

// Two cells for D206: S (1) at the origin and T (2) touching it to the north; S's one template
// drives its socket 0 (north) at `level`. T's socket 4 (south, facing S) a junction, unless `vent`.
struct Pair206 {
  evolab::Organism body;
  explicit Pair206(std::uint8_t level, bool vent = false) {
    evolab::SkeletonNode s = cellAt(1, 0.0f, 0.0f, 5000);
    evolab::SkeletonNode t = cellAt(2, 0.0f, 2.0f * evolab::cellColliderRadius(kCell), 0);
    evolab::RegisterTemplate drive;
    drive.drive[0] = level;
    s.energyRegister.templates = {drive};
    t.energyRegister.templates = {evolab::RegisterTemplate{}};
    if (!vent) {
      t.socketTypes[4] = SocketType::Junction;
    }
    body = bodyOf({s, t});
  }
  // S's axon out of socket 0 (north): bonded to T (rest `rest`) or, with `loose`, a cone of
  // length 0; its reach `reach`; full bandwidth; being built (D207), its growth share `share`
  // (a level; the seed 32 by default), nothing paid yet.
  evolab::NeuralAxon& add(float rest, float reach, bool loose,
                          std::uint8_t share = evolab::kGrowthShareSeed) {
    evolab::NeuralAxon axon = rayAxon(1, 2, 0.0f, rest, 0);
    axon.feedWeight = 1.0f;
    axon.feedWeightGene = 1.0f;
    axon.boneReach = reach;
    axon.growing = true;
    axon.growthShare = share;
    if (loose) {
      const std::uint32_t open = body.freshNodeId();
      axon.dstNodeId = open;
      axon.uncappedNodeId = open;
      axon.dstSocket = evolab::kNoSocket;
      axon.boneRestLength = 0.0f;
    } else {
      axon.dstSocket = 4;
    }
    body.addNeuralAxon(axon);
    evolab::updateFreeBoneTips(body);
    return body.neuralAxons.back();
  }
};

}  // namespace

TEST_CASE("grow 10: a growing bond: its growth share of the push builds it, what it already is "
          "first, then length; the rest flows on; complete at its reach, paid in full (D207)",
          "[growth][axon-growth][cost][part][gate1]") {
  const float touching = 2.0f * evolab::cellColliderRadius(kCell);
  const float reach = 1.5f;
  const double share = static_cast<double>(evolab::kGrowthShareSeed) / 63.0;
  SECTION("one run, tick by tick") {
    Pair206 p(63);
    p.add(touching, reach, false);
    const std::int64_t drift = evolab::stem::organismLedgerDrift(p.body);
    evolab::Rng rng(5);
    const evolab::NeuralAxon& a0 = p.body.neuralAxons[0];
    const double priceRest = evolab::stem::axonBuildCost(a0, touching);
    const double priceReach = evolab::stem::axonBuildCost(a0, reach);
    // It is born owing the bone it is (D207): the build price of its 1.2.
    CHECK(evolab::axonStructureOwed(a0) == Catch::Approx(priceRest));
    REQUIRE(priceReach > 10.0 * 64.0 * share);  // many pushes
    std::uint64_t paid = 0;
    int ticks = 0;
    bool lengthened = false;
    for (; ticks < 80 && evolab::axonGrowing(p.body.neuralAxons[0]); ++ticks) {
      const evolab::NeuralAxon before = p.body.neuralAxons[0];
      const std::size_t storeS = p.body.findNode(1)->store.size();
      const std::size_t storeT = p.body.findNode(2)->store.size();
      const std::uint64_t builtS = p.body.findNode(1)->ledgerBuiltOut;
      evolab::stem::push(p.body, static_cast<std::uint64_t>(ticks), evolab::kEntropyRate, rng);
      const evolab::NeuralAxon& a = p.body.neuralAxons[0];
      const std::uint32_t g = a.lastGrowthBytes;
      const std::uint32_t flow = a.lastCarriedBytes - g;
      const double due = priceReach - static_cast<double>(before.structuralMass);
      CHECK(g > 0u);
      CHECK(static_cast<double>(g) <= std::ceil(std::min(64.0 * share, due)));
      CHECK(a.structuralMass == before.structuralMass + g);  // booked as its structure
      CHECK(p.body.findNode(1)->ledgerBuiltOut == builtS + g);
      CHECK(storeS - p.body.findNode(1)->store.size() == a.lastCarriedBytes);
      if (storeT == 0) {
        // The rest of the push flows on (T empty: its room does not limit it): (1 - share) x 64.
        CHECK(std::fabs(static_cast<double>(flow) - 64.0 * (1.0 - share)) <= 1.0);
      }
      paid += g;
      if (static_cast<double>(a.structuralMass) < priceRest) {
        CHECK(a.boneRestLength == before.boneRestLength);  // what it is first: no length yet
      } else if (evolab::axonGrowing(a)) {
        lengthened = lengthened || a.boneRestLength > before.boneRestLength;
        CHECK(a.boneRestLength ==
              Catch::Approx(evolab::stem::axonLengthAtPrice(a, a.structuralMass)).epsilon(1e-5));
      } else {
        CHECK(a.boneRestLength == reach);  // the last tick: exactly its reach, and complete
      }
      CHECK(evolab::stem::ledgerImbalancedNodes(p.body) == 0);
      CHECK(evolab::stem::organismLedgerDrift(p.body) == drift);
    }
    CHECK(lengthened);
    CHECK_FALSE(evolab::axonGrowing(p.body.neuralAxons[0]));
    // Its whole length paid, the bone it was born with included (within the last rounding).
    CHECK(std::fabs(static_cast<double>(paid) - priceReach) < 1.0);
    CHECK(std::abs(ticks - static_cast<int>(std::ceil(priceReach / (64.0 * share)))) <= 1);
    // Complete: no share any more, the whole push flows on.
    evolab::stem::push(p.body, 99, evolab::kEntropyRate, rng);
    CHECK(p.body.neuralAxons[0].lastGrowthBytes == 0u);
    CHECK(p.body.neuralAxons[0].boneRestLength == reach);
    CHECK(p.body.neuralAxons[0].structuralMass == paid);
  }
  SECTION("what it pays is exact in the mean (stochastic rounding): its whole build price") {
    constexpr int kRuns = 2000;
    double sum = 0.0;
    double price = 0.0;
    for (int run = 0; run < kRuns; ++run) {
      Pair206 p(63);
      p.add(touching, reach, false);
      price = evolab::stem::axonBuildCost(p.body.neuralAxons[0], reach);
      evolab::Rng rng(static_cast<std::uint64_t>(run) + 1);
      for (int t = 0; t < 80 && evolab::axonGrowing(p.body.neuralAxons[0]); ++t) {
        evolab::stem::push(p.body, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
      }
      REQUIRE_FALSE(evolab::axonGrowing(p.body.neuralAxons[0]));
      sum += p.body.neuralAxons[0].structuralMass;
    }
    std::cout << "[grow 10] bond 1.2 -> 1.5, share 32: mean paid " << sum / kRuns << " (price "
              << price << ")\n";
    CHECK(std::fabs(sum / kRuns - price) < 5.0 * 0.5 / std::sqrt(static_cast<double>(kRuns)));
  }
  SECTION("an undriven socket builds nothing") {
    Pair206 p(0);
    p.add(touching, reach, false);
    evolab::Rng rng(5);
    for (int t = 0; t < 5; ++t) {
      evolab::stem::push(p.body, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
    }
    CHECK(p.body.neuralAxons[0].boneRestLength == touching);
    CHECK(p.body.neuralAxons[0].structuralMass == 0u);
    CHECK(evolab::axonGrowing(p.body.neuralAxons[0]));
  }
}

TEST_CASE("grow 13: the growth share's ends and its unused part: share 0 builds nothing and "
          "everything flows; share 63 sends nothing on while it grows; a share its growth does "
          "not need stays with the sender (D207)",
          "[growth][axon-growth][cost][part][gate1]") {
  const float touching = 2.0f * evolab::cellColliderRadius(kCell);
  const float reach = 1.5f;
  SECTION("share 0") {
    Pair206 p(63);
    p.add(touching, reach, false, 0);
    evolab::Rng rng(5);
    evolab::stem::push(p.body, 0, evolab::kEntropyRate, rng);
    const evolab::NeuralAxon& a = p.body.neuralAxons[0];
    CHECK(a.lastGrowthBytes == 0u);
    CHECK(a.lastCarriedBytes == 64u);  // the whole push flowed on
    CHECK(a.structuralMass == 0u);
    CHECK(a.boneRestLength == touching);
    CHECK(evolab::axonGrowing(a));  // never complete: nothing builds it
  }
  SECTION("share 63") {
    Pair206 p(63);
    p.add(touching, reach, false, 63);
    evolab::Rng rng(5);
    for (int t = 0; t < 40 && evolab::axonGrowing(p.body.neuralAxons[0]); ++t) {
      evolab::stem::push(p.body, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
      const evolab::NeuralAxon& a = p.body.neuralAxons[0];
      if (evolab::axonGrowing(a)) {
        CHECK(a.lastGrowthBytes == 64u);  // every byte of the push builds it
        CHECK(a.lastCarriedBytes == 64u);
      } else {
        CHECK(a.lastCarriedBytes == a.lastGrowthBytes);  // the last tick's spare share stays
      }
    }
    CHECK_FALSE(evolab::axonGrowing(p.body.neuralAxons[0]));
    CHECK(p.body.neuralAxons[0].boneRestLength == reach);
  }
  SECTION("a bond at its reach that still owes: the share pays it, the unused share stays") {
    Pair206 p(63);
    evolab::NeuralAxon& a = p.add(reach, reach, false);
    const double price = evolab::stem::axonBuildCost(a, reach);
    a.structuralMass = static_cast<std::uint32_t>(std::floor(price)) - 5u;  // owes 5 and a bit
    p.body.findNode(1)->ledgerBuiltOut += a.structuralMass;  // as if its sender had paid it
    p.body.findNode(1)->store.resize(p.body.findNode(1)->store.size() - a.structuralMass);
    const std::int64_t drift = evolab::stem::organismLedgerDrift(p.body);
    const std::size_t storeS = p.body.findNode(1)->store.size();
    evolab::Rng rng(5);
    evolab::stem::push(p.body, 0, evolab::kEntropyRate, rng);
    const evolab::NeuralAxon& b = p.body.neuralAxons[0];
    CHECK(b.lastGrowthBytes >= 5u);
    CHECK(b.lastGrowthBytes <= 7u);
    CHECK_FALSE(evolab::axonGrowing(b));  // paid for what it is, at its reach: complete
    CHECK(b.boneRestLength == reach);
    const std::uint32_t flow = b.lastCarriedBytes - b.lastGrowthBytes;
    CHECK(std::fabs(static_cast<double>(flow) - 64.0 * (1.0 - 32.0 / 63.0)) <= 1.0);
    // The sender gave the growth and the flow; the rest of the share (about 26) stayed.
    CHECK(storeS - p.body.findNode(1)->store.size() == b.lastCarriedBytes);
    CHECK(b.lastCarriedBytes < 50u);
    CHECK(evolab::stem::organismLedgerDrift(p.body) == drift);
  }
}

TEST_CASE("grow 11: a growth cone pays its start, extends by what its share pays, connects where "
          "its tip touches a cell whose junction allows a bond (rest = the span, D205), pays the "
          "jump and grows on to its reach (D206, D207)",
          "[growth][axon-growth][part][gate1]") {
  const float touching = 2.0f * evolab::cellColliderRadius(kCell);
  const float reach = 1.5f;
  SECTION("a junction faces it: it bonds and grows on") {
    Pair206 p(63);
    p.add(0.0f, reach, true);
    // Its start is owed: the price of length 0 (its end caps).
    CHECK(evolab::axonStructureOwed(p.body.neuralAxons[0]) ==
          Catch::Approx(evolab::stem::axonBuildCost(p.body.neuralAxons[0], 0.0f)));
    evolab::Rng rng(7);
    int contact = -1;
    float lastLoose = 0.0f;
    for (int t = 0; t < 80 && evolab::axonGrowing(p.body.neuralAxons[0]); ++t) {
      evolab::stem::push(p.body, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
      const evolab::NeuralAxon& a = p.body.neuralAxons[0];
      if (a.uncappedNodeId != 0) {
        CHECK(a.boneRestLength >= lastLoose);
        if (static_cast<double>(a.structuralMass) < evolab::stem::axonBuildCost(a, 0.0f)) {
          CHECK(a.boneRestLength == 0.0f);  // its start first
        }
        lastLoose = a.boneRestLength;
        float x = 0.0f;
        float z = 0.0f;
        REQUIRE(evolab::freeBoneTipPose(p.body, a, x, z));
        CHECK(z == Catch::Approx(a.boneRestLength).margin(1e-5));  // its tip, north of S
      } else if (contact < 0) {
        contact = t;
        CHECK(a.dstNodeId == 2u);
        CHECK(a.dstSocket == 4);
        // Its tip touched T's edge (T's centre less its radius and the bone's) and its rest
        // length is the span, centre to centre (D205): the jump is owed (D207).
        CHECK(lastLoose < touching - evolab::cellColliderRadius(kCell));
        CHECK(a.boneRestLength == Catch::Approx(touching).margin(1e-6));
        CHECK(a.boneReach == reach);
        CHECK(evolab::axonStructureOwed(a) > 0.0);
      }
    }
    CHECK(contact > 0);
    const evolab::NeuralAxon& a = p.body.neuralAxons[0];
    CHECK(a.uncappedNodeId == 0u);
    CHECK(a.boneRestLength == reach);  // grown on to its reach, as a strut
    CHECK_FALSE(evolab::axonGrowing(a));
    // It holds the build price of its whole length: its start and the jump were paid too.
    CHECK(std::fabs(static_cast<double>(a.structuralMass) -
                    evolab::stem::axonBuildCost(a, reach)) < 1.0);
    CHECK(evolab::stem::ledgerImbalancedNodes(p.body) == 0);
  }
  SECTION("no junction faces it: its tip stops at the surface; its share then stays with S") {
    Pair206 p(63, true);
    p.add(0.0f, reach, true);
    evolab::Rng rng(7);
    for (int t = 0; t < 40; ++t) {
      evolab::stem::push(p.body, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
    }
    const evolab::NeuralAxon& a = p.body.neuralAxons[0];
    CHECK(a.uncappedNodeId != 0u);
    CHECK(a.boneRestLength ==
          Catch::Approx(touching - evolab::cellColliderRadius(kCell) - evolab::kBoneColliderRadius)
              .margin(1e-4));
    CHECK(evolab::axonGrowing(a));  // still below its reach, waiting at the surface
    const std::uint32_t held = a.structuralMass;
    const std::size_t storeS = p.body.findNode(1)->store.size();
    evolab::stem::push(p.body, 50, evolab::kEntropyRate, rng);
    const evolab::NeuralAxon& b = p.body.neuralAxons[0];
    CHECK(b.structuralMass == held);
    CHECK(b.lastGrowthBytes == 0u);
    // A loose cone is a sealed end (D219): nothing bleeds from its tip, and its growth needs
    // nothing more, so nothing at all left S; the whole push stayed with it.
    CHECK(b.lastCarriedBytes == 0u);
    CHECK(b.lastDeliveredBytes == 0u);
    CHECK(p.body.findNode(1)->store.size() == storeS);
  }
}

namespace {

std::size_t bleedParcels(const evolab::Organism& o) {
  std::size_t n = 0;
  for (const evolab::EmissionParcel& parcel : o.emissions) {
    n += parcel.kind == evolab::EmissionKind::Bleed ? 1u : 0u;
  }
  return n;
}

}  // namespace

TEST_CASE("grow 16: a loose cone is a sealed end that does not learn: nothing leaks into the "
          "water, its sender keeps what the share does not take, its bandwidth stays as it "
          "started; once connected it learns (D218, D219)",
          "[growth][axon-growth][part][gate1]") {
  const float reach = 1.5f;
  const float gene = 0.6f;  // below full, so learning would move it either way
  SECTION("a junction faces it: sealed and fixed while loose, learning from its first joined push") {
    Pair206 p(63);
    evolab::NeuralAxon& added = p.add(0.0f, reach, true);
    added.feedWeight = gene;
    added.feedWeightGene = gene;
    REQUIRE(added.feedLearnRate > 0.0f);
    const std::int64_t drift = evolab::stem::organismLedgerDrift(p.body);
    evolab::Rng rng(7);
    int looseTicks = 0;
    int joinedTicks = 0;
    for (int t = 0; t < 120 && evolab::axonGrowing(p.body.neuralAxons[0]); ++t) {
      const evolab::NeuralAxon before = p.body.neuralAxons[0];
      const std::size_t storeS = p.body.findNode(1)->store.size();
      const std::size_t bleeds = bleedParcels(p.body);
      evolab::stem::push(p.body, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
      const evolab::NeuralAxon& a = p.body.neuralAxons[0];
      if (before.uncappedNodeId != 0) {
        // Loose for this push (connecting or not by its end): only its growth left S.
        ++looseTicks;
        CHECK(a.lastCarriedBytes == a.lastGrowthBytes);
        CHECK(a.lastDeliveredBytes == 0u);
        CHECK(storeS - p.body.findNode(1)->store.size() == a.lastGrowthBytes);
        CHECK(bleedParcels(p.body) == bleeds);  // nothing into the water
        // Its push was about 0.6 x 64 = 38; the share took at most 32/63 of it.
        CHECK(static_cast<double>(a.lastGrowthBytes) <=
              std::ceil(static_cast<double>(a.lastBandwidthBytes) * 32.0 / 63.0));
        CHECK(a.feedWeight == gene);  // no feedback, no learning (D218)
      } else {
        // Joined for this push: one learning step from where it stood, as any joined axon.
        ++joinedTicks;
        evolab::NeuralAxon expected = before;
        evolab::stem::updateFeedWeight(expected, a.lastCarriedBytes,
                                       static_cast<int>(a.lastBandwidthBytes),
                                       p.body.forgetTicks);
        CHECK(a.feedWeight == expected.feedWeight);
        if (joinedTicks == 1) {
          CHECK(before.feedWeight == gene);  // it starts learning from the weight it started with
          CHECK(a.feedWeight != gene);
        }
      }
      CHECK(evolab::stem::ledgerImbalancedNodes(p.body) == 0);
      CHECK(evolab::stem::organismLedgerDrift(p.body) == drift);
    }
    CHECK(looseTicks > 3);
    CHECK(joinedTicks > 0);
    CHECK(p.body.neuralAxons[0].uncappedNodeId == 0u);
  }
  SECTION("no junction faces it: waiting at the surface it keeps the whole push and its weight") {
    Pair206 p(63, true);
    evolab::NeuralAxon& added = p.add(0.0f, reach, true);
    added.feedWeight = gene;
    added.feedWeightGene = gene;
    const std::int64_t drift = evolab::stem::organismLedgerDrift(p.body);
    const std::size_t store0 = p.body.findNode(1)->store.size();
    evolab::Rng rng(7);
    std::uint64_t grown = 0;
    for (int t = 0; t < 300; ++t) {
      evolab::stem::push(p.body, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
      grown += p.body.neuralAxons[0].lastGrowthBytes;
      CHECK(p.body.neuralAxons[0].feedWeight == gene);
    }
    const evolab::NeuralAxon& a = p.body.neuralAxons[0];
    CHECK(a.uncappedNodeId != 0u);
    CHECK(evolab::axonGrowing(a));
    CHECK(bleedParcels(p.body) == 0u);
    // S gave exactly what built the cone, nothing else (no upkeep is charged by the push).
    CHECK(store0 - p.body.findNode(1)->store.size() == grown);
    CHECK(a.structuralMass == grown);
    CHECK(evolab::stem::organismLedgerDrift(p.body) == drift);
  }
}

TEST_CASE("grow 17: an axon that never connected stays sealed at its full reach (a tumour, no "
          "leak); one whose receiver dies bleeds at its open end (D220, D101, D102)",
          "[growth][axon-growth][emission][part][gate1]") {
  SECTION("a cone grown to its full reach touching nothing leaks nothing for 300 ticks") {
    evolab::SkeletonNode s = cellAt(1, 0.0f, 0.0f, 5000);
    evolab::RegisterTemplate drive;
    drive.drive[0] = 63;
    s.energyRegister.templates = {drive};
    evolab::Organism body = bodyOf({s});
    evolab::NeuralAxon cone = rayAxon(1, 2, 0.0f, 0.0f, 0);
    cone.feedWeight = cone.feedWeightGene = 1.0f;  // a push of 64 a tick
    cone.boneReach = 1.5f;
    cone.growing = true;
    const std::uint32_t open = body.freshNodeId();
    cone.dstNodeId = open;
    cone.uncappedNodeId = open;
    cone.dstSocket = evolab::kNoSocket;
    body.addNeuralAxon(cone);
    evolab::updateFreeBoneTips(body);
    evolab::Rng rng(17);
    int t = 0;
    for (; t < 400 && evolab::axonGrowing(body.neuralAxons[0]); ++t) {
      evolab::stem::push(body, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
    }
    const evolab::NeuralAxon& done = body.neuralAxons[0];
    REQUIRE_FALSE(evolab::axonGrowing(done));  // complete
    REQUIRE(done.uncappedNodeId != 0u);         // touching nothing: loose
    REQUIRE(done.boneRestLength >= done.boneReach);
    REQUIRE_FALSE(done.everJoined);
    REQUIRE(evolab::axonHasFreeTip(body, done));
    REQUIRE(bleedParcels(body) == 0u);
    const std::int64_t drift = evolab::stem::organismLedgerDrift(body);
    const std::size_t store0 = body.findNode(1)->store.size();
    const float weight = done.feedWeight;
    for (int k = 0; k < 300; ++k, ++t) {
      const std::size_t storeS = body.findNode(1)->store.size();
      evolab::stem::push(body, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
      const evolab::NeuralAxon& a = body.neuralAxons[0];
      CHECK(a.lastCarriedBytes == 0u);
      CHECK(a.lastDeliveredBytes == 0u);
      CHECK(a.lastGrowthBytes == 0u);
      CHECK(body.findNode(1)->store.size() == storeS);  // the whole push stays with the sender
      CHECK(a.feedWeight == weight);                    // unjoined: no learning (D218)
    }
    CHECK(bleedParcels(body) == 0u);  // nothing into the water
    CHECK(body.findNode(1)->store.size() == store0);
    CHECK(evolab::stem::organismLedgerDrift(body) == drift);
    CHECK(evolab::stem::ledgerImbalancedNodes(body) == 0);
  }
  SECTION("a joined axon whose receiver dies bleeds at the end it left open, as before") {
    const float touching = 2.0f * evolab::cellColliderRadius(kCell);
    Pair206 p(63);
    evolab::NeuralAxon& bond = p.add(touching, touching, false);
    bond.growing = false;  // a complete bond
    bond.feedLearnRate = 0.0f;  // its bandwidth kept, so its push is the same throughout
    evolab::Rng rng(17);
    for (int t = 0; t < 5; ++t) {
      evolab::stem::push(p.body, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
      CHECK(p.body.neuralAxons[0].lastDeliveredBytes > 0u);
    }
    REQUIRE(p.body.neuralAxons[0].everJoined);
    REQUIRE(bleedParcels(p.body) == 0u);
    evolab::EnergonField field(5, noSunfall());
    evolab::stem::killCell(p.body, *p.body.findNode(2), field, evolab::kEntropyRate, rng);
    REQUIRE(p.body.neuralAxons[0].uncappedNodeId == 2u);  // open at the dead cell
    const auto bleedsFor = [&](int ticks, std::uint64_t from) {
      for (int k = 0; k < ticks; ++k) {
        const std::size_t storeS = p.body.findNode(1)->store.size();
        const std::size_t bleeds = bleedParcels(p.body);
        evolab::stem::push(p.body, from + static_cast<std::uint64_t>(k), evolab::kEntropyRate,
                           rng);
        const evolab::NeuralAxon& a = p.body.neuralAxons[0];
        CHECK(a.lastCarriedBytes > 0u);
        CHECK(a.lastDeliveredBytes <= a.lastCarriedBytes);  // what reached the tip (less hop loss)
        CHECK(storeS - p.body.findNode(1)->store.size() == a.lastCarriedBytes);
        CHECK(bleedParcels(p.body) == bleeds + 1u);  // it leaves at the open end
      }
    };
    bleedsFor(1, 10);  // the dead cell still in the body: its end is that cell
    evolab::stem::disposeDeadCells(p.body, field, evolab::kEntropyRate, rng);
    REQUIRE(p.body.findNode(2) == nullptr);
    REQUIRE(evolab::axonHasFreeTip(p.body, p.body.neuralAxons[0]));  // a free stick now
    REQUIRE(p.body.neuralAxons[0].everJoined);
    bleedsFor(20, 20);
    CHECK(evolab::stem::ledgerImbalancedNodes(p.body) == 0);
  }
}

TEST_CASE("grow 12: GROW places its cell touching its parent, joined by a short bonded bone that "
          "grows to the planned length; the bone is not paid by the GROW but owed (D206, D207)",
          "[growth][axon-growth][cost][budding][part][gate1]") {
  Room room;
  evolab::Organism mother = *room.camper();
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(mother, C, kCell, 0, evolab::kEntropyRate, rng, options));
  endowPlacenta(mother, 2000000);
  const std::int64_t drift = evolab::stem::organismLedgerDrift(mother);
  const std::uint32_t placentaId = mother.buds.front().placentaNodeId;
  const std::uint64_t builtBefore = mother.findNode(placentaId)->ledgerBuiltOut;
  const std::size_t axonsBefore = mother.neuralAxons.size();
  REQUIRE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, rng, nullptr,
                                               10000, false));
  const evolab::SkeletonNode& m = mother.nodes.back();
  const evolab::SkeletonNode* placenta = mother.findNode(placentaId);
  REQUIRE(mother.neuralAxons.size() == axonsBefore + 1);
  const evolab::NeuralAxon& feed = mother.neuralAxons.back();
  const float touching = 2.0f * evolab::cellColliderRadius(kCell);
  CHECK(std::hypot(m.worldX - placenta->worldX, m.worldZ - placenta->worldZ) ==
        Catch::Approx(touching).margin(1e-5));
  CHECK(feed.uncappedNodeId == 0u);
  CHECK(feed.boneRestLength == touching);
  CHECK(feed.boneReach == evolab::placentaFeedLength(mother.buds.front().genome));
  CHECK(feed.structuralMass == 0u);
  CHECK(evolab::axonGrowing(feed));
  CHECK(feed.growing);
  // D207: it owes the bone it is born with (the build price of its 1.2), paid by its sender's
  // growth share before it lengthens.
  CHECK(evolab::axonStructureOwed(feed) ==
        Catch::Approx(evolab::stem::axonBuildCost(feed, touching)));
  // The placenta paid the cell (its step cost, capacities and tank) and nothing for the bone.
  CHECK(placenta->ledgerBuiltOut - builtBefore == m.structuralMass);
  CHECK(evolab::stem::ledgerImbalancedNodes(mother) == 0);
  CHECK(evolab::stem::organismLedgerDrift(mother) == drift);
}

TEST_CASE("grow 5: a loose axon past its grace withers: it held no content; its structure refunds "
          "to its cell (D236; was: into the water at its booked mass); the ledger is exact",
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
    const std::uint32_t cellMass = o.findNode(1)->structuralMass;
    pruned = evolab::stem::pruneAxons(o, field, evolab::kEntropyRate, rng);
    if (pruned > 0) {
      CHECK(o.neuralAxons.empty());
      // D236 (2026-12-11): a complete loose axon (not a growing cone) withers: its structure, the
      // booked 10 (under its 3 x bandwidth a tick), refunds to its maker in one tick, the hop loss
      // as heat; nothing into the water (until D236: into the water less the entropy rate, D55).
      // It held no content, so the refund is all its cell gets (what lands beyond its tank grows
      // the tank and pays for it, D157: the cell's structure).
      CHECK(o.ledgerReleasedToField == toField);
      CHECK((o.findNode(1)->store.size() - store) + (o.findNode(1)->structuralMass - cellMass) +
                (o.ledgerEntropy - heat) ==
            10u);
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
                evolab::testsupport::geneBoneTurn(read, g) -
                evolab::socketLocalTurn(socket, evolab::kRegisterSocketCount))) < 1.0e-5f);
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
  addWiredUnendedGene(genome, unendedGene(M, socket, reach), socket);  // D177: and its WIRE
  endowPlacenta(parent, 2000000);
  int steps = 0;
  while (evolab::testsupport::growNextBudCell(parent, 0, evolab::kEntropyRate, rng) && steps < 10) {
    ++steps;
  }
  REQUIRE(steps == 4);
  REQUIRE(evolab::testsupport::buildBudToLaunch(parent, 0, evolab::kEntropyRate, rng));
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

// "grow 8:..." retired 2026-12-04 (D180: the copy no longer makes that structural
// change); its text is in tests/retired/test_d180_structural_copy.cpp.

// "grow 9:..." retired 2026-12-04 (D180: the copy no longer makes that structural
// change); its text is in tests/retired/test_d180_structural_copy.cpp.

TEST_CASE("grow 14: the growth share is a gene: seed 32, built into the axon and read back, copied "
          "exactly or moved one level at the rate, written and read; a file without it loads 32 "
          "(D207)",
          "[growth][axon-growth][genome][part][gate1]") {
  CHECK(evolab::axonGenesAtSeed().growthShare == 32);
  CHECK(evolab::NeuralAxon{}.growthShare == 32);
  Room room;
  evolab::Genome g = evolab::extractGenome(*room.camper());
  REQUIRE(g.axons.size() >= 3u);
  for (const evolab::AxonGenes& a : g.axons) {
    CHECK(a.growthShare == evolab::kGrowthShareSeed);  // gen-0: the seed, no spawn jitter
  }
  // Built into the body and read back.
  g.axons[0].growthShare = 0;
  g.axons[1].growthShare = 63;
  g.axons[2].growthShare = 17;
  CHECK(evolab::buildAxon(g.axons[2], g.axons[2].srcLocusId, g.axons[2].dstLocusId).growthShare ==
        17);
  // Copied: exactly at rate 0; at rate 1, one level each copy, reflecting at 0 and 63.
  {
    evolab::Rng rng(9);
    const evolab::Genome c = evolab::copyGenomeWithEntropy(g, rng, evolab::GenomeCopyRates(0.0f, 0.0f));
    for (std::size_t i = 0; i < g.axons.size(); ++i) {
      CHECK(c.axons[i].growthShare == g.axons[i].growthShare);
    }
  }
  int moved = 0;
  int copies = 0;
  for (std::uint64_t k = 0; k < 200; ++k) {
    evolab::Rng rng(300 + k);
    const evolab::Genome c = evolab::copyGenomeWithEntropy(g, rng, evolab::GenomeCopyRates(1.0f, 0.0f));
    CHECK(c.axons[0].growthShare == 1);   // reflect at 0
    CHECK(c.axons[1].growthShare == 62);  // reflect at 63
    CHECK(std::abs(static_cast<int>(c.axons[2].growthShare) - 17) == 1);
    CHECK(std::abs(static_cast<int>(c.fruiting.placenta.feedAxon.growthShare) - 32) == 1);
    CHECK(std::abs(static_cast<int>(c.fruiting.cord.axon.growthShare) - 32) == 1);
  }
  for (std::uint64_t k = 0; k < 400; ++k) {
    evolab::Rng rng(900 + k);
    const evolab::Genome c =
        evolab::copyGenomeWithEntropy(g, rng, evolab::GenomeCopyRates(evolab::kEntropyRate, 0.0f));
    for (std::size_t i = 3; i < c.axons.size(); ++i) {
      const int step = static_cast<int>(c.axons[i].growthShare) - 32;
      CHECK(std::abs(step) <= 1);
      moved += step != 0 ? 1 : 0;
      ++copies;
    }
  }
  const double expected = static_cast<double>(copies) * static_cast<double>(evolab::kEntropyRate);
  std::cout << "[grow 14] growth shares moved " << moved << " of " << copies << " (expected "
            << expected << ")\n";
  CHECK(std::fabs(moved - expected) < 5.0 * std::sqrt(expected));
  // Written and read back; a file without the key loads the seed.
  const std::string text = evolab::genomeToJson(g);
  CHECK(text.find("\"growthShare\": 17") != std::string::npos);
  evolab::Genome back;
  std::string error;
  REQUIRE(evolab::genomeFromJson(text, back, &error));
  for (std::size_t i = 0; i < g.axons.size(); ++i) {
    CHECK(back.axons[i].growthShare == g.axons[i].growthShare);
  }
  std::string old = text;
  for (std::size_t at = old.find(",\n"); at != std::string::npos;) {
    const std::size_t key = old.find("\"growthShare\"", at);
    if (key == std::string::npos) {
      break;
    }
    // Drop ", <newline + indent>"growthShare": N" (the key is the last of its object).
    const std::size_t comma = old.rfind(',', key);
    const std::size_t end = old.find_first_of("\n}", key);
    old.erase(comma, end - comma);
    at = comma;
  }
  REQUIRE(old.find("growthShare") == std::string::npos);
  evolab::Genome seeded;
  REQUIRE(evolab::genomeFromJson(old, seeded, &error));
  for (const evolab::AxonGenes& a : seeded.axons) {
    CHECK(a.growthShare == evolab::kGrowthShareSeed);
  }
  CHECK(seeded.fruiting.cord.axon.growthShare == evolab::kGrowthShareSeed);
  CHECK(seeded.fruiting.placenta.feedAxon.growthShare == evolab::kGrowthShareSeed);
}
