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

#include "support/BudProgram.hpp"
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
        (p.srcSocket != q.srcSocket || p.dstSocket != q.dstSocket)) {  // D185: bones by socket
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
// bones agrees with where its two cells are laid out: its length always, its direction (D185: its
// source socket's) on its seat bond (the bond in the new cell's socket 0). Its other bones run
// along the sockets nearest their straight lines (was: every bone's angle gene on its line).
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
    CHECK(std::fabs(std::hypot(d->worldX - s->worldX, d->worldZ - s->worldZ) - a.boneRestLength) <
          1.0e-3f);
    const bool seat = a.srcLocusId == id ? a.srcSocket == 0 : a.dstSocket == 0;
    if (!seat) {
      continue;
    }
    // The bone is written in its source cell's frame (D98).
    const float turn = evolab::localToLinkTurn(evolab::cellSocketFrame(*s),
                                               evolab::testsupport::geneBoneTurn(g, a));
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

  SECTION("a duplicate of any kite cell is seated by the cell alone; its other axons grow from "
          "their sockets (D185) and some do not reach their targets") {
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
        // Grown at the plan: every axon of the duplicate grows by ray cast from its socket (D99)
        // and none bonds into another cell (a gen-0 cell has no free junction). D185 (Paul
        // 2026-12-04: a bone grows radially out of its socket): the duplicate carries its source's
        // sockets, so its axons other than its seat grow along those sockets in its own frame,
        // not straight at their targets: each reaches its target, stops at the first cell in its
        // way, or grows loose to its reach. (Until D185 each ran straight at its target, by its
        // bone-angle gene, and at least one was blocked by the diamond: that premise was the
        // straight bone.)
        std::vector<evolab::AxonGrowthResult> growth;
        evolab::growGenomeAtPlan(g, &growth);
        int notPlanned = 0;
        for (std::size_t i = 0; i < g.axons.size(); ++i) {
          const evolab::AxonGenes& a = g.axons[i];
          if (a.srcLocusId != dup && a.dstLocusId != dup) {
            continue;
          }
          CAPTURE(a.srcLocusId, a.dstLocusId);
          REQUIRE(growth[i].grown);
          CHECK(growth[i].outcome != evolab::AxonGrowthOutcome::OtherCell);
          if (growth[i].outcome == evolab::AxonGrowthOutcome::Surface) {
            CHECK(growth[i].hitNodeId != a.dstLocusId);
            CHECK(growth[i].grownLength < a.boneRestLength);
          }
          if (growth[i].outcome == evolab::AxonGrowthOutcome::Nothing) {
            CHECK(std::fabs(growth[i].grownLength - a.boneRestLength) <= 1.0e-4f);
          }
          notPlanned += growth[i].outcome != evolab::AxonGrowthOutcome::Target ? 1 : 0;
        }
        CHECK(notPlanned >= 1);  // wherever it sits, some of its source's wiring cannot reach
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
      CHECK(sameAngle(evolab::testsupport::geneBoneTurn(g, bone),
                      evolab::socketLocalTurn(expected, evolab::kRegisterSocketCount)));  // in P's frame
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
    out.srcSocket = socket;
    out.dstSocket = static_cast<std::uint8_t>((socket + 4) % 8);
    evolab::AxonGenes in = out;
    std::swap(in.srcLocusId, in.dstLocusId);
    std::swap(in.srcSocket, in.dstSocket);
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

// "hand 5:..." retired 2026-12-04 (D180: the copy no longer makes that structural
// change); its text is in tests/retired/test_d180_structural_copy.cpp.
