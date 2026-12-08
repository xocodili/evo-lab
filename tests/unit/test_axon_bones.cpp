// Axon bones (2026-11-26, collision-and-axon-bones-v1 step 2, approved by Paul).
//
// Every axon is both a wire and a structural bone: the body is one graph (sim/AxonBones.hpp).
// The kinematic edge of a pair of cells is the mean of every bone on the pair (D52); every bone
// is a capsule of radius kBoneColliderRadius; an open axon keeps its bone; a dock or graft needs
// contact with an open bone's tip region.

#include "support/BudProgram.hpp"
#include "engine/core/kinematics/Math.hpp"

#include "harness/FeedbagHarness.hpp"
#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"
#include "support/GenomeDerived.hpp"
#include "support/WorldStateHash.hpp"
#include "support/BuildProvision.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <sstream>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

namespace kin = engine::core::kinematics;
using evolab::NeuronType;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr std::uint32_t P = evolab::kCampPerceptorId;
constexpr std::uint32_t M = evolab::kCampMouthId;
constexpr std::uint32_t C = evolab::kCampComputerId;
constexpr std::uint32_t A = evolab::kCampActuatorId;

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

// Still water, no sunfall, the open-water site with the most clearance (test_steric_exclusion's
// tank, the same search).
struct Tank {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
  evolab::harness::FeedbagHarness feedbag;
  float siteX = 0.0f;
  float siteZ = 0.0f;

  Tank() : world(config.seed, config.resolution, evolab::Tide(stillWater())), energon(42, noSunfall()) {
    const int res = world.heightmap().resolution;
    const float half = static_cast<float>(res - 1) * kCell * 0.5f;
    float bestClear = 0.0f;
    for (float x = -half; x <= half; x += kCell) {
      for (float z = -half; z <= half; z += kCell) {
        if (!world.isWetWorld(x, z, kCell)) {
          continue;
        }
        float clear = 1.0e9f;
        for (int i = 0; i < 16; ++i) {
          const float angle = static_cast<float>(i) * 6.2831853f / 16.0f;
          for (float r = kCell; r < 30.0f; r += kCell) {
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
          siteX = x;
          siteZ = z;
        }
      }
    }
  }

  std::uint32_t seedAt(float x, float z, std::uint64_t seed) {
    REQUIRE(population.seedCamperAt(world, kCell, kHeight, x, z, seed));
    evolab::Organism* organism = population.findById(population.organisms().back().id);
    organism->disableTideAdvection = true;
    return organism->id;
  }

  void step() {
    world.tick();
    energon.tick(world, 1.0f, kCell, kHeight);
    feedbag.supply(population, energon, kCell, world.tickCount());
    population.tick(world, energon, kCell, kHeight, 1.0f);
    if (holdContraction) {
      // Fixture (2026-11-28): the flows the push recorded are cleared, so no bone contracts
      // (D77) in the next body step; the case measures the passive frame.
      for (const evolab::Organism& o : population.organisms()) {
        for (evolab::NeuralAxon& axon : population.findById(o.id)->neuralAxons) {
          axon.lastCarriedBytes = 0;
        }
      }
    }
  }
  bool holdContraction = false;
};

const evolab::SkeletonLink* edge(const evolab::Organism& o, std::uint32_t a, std::uint32_t b,
                                 bool treeOnly = true) {
  for (const evolab::SkeletonLink& link : treeOnly ? o.skeletonLinks() : o.bonePairs()) {
    if ((link.parentNodeId == a && link.childNodeId == b) ||
        (link.parentNodeId == b && link.childNodeId == a)) {
      return &link;
    }
  }
  return nullptr;
}

float dist(const evolab::SkeletonNode& a, const evolab::SkeletonNode& b) {
  return std::hypot(b.worldX - a.worldX, b.worldZ - a.worldZ);
}

// Distance from point (px, pz) to segment (ax, az)-(bx, bz).
float pointSegment(float px, float pz, float ax, float az, float bx, float bz) {
  const float dx = bx - ax;
  const float dz = bz - az;
  const float lenSq = dx * dx + dz * dz;
  const float t = lenSq > 0.0f ? std::clamp(((px - ax) * dx + (pz - az) * dz) / lenSq, 0.0f, 1.0f)
                               : 0.0f;
  return std::hypot(px - (ax + dx * t), pz - (az + dz * t));
}

// Kill a cell the way the world does (its axons open at it), then mark it dead.
void killCell(evolab::Organism& organism, std::uint32_t id) {
  evolab::SkeletonNode* node = organism.findNode(id);
  REQUIRE(node != nullptr);
  evolab::transitionAxonsOnNeuronDeath(organism, *node);
  node->alive = false;
  node->neuron = NeuronType::None;
}

// A gen-0 camper laid out at its rest pose at (x, z), heading 0 (chain along +Z, mouth first).
evolab::Organism restCamper(std::uint32_t id, float x, float z, const evolab::BarrenWorld& world) {
  evolab::Organism organism = evolab::makeCamperOrganism(id, x, z, 1.0f, 100000, 0,
                                                         evolab::nominalBoneLength(kCell), 0.0f);
  organism.alive = true;
  evolab::Rng rng(5);
  organism.finalizeSpawn(evolab::kEntropyRate, rng);
  evolab::initializeArticulatedSpawnPose(organism, world, kCell, kHeight, 0.0f);
  return organism;
}

}  // namespace

TEST_CASE("axon bones 1: a fed gen-0 kite keeps its bones on its axons and at rest length every "
          "tick; the same run twice is bit-identical",
          "[axon-bones][kinematics][part][gate1]") {
  Tank tank;
  const std::uint32_t id = tank.seedAt(tank.siteX, tank.siteZ, 42);
  tank.feedbag.attachFirstCamper(tank.population);
  {
    const evolab::Organism& camper = *tank.population.findById(id);
    // The gen-0 kite (D79, 2026-11-27; was the torpedo chain): six pairs, every pair wired both
    // ways. The kinematic tree is three of the four sides (the shortest by jittered length);
    // the fourth side and both diagonals close loops, and every bone is held (D79).
    REQUIRE(camper.skeletonLinks().size() == 3);
    REQUIRE(camper.bonePairs().size() == 6);
    for (const evolab::SkeletonLink& pair : camper.bonePairs()) {
      INFO("pair " << pair.parentNodeId << "-" << pair.childNodeId);
      CHECK(pair.axonCount == 2);
      const bool diagonal = (pair.parentNodeId == M && pair.childNodeId == A) ||
                            (pair.parentNodeId == A && pair.childNodeId == M) ||
                            (pair.parentNodeId == P && pair.childNodeId == C) ||
                            (pair.parentNodeId == C && pair.childNodeId == P);
      CHECK(pair.muscleBundle);  // every bone a muscle, diagonals included (D90)
      if (diagonal) {
        CHECK_FALSE(pair.inTree);  // the tree is three sides
      }
      // Its two axons carry the bone the spawn jitter drew or derived for it (exact on a
      // recorded pair; a derived pair's two directions are composed separately, to the last bit).
      for (const evolab::NeuralAxon& axon : camper.neuralAxons) {
        if ((axon.srcNodeId == pair.parentNodeId && axon.dstNodeId == pair.childNodeId) ||
            (axon.srcNodeId == pair.childNodeId && axon.dstNodeId == pair.parentNodeId)) {
          CHECK(axon.boneRestLength == Catch::Approx(pair.restLength).margin(1.0e-5f));
        }
      }
    }
    // Each bone end sits in the socket nearest its direction (8 sockets, D49).
    for (const evolab::NeuralAxon& axon : camper.neuralAxons) {
      CHECK(evolab::boneEndSocket(camper, axon, axon.srcNodeId) == axon.srcSocket);
      CHECK(evolab::boneEndSocket(camper, axon, axon.dstNodeId) == axon.dstSocket);
    }
  }


  // Until 2026-11-28 this case compared 1000 fed ticks with a trace of positions, stores and
  // joint state recorded from the same build (a change detector, re-recorded after every change:
  // QA 2026-11-27 M5). The trace is replaced by what the physics says must hold on every tick:
  //   - every bone is held (D79): each pair of cells sits at its bone's rest length (tree and
  //     loop-closing bones alike);
  //   - every axon still carries its pair's bone and sits in its socket;
  //   - the ledger: every cell balances and the world audit drift is 0;
  //   - determinism: a second tank built the same way, stepped alongside, is bit-identical to the
  //     first on every tick (the two runs are compared with each other, not with a recording).
  constexpr float kBoneTol = 1.0e-3f;  // world units, on bones of 1.26 and 1.78
  Tank twin;
  tank.holdContraction = true;
  twin.holdContraction = true;
  const std::uint32_t twinId = twin.seedAt(twin.siteX, twin.siteZ, 42);
  REQUIRE(twinId == id);
  twin.feedbag.attachFirstCamper(twin.population);
  // Fixture (D159, 2026-12-01): with real drag the kite's flagellum swims it to the waterline in
  // about 280 ticks, where the shore's stop (D97, unchanged) leaves its bones up to 1.9e-3 off
  // rest; the case measures the frame in open water, so every flagellum is held (as contraction
  // is held above) and the kite stays where it was fed.
  for (Tank* t : {&tank, &twin}) {
    for (evolab::SkeletonNode& n : t->population.findById(id)->nodes) {
      for (std::size_t s = 0; s < n.socketTypes.size(); ++s) {
        if (n.socketTypes[s] == evolab::SocketType::Flagellum) {
          for (evolab::RegisterTemplate& rt : n.energyRegister.templates) {
            rt.drive[s] = 0.0f;
          }
        }
      }
    }
  }
  float worstBone = 0.0f;
  int ledgerBad = 0;
  std::int64_t driftAbs = 0;
  int diverged = 0;
  int firstDiverged = -1;
  int axonsOffBone = 0;
  int ticks = 0;
  for (int t = 0; t < 1000; ++t) {
    tank.step();
    twin.step();
    const evolab::Organism* camper = tank.population.findById(id);
    REQUIRE(camper != nullptr);
    REQUIRE(camper->alive);
    ++ticks;
    for (const evolab::SkeletonLink& pair : camper->bonePairs()) {
      const evolab::SkeletonNode* a = camper->findNode(pair.parentNodeId);
      const evolab::SkeletonNode* b = camper->findNode(pair.childNodeId);
      REQUIRE(a != nullptr);
      REQUIRE(b != nullptr);
      worstBone = std::max(worstBone, std::abs(dist(*a, *b) - pair.restLength));
      for (const evolab::NeuralAxon& axon : camper->neuralAxons) {
        if ((axon.srcNodeId == pair.parentNodeId && axon.dstNodeId == pair.childNodeId) ||
            (axon.srcNodeId == pair.childNodeId && axon.dstNodeId == pair.parentNodeId)) {
          axonsOffBone += std::abs(axon.boneRestLength - pair.restLength) <= 1.0e-5f ? 0 : 1;
        }
      }
    }
    ledgerBad += evolab::stem::ledgerImbalancedNodes(*camper);
    driftAbs += std::abs(tank.population.energyAudit().drift());
    const bool same = evolab::testsupport::worldStateHash(tank.population, tank.energon) ==
                      evolab::testsupport::worldStateHash(twin.population, twin.energon);
    if (!same) {
      ++diverged;
      firstDiverged = firstDiverged < 0 ? t : firstDiverged;
    }
  }
  const evolab::Organism& camper = *tank.population.findById(id);
  std::cout << "[axon bones 1] ticks=" << ticks << " worstBone=" << worstBone
            << " ledgerBad=" << ledgerBad << " auditDrift=" << driftAbs
            << " divergedTicks=" << diverged << " firstDiverged=" << firstDiverged
            << " stores";
  for (const evolab::SkeletonNode& n : camper.nodes) {
    std::cout << ' ' << n.id << ':' << n.store.size();
  }
  std::cout << '\n';
  REQUIRE(camper.nodes.size() == 4);
  CHECK(ticks == 1000);
  CHECK(worstBone < kBoneTol);
  CHECK(axonsOffBone == 0);
  CHECK(ledgerBad == 0);
  CHECK(driftAbs == 0);
  CHECK(diverged == 0);
  for (const evolab::NeuralAxon& axon : camper.neuralAxons) {
    CHECK(evolab::boneEndSocket(camper, axon, axon.srcNodeId) == axon.srcSocket);
    CHECK(evolab::boneEndSocket(camper, axon, axon.dstNodeId) == axon.dstSocket);
  }
}

TEST_CASE("axon bones 2: the genome carries every axon's bone genes", "[axon-bones][genome][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  const evolab::Organism camper = restCamper(1, 0.0f, 0.0f, world);
  const evolab::Genome genome = evolab::extractGenome(camper);
  REQUIRE(genome.axons.size() == camper.neuralAxons.size());
  CHECK(genome.morphology.chains.empty());
  CHECK(genome.morphology.binds.empty());
  // Each bone gene is written in its source cell's frame (D98), and a cell is counted from the
  // cell it hangs off in the genome's build tree. The spawn jitters the plan's rest lengths, which
  // can make P or C hang off A instead of M (two equal sides), so the read genome re-counts that
  // cell: the bone is the same direction in the link frame (it was compared turn for turn).
  const evolab::GenomeFrames frames = evolab::genomeFrames(genome);
  for (std::size_t i = 0; i < genome.axons.size(); ++i) {
    const evolab::AxonGenes& g = genome.axons[i];
    const evolab::NeuralAxon& a = camper.neuralAxons[i];
    INFO("axon " << a.srcNodeId << " -> " << a.dstNodeId);
    // D205: a bond grown by ray cast keeps its reach as its gene (boneReach) and the distance it
    // spans as its rest length; every other bone's rest length is its gene.
    CHECK(g.boneRestLength == (a.boneReach >= 0.0f ? a.boneReach : a.boneRestLength));
    CHECK(std::abs(kin::normalizeAngle(
              evolab::localToLinkTurn(evolab::locusSocketFrame(genome, frames, g.srcLocusId),
                                      evolab::testsupport::geneBoneTurn(genome, g)) -
              evolab::axonBoneLinkTurn(camper, a, a.srcNodeId))) <= 1.0e-5f);
    CHECK(g.boneMuscle == a.boneMuscle);
  }

  // Built back into a body and read again: the same genes.
  const evolab::Organism body = evolab::buildBodyFromGenome(genome);
  const evolab::Genome again = evolab::extractGenome(body);
  REQUIRE(again.axons.size() == genome.axons.size());
  for (std::size_t i = 0; i < genome.axons.size(); ++i) {
    CHECK(again.axons[i].boneRestLength == genome.axons[i].boneRestLength);
    CHECK(again.axons[i].srcSocket == genome.axons[i].srcSocket);  // D185: its direction
    CHECK(again.axons[i].boneMuscle == genome.axons[i].boneMuscle);
  }
  // And the body it builds has the same kinematic tree (rest lengths and frame-relative angles).
  REQUIRE(body.skeletonLinks().size() == camper.skeletonLinks().size());
  for (const evolab::SkeletonLink& link : camper.skeletonLinks()) {
    const evolab::SkeletonLink* built = edge(body, link.parentNodeId, link.childNodeId);
    REQUIRE(built != nullptr);
    // D205: a WIRE's rest length is the distance it spans, measured between its cells as they lie
    // in the world, so two builds of one genome agree to float precision, not to the bit.
    CHECK(std::abs(built->restLength - link.restLength) <= 1.0e-5f);
    CHECK(std::abs(kin::normalizeAngle((built->jointAngle - body.linkFrameYaw) -
                                       (link.jointAngle - camper.linkFrameYaw))) <= 1.0e-5f);
  }

  // Copy with entropy: every bone gene within one copy error, and they move.
  const float r = evolab::chaosJitterRate(evolab::kEntropyRate);
  int moved = 0;
  int outOfBounds = 0;
  for (int i = 0; i < 200; ++i) {
    evolab::Rng rng(static_cast<std::uint64_t>(i) + 100);
    // Read in the source's frames (a copy whose jitter re-hangs P or C is re-counted, D98).
    const evolab::Genome c = evolab::testsupport::inSourceFrames(
        evolab::copyGenomeWithEntropy(genome, rng, evolab::GenomeCopyRates{r, 0.0f}), genome);
    REQUIRE(c.axons.size() == genome.axons.size());
    for (std::size_t k = 0; k < c.axons.size(); ++k) {
      const float L = genome.axons[k].boneRestLength;
      outOfBounds += c.axons[k].boneRestLength >= L * (1.0f - r) - 1e-5f &&
                             c.axons[k].boneRestLength <= L * (1.0f + r) + 1e-5f
                         ? 0
                         : 1;
      // D185: its direction is its socket's, which the jitter never moves.
      outOfBounds += c.axons[k].srcSocket == genome.axons[k].srcSocket ? 0 : 1;
      outOfBounds += c.axons[k].boneMuscle == genome.axons[k].boneMuscle ? 0 : 1;
      moved += c.axons[k].boneRestLength != genome.axons[k].boneRestLength ? 1 : 0;
    }
  }
  CHECK(outOfBounds == 0);
  CHECK(moved > 1000);
  // Without entropy the copy is exact.
  evolab::Rng rng(1);
  const evolab::Genome exact =
      evolab::copyGenomeWithEntropy(genome, rng, evolab::GenomeCopyRates{0.0f, 0.0f});
  for (std::size_t k = 0; k < exact.axons.size(); ++k) {
    CHECK(exact.axons[k].boneRestLength == genome.axons[k].boneRestLength);
    CHECK(exact.axons[k].srcSocket == genome.axons[k].srcSocket);
  }
}

TEST_CASE("axon bones 3: twins are bones of their own; the kinematic edge is their mean",
          "[axon-bones][twins][kinematics][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  evolab::Organism camper = restCamper(1, 0.0f, 0.0f, world);
  const evolab::SkeletonLink before = *edge(camper, P, M);
  const float L0 = before.restLength;
  const float offset0 = kin::normalizeAngle(before.jointAngle - camper.linkFrameYaw);

  // A twin P -> M, longer and turned, and a reverse twin M -> P, shorter and turned the other way.
  // Their lengths average to the pair's (L0 +- 0.3; until 2026-11-27 they were 1.6 and 1.0):
  // every bone of the kite is held (D79), so the P-M edge can sit at its mean only where the mean
  // agrees with the rest of the rigid diamond. The mean formula is checked on the lengths as
  // given.
  constexpr float kTwinLong = 0.3f;
  evolab::NeuralAxon twin = *camper.findNeuralAxon(P, M);
  twin.boneRestLength = L0 + kTwinLong;
  // Bone turns are written in the source cell's frame (D98): given here in the link frame.
  twin.boneAngle = evolab::axonBoneFromLinkTurn(camper, twin, kin::normalizeAngle(offset0 + 0.2f));
  camper.addNeuralAxon(twin);
  evolab::NeuralAxon reverse = *camper.findNeuralAxon(M, P);
  reverse.boneRestLength = L0 - kTwinLong;
  reverse.boneAngle =
      evolab::axonBoneFromLinkTurn(camper, reverse, kin::normalizeAngle(offset0 - 0.1f + kin::kPi));
  camper.addNeuralAxon(reverse);

  REQUIRE(edge(camper, P, M) != nullptr);
  const evolab::SkeletonLink edgeCopy = *edge(camper, P, M);
  const evolab::SkeletonLink* link = &edgeCopy;
  CHECK(link->axonCount == 4);
  CHECK(link->parentNodeId == P);
  CHECK(link->restLength ==
        Catch::Approx((2.0f * L0 + (L0 + kTwinLong) + (L0 - kTwinLong)) / 4.0f).margin(1e-5f));
  CHECK(kin::normalizeAngle(link->jointAngle - camper.linkFrameYaw) ==
        Catch::Approx(offset0 + (0.2f - 0.1f) / 4.0f).margin(1e-5f));
  // Still one edge per pair: the tree spans the four cells.
  CHECK(camper.skeletonLinks().size() == 3);

  // The articulated solver holds the mean: the joint built for the edge has the mean length.
  camper.updateKinematics(world, kCell, kHeight);
  REQUIRE(camper.kinematicsSkeletonScratchValid_);
  const kin::KinematicSkeleton& skeleton = camper.kinematicsSkeletonScratch_;
  bool found = false;
  for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
    const auto& joint = skeleton.joint(j);
    if (joint.parentIndex < 0) {
      continue;
    }
    const std::uint32_t parentId = skeleton.joint(static_cast<std::size_t>(joint.parentIndex)).nodeId;
    if ((parentId == P && joint.nodeId == M) || (parentId == M && joint.nodeId == P)) {
      CHECK(joint.restLength == link->restLength);
      found = true;
    }
  }
  CHECK(found);
  for (int t = 0; t < 20; ++t) {
    camper.updateKinematics(world, kCell, kHeight);
  }
  CHECK(dist(*camper.findNode(P), *camper.findNode(M)) ==
        Catch::Approx(link->restLength).margin(1e-3f));

  // Twins share their cells, so their bones never touch each other (one collider stands for the
  // pair; the rule: bones sharing a cell do not respond).
  const engine::core::collision::Collider a = engine::core::collision::Collider::capsule(
      {0, 0}, {0, 1}, {0, 0}, {0, 1}, evolab::kBoneColliderRadius, 1, P, M,
      static_cast<std::uint8_t>(evolab::ColliderClass::Bone));
  CHECK_FALSE(evolab::collidersRespond(a, a));
}

TEST_CASE("axon bones 4: an open bone with no cell at its tip hangs from its live cell and collides",
          "[axon-bones][dangling][collision][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  evolab::Organism camper = restCamper(1, 0.0f, 0.0f, world);
  // An open axon from the mouth whose open end has no cell (a dispersed cell, step 3): a bone
  // pointing sideways in the body frame.
  evolab::NeuralAxon open = evolab::makeDevelopmentalAxon(M, 99);
  open.uncappedNodeId = 99;
  open.boneRestLength = 1.5f;
  open.boneAngle = evolab::axonBoneFromLinkTurn(camper, open, 0.5f * kin::kPi);  // link frame (D98)
  open.boneMuscle = false;
  const std::uint32_t openId = camper.addNeuralAxon(open).id;
  REQUIRE(evolab::axonHasFreeTip(camper, *camper.findNeuralAxonById(openId)));
  // It is not a kinematic edge (no cell to hold) and the body's tree is unchanged.
  CHECK(camper.skeletonLinks().size() == 3);

  for (int t = 0; t < 30; ++t) {
    camper.updateKinematics(world, kCell, kHeight);
  }
  const evolab::NeuralAxon& stick = *camper.findNeuralAxonById(openId);
  const evolab::SkeletonNode& mouth = *camper.findNode(M);
  const float reach = std::hypot(stick.uncappedWorldX - mouth.worldX, stick.uncappedWorldZ - mouth.worldZ);
  CHECK(reach == Catch::Approx(1.5f).margin(1e-4f));
  // Rigid at its direction relative to the mouth: a quarter turn off the mouth's bone (M -> P).
  const evolab::SkeletonNode& perceptor = *camper.findNode(P);
  const float boneYaw = std::atan2(perceptor.worldX - mouth.worldX, perceptor.worldZ - mouth.worldZ);
  const float tipYaw = std::atan2(stick.uncappedWorldX - mouth.worldX, stick.uncappedWorldZ - mouth.worldZ);
  // M -> P points along the mouth's socket 5 in the kite (its bone direction; the torpedo's
  // pointed back, pi); the stick a quarter turn from forward.
  const float mpTurn = evolab::axonBoneLinkTurn(camper, *camper.findNeuralAxon(M, P), M);
  CHECK(std::abs(kin::normalizeAngle(tipYaw - (boneYaw - mpTurn) - 0.5f * kin::kPi)) <= 0.05f);

  // A foreign cell on the stick is pushed off it (bone-cell is solid between bodies).
  evolab::Organism foreign = evolab::makeActuatorOrganism(2, 0.0f, 0.0f, 1.0f, 100, 0);
  foreign.alive = true;
  const float midX = 0.5f * (mouth.worldX + stick.uncappedWorldX);
  const float midZ = 0.5f * (mouth.worldZ + stick.uncappedWorldZ);
  // Beside the stick, off the mouth's side, 0.2 from its core.
  const float nx = -(stick.uncappedWorldZ - mouth.worldZ) / 1.5f;
  const float nz = (stick.uncappedWorldX - mouth.worldX) / 1.5f;
  foreign.nodes.front().worldX = midX + nx * 0.2f + (stick.uncappedWorldX - mouth.worldX) * 0.3f;
  foreign.nodes.front().worldZ = midZ + nz * 0.2f + (stick.uncappedWorldZ - mouth.worldZ) * 0.3f;
  std::vector<evolab::Organism> population{camper, foreign};
  evolab::PopulationStericScratch scratch;
  evolab::capturePopulationStartPose(population, scratch);
  const evolab::PopulationStericReport report =
      evolab::resolvePopulationStericExclusion(population, world, kCell, kHeight, scratch);
  CHECK(report.contactPairs > 0);
  const evolab::NeuralAxon& tip = *population[0].findNeuralAxonById(openId);
  const evolab::SkeletonNode& m = *population[0].findNode(M);
  const evolab::SkeletonNode& cell = population[1].nodes.front();
  const float clearance = pointSegment(cell.worldX, cell.worldZ, m.worldX, m.worldZ,
                                       tip.uncappedWorldX, tip.uncappedWorldZ);
  std::cout << "[axon bones 4] reach=" << reach << " clearance=" << clearance << '\n';
  CHECK(clearance >= evolab::cellColliderRadius(kCell) + evolab::kBoneColliderRadius - 1e-3f);
}

TEST_CASE("axon bones 5: a dock needs contact with the open bone's tip, not its base",
          "[axon-bones][hgt][graft][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  // A donor with only its mouth alive: the mouth's open bones run M -> P (dead P on the tree
  // edge). The toucher is one live cell of another body, placed beside the M - P bone.
  evolab::Organism donor = restCamper(1, 0.0f, 0.0f, world);
  killCell(donor, P);
  killCell(donor, C);
  killCell(donor, A);
  const evolab::SkeletonNode& mouth = *donor.findNode(M);
  const evolab::SkeletonNode& dead = *donor.findNode(P);
  const float len = dist(mouth, dead);
  const float ux = (dead.worldX - mouth.worldX) / len;
  const float uz = (dead.worldZ - mouth.worldZ) / len;
  // A side offset touching the bone's surface (core distance 0.6 + 0.06 - 0.02).
  const float side = evolab::cellColliderRadius(kCell) + evolab::kBoneColliderRadius - 0.02f;

  const auto tryAt = [&](float s, std::uint64_t seed, evolab::HgtDockPassReport& report) {
    evolab::Organism toucher = evolab::makeActuatorOrganism(2, 0.0f, 0.0f, 1.0f, 50000, 0);
    toucher.alive = true;
    toucher.nodes.front().worldX = mouth.worldX + ux * len * s - uz * side;
    toucher.nodes.front().worldZ = mouth.worldZ + uz * len * s + ux * side;
    std::vector<evolab::Organism> population{donor, toucher};
    engine::core::random::WorldRandom random(seed);
    random.beginTick(1);
    evolab::HgtDockPassOptions options;
    options.dockRateOverride = 1.0f;
    evolab::EnergonField field(seed);
    report =
        evolab::tickHgtDockPass(population, field, kCell, evolab::kEntropyRate, random, options);
    return population;
  };

  evolab::HgtDockPassReport base;
  const std::vector<evolab::Organism> atBase = tryAt(0.25f, 3, base);
  CHECK(base.candidates == 0);
  CHECK(base.grafts == 0);
  CHECK(atBase[1].nodes.size() == 1);

  evolab::HgtDockPassReport middle;
  tryAt(0.5f, 3, middle);
  CHECK(middle.candidates == 0);  // the tip region is the last third

  evolab::HgtDockPassReport tipReport;
  const std::vector<evolab::Organism> atTip = tryAt(0.85f, 3, tipReport);
  CHECK(tipReport.candidates > 0);
  CHECK(tipReport.grafts == 1);
  CHECK(atTip[1].nodes.size() == 2);  // the mouth moved onto the toucher
}

TEST_CASE("axon bones 6: a graft through the tip: the stub's bone joins the grafted cell",
          "[axon-bones][hgt][graft][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  evolab::Organism donor = restCamper(1, 0.0f, 0.0f, world);
  killCell(donor, P);
  killCell(donor, C);
  killCell(donor, A);
  const evolab::SkeletonNode& mouth = *donor.findNode(M);
  const evolab::SkeletonNode& dead = *donor.findNode(P);
  evolab::Organism toucher = evolab::makeActuatorOrganism(2, 0.0f, 0.0f, 1.0f, 50000, 0);
  toucher.alive = true;
  // On the bone's axis just short of the dead cell: touching the tip region.
  toucher.nodes.front().worldX = mouth.worldX + (dead.worldX - mouth.worldX) * 0.9f;
  toucher.nodes.front().worldZ = mouth.worldZ + (dead.worldZ - mouth.worldZ) * 0.9f;
  std::vector<float> stubLengths;
  for (const evolab::NeuralAxon& axon : donor.neuralAxons) {
    if (evolab::axonIsDangling(axon) && evolab::axonLiveEndNodeId(donor, axon) == M) {
      stubLengths.push_back(axon.boneRestLength);
    }
  }
  REQUIRE(!stubLengths.empty());
  std::vector<evolab::Organism> population{donor, toucher};
  engine::core::random::WorldRandom random(8);
  random.beginTick(1);
  evolab::HgtDockPassOptions options;
  options.dockRateOverride = 1.0f;
  evolab::EnergonField field(8);
  const evolab::HgtDockPassReport report =
      evolab::tickHgtDockPass(population, field, kCell, evolab::kEntropyRate, random, options);
  REQUIRE(report.grafts == 1);
  const evolab::Organism& recipient = population[1];
  REQUIRE(recipient.nodes.size() == 2);
  const evolab::SkeletonNode& grafted = recipient.nodes.back();
  CHECK(grafted.neuron == NeuronType::Mouth);
  REQUIRE(recipient.neuralAxons.size() == 1);
  const evolab::NeuralAxon& join = recipient.neuralAxons.front();
  CHECK_FALSE(evolab::axonIsDangling(join));
  // The join is a bone: its own rest length (one of the stub's), passive, the recipient's one edge.
  CHECK(std::find(stubLengths.begin(), stubLengths.end(), join.boneRestLength) != stubLengths.end());
  CHECK_FALSE(join.boneMuscle);
  REQUIRE(recipient.skeletonLinks().size() == 1);
  const evolab::SkeletonLink& bone = recipient.skeletonLinks().front();
  CHECK(bone.restLength == join.boneRestLength);
  CHECK(((bone.parentNodeId == grafted.id) != (bone.childNodeId == grafted.id)));
  CHECK(evolab::stem::ledgerImbalancedNodes(recipient) == 0);
  // The donor lost its last live cell: dead by the ordinary rule.
  CHECK_FALSE(population[0].alive);
}

TEST_CASE("axon bones 7: the cord is an axon with its bone, and it drags the bud",
          "[axon-bones][budding][kinematics][part][gate1]") {
  Tank tank;
  const std::uint32_t id = tank.seedAt(tank.siteX, tank.siteZ, 42);
  evolab::Organism& parent = *tank.population.findById(id);
  evolab::Rng rng = evolab::chaosSpawnRng(7, 99);
  // The copy's structural dial 0 (jitter at the world's): since D180 (2026-12-04) the program
  // mutates at the structural dial and most changed programs do not build the kite; this test is
  // about the cord and the bud it drags, not the program.
  evolab::ParthenogenesisPassOptions jitterOnly;
  jitterOnly.copyRates =
      evolab::GenomeCopyRates{evolab::chaosJitterRate(evolab::kEntropyRate), 0.0f};
  REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, 1, evolab::kEntropyRate, rng,
                              jitterOnly));
  const evolab::BudState& bud = parent.buds.front();
  const evolab::NeuralAxon* cord = parent.findNeuralAxonById(bud.cordAxonId);
  REQUIRE(cord != nullptr);
  CHECK(cord->cord);
  CHECK(cord->boneRestLength == bud.genome.fruiting.cord.restLength);
  // The gen-0 cord's socket: since 2026-11-27 a socket counts only where the placenta has room
  // (GrowthPlacement.hpp), and only a bud site builds one (D71): the computer's bud site,
  // perpendicular to the body axis (east). Since D98 it is read in the computer's own count.
  CHECK(evolab::boneEndSocket(parent, *cord, cord->srcNodeId) ==
        evolab::testsupport::budSiteSocket(parent, cord->srcNodeId));
  CHECK_FALSE(cord->boneMuscle);
  const std::uint32_t hubId = bud.hubNodeId;
  const std::uint32_t placentaId = bud.placentaNodeId;
  const evolab::SkeletonLink* cordBone = edge(parent, hubId, placentaId);
  REQUIRE(cordBone != nullptr);
  CHECK(cordBone->restLength == cord->boneRestLength);
  CHECK_FALSE(cordBone->muscleBundle);
  const float cordLength = cordBone->restLength;  // the edge list is rebuilt as cells are added
  // Two build steps: the bud's cells hang on the placenta by their own axons' bones.
  evolab::SkeletonNode* placenta = parent.findNode(placentaId);
  placenta->store.assign(evolab::kParthenogenesisChildEndowmentBytes +
      evolab::testsupport::provisionForBuild(parent),
      evolab::kNeuronConfidenceNeutral);
  placenta->ledgerBirthIn += placenta->store.size();
  REQUIRE(evolab::testsupport::growNextBudCell(parent, 0, evolab::kEntropyRate, rng));
  REQUIRE(evolab::testsupport::growNextBudCell(parent, 0, evolab::kEntropyRate, rng));
  std::vector<std::uint32_t> budCells{placentaId};
  for (std::uint32_t cell : parent.buds.front().builtNodeIds) {
    if (cell != 0) {
      budCells.push_back(cell);
    }
  }
  REQUIRE(budCells.size() == 3);
  parent.updateKinematics(tank.world, kCell, kHeight);
  for (std::uint32_t cell : budCells) {
    CHECK(parent.kinematicsSkeletonScratch_.hasJoint(cell));
  }
  // Drive the parent along its spine; the bud follows through the cord bone.
  const float hubStartX = parent.findNode(hubId)->worldX;
  const float hubStartZ = parent.findNode(hubId)->worldZ;
  float worstCord = 0.0f;
  for (int t = 0; t < 200; ++t) {
    const evolab::SkeletonNode* mouth = parent.findNode(parent.rootNodeId);
    const evolab::SkeletonNode* actuator = parent.findNode(A);
    const float sx = mouth->worldX - actuator->worldX;
    const float sz = mouth->worldZ - actuator->worldZ;
    const float l = std::hypot(sx, sz);
    parent.pendingImpulseNodeId = A;
    parent.pendingImpulseX = sx / l * 0.05f;
    parent.pendingImpulseZ = sz / l * 0.05f;
    parent.updateKinematics(tank.world, kCell, kHeight);
    worstCord = std::max(worstCord, std::abs(dist(*parent.findNode(hubId), *parent.findNode(placentaId)) -
                                             cordLength));
  }
  const evolab::SkeletonNode& hub = *parent.findNode(hubId);
  const float travelled = std::hypot(hub.worldX - hubStartX, hub.worldZ - hubStartZ);
  std::cout << "[axon bones 7] travelled=" << travelled << " worstCord=" << worstCord << '\n';
  CHECK(travelled > 3.0f * kCell);
  CHECK(worstCord < 0.05f);
  for (std::uint32_t cell : budCells) {
    CHECK(dist(hub, *parent.findNode(cell)) < 4.0f * kCell);  // dragged along, not left behind
  }
}

TEST_CASE("axon bones 8: a bone of one body cannot pass through another body's cell in a tick",
          "[axon-bones][collision][steric][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  // Body a: two cells 4 apart on one bone (the gap between them is wide open to cells alone).
  evolab::Organism a;
  a.id = 1;
  a.alive = true;
  for (std::uint32_t k = 1; k <= 2; ++k) {
    evolab::SkeletonNode node;
    node.id = k;
    node.neuron = NeuronType::Mouth;
    node.worldX = k == 1 ? -2.0f : 2.0f;
    node.worldZ = 0.0f;
    a.nodes.push_back(node);
  }
  evolab::NeuralAxon bone = evolab::makeDevelopmentalAxon(1, 2);
  bone.boneRestLength = 4.0f;
  bone.boneAngle = evolab::axonBoneFromLinkTurn(a, bone, 0.5f * kin::kPi);  // east (D98)
  a.addNeuralAxon(bone);
  a.rootNodeId = 1;
  REQUIRE(a.skeletonLinks().size() == 1);
  // Body b: one cell crossing the bone's middle in one tick, from z = +1.5 to z = -1.5.
  evolab::Organism b = evolab::makeActuatorOrganism(2, 0.0f, 1.5f, 1.0f, 100, 0);
  b.alive = true;
  std::vector<evolab::Organism> population{a, b};
  evolab::PopulationStericScratch scratch;
  evolab::capturePopulationStartPose(population, scratch);
  population[1].nodes.front().worldZ = -1.5f;
  const evolab::PopulationStericReport report =
      evolab::resolvePopulationStericExclusion(population, world, kCell, kHeight, scratch);
  const evolab::SkeletonNode& cell = population[1].nodes.front();
  const float minSide = evolab::cellColliderRadius(kCell) + evolab::kBoneColliderRadius;
  std::cout << "[axon bones 8] crossings=" << report.crossings << " substeps=" << report.substeps
            << " cellZ=" << cell.worldZ << " boneZ=" << population[0].nodes[0].worldZ << '\n';
  CHECK(report.crossings > 0);
  // Stopped on the side it came from (relative to the bone, which the shove moves too).
  CHECK(cell.worldZ - population[0].nodes[0].worldZ >= minSide - 1e-3f);

  // Without the bone (no axon) the cell passes the gap freely: the bone is what stops it.
  population = {a, b};
  population[0].neuralAxons.clear();
  evolab::capturePopulationStartPose(population, scratch);
  population[1].nodes.front().worldZ = -1.5f;
  evolab::resolvePopulationStericExclusion(population, world, kCell, kHeight, scratch);
  CHECK(population[1].nodes.front().worldZ == -1.5f);
}

TEST_CASE("axon bones 9: the world-edge clamp moves every cell once", "[axon-bones][kinematics][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  const float half = static_cast<float>(world.heightmap().resolution - 1) * kCell * 0.5f;
  evolab::Organism camper = restCamper(1, 0.0f, 0.0f, world);
  REQUIRE(camper.usesArticulatedLocomotion());
  // Put the body past the east edge, the root (mouth) beyond it.
  const float push = half + 2.0f;
  for (evolab::SkeletonNode& node : camper.nodes) {
    node.worldX += push;
  }
  std::vector<std::pair<float, float>> before;
  for (const evolab::SkeletonNode& node : camper.nodes) {
    before.emplace_back(node.worldX, node.worldZ);
  }
  const float rootBefore = camper.findNode(camper.rootNodeId)->worldX;
  camper.finalizeKinematicsBoundary(world, kCell, kHeight, half);
  const float rootAfter = camper.findNode(camper.rootNodeId)->worldX;
  const float delta = rootAfter - rootBefore;
  CHECK(delta < 0.0f);
  CHECK(rootAfter <= half);
  // Every cell, the root included, moved by the same delta once: the shape is unchanged.
  for (std::size_t i = 0; i < camper.nodes.size(); ++i) {
    INFO("node " << camper.nodes[i].id);
    CHECK(camper.nodes[i].worldX - before[i].first == Catch::Approx(delta).margin(1e-4f));
    CHECK(camper.nodes[i].worldZ == before[i].second);
  }
  for (const evolab::SkeletonLink& link : camper.skeletonLinks()) {
    CHECK(dist(*camper.findNode(link.parentNodeId), *camper.findNode(link.childNodeId)) ==
          Catch::Approx(link.restLength).margin(1e-4f));
  }
}
