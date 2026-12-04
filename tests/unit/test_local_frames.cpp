// Local frames (D98, 2026-11-28, Paul): there is no global compass inside a body. Every cell counts
// its sockets from the cell it grew from (socket 0 faces its attachment), in its handedness (right
// clockwise, left anticlockwise), and holds its socket types, register, axon sockets, bone turns
// and sense cone in that count (src/sim/LocalFrames.hpp).
//
// frames 1: the right-handed gen-0 kite is the kite of before (positions, bones, socket types and
//           register routing by physical direction); every cell's socket 0 faces its attachment.
// frames 2: a left-handed kite is its exact mirror image.
// frames 3: QA M1 is gone: with the computer's bud site moved (to the body-frame sockets 1 and 3),
//           the placenta's feed axon still carries bytes to the child's first cell.
// frames 4: a copy that flips the hand builds the mirror child.
// frames 5: a body read back as a genome is unchanged by the read (exact), a re-anchored genome
//           keeps its geometry, and the whole life cycle keeps the world ledger.

#include "support/BudProgram.hpp"
#include "harness/FeedbagHarness.hpp"
#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemBinding.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WaterColumn.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/WorldConstants.hpp"
#include "support/GenomeDerived.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <vector>

namespace {

using evolab::Genome;
using evolab::Handedness;
using evolab::NeuronType;
using evolab::SocketType;
using engine::core::kinematics::normalizeAngle;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr std::uint32_t P = evolab::kCampPerceptorId;
constexpr std::uint32_t M = evolab::kCampMouthId;
constexpr std::uint32_t C = evolab::kCampComputerId;
constexpr std::uint32_t A = evolab::kCampActuatorId;
constexpr SocketType J = SocketType::Junction;
constexpr SocketType V = SocketType::Vent;
constexpr SocketType B = SocketType::BudSite;
constexpr SocketType F = SocketType::Flagellum;
constexpr float kAngleTol = 1.0e-5f;
constexpr float kPosTol = 1.0e-4f;

bool sameAngle(float a, float b, float tol = kAngleTol) {
  return std::fabs(normalizeAngle(a - b)) <= tol;
}

// The kite as it was specified and built before D98 (D79; StemBinding.hpp until 2026-11-27):
// every cell's sockets counted in the body frame (socket k at k x 45 degrees from the body's
// forward, hubSocketAngleRad), its rest positions relative to M (x = sin, z = cos).
const std::map<std::uint32_t, evolab::SocketTypes> kBodyFrameTypes = {
    {M, {V, V, V, J, J, J, V, V}},
    {A, {J, J, V, V, F, V, V, J}},
    {P, {V, J, J, J, V, V, V, V}},
    {C, {V, V, B, V, V, J, J, J}},
};
const std::map<std::uint32_t, std::map<std::uint32_t, int>> kBodyFrameBonds = {
    {M, {{C, 3}, {A, 4}, {P, 5}}},
    {A, {{M, 0}, {C, 1}, {P, 7}}},
    {P, {{M, 1}, {C, 2}, {A, 3}}},
    {C, {{A, 5}, {P, 6}, {M, 7}}},
};
struct Pos {
  float x;
  float z;
};
Pos kitePos(std::uint32_t id) {
  const float s = evolab::nominalBoneLength(kCell) / std::sqrt(2.0f);  // 0.891
  switch (id) {
    case M:
      return {0.0f, 0.0f};
    case A:
      return {0.0f, -2.0f * s};
    case P:
      return {-s, -s};
    default:
      return {s, -s};
  }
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

float clearanceRadius(const evolab::BarrenWorld& world, float x, float z) {
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * kCell * 0.5f;
  float minHit = 1.0e9f;
  for (int i = 0; i < 32; ++i) {
    const float angle = static_cast<float>(i) * 6.2831853f / 32.0f;
    for (float r = kCell * 0.5f; r < 40.0f; r += kCell * 0.5f) {
      const float px = x + std::sin(angle) * r;
      const float pz = z + std::cos(angle) * r;
      if (std::abs(px) > half || std::abs(pz) > half || !world.isWetWorld(px, pz, kCell)) {
        minHit = std::min(minHit, r);
        break;
      }
    }
  }
  return minHit;
}

// The clean room of the fruiting tests (socket 6): still water, no sunfall, fed, one camper at
// the most open wet spot. `hand` builds the gen-0 kite in that hand (the spawn path of
// CellPopulation::seedCamperAt, with the genome's hand set).
struct Room {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
  evolab::harness::FeedbagHarness feedbag;
  std::uint32_t camperId = 0;

  explicit Room(Handedness hand = Handedness::Right)
      : world(config.seed, config.resolution, evolab::Tide(stillWater())),
        energon(42, noSunfall()) {
    const int res = world.heightmap().resolution;
    const float half = static_cast<float>(res - 1) * kCell * 0.5f;
    float bestClear = 0.0f;
    float bestX = 0.0f;
    float bestZ = 0.0f;
    for (float x = -half; x <= half; x += kCell) {
      for (float z = -half; z <= half; z += kCell) {
        if (!world.isWetWorld(x, z, kCell)) {
          continue;
        }
        const float clear = clearanceRadius(world, x, z);
        if (clear > bestClear) {
          bestClear = clear;
          bestX = x;
          bestZ = z;
        }
      }
    }
    REQUIRE(population.seedCamperAt(world, kCell, kHeight, bestX, bestZ, 42));
    camperId = population.organisms().front().id;
    if (hand != Handedness::Right) {
      evolab::Organism kite = spawnKite(hand, bestX, bestZ);
      kite.id = camperId;
      *population.findById(camperId) = kite;
    }
    population.findById(camperId)->disableTideAdvection = true;
    feedbag.attach(camperId);
  }
  evolab::Organism spawnKite(Handedness hand, float x, float z) {
    // seedCamperAt's draws, with the genome's hand.
    evolab::Rng rng = evolab::chaosSpawnRng(42, evolab::kChaosSaltCamper);
    const evolab::WaterColumn column = evolab::sampleWaterColumn(world, x, z, kCell, kHeight);
    const float wy = column.surfaceY + evolab::chaosJitterFloat(evolab::kSpawnSurfaceYOffset,
                                                                evolab::kEntropyRate, rng);
    const float yaw = evolab::chaosSpawnHeading(rng);
    Genome kite = evolab::gen0KiteGenome(evolab::nominalBoneLength(kCell));
    kite.organism.handedness = hand;
    evolab::Organism o = evolab::assembleOrganismFromGenome(
        kite, 1, x, z, wy, evolab::chaosInitialStorage(evolab::kEntropyRate, rng),
        world.tickCount(), yaw);
    o.finalizeSpawn(evolab::kEntropyRate, rng);
    evolab::initializeArticulatedSpawnPose(o, world, kCell, kHeight, o.heading);
    return o;
  }
  evolab::Organism* camper() { return population.findByLineage(camperId); }
  void step() {
    world.tick();
    energon.tick(world, 1.0f, kCell, kHeight);
    feedbag.supply(population, energon, kCell, world.tickCount());
    population.tick(world, energon, kCell, kHeight, 1.0f);
  }
};

// The body's rest layout of a genome (plannedLayout from M), positions by locus.
std::map<std::uint32_t, Pos> layoutOf(const Genome& g) {
  evolab::Organism layout;
  REQUIRE(evolab::plannedLayout(g, M, layout));
  std::map<std::uint32_t, Pos> out;
  for (const evolab::SkeletonNode& n : layout.nodes) {
    out[n.id] = {n.worldX, n.worldZ};
  }
  return out;
}

// A body cell's position in the body frame, relative to M (the spawned body's heading undone).
Pos inBodyFrame(const evolab::Organism& o, std::uint32_t id) {
  const evolab::SkeletonNode* m = o.findNode(M);
  const evolab::SkeletonNode* c = o.findNode(id);
  const float dx = c->worldX - m->worldX;
  const float dz = c->worldZ - m->worldZ;
  const float yaw = -o.bodyDynamics.rootWorldYaw;  // the body frame's forward at the root (M)
  return {dx * std::cos(yaw) + dz * std::sin(yaw), -dx * std::sin(yaw) + dz * std::cos(yaw)};
}

std::uint8_t socketTo(const evolab::Organism& o, std::uint32_t cell, std::uint32_t nb) {
  const evolab::NeuralAxon* a = o.findNeuralAxon(cell, nb);
  REQUIRE(a != nullptr);
  return evolab::axonEndSocket(*a, cell);
}

// Every check of frames 1 and 2 on one spawned kite, against the body-frame specification turned
// by the hand: `mirror` = -1 reflects every direction about the forward axis.
void requireKiteOfHand(const evolab::Organism& o, const Genome& kite, float mirror) {
  REQUIRE(o.nodes.size() == 4);
  REQUIRE(o.neuralAxons.size() == 12);
  // Positions: the diamond (spawn jitter moves only the rest lengths of the three plan records
  // and their derived bones; bones are held, so within that jitter).
  for (const std::uint32_t id : {M, A, P, C}) {
    CAPTURE(id);
    const Pos p = inBodyFrame(o, id);
    const Pos q = kitePos(id);
    CHECK(p.x == Catch::Approx(mirror * q.x).margin(0.06));
    CHECK(p.z == Catch::Approx(q.z).margin(0.06));
  }
  for (const auto& [cell, bonds] : kBodyFrameBonds) {
    const evolab::SkeletonNode& node = *o.findNode(cell);
    const evolab::SocketFrame frame = evolab::cellSocketFrame(node);
    for (const auto& [nb, bodySocket] : bonds) {
      CAPTURE(cell, nb);
      const float direction = mirror * evolab::hubSocketAngleRad(0.0f, static_cast<std::uint8_t>(bodySocket));
      // The bond sits in the socket of the cell that points at its neighbour, and in the
      // genome's socket.
      const std::uint8_t s = socketTo(o, cell, nb);
      CHECK(sameAngle(evolab::socketLinkTurn(frame, s), direction));
      for (const evolab::AxonGenes& g : kite.axons) {
        if (g.srcLocusId == cell && g.dstLocusId == nb) {
          CHECK(g.srcSocket == s);
        }
      }
      // The bone leaves the cell along it: exactly on the build plan's three records (the spawn
      // jitters their rest lengths only), within that jitter on the bones derived from them.
      const bool record = std::any_of(
          o.stemAssembly.chains.begin(), o.stemAssembly.chains.end(),
          [&](const evolab::StemChainRecord& rec) {
            return (rec.parentNodeId == cell && rec.childNodeId == nb) ||
                   (rec.parentNodeId == nb && rec.childNodeId == cell);
          });
      CHECK(sameAngle(evolab::axonBoneLinkTurn(o, *o.findNeuralAxon(cell, nb), cell), direction,
                      record ? kAngleTol : 0.05f));
    }
    // Socket types by physical direction: the type of the socket pointing along body-frame
    // socket k is the old table's type k.
    for (std::uint8_t k = 0; k < evolab::kWorldHubSocketCount; ++k) {
      CAPTURE(cell, static_cast<int>(k));
      const std::uint8_t s = evolab::nearestFreeSocket(
          evolab::linkToLocalTurn(frame, mirror * evolab::hubSocketAngleRad(0.0f, k)), evolab::kRegisterSocketCount, nullptr);
      CHECK(sameAngle(evolab::socketLinkTurn(frame, s), mirror * evolab::hubSocketAngleRad(0.0f, k)));
      CHECK(node.socketTypes[s] == kBodyFrameTypes.at(cell)[k]);
    }
    // Register routing to the same physical neighbours: a driven socket holds an outbound axon
    // to a neighbour of the type its seed drives, and an empty socket is not driven, but for the
    // gen-0 emission sockets (D74, D107: the actuator's flagellum and the two waste vents beside
    // it, driven at the gen-0 seed; derived from the authoring table, in the cell's own count,
    // which the mirror keeps).
    for (const evolab::RegisterTemplate& t : node.energyRegister.templates) {
      for (std::uint8_t s = 0; s < evolab::kRegisterSocketCount; ++s) {
        const bool wired = std::any_of(o.neuralAxons.begin(), o.neuralAxons.end(),
                                       [&](const evolab::NeuralAxon& a) {
                                         return a.srcNodeId == cell && a.srcSocket == s;
                                       });
        if (wired) {
          continue;
        }
        const std::uint8_t seed = evolab::testsupport::gen0EmissionSeedDrive(cell, s);
        const bool emission = seed > 0;
        if (emission) {
          // A valve is a level (D116): the seed 0.066 is level 4, and the spawn jitter is the
          // copy's (fx 2026-11-30: one level at the dial; was x 1 +- 3% rounded, which could not
          // move a level 4).
          CHECK(seed == 4);  // the authored seed level (0.066 rounded once)
          CHECK(std::abs(static_cast<int>(t.drive[s]) - static_cast<int>(seed)) <= 1);
        } else {
          CHECK(t.drive[s] <= 1);  // a sealed vent's 0, opened one level by a rare event
        }
      }
    }
  }
}

}  // namespace

TEST_CASE("frames 1: the right-handed gen-0 kite is the kite of before; every cell's socket 0 "
          "faces its attachment",
          "[frames][kite][handedness][part][gate1]") {
  const Genome kite = evolab::gen0KiteGenome();
  REQUIRE(kite.organism.handedness == Handedness::Right);

  // The genome's own layout is the kite of before, exactly (to float rounding).
  const std::map<std::uint32_t, Pos> layout = layoutOf(kite);
  for (const std::uint32_t id : {M, A, P, C}) {
    CAPTURE(id);
    CHECK(layout.at(id).x == Catch::Approx(kitePos(id).x).margin(kPosTol));
    CHECK(layout.at(id).z == Catch::Approx(kitePos(id).z).margin(kPosTol));
  }

  // Every cell's socket 0 faces its attachment (the build tree: M the root, A, P and C off M),
  // and the bond to it is in that socket. M, the first cell, counts from where its placenta
  // would be: the body's forward.
  const evolab::BuildTree tree = evolab::genomeBuildTree(kite);
  const evolab::GenomeFrames frames = evolab::genomeFrames(kite);
  REQUIRE(tree.size() == 4);
  std::map<std::uint32_t, std::uint32_t> parent;
  for (const evolab::BuildTreeEdge& e : tree) {
    parent[e.locusId] = e.parentId;
  }
  CHECK(parent.at(M) == 0u);
  CHECK(parent.at(A) == M);
  CHECK(parent.at(P) == M);
  CHECK(parent.at(C) == M);
  for (const std::uint32_t id : {M, A, P, C}) {
    CAPTURE(id);
    const evolab::SocketFrame f = evolab::locusSocketFrame(kite, frames, id);
    CHECK(f.hand == Handedness::Right);
    if (parent.at(id) == 0) {
      CHECK(sameAngle(f.turn, 0.0f));
      continue;
    }
    const Pos me = layout.at(id);
    const Pos at = layout.at(parent.at(id));
    CHECK(sameAngle(f.turn, std::atan2(at.x - me.x, at.z - me.z), 1.0e-4f));
    bool bonded = false;
    for (const evolab::AxonGenes& g : kite.axons) {
      if (g.srcLocusId == id && g.dstLocusId == parent.at(id)) {
        bonded = true;
        CHECK(g.srcSocket == 0);
        // the bone runs along socket 0 (D185: along its socket)
        CHECK(sameAngle(evolab::testsupport::geneBoneTurn(kite, g), 0.0f));
      }
    }
    CHECK(bonded);
  }
  // Right-handed counts clockwise, and clockwise runs right (Paul, 2026-11-28): M's socket 1 is
  // 45 degrees from its socket 0 toward the east (north -> east, a positive turn), so the kite's
  // east cell C is on M's socket 3 and its west cell P on 5.
  CHECK(evolab::socketLinkTurn(evolab::locusSocketFrame(kite, frames, M), 1) ==
        Catch::Approx(evolab::kWorldHubSocketSeparationRad));

  // The spawned body (seedCamperAt) is the kite of before, by physical direction.
  Room room;
  requireKiteOfHand(*room.camper(), kite, 1.0f);
  for (const evolab::SkeletonNode& node : room.camper()->nodes) {
    CAPTURE(node.id);
    CHECK(sameAngle(node.socketFrameTurn, evolab::locusSocketFrame(kite, frames, node.id).turn));
    CHECK(node.socketHand == Handedness::Right);
  }
}

TEST_CASE("frames 2: a left-handed kite is the exact mirror image of the right-handed one",
          "[frames][kite][handedness][part][gate1]") {
  const Genome right = evolab::gen0KiteGenome();
  Genome left = right;
  left.organism.handedness = Handedness::Left;
  // The same genes: the hand is the only difference.
  for (std::size_t i = 0; i < right.loci.size(); ++i) {
    CHECK(left.loci[i].socketTypes == right.loci[i].socketTypes);
  }
  // Its layout is the mirror (x -> -x about the forward axis), exactly.
  const std::map<std::uint32_t, Pos> r = layoutOf(right);
  const std::map<std::uint32_t, Pos> l = layoutOf(left);
  for (const std::uint32_t id : {M, A, P, C}) {
    CAPTURE(id);
    CHECK(l.at(id).x == Catch::Approx(-r.at(id).x).margin(kPosTol));
    CHECK(l.at(id).z == Catch::Approx(r.at(id).z).margin(kPosTol));
  }
  // Every frame and every bone mirrored.
  const evolab::GenomeFrames rf = evolab::genomeFrames(right);
  const evolab::GenomeFrames lf = evolab::genomeFrames(left);
  for (const std::uint32_t id : {M, A, P, C}) {
    CHECK(sameAngle(evolab::locusSocketFrame(left, lf, id).turn,
                    -evolab::locusSocketFrame(right, rf, id).turn));
  }
  for (const evolab::AxonGenes& g : right.axons) {
    const evolab::SocketFrame fr = evolab::locusSocketFrame(right, rf, g.srcLocusId);
    const evolab::SocketFrame fl = evolab::locusSocketFrame(left, lf, g.srcLocusId);
    // D185: each bone along its socket.
    CHECK(sameAngle(evolab::localToLinkTurn(fl, evolab::testsupport::geneBoneTurn(left, g)),
                    -evolab::localToLinkTurn(fr, evolab::testsupport::geneBoneTurn(right, g))));
  }
  // Spawned: the mirror of the right-handed body, by physical direction.
  Room room(Handedness::Left);
  REQUIRE(room.camper()->handedness == Handedness::Left);
  requireKiteOfHand(*room.camper(), left, -1.0f);
  for (const evolab::SkeletonNode& node : room.camper()->nodes) {
    CHECK(node.socketHand == Handedness::Left);
  }
}

TEST_CASE("frames 3: QA M1 is gone: a moved bud site still feeds the child's first cell",
          "[frames][fruiting][budding][part][.aspire]") {
  // QA 2026-11-27, M1: the placenta's feed drive is seeded on its socket toward the child's first
  // cell, which was read in the parent's frame (socket 2 for the gen-0 bud site), while the feed
  // socket followed the cord. A copy that moved the bud site (about 2% of copies) left the drive
  // on an empty socket: the QA probe's feed axon carried 0 bytes from body-frame bud sites 1 and
  // 3. Since D98 the placenta counts from its cord: its feed is its socket 4, wherever the cord
  // leaves. Here the computer's bud site is moved by mutating its socket types (the bud site
  // becomes a vent, the socket pointing along body-frame socket 1, or 3, becomes the bud site),
  // the computer drives it, the copy is exact, and the life runs in the clean room until the
  // child's first cell has been fed for 100 ticks.
  for (const std::uint8_t bodySite : {std::uint8_t{1}, std::uint8_t{3}, std::uint8_t{2}}) {
    CAPTURE(static_cast<int>(bodySite));
    Room room;
    evolab::Organism& o = *room.camper();
    const std::uint8_t oldSite = evolab::testsupport::budSiteSocket(o, C);
    const std::uint8_t site = evolab::testsupport::socketFacing(o, C, bodySite);
    REQUIRE(site != evolab::kNoSocket);
    REQUIRE(o.findNode(C)->socketTypes[site] == (bodySite == 2 ? B : V));
    o.findNode(C)->socketTypes[oldSite] = V;
    o.findNode(C)->socketTypes[site] = B;
    o.fruiting.cord.exitSocket = site;
    for (evolab::RegisterTemplate& t : o.findNode(C)->energyRegister.templates) {
      t.drive[site] = evolab::valveLevel(1.0f);
    }
    o.findNode(C)->startingStoreGene = 20000.0f;
    // The placenta's genes, as the gen-0 seed wrote them: cord junction 0, feed junction 4, the
    // hungry drive on 4 (independent of the bud site).
    const evolab::PlacentaSockets plan = evolab::testsupport::plannedPlacenta(o);
    CHECK(plan.cord == 0);
    CHECK(plan.feed == 4);
    CHECK(o.fruiting.placenta.cell.energyRegister.templates.at(0).drive ==
          evolab::testsupport::plannedPlacentaFeedDrive(plan));
    evolab::ParthenogenesisPassOptions options;
    options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
    room.population.setReproductionOptions(options);

    std::uint64_t carried = 0;
    int fedTicks = 0;
    bool placentaSeen = false;
    std::uint8_t cordSocket = evolab::kNoSocket;
    std::int64_t driftAbs = 0;
    for (int t = 0; t < 3000 && fedTicks < 100; ++t) {
      room.step();
      driftAbs += std::abs(room.population.energyAudit().drift());
      const evolab::Organism* c = room.camper();
      REQUIRE(c != nullptr);
      for (const evolab::BudState& bud : c->buds) {
        if (bud.hubNodeId != C) {
          continue;
        }
        placentaSeen = true;
        const evolab::NeuralAxon* cord = c->findNeuralAxonById(bud.cordAxonId);
        if (cord != nullptr) {
          cordSocket = cord->srcSocket;
        }
        CHECK(bud.placentaFeedSocket == plan.feed);
        for (std::size_t i = 0; i < bud.builtNodeIds.size(); ++i) {
          if (bud.builtNodeIds[i] == 0 ||
              bud.genome.morphology.loci[i].nodeId != bud.genome.fruiting.buildOrder.front()) {
            continue;
          }
          const evolab::NeuralAxon* feed =
              c->findNeuralAxon(bud.placentaNodeId, bud.builtNodeIds[i]);
          if (feed != nullptr) {
            CHECK(feed->srcSocket == plan.feed);
            carried += feed->lastCarriedBytes;
            ++fedTicks;
          }
        }
      }
    }
    std::cout << "[frames 3] body-frame bud site " << static_cast<int>(bodySite) << " (socket "
              << static_cast<int>(site) << " of C's count): cord at " << static_cast<int>(cordSocket)
              << ", feed carried " << carried << " B over " << fedTicks << " ticks\n";
    REQUIRE(placentaSeen);
    CHECK(cordSocket == site);
    CHECK(fedTicks > 0);
    CHECK(carried > 0);
    CHECK(driftAbs == 0);
  }
}

TEST_CASE("frames 4: a copy that flips the hand builds the mirror-image child",
          "[frames][fruiting][budding][handedness][part][gate1]") {
  // A bud whose copy flipped the hand and nothing else (copies at the structural dial, jitter
  // off, the first seed whose copy is that), built step by step with every step's store, against
  // the exact copy. The child's cells, in the child's frame (north from its first cell to the
  // placenta), sit at the mirror positions; its genes are the parent's, hand aside.
  Room room;
  const evolab::Organism parent = *room.camper();
  const Genome germ = evolab::extractGenome(parent);
  const auto build = [&](evolab::Organism mother) {
    std::map<std::uint32_t, Pos> out;
    evolab::Rng rng(3);
    const auto feed = [&] {
      mother.findNode(mother.buds.front().placentaNodeId)
          ->store.assign(2000000, evolab::kNeuronConfidenceNeutral);
    };
    while (!evolab::budPlanComplete(mother.buds.front())) {
      feed();
      REQUIRE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, rng));
    }
    REQUIRE(evolab::testsupport::buildBudToLaunch(mother, 0, evolab::kEntropyRate, rng));  // D177: wired by its program
    const evolab::BudState& bud = mother.buds.front();
    const evolab::SkeletonNode& placenta = *mother.findNode(bud.placentaNodeId);
    std::map<std::uint32_t, const evolab::SkeletonNode*> cell;
    for (std::size_t i = 0; i < bud.builtNodeIds.size(); ++i) {
      cell[bud.genome.morphology.loci[i].nodeId] = mother.findNode(bud.builtNodeIds[i]);
    }
    const float d = std::hypot(placenta.worldX - cell[M]->worldX, placenta.worldZ - cell[M]->worldZ);
    const float nx = (placenta.worldX - cell[M]->worldX) / d;
    const float nz = (placenta.worldZ - cell[M]->worldZ) / d;
    for (const auto& [locus, n] : cell) {
      const float dx = n->worldX - cell[M]->worldX;
      const float dz = n->worldZ - cell[M]->worldZ;
      out[locus] = {dx * nz - dz * nx, dx * nx + dz * nz};  // (x, north) in the child's frame
    }
    return out;
  };

  evolab::ParthenogenesisPassOptions exact;
  exact.forceBudStart = true;
  exact.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  evolab::Organism same = parent;
  evolab::Rng rng0(1);
  REQUIRE(evolab::initiateBud(same, C, kCell, 0, evolab::kEntropyRate, rng0, exact));
  REQUIRE(same.buds.front().genome.organism.handedness == Handedness::Right);
  const std::map<std::uint32_t, Pos> r = build(same);

  evolab::ParthenogenesisPassOptions flipping = exact;
  flipping.copyRates =
      evolab::GenomeCopyRates{0.0f, evolab::misalignmentRate(evolab::kEntropyRate)};
  bool found = false;
  for (std::uint64_t seed = 1; seed < 20000 && !found; ++seed) {
    evolab::Organism mother = parent;
    evolab::Rng rng(seed);
    REQUIRE(evolab::initiateBud(mother, C, kCell, 0, evolab::kEntropyRate, rng, flipping));
    const Genome& g = mother.buds.front().genome;
    bool onlyHand = g.organism.handedness == Handedness::Left &&
                    g.loci.size() == germ.loci.size() && g.axons.size() == germ.axons.size() &&
                    g.fruiting.buildOrder == germ.fruiting.buildOrder;
    for (std::size_t i = 0; onlyHand && i < g.loci.size(); ++i) {
      onlyHand = g.loci[i].socketTypes == germ.loci[i].socketTypes &&
                 g.loci[i].energyRegister.templates.size() ==
                     germ.loci[i].energyRegister.templates.size();
    }
    for (std::size_t i = 0; onlyHand && i < g.axons.size(); ++i) {
      onlyHand = g.axons[i].srcLocusId == germ.axons[i].srcLocusId &&
                 g.axons[i].dstLocusId == germ.axons[i].dstLocusId &&
                 g.axons[i].srcSocket == germ.axons[i].srcSocket &&
                 g.axons[i].dstSocket == germ.axons[i].dstSocket;  // D185: bones by socket
    }
    onlyHand = onlyHand && g.fruiting.placenta.cell.socketTypes == germ.fruiting.placenta.cell.socketTypes;
    // and its program unchanged (D180, 2026-12-04: the program mutates at the structural dial)
    onlyHand = onlyHand && evolab::build::sameProgram(g.program, germ.program);
    if (!onlyHand) {
      continue;
    }
    found = true;
    std::cout << "[frames 4] hand flipped alone at seed " << seed << "\n";
    // The placenta counts in the child's hand, from its cord: the same plan sockets.
    const evolab::SkeletonNode& placenta = *mother.findNode(mother.buds.front().placentaNodeId);
    CHECK(placenta.socketHand == Handedness::Left);
    CHECK(mother.buds.front().placentaFeedSocket == 4);
    const std::map<std::uint32_t, Pos> l = build(mother);
    for (const std::uint32_t id : {M, A, P, C}) {
      CAPTURE(id);
      CHECK(l.at(id).x == Catch::Approx(-r.at(id).x).margin(kPosTol));
      CHECK(l.at(id).z == Catch::Approx(r.at(id).z).margin(kPosTol));
    }
    // The right child has P to the west of its first cell's line (as the kite has it).
    CHECK(r.at(P).x < -0.5f);
    CHECK(l.at(P).x > 0.5f);
  }
  REQUIRE(found);
}

TEST_CASE("frames 5: reading a genome off its body is exact; re-anchoring keeps the geometry; "
          "the cycle keeps the world ledger and is deterministic",
          "[frames][budding][part][gate1]") {
  // A body built from a genome and unchanged reads back exactly: the born child of an exact copy.
  Room room;
  const Genome germAll = evolab::extractGenome(*room.camper());
  SECTION("a re-anchored genome keeps its geometry: the kite with A built first") {
    // A transposition of the first two build steps (A, M, P, C): A becomes the first cell (its
    // socket 0 faces the placenta), M hangs off A, and each is re-counted from its new
    // attachment. The planned layout, relative to A, is unchanged.
    // D177 (2026-12-04): a genome with a program takes the program's tree, which no build-order
    // gene moves; the re-anchoring is exercised on the genome without it (its tree the guess,
    // in build order), as a genome with no program is built.
    Genome germ = germAll;
    germ.program.clear();
    Genome moved = germ;
    const evolab::GenomeFrames before = evolab::genomeFrames(moved);
    std::swap(moved.fruiting.buildOrder[0], moved.fruiting.buildOrder[1]);
    evolab::reanchorGenome(moved, before);
    const evolab::GenomeFrames after = evolab::genomeFrames(moved);
    CHECK(evolab::findLocusFrame(after, M)->parentId == A);
    // M's bond to A is now its socket 0.
    for (const evolab::AxonGenes& g : moved.axons) {
      if (g.srcLocusId == M && g.dstLocusId == A) {
        CHECK(g.srcSocket == 0);
      }
    }
    evolab::Organism a;
    evolab::Organism b;
    REQUIRE(evolab::plannedLayout(germ, A, a));
    REQUIRE(evolab::plannedLayout(moved, A, b));
    for (const std::uint32_t id : {M, A, P, C}) {
      CAPTURE(id);
      CHECK(b.findNode(id)->worldX == Catch::Approx(a.findNode(id)->worldX).margin(kPosTol));
      CHECK(b.findNode(id)->worldZ == Catch::Approx(a.findNode(id)->worldZ).margin(kPosTol));
      // The same socket types by physical direction.
      const evolab::SocketFrame fa = evolab::cellSocketFrame(*a.findNode(id));
      const evolab::SocketFrame fb = evolab::cellSocketFrame(*b.findNode(id));
      for (std::uint8_t k = 0; k < evolab::kWorldHubSocketCount; ++k) {
        const std::uint8_t kb =
            evolab::nearestFreeSocket(evolab::linkToLocalTurn(fb, evolab::socketLinkTurn(fa, k)), evolab::kRegisterSocketCount,
                                      nullptr);
        CHECK(b.findNode(id)->socketTypes[kb] == a.findNode(id)->socketTypes[k]);
      }
    }
    // Re-anchoring twice is the same as once (nothing left to move).
    Genome again = moved;
    evolab::reanchorGenome(again, evolab::genomeFrames(again));
    for (std::size_t i = 0; i < moved.axons.size(); ++i) {
      CHECK(again.axons[i].boneRestLength == moved.axons[i].boneRestLength);
      CHECK(again.axons[i].srcSocket == moved.axons[i].srcSocket);
      CHECK(again.axons[i].dstSocket == moved.axons[i].dstSocket);
    }
  }
  SECTION("an exact copy, born, reads back exactly; ledger drift 0; two runs are identical") {
    const auto bornChild = [&](std::uint64_t seed, std::int64_t& drift) {
      Room r;
      evolab::Organism mother = *r.camper();
      evolab::Rng rng(seed);
      evolab::ParthenogenesisPassOptions exact;
      exact.forceBudStart = true;
      exact.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
      REQUIRE(evolab::initiateBud(mother, C, kCell, 0, evolab::kEntropyRate, rng, exact));
      while (!evolab::budPlanComplete(mother.buds.front())) {
        mother.findNode(mother.buds.front().placentaNodeId)
            ->store.assign(2000000, evolab::kNeuronConfidenceNeutral);
        REQUIRE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, rng));
      }
      REQUIRE(evolab::testsupport::buildBudToLaunch(mother, 0, evolab::kEntropyRate, rng));  // D177: wired by its program
      const Genome bud = mother.buds.front().genome;
      std::vector<evolab::Organism> newborns;
      std::uint32_t nextId = 700;
      evolab::BudReleaseResult result;
      for (std::uint64_t s = 1; s < 200 && !result.born; ++s) {
        evolab::Organism attempt = mother;
        newborns.clear();
        evolab::Rng cut(s);
        result = evolab::releaseBud(attempt, 0, newborns, r.energon, r.world, kCell, kHeight,
                                    r.world.tickCount(), nextId, cut);
      }
      REQUIRE(result.born);
      drift = evolab::stem::ledgerImbalancedNodes(newborns.front());
      return std::pair<Genome, evolab::Organism>{bud, newborns.front()};
    };
    std::int64_t drift = 0;
    const auto [bud, child] = bornChild(5, drift);
    CHECK(drift == 0);
    const Genome read = evolab::extractGenome(child);
    REQUIRE(read.axons.size() == bud.axons.size());
    for (const evolab::AxonGenes& g : bud.axons) {
      int matched = 0;
      for (const evolab::AxonGenes& h : read.axons) {
        if (h.srcLocusId == g.srcLocusId && h.dstLocusId == g.dstLocusId) {
          ++matched;
          // D185 (2026-12-04): a bone's direction is its socket's (no angle gene): the read
          // back is exact in its length and sockets (was: its angle gene too).
          INFO("axon " << g.srcLocusId << "->" << g.dstLocusId << " read " << h.boneRestLength
                       << " bud " << g.boneRestLength);
          CHECK(h.boneRestLength == g.boneRestLength);
          CHECK(h.srcSocket == g.srcSocket);
          CHECK(h.dstSocket == g.dstSocket);
        }
      }
      CHECK(matched == 1);
    }
    for (std::size_t i = 0; i < bud.loci.size(); ++i) {
      CHECK(read.loci[i].socketTypes == bud.loci[i].socketTypes);
      CHECK(read.loci[i].senseConeDirection == bud.loci[i].senseConeDirection);
    }
    // Every cell of the born child has its genome frame.
    const evolab::GenomeFrames frames = evolab::genomeFrames(bud);
    for (const evolab::SkeletonNode& n : child.nodes) {
      CHECK(n.socketFrameTurn == evolab::locusSocketFrame(bud, frames, n.id).turn);
    }
    // D185 (Paul 2026-12-04): every bone of the born child grows radially out of its source
    // socket (GROW and WIRE alike), exactly.
    for (const evolab::NeuralAxon& axon : child.neuralAxons) {
      const evolab::SkeletonNode* src = child.findNode(axon.srcNodeId);
      REQUIRE(src != nullptr);
      CAPTURE(axon.srcNodeId, axon.dstNodeId);
      CHECK(axon.boneAngle == evolab::radialBoneTurn(axon.srcSocket, evolab::socketCount(*src)));
    }
    std::int64_t drift2 = 0;
    const auto [bud2, child2] = bornChild(5, drift2);
    REQUIRE(child2.nodes.size() == child.nodes.size());
    for (std::size_t i = 0; i < child.nodes.size(); ++i) {
      CHECK(child2.nodes[i].worldX == child.nodes[i].worldX);
      CHECK(child2.nodes[i].worldZ == child.nodes[i].worldZ);
      CHECK(child2.nodes[i].socketFrameTurn == child.nodes[i].socketFrameTurn);
    }
  }
}
