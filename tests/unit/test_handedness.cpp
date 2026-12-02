// Handedness, and seating duplicated cells by geometry (D67, 2026-11-27, approved by Paul).
//
// - The genome carries one organism-wide handedness gene (right or left; gen-0 right). A copy
//   keeps it exactly unless its rare mutation event fires (one draw per copy at the structural
//   rate, kEntropyRate by default), drawn after every other draw of the copy.
// - A duplicated or inserted locus is seated on its attach cell at the nearest socket with room in
//   the child's planned layout (the geometry the genome describes), searched around the clock from
//   the source's socket: clockwise (negative turn) for right-handed, anticlockwise for left. With
//   no socket with room the locus is not inserted.
// - Every socket tie follows the hand: right takes the clockwise candidate (the old negative-turn
//   rule, so the gen-0 torpedo seats as before), left the anticlockwise one.

#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/AxonGrowth.hpp"
#include "sim/Genome.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemBinding.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/WorldConstants.hpp"
#include "support/GenomeDerived.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

using evolab::Genome;
using evolab::Handedness;
using evolab::NeuronType;
using engine::core::kinematics::normalizeAngle;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kDiameter = kCell;
constexpr float kTouch = evolab::kContactTouchTolerance;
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

// A gen-0 camper (still water), as the bud-copy measurements of 2026-11-27 (a) use.
struct Gen0 {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::CellPopulation population;
  Gen0() : world(config.seed, config.resolution, evolab::Tide(stillWater())) {
    REQUIRE(population.seedCamperAt(world, kCell, evolab::kTerrainHeightScale, 0.0f, 0.0f, 42));
  }
  const evolab::Organism& camper() const { return population.organisms().front(); }
};

Genome withHand(Genome g, Handedness hand) {
  g.organism.handedness = hand;
  return g;
}

Handedness other(Handedness h) { return h == Handedness::Right ? Handedness::Left : Handedness::Right; }

std::uint8_t socketAt(const Genome& g, std::uint32_t cell, std::uint32_t neighbour) {
  for (const evolab::AxonGenes& a : g.axons) {
    if (a.srcLocusId == cell && a.dstLocusId == neighbour) {
      return a.srcSocket;
    }
    if (a.dstLocusId == cell && a.srcLocusId == neighbour) {
      return a.dstSocket;
    }
  }
  return evolab::kNoSocket;
}

bool sameAngle(float a, float b) { return std::fabs(normalizeAngle(a - b)) < 1.0e-5f; }
bool sameAngleTol(float a, float b, float tol) { return std::fabs(normalizeAngle(a - b)) < tol; }

// Every gene the hand must not move when no locus is added (the copy's other genes).
// `seated(src, dst)`: true for an axon whose seating the hand may set (a bond that migrated in
// either copy, 2026-11-27 (g)); its sockets and bone direction are then not compared.
template <typename Seated>
bool sameOtherGenes(const Genome& x, const Genome& y, Seated seated, float angleTol = 0.0f) {
  if (x.morphology.loci.size() != y.morphology.loci.size() || x.axons.size() != y.axons.size() ||
      x.loci.size() != y.loci.size()) {
    return false;
  }
  for (std::size_t i = 0; i < x.morphology.loci.size(); ++i) {
    if (x.morphology.loci[i].nodeId != y.morphology.loci[i].nodeId ||
        x.morphology.loci[i].type != y.morphology.loci[i].type) {
      return false;
    }
  }
  for (std::size_t i = 0; i < x.loci.size(); ++i) {
    const evolab::LocusGenes& p = x.loci[i];
    const evolab::LocusGenes& q = y.loci[i];
    if (p.activationBias != q.activationBias || p.tasteRadiusFactor != q.tasteRadiusFactor ||
        p.startingStore != q.startingStore ||
        p.energyRegister.templates.size() != q.energyRegister.templates.size()) {
      return false;
    }
  }
  for (std::size_t i = 0; i < x.axons.size(); ++i) {
    const evolab::AxonGenes& p = x.axons[i];
    const evolab::AxonGenes& q = y.axons[i];
    if (p.srcLocusId != q.srcLocusId || p.dstLocusId != q.dstLocusId ||
        p.feedWeightGene != q.feedWeightGene ||
        std::fabs(p.boneRestLength - q.boneRestLength) > angleTol) {
      return false;
    }
    if (!seated(p.srcLocusId, p.dstLocusId) &&
        (std::fabs(normalizeAngle(p.boneAngle - q.boneAngle)) > angleTol ||
         p.srcSocket != q.srcSocket || p.dstSocket != q.dstSocket)) {
      return false;
    }
  }
  return x.organism.tumbleChiralityBias == y.organism.tumbleChiralityBias &&
         x.organism.forgetTicks == y.organism.forgetTicks &&
         x.fruiting.cord.restLength == y.fruiting.cord.restLength &&
         x.fruiting.cord.exitSocket == y.fruiting.cord.exitSocket &&
         x.fruiting.buildOrder == y.fruiting.buildOrder;
}

bool sameOtherGenes(const Genome& x, const Genome& y) {
  return sameOtherGenes(x, y, [](std::uint32_t, std::uint32_t) { return false; });
}

// The new locus (the last in the morphology) sits clear in the planned layout, and each of its
// bones agrees with where its two cells are laid out.
void requireSeatedClear(const Genome& g) {
  const std::uint32_t id = g.morphology.loci.back().nodeId;
  evolab::Organism lay;
  REQUIRE(evolab::plannedLayout(g, g.morphology.loci.front().nodeId, lay));
  const evolab::SkeletonNode* cell = lay.findNode(id);
  REQUIRE(cell != nullptr);
  for (const evolab::SkeletonNode& n : lay.nodes) {
    if (n.id != id) {
      CHECK(std::hypot(n.worldX - cell->worldX, n.worldZ - cell->worldZ) >= kDiameter - kTouch);
    }
  }
  CHECK(evolab::newCellClear(lay, id, kCell));
  for (const evolab::AxonGenes& a : g.axons) {
    if ((a.srcLocusId != id && a.dstLocusId != id) || a.srcLocusId == a.dstLocusId) {
      continue;
    }
    const evolab::SkeletonNode* s = lay.findNode(a.srcLocusId);
    const evolab::SkeletonNode* d = lay.findNode(a.dstLocusId);
    REQUIRE(s != nullptr);
    REQUIRE(d != nullptr);
    // The bone is written in its source cell's frame (D98).
    const float turn = evolab::localToLinkTurn(evolab::cellSocketFrame(*s), a.boneAngle);
    CHECK(std::fabs(s->worldX + std::sin(turn) * a.boneRestLength - d->worldX) < 1.0e-3f);
    CHECK(std::fabs(s->worldZ + std::cos(turn) * a.boneRestLength - d->worldZ) < 1.0e-3f);
  }
}

}  // namespace

TEST_CASE("hand 1: the handedness gene is organism-wide, right at gen-0, copied exactly with the "
          "entropy off and flipped at about the entropy rate with it on",
          "[handedness][genome][part][gate1]") {
  Gen0 room;
  const evolab::Organism& camper = room.camper();
  CHECK(camper.handedness == Handedness::Right);
  const Genome germ = evolab::extractGenome(camper);
  CHECK(germ.organism.handedness == Handedness::Right);

  SECTION("round trip: body -> genome -> body") {
    evolab::Organism left = camper;
    left.handedness = Handedness::Left;
    const Genome g = evolab::extractGenome(left);
    CHECK(g.organism.handedness == Handedness::Left);
    CHECK(evolab::buildBodyFromGenome(g).handedness == Handedness::Left);
    // Steering is a separate gene.
    CHECK(g.organism.tumbleChiralityBias == camper.tumbleChiralityBias);
  }

  SECTION("entropy off: an exact copy") {
    const evolab::GenomeCopyRates off{0.0f, 0.0f};
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      const Genome source = withHand(germ, hand);
      int changed = 0;
      for (int k = 0; k < 1000; ++k) {
        evolab::Rng rng(static_cast<std::uint64_t>(k + 1));
        changed += evolab::copyGenomeWithEntropy(source, rng, off).organism.handedness != hand;
      }
      CHECK(changed == 0);
    }
  }

  SECTION("entropy on: flips at the rate, both ways") {
    constexpr int kCopies = 10000;  // per hand; sd of the fraction 0.0017
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      const Genome source = withHand(germ, hand);
      int flipped = 0;
      for (int k = 0; k < kCopies; ++k) {
        evolab::Rng rng(static_cast<std::uint64_t>(50000 + k));
        flipped +=
            evolab::copyGenomeWithEntropy(source, rng, evolab::worldCopyRates(evolab::kEntropyRate))
                .organism.handedness != hand;
      }
      const double fraction = static_cast<double>(flipped) / kCopies;
      std::cout << "[hand 1] from " << (hand == Handedness::Right ? "right" : "left")
                << ": flipped " << flipped << " of " << kCopies << " (" << fraction << ")\n";
      CHECK(fraction > evolab::kEntropyRate - 0.006);
      CHECK(fraction < evolab::kEntropyRate + 0.006);
    }
  }

  SECTION("the hand moves no draw, and the two hands give the same genes: each cell's count "
          "runs with its hand, so every seating of the copy is the mirror of the other's") {
    // Until D98 (2026-11-28) the two hands seated a new locus or a migrating bond in opposite
    // directions of one body-frame count, so this compared the other genes only, with no locus
    // added and the migrated bonds left out. Since D98 every seating runs along the cell's own
    // count in its own (mirrored) geometry: the copies are the same genes, sockets exactly, bone
    // turns and the straight bones of an added locus to float rounding (1e-5: the mirrored
    // arithmetic rounds differently).
    int compared = 0;
    int withMigration = 0;
    int withAdded = 0;
    for (int k = 0; k < 300; ++k) {
      evolab::Rng r1(static_cast<std::uint64_t>(900 + k));
      evolab::Rng r2(static_cast<std::uint64_t>(900 + k));
      const Genome a = evolab::copyGenomeWithEntropy(withHand(germ, Handedness::Right), r1,
                                                     evolab::worldCopyRates(evolab::kEntropyRate));
      const Genome b = evolab::copyGenomeWithEntropy(withHand(germ, Handedness::Left), r2,
                                                     evolab::worldCopyRates(evolab::kEntropyRate));
      // One flip draw, shared: either both flipped or neither.
      CHECK((a.organism.handedness != Handedness::Right) ==
            (b.organism.handedness != Handedness::Left));
      CHECK(r1.unit() == r2.unit());
      ++compared;
      bool migrated = false;
      for (const evolab::AxonGenes& x : germ.axons) {
        migrated = migrated || socketAt(a, x.srcLocusId, x.dstLocusId) !=
                                   socketAt(germ, x.srcLocusId, x.dstLocusId);
      }
      withMigration += migrated ? 1 : 0;
      withAdded += a.morphology.loci.size() > germ.morphology.loci.size() ? 1 : 0;
      CHECK(sameOtherGenes(a, b, [](std::uint32_t, std::uint32_t) { return false; }, 1.0e-5f));
      for (std::size_t i = 0; i < a.loci.size() && i < b.loci.size(); ++i) {
        CHECK(a.loci[i].socketTypes == b.loci[i].socketTypes);
      }
    }
    std::cout << "[hand 1] draws: compared " << compared << ", with a migrated bond "
              << withMigration << ", with a locus added " << withAdded << '\n';
    CHECK(compared == 300);
  }
}

TEST_CASE("hand 2: a duplicated or inserted locus is seated at the nearest socket with room, "
          "around the clock from the source's socket in the genome's hand",
          "[handedness][genome][growth][part][gate1]") {
  Gen0 room;
  // An exact copy of the gen-0 genome: the planned kite (D79, 2026-11-27), M forward, P west of
  // it, C east, A south. Since D98 every cell counts from its attachment (literals here were P:
  // M 1, C 2, A 3, the body frame's count); P's neighbours sit in the sockets of P that point at
  // them, and its bond to the cell it hangs off is its socket 0.
  const Genome germ = evolab::extractGenome(room.camper());
  evolab::Organism lay;
  REQUIRE(evolab::plannedLayout(germ, M, lay));
  {
    const evolab::SkeletonNode& p = *lay.findNode(P);
    const evolab::SocketFrame frame = evolab::cellSocketFrame(p);
    for (const std::uint32_t nb : {M, C, A}) {
      const evolab::SkeletonNode& n = *lay.findNode(nb);
      CHECK(sameAngleTol(evolab::socketLinkTurn(frame, socketAt(germ, P, nb)),
                         std::atan2(n.worldX - p.worldX, n.worldZ - p.worldZ), 0.05f));
    }
    const evolab::GenomeFrames frames = evolab::genomeFrames(germ);  // outlives f (QA M-7)
    const evolab::LocusFrame* f = evolab::findLocusFrame(frames, P);
    REQUIRE(f != nullptr);
    CHECK(socketAt(germ, P, f->parentId) == 0);
  }

  SECTION("a duplicate of any kite cell is seated by the cell alone; its axons blocked by the "
          "diamond end at the cell that blocks them") {
    // D67 stands for the cell itself (D99, 2026-11-28): the duplicate needs a socket of its attach
    // cell with room for it and its seat bone; its other axons grow by ray cast at placement. A
    // duplicate copies its source's wiring (three neighbours), and wherever it sits round the
    // diamond one of its straight bones to the other two runs across a cell of it (e.g. M's
    // duplicate off P: its bone to C crosses P). Until D99 every bone had to be clear, so every
    // duplication of a kite cell was lost (this section asserted that).
    for (const std::uint32_t source : {M, A, P, C}) {
      for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
        CAPTURE(source, static_cast<int>(hand));
        Genome g = withHand(germ, hand);
        evolab::Rng rng(3);
        REQUIRE(evolab::duplicateGenomeLocus(g, source, rng));
        REQUIRE(g.morphology.loci.size() == germ.morphology.loci.size() + 1);
        const std::uint32_t dup = g.morphology.loci.back().nodeId;
        // Seated clear: a diameter from every planned cell.
        evolab::Organism planned;
        REQUIRE(evolab::plannedLayout(g, M, planned));
        const evolab::SkeletonNode* cell = planned.findNode(dup);
        REQUIRE(cell != nullptr);
        for (const evolab::SkeletonNode& n : planned.nodes) {
          if (n.id != dup) {
            CHECK(std::hypot(n.worldX - cell->worldX, n.worldZ - cell->worldZ) >= kDiameter - kTouch);
          }
        }
        // Grown at the plan: every axon of the duplicate reaches its target or stops at the first
        // cell in its way (a gen-0 cell has no free junction, so none bonds there), and at least
        // one is blocked.
        std::vector<evolab::AxonGrowthResult> growth;
        evolab::growGenomeAtPlan(g, &growth);
        int blocked = 0;
        for (std::size_t i = 0; i < g.axons.size(); ++i) {
          const evolab::AxonGenes& a = g.axons[i];
          if (a.srcLocusId != dup && a.dstLocusId != dup) {
            continue;
          }
          CAPTURE(a.srcLocusId, a.dstLocusId);
          REQUIRE(growth[i].grown);
          CHECK(growth[i].outcome != evolab::AxonGrowthOutcome::Nothing);
          CHECK(growth[i].outcome != evolab::AxonGrowthOutcome::OtherCell);
          if (growth[i].outcome == evolab::AxonGrowthOutcome::Surface) {
            ++blocked;
            CHECK(growth[i].hitNodeId != a.dstLocusId);
            CHECK(growth[i].grownLength < a.boneRestLength);
          }
        }
        CHECK(blocked >= 1);
      }
    }
  }

  SECTION("an inserted locus: the rule, from the socket nearest its drawn bone (socket 0)") {
    // The drawn bone (within 0.35 rad of 0) names P's socket 0 (since D98 the socket toward the
    // cell P hangs off, so held); the search runs along P's count (right: clockwise) to the first
    // socket that is empty with room for a cell one nominal bone out. Expected here by that rule
    // on the planned layout (until D98 literals of the body-frame count: right 7, left 5). The
    // left-handed genome is the mirror body, so it seats on the same socket of its own count.
    const evolab::SkeletonNode* at = lay.findNode(P);
    REQUIRE(at != nullptr);
    const float len = evolab::nominalBoneLength(kCell);
    std::uint8_t expected = evolab::kNoSocket;
    int skipped = 0;
    for (int k = 0; k < 8 && expected == evolab::kNoSocket; ++k) {
      const std::uint8_t s = evolab::socketAlongCount(0, k, evolab::kRegisterSocketCount);
      const float a = evolab::socketLinkTurn(evolab::cellSocketFrame(*at), s);
      if (evolab::socketEmpty(lay, P, s) &&
          evolab::growthSpotClear(lay, P, at->worldX + std::sin(a) * len,
                                  at->worldZ + std::cos(a) * len, kCell)) {
        expected = s;
      } else {
        ++skipped;
      }
    }
    REQUIRE(expected != evolab::kNoSocket);
    CHECK(skipped >= 1);  // socket 0 holds the attachment
    std::cout << "[hand 2] insertion off P: socket " << static_cast<int>(expected) << " of P's count, "
              << skipped << " skipped\n";
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      Genome g = withHand(germ, hand);
      evolab::Rng rng(11);
      REQUIRE(evolab::insertGenomeLocus(g, P, rng));
      const std::uint32_t id = g.morphology.loci.back().nodeId;
      const evolab::AxonGenes& bone = g.axons.back();
      CHECK(bone.srcLocusId == P);
      CHECK(bone.dstLocusId == id);
      CHECK(bone.boneMuscle);
      CHECK(bone.srcSocket == expected);
      CHECK(sameAngle(bone.boneAngle, evolab::socketLocalTurn(expected, evolab::kRegisterSocketCount)));  // in P's frame
      CHECK(bone.dstSocket == 0);  // the new cell counts from P: its end there is its socket 0
      requireSeatedClear(g);
      // normaliseAxonSockets finds nothing to move.
      Genome normalised = g;
      evolab::normaliseAxonSockets(normalised);
      for (std::size_t i = 0; i < g.axons.size(); ++i) {
        CHECK(normalised.axons[i].srcSocket == g.axons[i].srcSocket);
        CHECK(normalised.axons[i].dstSocket == g.axons[i].dstSocket);
      }
    }
  }
}

TEST_CASE("hand 3: with no socket with room the duplication or insertion is lost",
          "[handedness][genome][growth][part][gate1]") {
  // A star in the genome: a computer X with four neighbours on its sockets 0, 2, 4, 6 (each a
  // nominal bone). Its free sockets 1, 3, 5, 7 lie between two neighbours, 0.96 from each: no
  // room. A neighbour's only edge is to X, so its duplicate is seated on X, and so is a locus
  // inserted off X.
  Genome g;
  g.morphology.loci.push_back({1, NeuronType::Computer});
  const NeuronType arms[] = {NeuronType::Mouth, NeuronType::Perceptor, NeuronType::Actuator,
                             NeuronType::Mouth};
  for (std::uint32_t k = 0; k < 4; ++k) {
    g.morphology.loci.push_back({2 + k, arms[k]});
  }
  for (const evolab::StemLocusSpec& locus : g.morphology.loci) {
    evolab::LocusGenes genes;
    genes.locusId = locus.nodeId;
    genes.startingStore = 0.0f;
    g.loci.push_back(genes);
  }
  for (std::uint32_t k = 0; k < 4; ++k) {
    const auto socket = static_cast<std::uint8_t>(2 * k);
    evolab::AxonGenes out = evolab::axonGenesAtSeed();
    out.srcLocusId = 1;
    out.dstLocusId = 2 + k;
    out.boneAngle = normalizeAngle(evolab::hubSocketAngleRad(0.0f, socket));
    out.srcSocket = socket;
    out.dstSocket = static_cast<std::uint8_t>((socket + 4) % 8);
    evolab::AxonGenes in = out;
    std::swap(in.srcLocusId, in.dstLocusId);
    std::swap(in.srcSocket, in.dstSocket);
    in.boneAngle = normalizeAngle(out.boneAngle + 3.14159265f);
    g.axons.push_back(out);
    g.axons.push_back(in);
  }
  evolab::normaliseBuildOrder(g);
  // Authored above in the body frame's count (socket k at k x 45 degrees, an anticlockwise count
  // from north for every cell); since D98 a genome holds each cell in its own frame, so it is
  // rewritten in those frames, keeping the geometry (as gen0KiteGenome is).
  {
    evolab::GenomeFrames authored;
    for (const evolab::StemLocusSpec& locus : g.morphology.loci) {
      authored.push_back(
          {locus.nodeId, 0u, evolab::SocketFrame{0.0f, evolab::testsupport::bodyFrameCountHand()}});
    }
    g.organism.handedness = Handedness::Right;
    evolab::reanchorGenome(g, authored);
  }
  evolab::Organism lay;
  REQUIRE(evolab::plannedLayout(g, 1, lay));
  REQUIRE(lay.nodes.size() == 5);
  for (std::uint8_t s = 1; s < 8; s += 2) {
    REQUIRE(evolab::socketEmpty(lay, 1, s));
    const float a = evolab::hubSocketAngleRad(0.0f, s);
    const float len = evolab::nominalBoneLength(kCell);
    CHECK_FALSE(evolab::growthSpotClear(lay, 1, std::sin(a) * len, std::cos(a) * len, kCell));
  }
  for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
    for (std::uint32_t source = 2; source <= 5; ++source) {
      Genome copy = withHand(g, hand);
      evolab::Rng rng(5);
      CHECK_FALSE(evolab::duplicateGenomeLocus(copy, source, rng));
      CHECK(copy.morphology.loci.size() == g.morphology.loci.size());
      CHECK(copy.loci.size() == g.loci.size());
      CHECK(copy.axons.size() == g.axons.size());
    }
    Genome copy = withHand(g, hand);
    evolab::Rng rng(5);
    CHECK_FALSE(evolab::insertGenomeLocus(copy, 1, rng));
    CHECK(copy.morphology.loci.size() == g.morphology.loci.size());
    CHECK(copy.axons.size() == g.axons.size());
  }
  // The same cell with one arm fewer has room (the arm's socket, body-frame 6, is now empty and
  // clear): the duplicate of the arm on body-frame socket 0 is seated there. Right: one step along
  // X's count (no room), then the next. Since D98 the left-handed genome is the mirror body and
  // counts the other way, so it seats on the same socket of its own count (the mirror direction);
  // until D98 left searched 1, 2, ... through the same body and also reached 6.
  const std::uint8_t freed = socketAt(g, 1, 5);
  CHECK(sameAngle(evolab::socketLinkTurn(evolab::cellSocketFrame(*lay.findNode(1)), freed),
                  evolab::hubSocketAngleRad(0.0f, 6)));
  Genome three = g;
  three.axons.erase(std::remove_if(three.axons.begin(), three.axons.end(),
                                   [](const evolab::AxonGenes& a) {
                                     return a.srcLocusId == 5 || a.dstLocusId == 5;
                                   }),
                    three.axons.end());
  three.morphology.loci.pop_back();
  three.loci.pop_back();
  evolab::normaliseBuildOrder(three);
  for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
    Genome copy = withHand(three, hand);
    evolab::Rng rng(5);
    REQUIRE(evolab::duplicateGenomeLocus(copy, 2, rng));
    CHECK(socketAt(copy, 1, copy.morphology.loci.back().nodeId) == freed);
    requireSeatedClear(copy);
  }
}

TEST_CASE("hand 4: socket ties run along the cell's count; the gen-0 kite seats as its genome "
          "says",
          "[handedness][push][part][gate1]") {
  // D98: a tie is broken in the cell's own count (the candidate further along it), so the hand
  // enters only through the frame. In local turns: exactly between sockets 0 and 1 takes 1; a bone
  // at 0 with socket 0 held takes 1 before 7; not a tie: the nearest.
  constexpr std::size_t kBase = evolab::kRegisterSocketCount;
  const evolab::SocketMask none(kBase, false);
  const float between = evolab::kWorldHubSocketSeparationRad * 0.5f;
  CHECK(evolab::nearestFreeSocket(between, kBase, &none) == 1);
  evolab::SocketMask held0(kBase, false);
  held0[0] = true;
  CHECK(evolab::nearestFreeSocket(0.0f, kBase, &held0) == 1);
  CHECK(evolab::nearestFreeSocket(0.1f, kBase, &none) == 0);
  CHECK(evolab::socketAlongCount(0, 1, evolab::kRegisterSocketCount) == 1);
  CHECK(evolab::socketAlongCount(0, -1, evolab::kRegisterSocketCount) == 7);
  // In the link frame (a cell whose socket 0 points along turn 0): D67's rule. Right-handed, a
  // bone exactly between 0 and 45 degrees clockwise takes the clockwise socket (turn +45 degrees:
  // clockwise runs right, north -> east), left-handed the anticlockwise one; a held socket 0
  // sends right clockwise, left anticlockwise.
  for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
    CAPTURE(static_cast<int>(hand));
    const evolab::SocketFrame frame{0.0f, hand};
    const float sign = evolab::countSign(hand);
    const std::uint8_t tie = evolab::nearestFreeSocket(
        evolab::linkToLocalTurn(frame, sign * evolab::kWorldHubSocketSeparationRad * 0.5f), kBase,
        &none);
    CHECK(sameAngle(evolab::socketLinkTurn(frame, tie), sign * evolab::kWorldHubSocketSeparationRad));
    const std::uint8_t pass =
        evolab::nearestFreeSocket(evolab::linkToLocalTurn(frame, 0.0f), kBase, &held0);
    CHECK(sameAngle(evolab::socketLinkTurn(frame, pass), sign * evolab::kWorldHubSocketSeparationRad));
  }
  // Clockwise runs right (Paul, 2026-11-28): north -> east on the body's own compass, a positive
  // turn of the link frame; widdershins runs left.
  CHECK(evolab::countSign(Handedness::Right) == 1.0f);
  CHECK(evolab::countSign(Handedness::Left) == -1.0f);

  Gen0 room;
  const auto socketOf = [](const evolab::Organism& o, std::uint32_t cell, std::uint32_t nb) {
    const evolab::NeuralAxon* a = o.findNeuralAxon(cell, nb);
    REQUIRE(a != nullptr);
    return evolab::axonEndSocket(*a, cell);
  };
  // The gen-0 kite's table (D79, 2026-11-27), by physical direction: the old body-frame socket
  // numbers (socket k at k x 45 degrees from the body's forward). Every bond sits in the socket of
  // its cell that points that way, and in the genome's socket (each cell counts from its
  // attachment since D98, so the numbers are the genome's, not these).
  struct Row {
    std::uint32_t cell;
    std::uint32_t nb;
    int bodyFrameSocket;
  };
  const Row table[] = {{M, C, 3}, {M, A, 4}, {M, P, 5}, {A, M, 0}, {A, C, 1}, {A, P, 7},
                       {P, M, 1}, {P, C, 2}, {P, A, 3}, {C, A, 5}, {C, P, 6}, {C, M, 7}};
  const Genome kite = evolab::gen0KiteGenome();
  const evolab::Organism& right = room.camper();
  REQUIRE(right.handedness == Handedness::Right);
  for (const Row& r : table) {
    CAPTURE(r.cell, r.nb);
    const std::uint8_t socket = socketOf(right, r.cell, r.nb);
    CHECK(socket == socketAt(kite, r.cell, r.nb));
    CHECK(sameAngle(evolab::socketLinkTurn(evolab::cellSocketFrame(*right.findNode(r.cell)), socket),
                    evolab::hubSocketAngleRad(0.0f, static_cast<std::uint8_t>(r.bodyFrameSocket))));
  }
  // Re-seating the right-handed body gives the same table (the spawn seated it so).
  evolab::Organism reseated = room.camper();
  evolab::seatAxonSocketsFromAssembly(reseated);
  for (const Row& r : table) {
    CHECK(socketOf(reseated, r.cell, r.nb) == socketOf(right, r.cell, r.nb));
  }
}

TEST_CASE("hand 5: 2,000 gen-0 bud copies: every added locus has room in the child's planned "
          "layout with the placenta in it; nothing is seated on the placenta's spot",
          "[handedness][growth][budding][part][.aspire]") {
  Gen0 room;
  const evolab::Organism& parent = room.camper();
  const Genome germ = evolab::extractGenome(parent);
  std::uint32_t germMax = 0;
  for (const evolab::StemLocusSpec& l : germ.morphology.loci) {
    germMax = std::max(germMax, l.nodeId);
  }
  int copiesAdding = 0;
  int addedLoci = 0;
  int addedUnclear = 0;
  int blockedPlans = 0;
  int blockedOnAddedLocus = 0;
  int blockedOnPlacenta = 0;
  int blockedDisconnected = 0;
  int flips = 0;
  int typeFlips = 0;
  int bondsReseated = 0;
  int bondsFailed = 0;
  int copiesWithFailedBond = 0;
  // Copies left with no bud site at all.
  int copiesWithoutBudSite = 0;
  // In copies where something removed after the seating changed the layout: a bond that failed
  // (D72), or a locus or axon deletion drawn later in the same copy.
  int addedUnclearAfterFailure = 0;
  int blockedWithFailedBond = 0;
  // Blocked plans with no failed bond, no removal after the seating and a bone to a built cell:
  // nothing the copy did explains the block.
  int blockedUnexplained = 0;
  // Since 2026-11-27 (e) the forced start picks its bud site before the copy, so the copy knows
  // where the placenta will be: the gen-0 computer's bud site (read off the body: its socket in
  // the computer's own count since D98; it was the literal 2).
  const evolab::PlacentaPlan placenta{
      true, evolab::testsupport::budSiteSocket(parent, parent.computerNodeId)};
  for (int seed = 1; seed <= 2000; ++seed) {
    evolab::Organism m = parent;
    evolab::Rng rng(static_cast<std::uint64_t>(seed));
    evolab::ParthenogenesisPassOptions options;
    options.forceBudStart = true;
    bool failedBond = false;
    bool swungLimb = false;
    {
      // The same copy as the start makes (the copy is its first draw), with its report.
      evolab::Rng same(static_cast<std::uint64_t>(seed));
      evolab::GenomeCopyReport report;
      evolab::copyGenomeWithEntropy(germ, same, evolab::worldCopyRates(evolab::kEntropyRate),
                                    placenta, &report);
      failedBond = report.bondsFailed > 0;
      // A limb swung by a socket-count change (D100, 2026-11-28) is the same kind of change.
      swungLimb = report.limbsSwung > 0 || report.limbsSwungByCount > 0;
      typeFlips += report.socketTypeFlips;
      bondsReseated += report.bondsReseated;
      bondsFailed += report.bondsFailed;
      copiesWithFailedBond += report.bondsFailed > 0 ? 1 : 0;
    }
    REQUIRE(evolab::initiateBud(m, m.computerNodeId, kCell, 0, evolab::kEntropyRate, rng, options));
    REQUIRE(m.buds.front().hubNodeId == m.computerNodeId);
    REQUIRE(m.findNeuralAxonById(m.buds.front().cordAxonId)->srcSocket == placenta.hubSocket);
    const Genome g = m.buds.front().genome;
    flips += g.organism.handedness != germ.organism.handedness;
    copiesWithoutBudSite +=
        std::none_of(g.loci.begin(), g.loci.end(), [](const evolab::LocusGenes& l) {
          return std::find(l.socketTypes.begin(), l.socketTypes.end(),
                           evolab::SocketType::BudSite) != l.socketTypes.end();
        })
            ? 1
            : 0;

    // The guarantee of the rule: in the child's own planned layout, with the placenta in it,
    // every locus the copy added is a diameter clear of every other cell (the placenta included),
    // and it and its bones overlap nothing. A bond that fails later in the same copy (D72), or a
    // locus or axon deletion drawn after the seating, can change the layout (counted apart).
    std::size_t germAxonsKept = 0;
    bool germLociKept = true;
    for (const evolab::StemLocusSpec& l : germ.morphology.loci) {
      germLociKept = germLociKept && evolab::genomeLocus(g, l.nodeId) != nullptr;
    }
    for (const evolab::AxonGenes& a : g.axons) {
      germAxonsKept += a.srcLocusId <= germMax && a.dstLocusId <= germMax ? 1 : 0;
    }
    // A limb swung by a migrating attachment bond (2026-11-28, Paul) moves cells after the
    // seating too; room for it is judged at placement, where a blocked step waits.
    const bool removedAfter =
        failedBond || swungLimb || !germLociKept || germAxonsKept < germ.axons.size();
    evolab::Organism lay;
    REQUIRE(evolab::plannedLayout(g, g.fruiting.buildOrder.front(), lay, placenta));
    bool adds = false;
    for (const evolab::StemLocusSpec& l : g.morphology.loci) {
      if (l.nodeId <= germMax) {
        continue;
      }
      adds = true;
      ++addedLoci;
      const evolab::SkeletonNode* cell = lay.findNode(l.nodeId);
      // D67 stands for the cell itself (D99, 2026-11-28): the cell and its seat (its bones to the
      // cell it hangs off) must have room; its other axons grow by ray cast at placement, so they
      // are left out of the room test (until 2026-11-28 every bone of the cell was in it).
      Genome seatOnly = g;
      {
        const evolab::GenomeFrames frames = evolab::genomeFrames(g);  // outlives f (QA M-7)
        const evolab::LocusFrame* f = evolab::findLocusFrame(frames, l.nodeId);
        const std::uint32_t attach = f != nullptr ? f->parentId : 0u;
        std::erase_if(seatOnly.axons, [&](const evolab::AxonGenes& a) {
          const bool mine = a.srcLocusId == l.nodeId || a.dstLocusId == l.nodeId;
          const bool seat = (a.srcLocusId == l.nodeId && a.dstLocusId == attach) ||
                            (a.dstLocusId == l.nodeId && a.srcLocusId == attach);
          return mine && !seat;
        });
      }
      evolab::Organism seatLay;
      REQUIRE(evolab::plannedLayout(seatOnly, seatOnly.fruiting.buildOrder.front(), seatLay,
                                    placenta));
      bool clear = cell != nullptr && evolab::newCellClear(seatLay, l.nodeId, kCell);
      for (const evolab::SkeletonNode& n : lay.nodes) {
        if (cell != nullptr && n.id != l.nodeId &&
            std::hypot(n.worldX - cell->worldX, n.worldZ - cell->worldZ) < kDiameter - kTouch) {
          clear = false;
        }
      }
      (removedAfter ? addedUnclearAfterFailure : addedUnclear) += clear ? 0 : 1;
    }
    copiesAdding += adds ? 1 : 0;

    // Gestation, statically (the 2026-11-27 (a) measurement): the parent at rest, the placenta
    // given every step's store, every step tried.
    const std::uint32_t placentaId = m.buds.front().placentaNodeId;
    bool blocked = false;
    while (!evolab::budPlanComplete(m.buds.front())) {
      m.findNode(placentaId)->store.assign(2000000, evolab::kNeuronConfidenceNeutral);
      if (!evolab::tryBuildStep(m, 0, evolab::kEntropyRate, rng, &blocked)) {
        break;
      }
    }
    if (!blocked) {
      continue;
    }
    ++blockedPlans;
    blockedWithFailedBond += failedBond ? 1 : 0;
    const evolab::BudState& bud = m.buds.front();
    const std::uint32_t locus = g.fruiting.buildOrder[bud.nextStep];
    blockedOnAddedLocus += locus > germMax ? 1 : 0;
    // Where the step would put the cell (planNextStep's rule, planBuildAttach: off the built cell
    // whose edge, the mean of the plan's bones on the pair, is shortest; along their mean
    // direction, each bone read in its source cell's frame, D98). Until D98 this test summed the
    // bone turns itself, as turns of one body frame.
    const auto builtNode = [&](std::uint32_t nb) -> std::uint32_t {
      for (std::size_t i = 0; i < g.morphology.loci.size(); ++i) {
        if (g.morphology.loci[i].nodeId == nb) {
          const std::uint32_t id = bud.builtNodeIds[i];
          return id != 0 && m.findNode(id) != nullptr && m.findNode(id)->alive ? id : 0u;
        }
      }
      return 0u;
    };
    const evolab::BuildAttach best = evolab::planBuildAttach(g, locus, builtNode);
    if (!best.found) {
      // No plan bone reaches a built cell: the locus hangs off the placenta along the cord,
      // which is the first cell's spot (a plan left in pieces, e.g. by a bond that failed).
      ++blockedDisconnected;
      continue;
    }
    blockedUnexplained += failedBond || removedAfter ? 0 : 1;
    const float length = best.restLength;
    // In the child's frame (D88, 2026-11-27): the parent's turned by the direction of the
    // placenta's planned feed socket + pi (D122, 2026-11-29; was the cord's direction, the same
    // for the seeded feed socket), so the child's north points back to the placenta.
    const evolab::SkeletonNode* attach = m.findNode(best.attachNodeId);
    const evolab::SkeletonNode* placenta = m.findNode(placentaId);
    REQUIRE(attach != nullptr);
    REQUIRE(placenta != nullptr);
    REQUIRE(bud.placentaFeedSocket < evolab::socketCount(*placenta));
    const float childFrame = normalizeAngle(
        evolab::socketLinkTurn(evolab::cellSocketFrame(*placenta), bud.placentaFeedSocket) +
        3.14159265f);
    const float turn = normalizeAngle(best.turn + childFrame);
    const float dir = evolab::frameTurnToWorldDirection(m, best.attachNodeId, turn);
    const float x = attach->worldX + std::sin(dir) * length;
    const float z = attach->worldZ + std::cos(dir) * length;
    blockedOnPlacenta += std::hypot(placenta->worldX - x, placenta->worldZ - z) < kDiameter ? 1 : 0;
  }
  std::cout << "[hand 5] copies adding a locus " << copiesAdding << ", loci added " << addedLoci
            << ", added without room for the cell and its seat " << addedUnclear
            << "; gestation: plans with a "
            << "blocked step " << blockedPlans << " (was 104, then 28), on an added locus "
            << blockedOnAddedLocus << ", spot on the placenta " << blockedOnPlacenta
            << ", locus with no bone to a built cell " << blockedDisconnected << "; hand flips "
            << flips << "; socket-type flips " << typeFlips << ", bonds re-seated "
            << bondsReseated << " (was 78), bonds failed " << bondsFailed << " (in "
            << copiesWithFailedBond << " copies; was 663 in 583)"
            << "; added loci unclear after a later removal or a limb swing " << addedUnclearAfterFailure
            << "; blocked plans with a failed bond " << blockedWithFailedBond << ", without "
            << blockedPlans - blockedWithFailedBond << " (blocked plans were 240 before the "
            << "migration); copies with no bud site " << copiesWithoutBudSite
            << " (76 from (g) to (h), when the vacated socket kept its mutated type)"
            << "; blocked plans not explained by a failed bond, a later removal, a limb swing or a "
            << "disconnected step " << blockedUnexplained << '\n';
  CHECK(addedLoci > 50);
  CHECK(addedUnclear == 0);
  // With the placenta in the planned layout (2026-11-27 (e)), no locus is seated where the
  // placenta sits during gestation (before: all 28 blocked plans were).
  CHECK(blockedOnPlacenta == 0);
  // What the seating left blocked is gone: a plan with no failed bond blocks only where an axon
  // deletion put a tree bone across a cell or left a step with no bone to a built cell (before:
  // 28, every one on the placenta). Until 2026-11-28 this was a ratchet against a past count
  // (blockedPlans - blockedWithFailedBond < 28); it now asserts the explanation itself: every
  // blocked plan has a failed bond, a removal after the seating, or a step with no bone to a
  // built cell (audit 2026-11-27).
  CHECK(blockedUnexplained == 0);
  // Type mutation (D71, D72): before 2026-11-27 (g) a mutated junction re-seated only onto an
  // empty junction, gen-0 cells have none spare, and 663 bonds failed in 583 copies, leaving 240
  // plans with a step the factory could not place (this asserted bondsFailed > 0). Since (g) the
  // bond migrates to the nearest socket with room of any type, and every gen-0 cell has one, so
  // no bond fails and no plan is blocked by a failed bond.
  CHECK(bondsReseated > 0);
  CHECK(bondsFailed == 0);
  CHECK(blockedWithFailedBond == 0);
  // From (g) to (h) this asserted that no migration took a cell's only bud site (budSitesTaken
  // 0). D83 (h) has no bud-site preference, and the types swap, so a migration that takes a bud
  // site moves it to the vacated socket: the unit cases in socket 3 check that.
}
