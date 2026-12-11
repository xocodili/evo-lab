// The gen-0 kite (2026-11-27 (i), Paul: D79, D80, D81, D85).
//
//   - D79: four cells in a diamond, M forward (north), P west, C east, A south. Every pair is
//     wired and every bone is held: the four sides at the nominal bone length (1.26) and the two
//     diagonals M-A and P-C at side x sqrt 2 (1.78). The computer's bud site on its socket 2, the
//     actuator's flagellum on its socket 4.
//   - D81: one axon each way per pair: 12 axons, each a bone.
//   - D80: bones of one body pass over each other (a layered sheet): the two diagonals cross at
//     the centre. They still collide with cells and with other bodies.
//   - D85: build order M, A, P, C (the bud-bearing computer last).
//   - D59 (factory path): the body is built from its genome (gen0KiteGenome).

#include "support/BudProgram.hpp"
#include "harness/FeedbagHarness.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/Energon.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemBinding.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/WorldConstants.hpp"
#include "support/GenomeDerived.hpp"

#include "engine/core/collision/NarrowPhase.hpp"
#include "engine/core/kinematics/BodyCollision.hpp"
#include "engine/core/kinematics/Math.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <span>
#include <vector>

namespace {

namespace col = engine::core::collision;
namespace kin = engine::core::kinematics;
using evolab::SocketType;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr std::uint32_t M = evolab::kCampMouthId;
constexpr std::uint32_t A = evolab::kCampActuatorId;
constexpr std::uint32_t P = evolab::kCampPerceptorId;
constexpr std::uint32_t C = evolab::kCampComputerId;
constexpr SocketType J = SocketType::Junction;
constexpr SocketType V = SocketType::Vent;
constexpr SocketType B = SocketType::BudSite;
constexpr SocketType F = SocketType::Flagellum;

// cell -> {neighbour -> socket}, Paul's socket map, counted in the body frame (socket k at k x 45
// degrees from the body's forward: the count it was drawn in).
const std::map<std::uint32_t, std::map<std::uint32_t, int>> kBodyFrameSockets = {
    {M, {{C, 3}, {A, 4}, {P, 5}}},
    {A, {{M, 0}, {C, 1}, {P, 7}}},
    {P, {{M, 1}, {C, 2}, {A, 3}}},
    {C, {{A, 5}, {P, 6}, {M, 7}}}};
const std::map<std::uint32_t, evolab::SocketTypes> kBodyFrameTypes = {
    {M, {V, V, V, J, J, J, V, V}},
    {A, {J, J, V, V, F, V, V, J}},
    {P, {V, J, J, J, V, V, V, V}},
    {C, {V, V, B, V, V, J, J, J}}};
// The same map in each cell's own count (D98, 2026-11-28), derived, not pinned: socket 0 toward
// the cell it grows from (M: its forward, where its placenta would be, body-frame socket 0; A, P
// and C: M), counted clockwise (right-handed). Clockwise runs right (Paul, 2026-11-28): north ->
// east, the same way the body frame counts, so a right-handed cell's socket k is the body frame's
// socket (k + its socket 0's body-frame socket). For the kite: M: C 3, A 4, P 5; A: M 0, C 1,
// flagellum 4, P 7; P: M 0, C 1, A 2; C: M 0, bud site 3, A 6, P 7 (the mirror of the table the
// mirrored reading of clockwise gave until 2026-11-28).
int bodyFrameSocketZero(std::uint32_t cell) {
  return cell == M ? 0 : kBodyFrameSockets.at(cell).at(M);
}
int localSocketOf(std::uint32_t cell, int bodyFrameSocket) {
  // The body frame counts by positive turns; a right-handed cell counts by countSign(Right).
  const int sign = evolab::countSign(evolab::Handedness::Right) > 0.0f ? 1 : -1;
  return ((sign * (bodyFrameSocket - bodyFrameSocketZero(cell))) % 8 + 8) % 8;
}
std::map<std::uint32_t, std::map<std::uint32_t, int>> deriveLocalSockets() {
  std::map<std::uint32_t, std::map<std::uint32_t, int>> out;
  for (const auto& [cell, neighbours] : kBodyFrameSockets) {
    for (const auto& [nb, socket] : neighbours) {
      out[cell][nb] = localSocketOf(cell, socket);
    }
  }
  return out;
}
std::map<std::uint32_t, evolab::SocketTypes> deriveLocalTypes() {
  std::map<std::uint32_t, evolab::SocketTypes> out;
  for (const auto& [cell, types] : kBodyFrameTypes) {
    out[cell] = evolab::allVents(types.size());
    for (int k = 0; k < 8; ++k) {
      out[cell][static_cast<std::size_t>(localSocketOf(cell, k))] = types[static_cast<std::size_t>(k)];
    }
  }
  return out;
}
const std::map<std::uint32_t, std::map<std::uint32_t, int>> kSockets = deriveLocalSockets();
const std::map<std::uint32_t, evolab::SocketTypes> kTypes = deriveLocalTypes();

bool isDiagonal(std::uint32_t a, std::uint32_t b) {
  return (std::min(a, b) == std::min(M, A) && std::max(a, b) == std::max(M, A)) ||
         (std::min(a, b) == std::min(P, C) && std::max(a, b) == std::max(P, C));
}

float side() { return evolab::nominalBoneLength(kCell); }
float diagonal() { return side() * std::sqrt(2.0f); }

float dist(const evolab::SkeletonNode& a, const evolab::SkeletonNode& b) {
  return std::hypot(b.worldX - a.worldX, b.worldZ - a.worldZ);
}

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

// The clean room: one fed camper in still water, no sunfall, at a wet spot near the centre.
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

// Every pair of the kite at its rest length (held), within the contact tolerance; the rest
// lengths within one gen-0 jitter of the nominal side and diagonal. Returns the worst error.
float requireDiamond(const evolab::Organism& o) {
  const float bound = evolab::chaosJitterRate(evolab::kEntropyRate) * 1.01f;
  REQUIRE(o.bonePairs().size() == 6);
  float worst = 0.0f;
  for (const evolab::SkeletonLink& pair : o.bonePairs()) {
    INFO("pair " << pair.parentNodeId << "-" << pair.childNodeId);
    const float nominal = isDiagonal(pair.parentNodeId, pair.childNodeId) ? diagonal() : side();
    CHECK(std::fabs(pair.restLength - nominal) <= nominal * bound);
    const evolab::SkeletonNode* a = o.findNode(pair.parentNodeId);
    const evolab::SkeletonNode* b = o.findNode(pair.childNodeId);
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    const float error = std::fabs(dist(*a, *b) - pair.restLength);
    CHECK(error <= evolab::kContactTouchTolerance);
    worst = std::max(worst, error);
  }
  return worst;
}

}  // namespace

TEST_CASE("kite 1: the gen-0 genome and body: four cells, 12 axons, Paul's socket map and types",
          "[kite][genome][socket-types][part][gate1]") {
  const evolab::Genome genome = evolab::gen0KiteGenome();
  REQUIRE(genome.morphology.loci.size() == 4);
  CHECK(genome.morphology.loci[0].nodeId == M);
  CHECK(genome.morphology.loci[0].type == evolab::NeuronType::Mouth);
  CHECK(genome.morphology.loci[1].nodeId == A);
  CHECK(genome.morphology.loci[1].type == evolab::NeuronType::Actuator);
  CHECK(genome.morphology.loci[2].nodeId == P);
  CHECK(genome.morphology.loci[2].type == evolab::NeuronType::Perceptor);
  CHECK(genome.morphology.loci[3].nodeId == C);
  CHECK(genome.morphology.loci[3].type == evolab::NeuronType::Computer);
  CHECK(kBodyFrameTypes.at(C)[evolab::kComputerBudSiteSocketSeed] == B);
  // The two maps are one: each cell's socket points where the body-frame socket of the same
  // neighbour or type points (the genome's frames, D98).
  {
    const evolab::Genome g = evolab::gen0KiteGenome();
    const evolab::GenomeFrames frames = evolab::genomeFrames(g);
    for (const auto& [cell, neighbours] : kSockets) {
      const evolab::SocketFrame f = evolab::locusSocketFrame(g, frames, cell);
      CHECK(f.hand == evolab::Handedness::Right);
      for (const auto& [nb, socket] : neighbours) {
        CHECK(std::fabs(kin::normalizeAngle(
                  evolab::socketLinkTurn(f, static_cast<std::uint8_t>(socket)) -
                  evolab::hubSocketAngleRad(
                      0.0f, static_cast<std::uint8_t>(kBodyFrameSockets.at(cell).at(nb))))) <=
              1.0e-5f);
      }
      for (std::uint8_t k = 0; k < 8; ++k) {
        const std::uint8_t body = evolab::nearestFreeSocket(
            evolab::linkToLocalTurn(
                evolab::SocketFrame{0.0f, evolab::testsupport::bodyFrameCountHand()},
                                    evolab::socketLinkTurn(f, k)), evolab::kRegisterSocketCount,
            nullptr);
        CHECK(kTypes.at(cell)[k] == kBodyFrameTypes.at(cell)[body]);
      }
    }
  }

  // The genome as authored: one axon each way per pair (D81), each a bone along its source
  // socket, the sides nominal and muscles, the diagonals x sqrt 2 and passive.
  REQUIRE(genome.axons.size() == 12);
  std::map<std::pair<std::uint32_t, std::uint32_t>, int> perDirection;
  for (const evolab::AxonGenes& a : genome.axons) {
    INFO(a.srcLocusId << "->" << a.dstLocusId);
    ++perDirection[{a.srcLocusId, a.dstLocusId}];
    CHECK(static_cast<int>(a.srcSocket) == kSockets.at(a.srcLocusId).at(a.dstLocusId));
    CHECK(static_cast<int>(a.dstSocket) == kSockets.at(a.dstLocusId).at(a.srcLocusId));
    // Its bone along its source socket, in the source cell's own frame (D98).
    CHECK(std::fabs(kin::normalizeAngle(evolab::testsupport::geneBoneTurn(genome, a) -
                                        evolab::socketLocalTurn(a.srcSocket, evolab::kRegisterSocketCount))) <=
          1.0e-5f);
    const bool diag = isDiagonal(a.srcLocusId, a.dstLocusId);
    CHECK(a.boneRestLength == Catch::Approx(diag ? diagonal() : side()).margin(1.0e-6f));
    CHECK(a.boneMuscle);  // every bone a muscle, diagonals included (D90)
  }
  CHECK(perDirection.size() == 12);
  for (const auto& [edge, count] : perDirection) {
    CHECK(count == 1);
  }
  for (const evolab::LocusGenes& l : genome.loci) {
    CHECK(l.socketTypes == kTypes.at(l.locusId));
  }
  // Build order (D85).
  CHECK(genome.fruiting.buildOrder == std::vector<std::uint32_t>{M, A, P, C});

  // The spawned body (factory, spawn jitter, spawn pose), read off and against the map.
  Room room;
  const evolab::Organism& camper = *room.camper();
  REQUIRE(camper.nodes.size() == 4);
  REQUIRE(camper.neuralAxons.size() == 12);
  CHECK(evolab::organismHasCampTopology(camper));
  CHECK(camper.rootNodeId == M);
  CHECK(camper.computerNodeId == C);
  for (const evolab::NeuralAxon& a : camper.neuralAxons) {
    INFO(a.srcNodeId << "->" << a.dstNodeId);
    CHECK(static_cast<int>(a.srcSocket) == kSockets.at(a.srcNodeId).at(a.dstNodeId));
    CHECK(static_cast<int>(a.dstSocket) == kSockets.at(a.dstNodeId).at(a.srcNodeId));
    CHECK(a.boneMuscle);  // every bone a muscle (D90)
  }
  for (const evolab::SkeletonNode& n : camper.nodes) {
    INFO("cell " << n.id);
    CHECK(n.socketTypes == kTypes.at(n.id));
  }
  // Seeds: the actuator's flagellum and its two waste vents driven at the gen-0 seed (D74, D107,
  // 2026-11-29: the flagellum's drive was 0 while it had no physics; jittered), every other vent
  // sealed, the computer's hungry template on its three wired sockets, its bud site undriven.
  const evolab::SkeletonNode& actuator = *camper.findNode(A);
  int emitting = 0;
  for (std::size_t s = 0; s < actuator.socketTypes.size(); ++s) {
    const std::uint8_t seed =
        evolab::testsupport::gen0EmissionSeedDrive(A, static_cast<std::uint8_t>(s));
    if (seed > 0) {
      ++emitting;
      CHECK((actuator.socketTypes[s] == evolab::SocketType::Vent ||
             actuator.socketTypes[s] == evolab::SocketType::Flagellum));
      // A valve is a level (D116): the authored seed is level 4 (0.066 rounded once).
      CHECK(seed == 4);
    }
    for (const evolab::RegisterTemplate& t : actuator.energyRegister.templates) {
      if (seed > 0) {
        // The spawn jitter is the copy's (D116; fx 2026-11-30: one level at the dial, was
        // x 1 +- 3% rounded, which could not move level 4).
        CHECK(std::abs(static_cast<int>(t.drive[s]) - static_cast<int>(seed)) <= 1);
      } else if (actuator.socketTypes[s] != evolab::SocketType::Junction) {
        CHECK(t.drive[s] <= 1);  // sealed, or opened one level by a rare event
      }
    }
  }
  CHECK(emitting == 3);  // the flagellum and the two vents beside it
  for (const evolab::RegisterTemplate& t : camper.findNode(C)->energyRegister.templates) {
    CHECK(t.drive[evolab::testsupport::budSiteSocket(camper, C)] <= 1);  // D116 spawn jitter
  }
  // C's bud site in its own count (derived from the body-frame map: body socket 2, east).
  CHECK(static_cast<int>(evolab::testsupport::budSiteSocket(camper, C)) ==
        localSocketOf(C, evolab::kComputerBudSiteSocketSeed));
  // The genome read off the body has the same plan. (The spawn jitters the plan's rest lengths,
  // which can make P or C hang off A, so the read genome may count them from A: read in the
  // gen-0 genome's frames, D98.)
  const evolab::Genome read =
      evolab::testsupport::inSourceFrames(evolab::extractGenome(camper), genome);
  CHECK(read.fruiting.buildOrder == std::vector<std::uint32_t>{M, A, P, C});
  REQUIRE(read.axons.size() == 12);
  for (const evolab::LocusGenes& l : read.loci) {
    CHECK(l.socketTypes == kTypes.at(l.locusId));
  }
}

TEST_CASE("kite 2: the body is the diamond at spawn and stays it, every bone held",
          "[kite][kinematics][part][gate2]") {
  SECTION("exact (no spawn jitter): side 1.26, diagonal 1.78, the diamond's corners") {
    evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
    evolab::Organism o =
        evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 100000, 0, side(), 0.0f);
    o.alive = true;
    evolab::layoutNodesFromSkeletonLinks(o);
    const evolab::SkeletonNode& m = *o.findNode(M);
    const evolab::SkeletonNode& a = *o.findNode(A);
    const evolab::SkeletonNode& p = *o.findNode(P);
    const evolab::SkeletonNode& c = *o.findNode(C);
    const float half = side() / std::sqrt(2.0f);
    CHECK(a.worldX - m.worldX == Catch::Approx(0.0f).margin(1e-5f));
    CHECK(a.worldZ - m.worldZ == Catch::Approx(-diagonal()).margin(1e-5f));
    CHECK(p.worldX - m.worldX == Catch::Approx(-half).margin(1e-5f));
    CHECK(p.worldZ - m.worldZ == Catch::Approx(-half).margin(1e-5f));
    CHECK(c.worldX - m.worldX == Catch::Approx(half).margin(1e-5f));
    CHECK(c.worldZ - m.worldZ == Catch::Approx(-half).margin(1e-5f));
    CHECK(dist(m, p) == Catch::Approx(1.26f).margin(1e-5f));
    CHECK(dist(p, a) == Catch::Approx(1.26f).margin(1e-5f));
    CHECK(dist(m, a) == Catch::Approx(1.26f * std::sqrt(2.0f)).margin(1e-5f));
    CHECK(dist(p, c) == Catch::Approx(1.26f * std::sqrt(2.0f)).margin(1e-5f));
    // Cells a diameter or more apart.
    for (const evolab::SkeletonNode& x : o.nodes) {
      for (const evolab::SkeletonNode& y : o.nodes) {
        if (x.id < y.id) {
          CHECK(dist(x, y) >= kCell);
        }
      }
    }
  }

  SECTION("spawned and fed in the clean room for 3,000 ticks, contraction held: still the "
          "diamond every tick") {
    // Fed, the kite's fibres carry energy and its bones contract (D77, 2026-11-28): the shape
    // changes by design (tests/unit/test_contraction.cpp). Here the recorded flows are cleared
    // each tick, so the passive frame is what is held.
    Room room;
    room.holdContraction = true;
    requireDiamond(*room.camper());
    float worst = 0.0f;
    float startX = room.camper()->rootWorldX();
    float startZ = room.camper()->rootWorldZ();
    float travelled = 0.0f;
    for (int t = 0; t < 3000; ++t) {
      room.step();
      const evolab::Organism* o = room.camper();
      REQUIRE(o != nullptr);
      if (t % 100 == 99) {
        worst = std::max(worst, requireDiamond(*o));
      }
      travelled = std::max(travelled, std::hypot(o->rootWorldX() - startX, o->rootWorldZ() - startZ));
    }
    std::cout << "[kite 2] worstPairError=" << worst << " travelled=" << travelled << '\n';
    CHECK(travelled > kCell);  // the body moves
  }
}

TEST_CASE("kite 3: bones of one body never touch each other; they still collide with cells",
          "[kite][collision][steric][part][gate1]") {
  Room room;
  for (int t = 0; t < 50; ++t) {
    room.step();
  }
  evolab::Organism& o = *room.camper();
  o.updateKinematics(room.world, kCell, kHeight);
  REQUIRE(o.kinematicsSkeletonScratchValid_);
  const kin::KinematicSkeleton& skeleton = o.kinematicsSkeletonScratch_;
  std::vector<kin::LoopBone> loops;
  for (const evolab::SkeletonLink& link : o.bonePairs()) {
    if (!link.inTree) {
      loops.push_back({link.parentNodeId, link.childNodeId, link.restLength});
    }
  }
  REQUIRE(loops.size() == 3);  // the fourth side and both diagonals
  kin::BodyCollisionParams params;
  params.cellRadius = evolab::cellColliderRadius(kCell);
  params.pairFilter = &evolab::organismCollisionFilter();
  params.boneRadius = evolab::kBoneColliderRadius;
  params.boneLayer = static_cast<std::uint8_t>(evolab::ColliderClass::Bone);
  params.loopBones = loops;
  params.detection = col::Detection::Discrete;
  kin::BodyCollisionScratch scratch;
  const kin::NodeSpanIndex<evolab::SkeletonNode> index(std::span(o.nodes));
  kin::prepareBodyCollision(skeleton, std::span(o.nodes), index, params, scratch);
  // 4 cells, 6 bones (3 tree edges, 3 loop bones).
  REQUIRE(scratch.colliders.size() == 10);
  const auto isBone = [&](std::uint32_t i) {
    return scratch.colliders[i].layer == static_cast<std::uint8_t>(evolab::ColliderClass::Bone);
  };
  int boneBonePairs = 0;
  int boneCellPairs = 0;
  int cellCellPairs = 0;
  for (const auto& [i, k] : scratch.pairs) {
    if (isBone(i) && isBone(k)) {
      ++boneBonePairs;
    } else if (isBone(i) || isBone(k)) {
      ++boneCellPairs;
    } else {
      ++cellCellPairs;
    }
  }
  // Every bone against the two cells that are not its ends; every pair of cells; no two bones.
  CHECK(boneBonePairs == 0);
  CHECK(boneCellPairs == 12);
  CHECK(cellCellPairs == 6);
  // The two diagonals do cross: the rule, not the distance, keeps them apart.
  int crossingBones = 0;
  for (std::uint32_t i = 0; i < scratch.colliders.size(); ++i) {
    for (std::uint32_t k = i + 1; k < scratch.colliders.size(); ++k) {
      if (!isBone(i) || !isBone(k)) {
        continue;
      }
      const col::Collider& a = scratch.colliders[i];
      const col::Collider& b = scratch.colliders[k];
      const col::CoreSeparation sep = col::coreSeparation(a.kind, a.p0, a.p1, b.kind, b.p0, b.p1);
      const bool sharesCell =
          a.keyA == b.keyA || a.keyA == b.keyB || a.keyB == b.keyA || a.keyB == b.keyB;
      crossingBones += !sharesCell && sep.distance < a.radius + b.radius ? 1 : 0;
    }
  }
  CHECK(crossingBones == 1);  // M-A across P-C
  // At rest no responding pair overlaps: the body's own step has nothing to correct beyond float
  // rounding. (2026-12-11, D239: measured over ticks 1-200 of this room, a responding pair touches
  // by 1e-7 to 2e-6 on about half the ticks, before the vents' recoil as after it (97 and 93 of
  // 200); tick 50 was clean before and touches by 9.5e-7 with the recoil. So the check is the
  // overlap's depth against rounding, not the projection's pair count.)
  float deepest = 0.0f;
  for (const auto& [i, k] : scratch.pairs) {
    const col::Collider& a = scratch.colliders[i];
    const col::Collider& b = scratch.colliders[k];
    const col::CoreSeparation sep = col::coreSeparation(a.kind, a.p0, a.p1, b.kind, b.p0, b.p1);
    deepest = std::max(deepest, a.radius + b.radius - sep.distance);
  }
  CHECK(deepest < 1.0e-5f);

  // Still solid against cells: each bone responds to the two kite cells that are not its ends
  // (the 12 pairs above) and to every cell of another body. (No cell of another body can touch a
  // kite bone without also touching a kite cell: every point of every bone lies within a
  // diameter of a cell, so the cross-body case is checked on the rule.)
  for (std::uint32_t i = static_cast<std::uint32_t>(scratch.circleCount);
       i < scratch.colliders.size(); ++i) {
    col::Collider other = col::Collider::circle({}, {}, 0.6f, scratch.colliders[i].body + 1, M,
                                                static_cast<std::uint8_t>(evolab::ColliderClass::Cell));
    CHECK(evolab::collidersRespond(scratch.colliders[i], other));
    CHECK(evolab::CrossOrganismCollisionFilter{}(scratch.colliders[i], other));
  }
}

TEST_CASE("kite 4: build order M, A, P, C; the plan places A off M by the diagonal, P off M at "
          "M 5 and C off M at M 3",
          "[kite][budding][genome][part][gate1]") {
  const evolab::Genome genome = evolab::gen0KiteGenome();
  CHECK(genome.fruiting.buildOrder == std::vector<std::uint32_t>{M, A, P, C});
  CHECK(evolab::genomeLocus(genome, genome.fruiting.buildOrder.back())->type ==
        evolab::NeuronType::Computer);  // the bud-bearing cell is built last (D85)
  // The build step's attach rule, step by step.
  const evolab::StemAssemblyPlan plan = evolab::assemblyPlanFromGenome(genome);
  REQUIRE(plan.chains.size() == 3);
  const struct {
    std::uint32_t child;
    std::uint8_t socket;
    float length;
  } steps[] = {{A, 4, diagonal()}, {P, 5, side()}, {C, 3, side()}};
  for (std::size_t i = 0; i < 3; ++i) {
    INFO("step " << i + 1);
    CHECK(plan.chains[i].parentNodeId == M);
    CHECK(plan.chains[i].childNodeId == steps[i].child);
    CHECK(std::fabs(kin::normalizeAngle(plan.chains[i].segmentAngleOffset -
                                        evolab::hubSocketAngleRad(0.0f, steps[i].socket))) <=
          1.0e-6f);
    CHECK(plan.chains[i].restLength == Catch::Approx(steps[i].length).margin(1e-6f));
  }

  // In gestation (exact copy, forced start at the computer's bud site, the placenta given every
  // step's store): the cells are built in that order, all four since the child grows back from
  // its mouth (D88, 2026-11-27 (j); before, the planned P lay 0.96 from the placenta and the
  // factory stopped after A). Printed: where the factory stops, if it does.
  Room room;
  evolab::Organism mother = *room.camper();
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(mother, C, kCell, 0, evolab::kEntropyRate, rng, options));
  const evolab::BudState& bud = mother.buds.front();
  CHECK(bud.genome.fruiting.buildOrder == std::vector<std::uint32_t>{M, A, P, C});
  std::vector<evolab::NeuronType> built;
  bool blocked = false;
  for (int k = 0; k < 4 && !evolab::budPlanComplete(mother.buds.front()); ++k) {
    mother.findNode(mother.buds.front().placentaNodeId)
        ->store.assign(2000000, evolab::kNeuronConfidenceNeutral);
    if (!evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, rng, &blocked)) {
      break;
    }
    built.push_back(mother.nodes.back().neuron);
  }
  const evolab::NeuronType order[] = {evolab::NeuronType::Mouth, evolab::NeuronType::Actuator,
                                      evolab::NeuronType::Perceptor, evolab::NeuronType::Computer};
  REQUIRE(built.size() >= 2);
  CHECK(built.size() == 4);
  CHECK_FALSE(blocked);
  for (std::size_t i = 0; i < built.size(); ++i) {
    CHECK(built[i] == order[i]);
  }
  float placentaToPlannedP = 0.0f;
  if (!evolab::budPlanComplete(mother.buds.front())) {
    const evolab::SkeletonNode& placenta = *mother.findNode(mother.buds.front().placentaNodeId);
    const evolab::SkeletonNode& childM = *mother.findNode(mother.buds.front().builtNodeIds[0]);
    const float turn = evolab::hubSocketAngleRad(0.0f, 5);
    const float dir = evolab::frameTurnToWorldDirection(mother, childM.id, turn);
    placentaToPlannedP = std::hypot(childM.worldX + std::sin(dir) * side() - placenta.worldX,
                                    childM.worldZ + std::cos(dir) * side() - placenta.worldZ);
  }
  std::cout << "[kite 4] gestation: cells built " << built.size() << " of 4, blocked "
            << (blocked ? 1 : 0) << ", planned P to placenta " << placentaToPlannedP << '\n';
}

TEST_CASE("kite 5: the child grows back from its mouth (D88) and the placenta feeds only its "
          "mouth (D89); a born child is the kite",
          "[kite][budding][fruiting][growth][part][.aspire]") {
  // Exact copy, forced start at the computer's bud site (socket 2, east), the placenta given every
  // step's store: the plan as the genome writes it, at rest.
  Room room;
  evolab::Organism mother = *room.camper();
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(mother, C, kCell, 0, evolab::kEntropyRate, rng, options));
  const std::uint32_t placentaId = mother.buds.front().placentaNodeId;
  const evolab::NeuralAxon* cord = mother.findNeuralAxonById(mother.buds.front().cordAxonId);
  REQUIRE(cord != nullptr);
  // The bud site and the placenta's plan, read off the genes (gen-0: socket 2; feed socket 2,
  // junctions 2 and 6, the hungry drive on 2; were literals). kite 1 pins the gen-0 values.
  const std::uint8_t site = evolab::testsupport::budSiteSocket(*room.camper(), C);
  const evolab::PlacentaSockets plan = evolab::testsupport::plannedPlacenta(*room.camper());
  CHECK(cord->srcSocket == site);
  // The placenta's plan sockets (D89): its cord's end and one feed socket, along the cord.
  CHECK(mother.buds.front().placentaFeedSocket == plan.feed);
  {
    const evolab::SkeletonNode& placenta = *mother.findNode(placentaId);
    CHECK(placenta.socketTypes == evolab::testsupport::plannedPlacentaTypes(plan));
    CHECK(placenta.energyRegister.templates.at(0).drive ==
          evolab::testsupport::plannedPlacentaFeedDrive(plan));
  }

  const auto feedStore = [&] {
    mother.findNode(mother.buds.front().placentaNodeId)
        ->store.assign(2000000, evolab::kNeuronConfidenceNeutral);
  };
  // Step 1: M, one nominal bone out from the placenta along the cord, on the placenta's one feed
  // axon, seated in M's socket 0 (its mouth direction), which points at the placenta.
  feedStore();
  REQUIRE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, rng));
  const std::uint32_t childM = mother.buds.front().builtNodeIds[0];
  {
    const evolab::SkeletonNode& m = *mother.findNode(childM);
    const evolab::SkeletonNode& placenta = *mother.findNode(placentaId);
    CHECK(m.neuron == evolab::NeuronType::Mouth);
    CHECK(dist(m, placenta) == Catch::Approx(side()).margin(1.0e-4f));
    const evolab::NeuralAxon* feed = mother.findNeuralAxon(placentaId, childM);
    REQUIRE(feed != nullptr);
    CHECK(feed->srcSocket == plan.feed);
    CHECK(feed->dstSocket == 0);
    CHECK(mother.findNeuralAxon(childM, placentaId) == nullptr);  // no return axon (D89)
    const float socket0 = evolab::frameTurnToWorldDirection(
        mother, childM, evolab::hubSocketAngleRad(m.socketFrameTurn, 0));
    const float toPlacenta =
        std::atan2(placenta.worldX - m.worldX, placenta.worldZ - m.worldZ);
    CHECK(std::fabs(kin::normalizeAngle(socket0 - toPlacenta)) <= 1.0e-4f);
  }
  while (!evolab::budPlanComplete(mother.buds.front())) {
    feedStore();
    REQUIRE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, rng));
  }
  REQUIRE(evolab::testsupport::buildBudToLaunch(mother, 0, evolab::kEntropyRate, rng));  // D177: wired by its program
  const evolab::BudState& bud = mother.buds.front();
  std::map<std::uint32_t, const evolab::SkeletonNode*> child;  // locus -> bud cell
  for (std::size_t i = 0; i < bud.builtNodeIds.size(); ++i) {
    child[bud.genome.morphology.loci[i].nodeId] = mother.findNode(bud.builtNodeIds[i]);
    REQUIRE(child[bud.genome.morphology.loci[i].nodeId] != nullptr);
  }
  const evolab::SkeletonNode& placenta = *mother.findNode(placentaId);
  const evolab::SkeletonNode& hub = *mother.findNode(C);
  // The child's frame: north from its M to the placenta, east a quarter turn clockwise of it.
  const float nx = (placenta.worldX - child[M]->worldX) / dist(*child[M], placenta);
  const float nz = (placenta.worldZ - child[M]->worldZ) / dist(*child[M], placenta);
  const float ex = nz;  // north rotated by +pi/2 (x = sin, z = cos)
  const float ez = -nx;
  const auto inChildFrame = [&](std::uint32_t locus) {
    const float dx = child[locus]->worldX - child[M]->worldX;
    const float dz = child[locus]->worldZ - child[M]->worldZ;
    return std::pair<float, float>{dx * ex + dz * ez, dx * nx + dz * nz};  // (east, north)
  };
  // The kite in the child's frame, M at the top: A straight behind it by the diagonal, P on its
  // west and C on its east, half a diagonal back (the parent's spawn jitter on the lengths).
  const float tol = evolab::chaosJitterRate(evolab::kEntropyRate) * diagonal() * 1.01f;
  const struct {
    std::uint32_t locus;
    float east;
    float north;
  } expected[] = {{A, 0.0f, -diagonal()},
                  {P, -0.5f * diagonal(), -0.5f * diagonal()},
                  {C, 0.5f * diagonal(), -0.5f * diagonal()}};
  for (const auto& e : expected) {
    INFO("locus " << e.locus);
    const auto [east, north] = inChildFrame(e.locus);
    CHECK(std::fabs(east - e.east) <= tol);
    CHECK(std::fabs(north - e.north) <= tol);
    // Its body away from the placenta and from the parent's computer.
    CHECK(dist(*child[e.locus], placenta) > dist(*child[M], placenta) + 0.5f * side());
    CHECK(dist(*child[e.locus], hub) > dist(*child[M], hub));
  }
  // The child's frame follows the cord: its north is the cord's direction turned by pi.
  // Look the cord up again: the build steps above grew the axon vector, so the earlier pointer
  // may dangle (QA M7, 2026-11-27).
  const evolab::NeuralAxon* cordNow = mother.findNeuralAxonById(mother.buds.front().cordAxonId);
  REQUIRE(cordNow != nullptr);
  const float cordWorld = evolab::frameTurnToWorldDirection(
      mother, C, evolab::axonBoneLinkTurn(mother, *cordNow, C));  // its bone through C's frame
  CHECK(std::fabs(kin::normalizeAngle(std::atan2(nx, nz) - cordWorld - 3.14159265f)) <= 1.0e-3f);
  // The placenta has exactly one feed axon, into the first-built cell, and no axon from a child
  // cell: its axons are the cord and that feed.
  int feeds = 0;
  int returns = 0;
  int placentaAxons = 0;
  for (const evolab::NeuralAxon& a : mother.neuralAxons) {
    if (a.srcNodeId != placentaId && a.dstNodeId != placentaId) {
      continue;
    }
    ++placentaAxons;
    feeds += a.srcNodeId == placentaId ? 1 : 0;
    returns += a.dstNodeId == placentaId && !a.cord ? 1 : 0;
    if (a.srcNodeId == placentaId) {
      CHECK(a.dstNodeId == bud.builtNodeIds[0]);
      CHECK(bud.genome.fruiting.buildOrder.front() == M);
    }
  }
  CHECK(feeds == 1);
  CHECK(returns == 0);
  CHECK(placentaAxons == 2);

  // Born (the first release stream that cuts clean): the kite, in its own frame.
  evolab::Organism born;
  bool released = false;
  for (std::uint64_t seed = 1; seed < 200 && !released; ++seed) {
    evolab::Organism attempt = mother;
    std::vector<evolab::Organism> newborns;
    std::uint32_t nextId = 500;
    evolab::Rng release(seed);
    if (evolab::releaseBud(attempt, 0, newborns, room.energon, room.world, kCell, kHeight, 0,
                           nextId, release)
            .born) {
      REQUIRE(newborns.size() == 1);
      born = newborns.front();
      released = true;
    }
  }
  REQUIRE(released);
  REQUIRE(born.nodes.size() == 4);
  CHECK(born.neuralAxons.size() == 12);
  // The born child is the bud genome built (an exact copy of the genome read off the mother,
  // which may count P or C from A when the spawn jitter made that side the shorter: D98), every
  // cell at its genome frame (it was socket frame 0 for every cell before D98).
  const evolab::GenomeFrames budFrames = evolab::genomeFrames(bud.genome);
  const auto socketIn = [&](std::uint32_t cell, std::uint32_t other) {
    for (const evolab::AxonGenes& g : bud.genome.axons) {
      if (g.srcLocusId == cell && g.dstLocusId == other) {
        return static_cast<int>(g.srcSocket);
      }
    }
    return -1;
  };
  for (const auto& [cell, neighbours] : kSockets) {
    INFO("cell " << cell);
    const evolab::SkeletonNode* node = born.findNode(cell);
    REQUIRE(node != nullptr);
    CHECK(node->socketTypes == evolab::genomeLocusGenes(bud.genome, cell)->socketTypes);
    CHECK(node->socketFrameTurn == evolab::locusSocketFrame(bud.genome, budFrames, cell).turn);
    for (const auto& [other, bodySocket] : neighbours) {
      INFO("neighbour " << other);
      (void)bodySocket;
      const int socket = socketIn(cell, other);
      const evolab::NeuralAxon* out = born.findNeuralAxon(cell, other);
      const evolab::NeuralAxon* in = born.findNeuralAxon(other, cell);
      REQUIRE(out != nullptr);
      REQUIRE(in != nullptr);
      CHECK(static_cast<int>(out->srcSocket) == socket);
      CHECK(static_cast<int>(in->dstSocket) == socket);
      // Its bones are the genome's own turns again (in the child's frame).
      CHECK(evolab::boneEndSocket(born, *out, cell) == socket);
    }
  }
  for (const evolab::NeuralAxon& a : born.neuralAxons) {
    bool gene = false;
    for (const evolab::AxonGenes& g : bud.genome.axons) {
      gene = gene || (g.srcLocusId == a.srcNodeId && g.dstLocusId == a.dstNodeId &&
                      g.srcSocket == a.srcSocket && g.boneRestLength == a.boneRestLength &&
                      // D185: radially out of its source socket
                      a.boneAngle == evolab::testsupport::geneBoneTurn(bud.genome, g));
    }
    CHECK(gene);
  }
  const float worst = requireDiamond(born);
  // Its forward (the link frame's north, the mouth's socket 0) points back to where the placenta
  // was: from its centre through its mouth.
  const float cx = 0.25f * (born.findNode(M)->worldX + born.findNode(A)->worldX +
                            born.findNode(P)->worldX + born.findNode(C)->worldX);
  const float cz = 0.25f * (born.findNode(M)->worldZ + born.findNode(A)->worldZ +
                            born.findNode(P)->worldZ + born.findNode(C)->worldZ);
  const float forward = evolab::frameTurnToWorldDirection(born, M, 0.0f);
  CHECK(std::fabs(kin::normalizeAngle(forward - std::atan2(born.findNode(M)->worldX - cx,
                                                           born.findNode(M)->worldZ - cz))) <=
        2.0f * evolab::chaosJitterRate(evolab::kEntropyRate));
  CHECK(std::fabs(kin::normalizeAngle(forward - std::atan2(nx, nz))) <=
        2.0f * evolab::chaosJitterRate(evolab::kEntropyRate));
  std::cout << "[kite 5] child in its frame: A " << inChildFrame(A).first << ","
            << inChildFrame(A).second << " P " << inChildFrame(P).first << ","
            << inChildFrame(P).second << " C " << inChildFrame(C).first << ","
            << inChildFrame(C).second << "; born diamond worst bone error " << worst << '\n';
}
