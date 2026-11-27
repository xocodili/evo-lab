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
#include "sim/Genome.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/WorldConstants.hpp"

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

// Every gene the hand must not move when no locus is added (the copy's other genes).
// `seated(src, dst)`: true for an axon whose seating the hand may set (a bond that migrated in
// either copy, 2026-11-27 (g)); its sockets and bone direction are then not compared.
template <typename Seated>
bool sameOtherGenes(const Genome& x, const Genome& y, Seated seated) {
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
        p.feedWeightGene != q.feedWeightGene || p.boneRestLength != q.boneRestLength) {
      return false;
    }
    if (!seated(p.srcLocusId, p.dstLocusId) &&
        (p.boneAngle != q.boneAngle || p.srcSocket != q.srcSocket || p.dstSocket != q.dstSocket)) {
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
    CHECK(std::fabs(s->worldX + std::sin(a.boneAngle) * a.boneRestLength - d->worldX) < 1.0e-3f);
    CHECK(std::fabs(s->worldZ + std::cos(a.boneAngle) * a.boneRestLength - d->worldZ) < 1.0e-3f);
  }
}

}  // namespace

TEST_CASE("hand 1: the handedness gene is organism-wide, right at gen-0, copied exactly with the "
          "entropy off and flipped at about the entropy rate with it on",
          "[handedness][genome]") {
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
        flipped += evolab::copyGenomeWithEntropy(source, rng).organism.handedness != hand;
      }
      const double fraction = static_cast<double>(flipped) / kCopies;
      std::cout << "[hand 1] from " << (hand == Handedness::Right ? "right" : "left")
                << ": flipped " << flipped << " of " << kCopies << " (" << fraction << ")\n";
      CHECK(fraction > evolab::kEntropyRate - 0.006);
      CHECK(fraction < evolab::kEntropyRate + 0.006);
    }
  }

  SECTION("the hand moves no draw: with no locus added, both hands give the same other genes and "
          "leave the stream at the same place") {
    int compared = 0;
    int withMigration = 0;
    for (int k = 0; k < 300; ++k) {
      evolab::Rng r1(static_cast<std::uint64_t>(900 + k));
      evolab::Rng r2(static_cast<std::uint64_t>(900 + k));
      const Genome a = evolab::copyGenomeWithEntropy(withHand(germ, Handedness::Right), r1);
      const Genome b = evolab::copyGenomeWithEntropy(withHand(germ, Handedness::Left), r2);
      // One flip draw, shared: either both flipped or neither.
      CHECK((a.organism.handedness != Handedness::Right) ==
            (b.organism.handedness != Handedness::Left));
      CHECK(r1.unit() == r2.unit());
      if (a.morphology.loci.size() > germ.morphology.loci.size() ||
          b.morphology.loci.size() > germ.morphology.loci.size()) {
        continue;  // an added locus is seated in each hand's own direction
      }
      ++compared;
      // A bond whose junction mutated migrates in each hand's own direction too (2026-11-27 (g):
      // to the nearest socket with room of any type, so it happens in most copies whose junction
      // mutated; before, only onto a spare junction, which gen-0 lacks). Its sockets and bone
      // direction are the seating's; every other gene, its bone length included, must match.
      const auto migrated = [&](std::uint32_t src, std::uint32_t dst) {
        for (const Genome* g : {&a, &b}) {
          if (socketAt(*g, src, dst) != socketAt(germ, src, dst) ||
              socketAt(*g, dst, src) != socketAt(germ, dst, src)) {
            return true;
          }
        }
        return false;
      };
      bool any = false;
      for (const evolab::AxonGenes& x : germ.axons) {
        any = any || migrated(x.srcLocusId, x.dstLocusId);
      }
      withMigration += any ? 1 : 0;
      CHECK(sameOtherGenes(a, b, migrated));
    }
    std::cout << "[hand 1] draws: compared " << compared << ", of which with a migrated bond "
              << withMigration << '\n';
    CHECK(compared > 250);
  }
}

TEST_CASE("hand 2: a duplicated or inserted locus is seated at the nearest socket with room, "
          "around the clock from the source's socket in the genome's hand",
          "[handedness][genome][growth]") {
  Gen0 room;
  // An exact copy of the gen-0 genome: the planned kite (D79, 2026-11-27), M forward, P on its
  // socket 5, C on 3, A on 4. P: M 1, C 2, A 3.
  const Genome germ = evolab::extractGenome(room.camper());
  REQUIRE(socketAt(germ, P, M) == 1);
  REQUIRE(socketAt(germ, P, C) == 2);
  REQUIRE(socketAt(germ, P, A) == 3);
  evolab::Organism lay;
  REQUIRE(evolab::plannedLayout(germ, M, lay));

  SECTION("a duplicate of any kite cell has no socket with room: the duplication is lost") {
    // A duplicate copies its source's wiring: three neighbours, every bone held (D79) and solid
    // against every cell but its own two (D80). Wherever it is seated around its attach cell, one
    // of its straight bones to the other two neighbours runs across a cell of the diamond (e.g.
    // M's duplicate at P 7: its bone to C passes 0.56 from M; A's at C 3: its bone to M runs
    // through C). Under the torpedo the long-range bones closed loops and had no collider, and
    // the duplicates of M and A were seated at P 6 / P 2 and C 2 / C 6; the seating rule itself
    // is tested on the star genomes of hand 3.
    for (const std::uint32_t source : {M, A, P, C}) {
      for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
        CAPTURE(source, static_cast<int>(hand));
        Genome g = withHand(germ, hand);
        evolab::Rng rng(3);
        CHECK_FALSE(evolab::duplicateGenomeLocus(g, source, rng));
        CHECK(g.morphology.loci.size() == germ.morphology.loci.size());
        CHECK(g.loci.size() == germ.loci.size());
        CHECK(g.axons.size() == germ.axons.size());
      }
    }
  }

  SECTION("an inserted locus: the rule, from the socket nearest its drawn bone (socket 0)") {
    // P's socket 0 is empty with no room (0.96 from M). Right: 0, then 7 (room). Left: 0, 1, 2, 3
    // held, 4 (no room: 0.96 from A), then 5. (Torpedo: P's 0 held M; right 7 no room, 6; left 1
    // no room, 2.)
    const evolab::SkeletonNode* at = lay.findNode(P);
    REQUIRE(at != nullptr);
    const float len = evolab::nominalBoneLength(kCell);
    for (const std::uint8_t skipped : {std::uint8_t{0}, std::uint8_t{4}}) {
      REQUIRE(evolab::socketEmpty(lay, P, skipped));
      const float a = evolab::hubSocketAngleRad(0.0f, skipped);
      CHECK_FALSE(evolab::growthSpotClear(lay, P, at->worldX + std::sin(a) * len,
                                          at->worldZ + std::cos(a) * len, kCell));
    }
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      Genome g = withHand(germ, hand);
      evolab::Rng rng(11);
      REQUIRE(evolab::insertGenomeLocus(g, P, rng));
      const std::uint32_t id = g.morphology.loci.back().nodeId;
      const evolab::AxonGenes& bone = g.axons.back();
      CHECK(bone.srcLocusId == P);
      CHECK(bone.dstLocusId == id);
      CHECK(bone.boneMuscle);
      const std::uint8_t expected = hand == Handedness::Right ? 7 : 5;
      CHECK(bone.srcSocket == expected);
      CHECK(sameAngle(bone.boneAngle, evolab::hubSocketAngleRad(0.0f, expected)));
      CHECK(bone.dstSocket == (expected + 4) % 8);  // the new cell's end faces back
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
          "[handedness][genome][growth]") {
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
  // The same cell with one arm fewer has room (socket 6 is now empty and clear): the duplicate of
  // the arm on socket 0 is seated there in both hands. Right: 7 (no room), then 6. Left: 1 (no
  // room), 2 (held), 3 (no room), 4 (held), 5 (no room), then 6.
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
    CHECK(socketAt(copy, 1, copy.morphology.loci.back().nodeId) == 6);
    requireSeatedClear(copy);
  }
}

TEST_CASE("hand 4: socket ties follow the hand; the gen-0 kite seats as its genome says in both "
          "hands",
          "[handedness][push]") {
  const bool none[evolab::kWorldHubSocketCount] = {};
  // Exactly between sockets 0 and 1: right takes 0 (the clockwise one), left 1.
  const float between = evolab::kWorldHubSocketSeparationRad * 0.5f;
  CHECK(evolab::nearestFreeSocket(between, none, Handedness::Right) == 0);
  CHECK(evolab::nearestFreeSocket(between, none, Handedness::Left) == 1);
  // A bone at 0 with socket 0 held: 7 before 1 for right (the old rule), 1 before 7 for left.
  bool held0[evolab::kWorldHubSocketCount] = {};
  held0[0] = true;
  CHECK(evolab::nearestFreeSocket(0.0f, held0, Handedness::Right) == 7);
  CHECK(evolab::nearestFreeSocket(0.0f, held0, Handedness::Left) == 1);
  // Not a tie: the nearest, whatever the hand.
  CHECK(evolab::nearestFreeSocket(0.1f, none, Handedness::Left) == 0);
  CHECK(evolab::handSocketStep(Handedness::Right) == -1);
  CHECK(evolab::handSocketStep(Handedness::Left) == 1);

  Gen0 room;
  const auto socketOf = [](const evolab::Organism& o, std::uint32_t cell, std::uint32_t nb) {
    const evolab::NeuralAxon* a = o.findNeuralAxon(cell, nb);
    REQUIRE(a != nullptr);
    return evolab::axonEndSocket(*a, cell);
  };
  struct Row {
    std::uint32_t cell;
    std::uint32_t nb;
    int right;
    int left;
  };
  // The gen-0 kite's table (D79, 2026-11-27). Every neighbour lies exactly on a socket of its
  // own, so the batch rule meets no tie and the left hand seats the same table. (The torpedo's
  // long-range bones lay along its direct ones, so they tied and the left hand seated the
  // mirror: M: P 4, C 3/5, A 5/3; P: M 0, C 4, A 3/5; C: P 0, M 7/1, A 4; A: C 0, P 7/1, M 1/7.)
  const Row table[] = {{M, C, 3, 3}, {M, A, 4, 4}, {M, P, 5, 5}, {A, M, 0, 0},
                       {A, C, 1, 1}, {A, P, 7, 7}, {P, M, 1, 1}, {P, C, 2, 2},
                       {P, A, 3, 3}, {C, A, 5, 5}, {C, P, 6, 6}, {C, M, 7, 7}};
  evolab::Organism right = room.camper();
  REQUIRE(right.handedness == Handedness::Right);
  for (const Row& r : table) {
    CAPTURE(r.cell, r.nb);
    CHECK(socketOf(right, r.cell, r.nb) == r.right);
  }
  evolab::Organism left = room.camper();
  left.handedness = Handedness::Left;
  evolab::seatAxonSocketsFromAssembly(left);
  for (const Row& r : table) {
    CAPTURE(r.cell, r.nb);
    CHECK(socketOf(left, r.cell, r.nb) == r.left);
  }
  // Re-seating the right-handed body gives the same table (the spawn seated it so).
  evolab::Organism reseated = room.camper();
  evolab::seatAxonSocketsFromAssembly(reseated);
  for (const Row& r : table) {
    CHECK(socketOf(reseated, r.cell, r.nb) == r.right);
  }
}

TEST_CASE("hand 5: 2,000 gen-0 bud copies: every added locus has room in the child's planned "
          "layout with the placenta in it; nothing is seated on the placenta's spot",
          "[handedness][growth][budding]") {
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
  // Since 2026-11-27 (e) the forced start picks its bud site before the copy, so the copy knows
  // where the placenta will be: the gen-0 computer's bud site, socket 2.
  const evolab::PlacentaPlan placenta{true, 2};
  for (int seed = 1; seed <= 2000; ++seed) {
    evolab::Organism m = parent;
    evolab::Rng rng(static_cast<std::uint64_t>(seed));
    evolab::ParthenogenesisPassOptions options;
    options.forceBudStart = true;
    bool failedBond = false;
    {
      // The same copy as the start makes (the copy is its first draw), with its report.
      evolab::Rng same(static_cast<std::uint64_t>(seed));
      evolab::GenomeCopyReport report;
      evolab::copyGenomeWithEntropy(germ, same, {}, placenta, &report);
      failedBond = report.bondsFailed > 0;
      typeFlips += report.socketTypeFlips;
      bondsReseated += report.bondsReseated;
      bondsFailed += report.bondsFailed;
      copiesWithFailedBond += report.bondsFailed > 0 ? 1 : 0;
    }
    REQUIRE(evolab::initiateBud(m, m.computerNodeId, kCell, 0, rng, options));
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
    const bool removedAfter =
        failedBond || !germLociKept || germAxonsKept < germ.axons.size();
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
      bool clear = cell != nullptr && evolab::newCellClear(lay, l.nodeId, kCell);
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
      if (!evolab::tryBuildStep(m, 0, rng, &blocked)) {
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
    // Where the step would put the cell (planNextStep's rule: off the built cell whose edge, the
    // mean of the plan's bones on the pair, is shortest; along their mean direction).
    struct Edge {
      std::uint32_t built = 0;
      float sumLength = 0.0f;
      float refTurn = 0.0f;
      float sumTurn = 0.0f;
      int count = 0;
    };
    std::vector<Edge> edges;
    for (const evolab::AxonGenes& a : g.axons) {
      const bool out = a.srcLocusId == locus;
      const bool in = a.dstLocusId == locus;
      if (out == in) {
        continue;
      }
      const std::uint32_t nb = out ? a.dstLocusId : a.srcLocusId;
      std::uint32_t built = 0;
      for (std::size_t i = 0; i < g.morphology.loci.size(); ++i) {
        if (g.morphology.loci[i].nodeId == nb) {
          built = bud.builtNodeIds[i];
        }
      }
      if (built == 0) {
        continue;
      }
      const float turn = in ? a.boneAngle : normalizeAngle(a.boneAngle + 3.14159265f);
      // (a locus none of whose bones reaches a built cell is counted below)
      auto it = std::find_if(edges.begin(), edges.end(), [&](const Edge& e) { return e.built == built; });
      if (it == edges.end()) {
        edges.push_back({built, 0.0f, turn, 0.0f, 0});
        it = edges.end() - 1;
      }
      it->sumLength += a.boneRestLength;
      it->sumTurn += normalizeAngle(turn - it->refTurn);
      ++it->count;
    }
    if (edges.empty()) {
      // No plan bone reaches a built cell: the locus hangs off the placenta along the cord,
      // which is the first cell's spot (a plan left in pieces, e.g. by a bond that failed).
      ++blockedDisconnected;
      continue;
    }
    const Edge* best = &edges.front();
    for (const Edge& e : edges) {
      if (e.sumLength / static_cast<float>(e.count) < best->sumLength / static_cast<float>(best->count)) {
        best = &e;
      }
    }
    const float length = best->sumLength / static_cast<float>(best->count);
    // In the child's frame (D88, 2026-11-27): the parent's turned by the cord's direction + pi,
    // so the child's north points back to the placenta (was the parent's frame).
    const evolab::NeuralAxon* cordAxon = m.findNeuralAxonById(bud.cordAxonId);
    REQUIRE(cordAxon != nullptr);
    const float childFrame = normalizeAngle(cordAxon->boneAngle + 3.14159265f);
    const float turn = normalizeAngle(best->refTurn + best->sumTurn / static_cast<float>(best->count) +
                                      childFrame);
    const float dir = evolab::frameTurnToWorldDirection(m, best->built, turn);
    const evolab::SkeletonNode* attach = m.findNode(best->built);
    const evolab::SkeletonNode* placenta = m.findNode(placentaId);
    REQUIRE(attach != nullptr);
    REQUIRE(placenta != nullptr);
    const float x = attach->worldX + std::sin(dir) * length;
    const float z = attach->worldZ + std::cos(dir) * length;
    blockedOnPlacenta += std::hypot(placenta->worldX - x, placenta->worldZ - z) < kDiameter ? 1 : 0;
  }
  std::cout << "[hand 5] copies adding a locus " << copiesAdding << ", loci added " << addedLoci
            << ", added without room in the layout " << addedUnclear << "; gestation: plans with a "
            << "blocked step " << blockedPlans << " (was 104, then 28), on an added locus "
            << blockedOnAddedLocus << ", spot on the placenta " << blockedOnPlacenta
            << ", locus with no bone to a built cell " << blockedDisconnected << "; hand flips "
            << flips << "; socket-type flips " << typeFlips << ", bonds re-seated "
            << bondsReseated << " (was 78), bonds failed " << bondsFailed << " (in "
            << copiesWithFailedBond << " copies; was 663 in 583)"
            << "; added loci unclear after a later removal " << addedUnclearAfterFailure
            << "; blocked plans with a failed bond " << blockedWithFailedBond << ", without "
            << blockedPlans - blockedWithFailedBond << " (blocked plans were 240 before the "
            << "migration); copies with no bud site " << copiesWithoutBudSite
            << " (76 from (g) to (h), when the vacated socket kept its mutated type)" << '\n';
  CHECK(addedLoci > 50);
  CHECK(addedUnclear == 0);
  // With the placenta in the planned layout (2026-11-27 (e)), no locus is seated where the
  // placenta sits during gestation (before: all 28 blocked plans were).
  CHECK(blockedOnPlacenta == 0);
  // What the seating left blocked is gone: a plan with no failed bond blocks only where an axon
  // deletion put a tree bone across a cell or left a step with no bone to a built cell (before:
  // 28, every one on the placenta).
  CHECK(blockedPlans - blockedWithFailedBond < 28);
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
