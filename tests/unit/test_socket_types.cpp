// Heritable socket types (D71, D72, 2026-11-27, approved by Paul).
//
// - Every socket of every cell carries one heritable type: junction (a bone and axon to a
//   neighbour), vent (emits into the water; not built yet), bud site (a sac, then a placenta) or
//   flagellum (thrust; semantics pending). Gen-0: every socket holding a bond is a junction, the
//   computer's socket 2 its bud site, every other socket a vent.
// - Copy: exact unless a rare event fires (per socket per copy at the structural rate,
//   kEntropyRate), then one of the other three types with equal odds; one draw per socket,
//   appended after every other draw of the copy.
// - A planned bond whose socket mutated away from junction migrates to the nearest socket with
//   room, of any type (bud site included), around the clock in the hand's direction (D83). The
//   types swap: that socket becomes a junction and the vacated one takes its old type, so the
//   mutation at the vacated socket is discarded and the cell's multiset of types is what it was
//   before the mutation. With no socket with room the bond fails (its axons are removed).
//   (2026-11-27 (g); before, only an existing empty junction would do. Corrected in (h): from (g)
//   the vacated socket kept its mutated type and the cell's only bud site was taken last.)
// - Push: an axon carries its socket's drive whatever the type; with no axon, only a bud site
//   moves anything (into a sac). An empty junction, a vent and a flagellum move nothing yet.
// - The placenta's sockets toward the cells it will build are junctions, driven at 1.0 (seed):
//   they carry nothing until each cell exists.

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
#include "sim/NeuronStem.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemBinding.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/WorldConstants.hpp"
#include "support/GenomeDerived.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace {

using evolab::Genome;
using evolab::Handedness;
using evolab::NeuronType;
using evolab::RegisterTemplate;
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

// The clean room of the push and growth tests: a gen-0 camper in still water, fed every tick.
struct Room {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
  evolab::harness::FeedbagHarness feedbag;
  std::uint32_t camperId = 0;

  Room()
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
    population.findById(camperId)->disableTideAdvection = true;
    feedbag.attach(camperId);
  }
  evolab::Organism* camper() { return population.findByLineage(camperId); }
  void step() {
    world.tick();
    energon.tick(world, 1.0f, kCell, kHeight);
    feedbag.supply(population, energon, kCell, world.tickCount());
    population.tick(world, energon, kCell, kHeight, 1.0f);
  }
};

void driveSocket(evolab::Organism& o, std::uint32_t cell, std::uint8_t socket, float drive) {
  for (RegisterTemplate& t : o.findNode(cell)->energyRegister.templates) {
    t.drive[socket] = evolab::valveLevel(drive);  // the drive rounded to its level (D116)
  }
}

Genome withHand(Genome g, Handedness hand) {
  g.organism.handedness = hand;
  return g;
}

evolab::LocusGenes* locusGenes(Genome& g, std::uint32_t id) {
  for (evolab::LocusGenes& l : g.loci) {
    if (l.locusId == id) {
      return &l;
    }
  }
  return nullptr;
}

// The socket at `cell` of its axon ends toward `neighbour` (all of them must agree), or kNoSocket.
std::uint8_t socketAt(const Genome& g, std::uint32_t cell, std::uint32_t neighbour) {
  std::uint8_t found = evolab::kNoSocket;
  for (const evolab::AxonGenes& a : g.axons) {
    std::uint8_t s = evolab::kNoSocket;
    if (a.srcLocusId == cell && a.dstLocusId == neighbour) {
      s = a.srcSocket;
    } else if (a.dstLocusId == cell && a.srcLocusId == neighbour) {
      s = a.dstSocket;
    } else {
      continue;
    }
    if (found == evolab::kNoSocket) {
      found = s;
    }
    CHECK(s == found);
  }
  return found;
}

int axonsBetween(const Genome& g, std::uint32_t x, std::uint32_t y) {
  int n = 0;
  for (const evolab::AxonGenes& a : g.axons) {
    n += (a.srcLocusId == x && a.dstLocusId == y) || (a.srcLocusId == y && a.dstLocusId == x) ? 1
                                                                                             : 0;
  }
  return n;
}

// A star in the genome: a computer (locus 1) with an arm on each of `sockets` (loci 2, 3, ...),
// each a nominal bone both ways; types from normaliseSocketTypes (junctions on the bonds, vents
// elsewhere).
Genome star(const std::vector<std::uint8_t>& sockets) {
  Genome g;
  g.morphology.loci.push_back({1, NeuronType::Computer});
  const NeuronType arms[] = {NeuronType::Mouth, NeuronType::Perceptor, NeuronType::Actuator,
                             NeuronType::Mouth};
  for (std::uint32_t k = 0; k < sockets.size(); ++k) {
    g.morphology.loci.push_back({2 + k, arms[k % 4]});
  }
  for (const evolab::StemLocusSpec& locus : g.morphology.loci) {
    evolab::LocusGenes genes;
    genes.locusId = locus.nodeId;
    genes.startingStore = 0.0f;
    g.loci.push_back(genes);
  }
  for (std::uint32_t k = 0; k < sockets.size(); ++k) {
    const std::uint8_t socket = sockets[k];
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
  evolab::normaliseSocketTypes(g);
  // Authored above in the body frame's count (socket k at k x 45 degrees from north, north ->
  // east); since D98 a genome holds every cell in its own frame (each arm counts from X), so it is
  // rewritten in those frames, keeping the geometry (as gen0KiteGenome is).
  evolab::GenomeFrames authored;
  for (const evolab::StemLocusSpec& locus : g.morphology.loci) {
    authored.push_back(
        {locus.nodeId, 0u, evolab::SocketFrame{0.0f, evolab::testsupport::bodyFrameCountHand()}});
  }
  g.organism.handedness = Handedness::Right;
  evolab::reanchorGenome(g, authored);
  return g;
}

// The body frame's socket k of the star's computer X in X's own count (right-handed, D98; X is the
// root, its socket 0 north), derived through the frame conversion.
std::uint8_t hubLocal(int bodySocket) {
  return evolab::nearestFreeSocket(
      evolab::linkToLocalTurn(evolab::SocketFrame{0.0f, Handedness::Right},
                              evolab::hubSocketAngleRad(0.0f, static_cast<std::uint8_t>(bodySocket))), evolab::kRegisterSocketCount,
      nullptr);
}

// The types a migration from s to c leaves (D83): c a junction, s with c's old type.
evolab::SocketTypes swappedTypes(evolab::SocketTypes types, std::uint8_t s, std::uint8_t c) {
  types[s] = types[c];
  types[c] = evolab::SocketType::Junction;
  return types;
}

// A cell's socket types as a multiset (sorted).
std::vector<int> typeMultiset(const evolab::SocketTypes& types) {
  std::vector<int> m;
  for (const evolab::SocketType t : types) {
    m.push_back(static_cast<int>(t));
  }
  std::sort(m.begin(), m.end());
  return m;
}

// The multiset before the mutation at s: s a junction again.
std::vector<int> unmutatedMultiset(evolab::SocketTypes types, std::uint8_t s) {
  types[s] = evolab::SocketType::Junction;
  return typeMultiset(types);
}

// Genes outside the socket types that a copy must leave the same in two genomes copied with one
// stream (the shape of the D67 hand test's comparison).
bool sameOtherGenes(const Genome& x, const Genome& y) {
  if (x.morphology.loci.size() != y.morphology.loci.size() || x.axons.size() != y.axons.size() ||
      x.loci.size() != y.loci.size()) {
    return false;
  }
  for (std::size_t i = 0; i < x.loci.size(); ++i) {
    if (x.loci[i].locusId != y.loci[i].locusId ||
        x.loci[i].activationBias != y.loci[i].activationBias ||
        x.loci[i].startingStore != y.loci[i].startingStore ||
        x.loci[i].energyRegister.templates.size() != y.loci[i].energyRegister.templates.size()) {
      return false;
    }
  }
  for (std::size_t i = 0; i < x.axons.size(); ++i) {
    const evolab::AxonGenes& p = x.axons[i];
    const evolab::AxonGenes& q = y.axons[i];
    if (p.srcLocusId != q.srcLocusId || p.dstLocusId != q.dstLocusId ||
        p.feedWeightGene != q.feedWeightGene || p.boneRestLength != q.boneRestLength ||
        p.boneAngle != q.boneAngle || p.srcSocket != q.srcSocket || p.dstSocket != q.dstSocket) {
      return false;
    }
  }
  return x.organism.handedness == y.organism.handedness &&
         x.organism.forgetTicks == y.organism.forgetTicks &&
         x.fruiting.cord.restLength == y.fruiting.cord.restLength &&
         x.fruiting.buildOrder == y.fruiting.buildOrder;
}

// The bone pieces of a body (cells joined by bones).
int bonePieces(const evolab::Organism& o) {
  std::map<std::uint32_t, std::uint32_t> parent;
  for (const evolab::SkeletonNode& n : o.nodes) {
    parent[n.id] = n.id;
  }
  const auto find = [&](std::uint32_t v) {
    while (parent[v] != v) {
      v = parent[v] = parent[parent[v]];
    }
    return v;
  };
  for (const evolab::SkeletonLink& link : o.skeletonLinks()) {
    parent[find(link.parentNodeId)] = find(link.childNodeId);
  }
  std::set<std::uint32_t> roots;
  for (const evolab::SkeletonNode& n : o.nodes) {
    roots.insert(find(n.id));
  }
  return static_cast<int>(roots.size());
}

}  // namespace

TEST_CASE("socket 1: gen-0 seeds: bonds are junctions, the computer's east socket its bud site, "
          "the actuator's back socket its flagellum, every other socket a vent",
          "[socket-types][part][gate1]") {
  Room room;
  const evolab::Organism& camper = *room.camper();
  // The gen-0 kite's socket table (D79, 2026-11-27), as drawn in the body frame's count: M: C 3,
  // A 4, P 5; A: M 0, C 1, P 7, flagellum 4; P: M 1, C 2, A 3; C: bud site 2, A 5, P 6, M 7. Each
  // cell holds it in its own count (D98): the local types are derived through the cell's frame
  // (the local table itself is pinned by kite 1).
  const std::map<std::uint32_t, evolab::SocketTypes> bodyFrameTypes = {
      {M, {V, V, V, J, J, J, V, V}},
      {A, {J, J, V, V, F, V, V, J}},
      {P, {V, J, J, J, V, V, V, V}},
      {C, {V, V, B, V, V, J, J, J}},
  };
  std::map<std::uint32_t, evolab::SocketTypes> expected;
  for (const auto& [id, types] : bodyFrameTypes) {
    expected[id] = evolab::allVents(types.size());
    for (std::uint8_t k = 0; k < evolab::kWorldHubSocketCount; ++k) {
      expected[id][k] = types[evolab::testsupport::bodyFrameSocketOf(camper, id, k)];
    }
  }
  for (const auto& [id, types] : expected) {
    INFO("cell " << id);
    const evolab::SkeletonNode* node = camper.findNode(id);
    REQUIRE(node != nullptr);
    CHECK(node->socketTypes == types);
    // Every socket an axon end sits in is a junction.
    for (const evolab::NeuralAxon& a : camper.neuralAxons) {
      const std::uint8_t s = evolab::axonEndSocket(a, id);
      if (s < evolab::kWorldHubSocketCount) {
        CHECK(node->socketTypes[s] == J);
      }
    }
  }
  // The genome carries them, and a body built from it has them. (Read in the gen-0 genome's
  // frames: the spawn's jittered rest lengths may hang P or C off A in the read genome, D98.)
  const Genome g =
      evolab::testsupport::inSourceFrames(evolab::extractGenome(camper), evolab::gen0KiteGenome());
  for (const evolab::LocusGenes& l : g.loci) {
    CHECK(l.socketTypes == expected.at(l.locusId));
  }
  const evolab::Organism built = evolab::buildBodyFromGenome(g);
  for (const auto& [id, types] : expected) {
    CHECK(built.findNode(id)->socketTypes == types);
  }
  // The placenta's seed (Question 12 revisited): it counts from its cord (D98), so its cord ends
  // in its socket 0 and its one feed axon, into the child's first cell M (D89, 2026-11-27),
  // leaves its socket 4, straight along the cord: junctions, the hungry template driving the feed
  // junction at 1.0, nothing else driven, no bud site. (Until D98 the plan was read in the
  // parent's frame from the computer's bud site: cord 6, feed 2, so a moved bud site moved the
  // feed away from its drive, QA M1. Until D89 the placenta fed every cell.)
  evolab::PlacentaSockets planned;
  REQUIRE(evolab::plannedPlacentaSockets(g, planned));
  CHECK(planned.cord == 0);
  CHECK(planned.feed == 4);
  const evolab::LocusGenes& placenta = g.fruiting.placenta.cell;
  CHECK(placenta.socketTypes == evolab::SocketTypes{J, V, V, V, J, V, V, V});
  CHECK(std::count(placenta.socketTypes.begin(), placenta.socketTypes.end(), B) == 0);
  const evolab::SocketLevels hungry{0, 0, 0, 0, evolab::kSignalLevelMax, 0, 0, 0};  // D116
  const evolab::SocketLevels none(8, 0);
  CHECK(placenta.energyRegister.templates.at(0).drive == hungry);
  CHECK(placenta.energyRegister.templates.at(1).drive == none);
}

TEST_CASE("socket 2: socket types copy exactly with the entropy off, and flip at the entropy rate "
          "with equal odds with it on; their draws come last",
          "[socket-types][genome][part][gate1]") {
  Room room;
  const Genome germ = evolab::extractGenome(*room.camper());
  std::uint32_t germMaxId = 0;
  for (const evolab::StemLocusSpec& l : germ.morphology.loci) {
    germMaxId = std::max(germMaxId, l.nodeId);
  }

  SECTION("entropy off: an exact copy") {
    const evolab::GenomeCopyRates off{0.0f, 0.0f};
    for (int k = 0; k < 500; ++k) {
      evolab::Rng rng(static_cast<std::uint64_t>(k + 1));
      evolab::GenomeCopyReport report;
      const Genome c = evolab::copyGenomeWithEntropy(germ, rng, off, {}, &report);
      REQUIRE(c.loci.size() == germ.loci.size());
      for (std::size_t i = 0; i < c.loci.size(); ++i) {
        CHECK(c.loci[i].socketTypes == germ.loci[i].socketTypes);
      }
      CHECK(c.fruiting.placenta.cell.socketTypes == germ.fruiting.placenta.cell.socketTypes);
      CHECK(c.axons.size() == germ.axons.size());
      CHECK(report.socketTypeFlips == 0);
      CHECK(report.bondsFailed == 0);
    }
  }

  SECTION("entropy on: about 3% of sockets flip, to each other type with equal odds") {
    // Copies that added a locus are left out: its bonds make their sockets junctions (build plans,
    // normaliseSocketTypes), which is not a copy error of the types.
    // 6,000 (was 5,000): the junctions counted are the placenta's two, about 9,800 in 5,000
    // copies, which gives 295 flips from a junction on average, under the 300 the share checks
    // below require (the run before D98 drew 300-odd by its RNG's luck).
    // 9,000 (was 6,000, D92): a cell whose socket list a socket-count error changed is left out
    // (about 20% of the placenta's cells), which took the junction flips under the 300 again.
    constexpr int kCopies = 9000;
    // Only the socket types' entropy: no jitter (it moves no type) and the structural rate on.
    const evolab::GenomeCopyRates rates{0.0f, evolab::misalignmentRate(evolab::kEntropyRate)};
    long sockets = 0;
    long flipped = 0;
    long reported = 0;
    long skippedBondSockets = 0;
    std::map<std::pair<int, int>, long> transitions;  // (from, to)
    std::map<int, long> fromCount;
    for (int k = 0; k < kCopies; ++k) {
      evolab::Rng rng(static_cast<std::uint64_t>(70000 + k));
      evolab::GenomeCopyReport report;
      // Read in the germ's frames (D98: a transposition, a lost cell or a bond moved at a cell's
      // attachment re-counts the cells it re-hangs, which would read as type flips).
      const Genome c = evolab::testsupport::inSourceFrames(
          evolab::copyGenomeWithEntropy(germ, rng, rates, {}, &report), germ);
      // (Loci beyond the germ's highest id: the kite's ids are not in id order by type, so the
      // highest is read off the germ; it was the torpedo's actuator.)
      if (std::any_of(c.morphology.loci.begin(), c.morphology.loci.end(),
                      [&](const evolab::StemLocusSpec& l) { return l.nodeId > germMaxId; })) {
        continue;
      }
      reported += report.socketTypeFlips;
      // Since 2026-11-27 (g) a bond whose junction mutated migrates to another socket and makes
      // it a junction. That is the seating, not a copy error of the types (as an added locus's
      // junctions are not). Since (h) the types swap (D83): the vacated socket takes the taken
      // socket's old type and the draw at it is discarded. So no socket that holds a bond end in
      // the germ or in the copy shows its draw: none is counted (all of them, moved or not, so
      // the count is not conditioned on the draw). From (g) to (h) only the sockets a bond moved
      // to were left out. The junctions counted are the placenta's (0 and 4 since D98: its cord
      // and its feed), which hold no planned bond.
      const auto bondEnds = [](const Genome& g, std::uint32_t cell) {
        std::set<std::uint8_t> ends;
        for (const evolab::AxonGenes& a : g.axons) {
          if (a.srcLocusId == a.dstLocusId) {
            continue;
          }
          if (a.srcLocusId == cell) {
            ends.insert(a.srcSocket);
          }
          if (a.dstLocusId == cell) {
            ends.insert(a.dstSocket);
          }
        }
        return ends;
      };
      const auto count = [&](const evolab::SocketTypes& from, const evolab::SocketTypes& to,
                             const std::set<std::uint8_t>& bondSockets) {
        for (std::size_t s = 0; s < from.size(); ++s) {
          if (bondSockets.count(static_cast<std::uint8_t>(s)) != 0) {
            ++skippedBondSockets;
            continue;
          }
          ++sockets;
          ++fromCount[static_cast<int>(from[s])];
          if (from[s] != to[s]) {
            ++flipped;
            ++transitions[{static_cast<int>(from[s]), static_cast<int>(to[s])}];
          }
        }
      };
      // A limb swung by a migrating attachment bond (2026-11-28) turns its cells' frames, which
      // reading in the germ's frames turns into moved types: such copies are left out (the swing
      // comes from the draw at a bond socket, which is not counted; every other socket's draw is
      // independent of it, so this is unbiased).
      // A cell whose socket list a socket-count error changed (D92) is renumbered: it is left
      // out (those ops are the copy's last draws, after the types, so this is unbiased too).
      const auto countPlacenta = [&] {
        if (!evolab::testsupport::socketListChanged(report, 0)) {
          count(germ.fruiting.placenta.cell.socketTypes, c.fruiting.placenta.cell.socketTypes, {});
        }
      };
      // A limb swung by a socket-count change (D100) turns its cells' frames the same way.
      if (report.limbsSwung > 0 || report.limbsSwungByCount > 0) {
        countPlacenta();
        continue;
      }
      for (const evolab::LocusGenes& l : germ.loci) {
        for (const evolab::LocusGenes& m : c.loci) {
          if (m.locusId == l.locusId && !evolab::testsupport::socketListChanged(report, l.locusId)) {
            std::set<std::uint8_t> bondSockets = bondEnds(germ, l.locusId);
            for (const std::uint8_t e : bondEnds(c, l.locusId)) {
              bondSockets.insert(e);
            }
            count(l.socketTypes, m.socketTypes, bondSockets);
          }
        }
      }
      countPlacenta();
    }
    const double fraction = static_cast<double>(flipped) / static_cast<double>(sockets);
    std::cout << "[socket 2] sockets " << sockets << " flipped " << flipped << " (" << fraction
              << "); reported " << reported << "; bond sockets not counted " << skippedBondSockets
              << '\n';
    // sd of the fraction ~ sqrt(0.03 x 0.97 / 130,000) = 0.0005.
    CHECK(fraction > evolab::kEntropyRate - 0.002);
    CHECK(fraction < evolab::kEntropyRate + 0.002);
    // Every flip of a surviving locus is in the report (a deleted locus's flips are too).
    CHECK(reported >= flipped);
    for (const int from : {static_cast<int>(J), static_cast<int>(V)}) {
      long total = 0;
      for (int to = 0; to < 4; ++to) {
        total += to == from ? 0 : transitions[{from, to}];
      }
      INFO("from type " << from << ": " << total << " flips of " << fromCount[from]);
      REQUIRE(total > 300);
      for (int to = 0; to < 4; ++to) {
        if (to == from) {
          continue;
        }
        const double share = static_cast<double>(transitions[{from, to}]) / total;
        INFO("to type " << to << ": " << share);
        CHECK(share > 1.0 / 3.0 - 0.06);
        CHECK(share < 1.0 / 3.0 + 0.06);
      }
    }
  }

  SECTION("the type draws come last and their count does not depend on the types") {
    // Two genomes that differ only in the type of sockets no bond holds (vent / flagellum),
    // copied with one stream at default rates: the stream ends at the same place, and every other
    // gene is the same. A migrating bond reads no type of the socket it takes (D83; from (g) to
    // (h) it read one, the cell's only bud site, and the copies in which that preference arose
    // were counted apart), and a vent and a flagellum that mutate on one draw become a junction
    // in both or in neither, so the seating is the same in every copy.
    Genome flag = germ;
    for (evolab::LocusGenes& l : flag.loci) {
      for (SocketType& t : l.socketTypes) {
        t = t == V ? F : t;
      }
    }
    int compared = 0;
    for (int k = 0; k < 300; ++k) {
      evolab::Rng r1(static_cast<std::uint64_t>(4400 + k));
      evolab::Rng r2(static_cast<std::uint64_t>(4400 + k));
      evolab::GenomeCopyReport ra;
      evolab::GenomeCopyReport rb;
      const Genome a = evolab::copyGenomeWithEntropy(
          germ, r1, evolab::worldCopyRates(evolab::kEntropyRate), {}, &ra);
      const Genome b = evolab::copyGenomeWithEntropy(
          flag, r2, evolab::worldCopyRates(evolab::kEntropyRate), {}, &rb);
      CHECK(r1.unit() == r2.unit());
      CHECK(ra.bondsReseated == rb.bondsReseated);
      CHECK(ra.bondsFailed == rb.bondsFailed);
      CHECK(sameOtherGenes(a, b));
      ++compared;
    }
    std::cout << "[socket 2] draws-last: compared " << compared << '\n';
    CHECK(compared == 300);
    // At rate 0 the types make no draw: a copy with the structural rate off leaves the stream
    // where a genome with no cells' worth of types would (the same as the vents-only genome).
    evolab::Rng r1(5);
    evolab::Rng r2(5);
    evolab::copyGenomeWithEntropy(
        germ, r1, evolab::GenomeCopyRates{evolab::chaosJitterRate(evolab::kEntropyRate), 0.0f});
    evolab::copyGenomeWithEntropy(
        flag, r2, evolab::GenomeCopyRates{evolab::chaosJitterRate(evolab::kEntropyRate), 0.0f});
    CHECK(r1.unit() == r2.unit());
  }
}

// The first socket of `cell` along its count from `s` that no other bond end holds (the
// migration's search, 2026-11-28), or kNoSocket.
std::uint8_t firstEmptyAlongCount(const Genome& g, std::uint32_t cell, std::uint32_t neighbour,
                                  std::uint8_t s) {
  bool taken[evolab::kWorldHubSocketCount] = {};
  for (const evolab::AxonGenes& a : g.axons) {
    if ((a.srcLocusId == cell && a.dstLocusId == neighbour) ||
        (a.dstLocusId == cell && a.srcLocusId == neighbour)) {
      continue;
    }
    if (a.srcLocusId == cell && a.srcSocket < evolab::kWorldHubSocketCount) {
      taken[a.srcSocket] = true;
    }
    if (a.dstLocusId == cell && a.dstSocket < evolab::kWorldHubSocketCount) {
      taken[a.dstSocket] = true;
    }
  }
  for (int k = 1; k < 8; ++k) {
    const std::uint8_t c = evolab::socketAlongCount(s, k, evolab::kRegisterSocketCount);
    if (!taken[c]) {
      return c;
    }
  }
  return evolab::kNoSocket;
}

TEST_CASE("socket 3: a mutated junction migrates to the first empty socket, of any type, "
          "around the clock in the hand's direction; the types swap; it fails only with no empty "
          "socket",
          "[socket-types][genome][handedness][part][gate1]") {
  // Since 2026-11-27 (g) (Paul): the bond "wiggles about and finds its way to the next junction".
  // D83, built in (h): the first socket in the search is taken whatever its type, bud site
  // included, and the types swap (the taken socket becomes a junction, the vacated one takes its
  // old type). Since 2026-11-28 (Paul): an attachment bond swings its limb (socket 7), and room is
  // judged at placement, so the search takes the first empty socket (until then the first with
  // room in the planned layout, and these sections asserted room-driven seats and failures).
  // Sockets are derived from the genome, not pinned (clockwise runs right since 2026-11-28).
  const Genome germ = evolab::gen0KiteGenome();
  // C's junction to P: the P - C diagonal closes a loop (C hangs off M or A by a side), so no
  // cell moves when it migrates.
  const std::uint8_t kMutated = socketAt(germ, C, P);
  REQUIRE(kMutated < evolab::kWorldHubSocketCount);
  const std::uint8_t kNext = firstEmptyAlongCount(germ, C, P, kMutated);
  REQUIRE(kNext < evolab::kWorldHubSocketCount);
  {
    const evolab::GenomeFrames frames = evolab::genomeFrames(germ);
    REQUIRE(evolab::findLocusFrame(frames, C)->parentId != P);
    REQUIRE(evolab::findLocusFrame(frames, P)->parentId != C);
  }
  const evolab::SocketTypes germC = locusGenes(const_cast<Genome&>(germ), C)->socketTypes;
  const std::uint8_t budSite = static_cast<std::uint8_t>(
      std::find(germC.begin(), germC.end(), B) - germC.begin());
  REQUIRE(budSite < evolab::kWorldHubSocketCount);

  SECTION("a bond that closes a loop: its end takes the first empty socket of any type, which "
          "becomes a junction; the vacated socket takes its old type; its bones stay") {
    for (const SocketType spare : {J, V, F}) {
      for (const SocketType mutated : {V, F, B}) {
        for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
          CAPTURE(static_cast<int>(spare), static_cast<int>(mutated), static_cast<int>(hand));
          Genome g = withHand(germ, hand);
          evolab::SocketTypes& types = locusGenes(g, C)->socketTypes;
          types[kMutated] = mutated;
          types[kNext] = spare;
          const evolab::SocketTypes before = types;
          evolab::GenomeCopyReport report;
          evolab::reseatMutatedJunctions(g, {}, &report);
          CHECK(report.bondsReseated == 1);
          CHECK(report.limbsSwung == 0);
          CHECK(report.bondsFailed == 0);
          CHECK(socketAt(g, C, P) == kNext);
          CHECK(socketAt(g, P, C) == socketAt(germ, P, C));  // P's end keeps its socket
          CHECK(axonsBetween(g, C, P) == axonsBetween(germ, C, P));
          const evolab::SocketTypes& after = locusGenes(g, C)->socketTypes;
          CHECK(after == swappedTypes(before, kMutated, kNext));
          CHECK(after[kNext] == J);
          CHECK(after[kMutated] == spare);
          CHECK(typeMultiset(after) == unmutatedMultiset(before, kMutated));
          for (const std::uint32_t id : {M, P, A}) {
            CHECK(locusGenes(g, id)->socketTypes ==
                  locusGenes(const_cast<Genome&>(germ), id)->socketTypes);
          }
          // No cell moved: every bone is the germ's.
          REQUIRE(g.axons.size() == germ.axons.size());
          for (std::size_t i = 0; i < g.axons.size(); ++i) {
            CHECK(g.axons[i].boneAngle == germ.axons[i].boneAngle);
            CHECK(g.axons[i].boneRestLength == germ.axons[i].boneRestLength);
          }
          Genome normalised = g;
          evolab::normaliseAxonSockets(normalised);
          for (std::size_t i = 0; i < g.axons.size(); ++i) {
            CHECK(normalised.axons[i].srcSocket == g.axons[i].srcSocket);
            CHECK(normalised.axons[i].dstSocket == g.axons[i].dstSocket);
          }
          evolab::GenomeCopyReport again;
          evolab::reseatMutatedJunctions(g, {}, &again);
          CHECK(again.bondsReseated == 0);
          CHECK(again.bondsFailed == 0);
        }
      }
    }
  }

  SECTION("the gen-0 kite: a mutated junction's bond migrates; nothing fails") {
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      Genome g = withHand(germ, hand);
      locusGenes(g, C)->socketTypes[kMutated] = F;
      const evolab::SocketTypes before = locusGenes(g, C)->socketTypes;
      evolab::GenomeCopyReport report;
      evolab::reseatMutatedJunctions(g, {}, &report);
      CHECK(report.bondsFailed == 0);
      CHECK(report.bondsReseated == 1);
      CHECK(socketAt(g, C, P) == kNext);
      CHECK(locusGenes(g, C)->socketTypes == swappedTypes(before, kMutated, kNext));
      CHECK(locusGenes(g, C)->socketTypes[kNext] == J);
      CHECK(locusGenes(g, C)->socketTypes[kMutated] == germC[kNext]);
      CHECK(typeMultiset(locusGenes(g, C)->socketTypes) == typeMultiset(germC));
      if (kNext != budSite) {
        CHECK(locusGenes(g, C)->socketTypes[budSite] == B);  // the bud site is untouched
      }
      CHECK(axonsBetween(g, C, P) == axonsBetween(germ, C, P));
      CHECK(bonePieces(evolab::buildBodyFromGenome(g)) == 1);
    }
  }

  SECTION("an attachment bond (a bridge): its limb swings to the first empty socket, its bones "
          "along it") {
    // A computer X with arms on body-frame 0 and 4; the arm on 0 hangs off X. X's junction there
    // is now a flagellum: the search along X's count takes its socket 1 (empty) in both hands, and
    // the arm swings there (the left-handed genome is the mirror body).
    const Genome base = star({0, 4});
    const std::uint8_t arm0 = socketAt(base, 1, 2);
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      Genome g = withHand(base, hand);
      evolab::SocketTypes& types = locusGenes(g, 1)->socketTypes;
      const std::uint8_t expected = evolab::socketAlongCount(arm0, 1, evolab::kRegisterSocketCount);
      types[arm0] = F;
      types[expected] = V;
      const evolab::SocketTypes before = types;
      evolab::GenomeCopyReport report;
      evolab::reseatMutatedJunctions(g, {}, &report);
      CHECK(report.bondsReseated == 1);
      CHECK(report.limbsSwung == 1);
      CHECK(report.bondsFailed == 0);
      CHECK(socketAt(g, 1, 2) == expected);
      CHECK(locusGenes(g, 1)->socketTypes == swappedTypes(before, arm0, expected));
      CHECK(typeMultiset(locusGenes(g, 1)->socketTypes) == unmutatedMultiset(before, arm0));
      evolab::Organism lay;
      REQUIRE(evolab::plannedLayout(g, 1, lay));
      const float angle = evolab::socketLinkTurn(evolab::cellSocketFrame(*lay.findNode(1)), expected);
      CHECK(std::fabs(normalizeAngle(angle - evolab::countSign(hand) *
                                                 evolab::kWorldHubSocketSeparationRad)) < 1.0e-5f);
      const evolab::SkeletonNode* arm = lay.findNode(2);
      REQUIRE(arm != nullptr);
      const float len = evolab::nominalBoneLength(kCell);
      CHECK(std::fabs(arm->worldX - std::sin(angle) * len) < 1.0e-3f);
      CHECK(std::fabs(arm->worldZ - std::cos(angle) * len) < 1.0e-3f);
      // Its bones along the socket, each in its source's frame (D98): X's along its socket, the
      // arm's along its socket 0 (it counts from X, and its genes are untouched).
      for (const evolab::AxonGenes& a : g.axons) {
        if (a.srcLocusId == 1 && a.dstLocusId == 2) {
          CHECK(std::fabs(normalizeAngle(a.boneAngle - evolab::socketLocalTurn(expected, evolab::kRegisterSocketCount))) < 1.0e-5f);
        }
        if (a.srcLocusId == 2 && a.dstLocusId == 1) {
          CHECK(std::fabs(normalizeAngle(a.boneAngle)) < 1.0e-5f);
        }
      }
    }
  }

  SECTION("a swing takes the first empty socket whether or not its limb has room there; room is "
          "judged at placement") {
    // Arms on body-frame 0, 2 and 5: X's first empty socket after the arm on 0 is next to the arm
    // on 2 (0.96 apart): the limb swings there and its spot has no room in the planned layout, so
    // a build step placing it waits (Paul, 2026-11-28). Until 2026-11-28 the search went on to the
    // one socket with room (body-frame 7).
    const Genome base = star({0, 2, 5});
    const std::uint8_t arm0 = socketAt(base, 1, 2);
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      CAPTURE(static_cast<int>(hand));
      Genome g = withHand(base, hand);
      const std::uint8_t expected = firstEmptyAlongCount(g, 1, 2, arm0);
      REQUIRE(expected == evolab::socketAlongCount(arm0, 1, evolab::kRegisterSocketCount));
      locusGenes(g, 1)->socketTypes[arm0] = F;
      evolab::GenomeCopyReport report;
      evolab::reseatMutatedJunctions(g, {}, &report);
      CHECK(report.bondsReseated == 1);
      CHECK(report.bondsFailed == 0);
      CHECK(socketAt(g, 1, 2) == expected);
      evolab::Organism lay;
      REQUIRE(evolab::plannedLayout(g, 1, lay));
      CHECK_FALSE(evolab::newCellClear(lay, 2, kCell));
    }
  }

  SECTION("no empty socket: the bond fails and the body is built without it") {
    // Arms on all eight sockets; the junction on 0 mutated: every other socket holds a bond, so the
    // bond fails in both hands, whatever the mutated type.
    const Genome base = star({0, 1, 2, 3, 4, 5, 6, 7});
    const std::uint8_t arm0 = socketAt(base, 1, 2);
    for (const SocketType mutated : {V, F, B}) {
      for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
        Genome g = withHand(base, hand);
        evolab::SocketTypes& types = locusGenes(g, 1)->socketTypes;
        types[arm0] = mutated;
        const evolab::SocketTypes before = types;
        evolab::GenomeCopyReport report;
        evolab::reseatMutatedJunctions(g, {}, &report);
        CHECK(report.bondsReseated == 0);
        CHECK(report.bondsFailed == 1);
        CHECK(report.axonsRemoved == 2);
        CHECK(locusGenes(g, 1)->socketTypes == before);  // no type changed
        CHECK(axonsBetween(g, 1, 2) == 0);
        CHECK(g.axons.size() == base.axons.size() - 2);
        CHECK(g.morphology.loci.size() == base.morphology.loci.size());  // the cell stays planned
        const evolab::Organism body = evolab::buildBodyFromGenome(g);
        CHECK(body.findNeuralAxon(1, 2) == nullptr);
        CHECK(body.findNeuralAxon(2, 1) == nullptr);
        CHECK(bonePieces(body) == 2);
      }
    }
  }

  SECTION("a bud site is taken like any other socket, in the search's order; the types swap, so "
          "the cell keeps its bud site") {
    // D83 (2026-11-27 (h)): no preference by type. The kite, C's junction to P mutated.
    struct Case {
      Handedness hand;
      evolab::SocketTypes types;  // C's, after the mutation of kMutated
    };
    evolab::SocketTypes onlyBudNext = germC;  // C's only bud site moved onto the first empty one
    onlyBudNext[budSite] = V;
    onlyBudNext[kNext] = B;
    onlyBudNext[kMutated] = V;
    evolab::SocketTypes mutatedToBud = onlyBudNext;  // the mutated socket itself became a bud site
    mutatedToBud[kMutated] = B;
    evolab::SocketTypes secondBud = onlyBudNext;  // a second bud site further along
    secondBud[budSite] = kNext == budSite ? V : B;
    const Case cases[] = {{Handedness::Right, onlyBudNext},
                          {Handedness::Right, mutatedToBud},
                          {Handedness::Right, secondBud},
                          {Handedness::Left, onlyBudNext}};
    for (const Case& k : cases) {
      CAPTURE(static_cast<int>(k.hand));
      Genome g = withHand(germ, k.hand);
      locusGenes(g, C)->socketTypes = k.types;
      int budSites = 0;
      for (std::size_t i = 0; i < k.types.size(); ++i) {
        budSites += i != kMutated && k.types[i] == B ? 1 : 0;
      }
      evolab::GenomeCopyReport report;
      evolab::reseatMutatedJunctions(g, {}, &report);
      CHECK(report.bondsReseated == 1);
      CHECK(report.bondsFailed == 0);
      CHECK(socketAt(g, C, P) == kNext);
      const evolab::SocketTypes& after = locusGenes(g, C)->socketTypes;
      CHECK(after == swappedTypes(k.types, kMutated, kNext));
      CHECK(after[kNext] == J);
      CHECK(after[kMutated] == k.types[kNext]);
      CHECK(typeMultiset(after) == unmutatedMultiset(k.types, kMutated));
      CHECK(std::count(after.begin(), after.end(), B) == budSites);
    }
  }

  SECTION("an attachment bond whose first empty socket is the only bud site: it is taken; the bud "
          "site moves to the vacated socket") {
    const Genome base = star({0, 2, 5});
    const std::uint8_t arm0 = socketAt(base, 1, 2);
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      Genome g = withHand(base, hand);
      const std::uint8_t expected = firstEmptyAlongCount(g, 1, 2, arm0);
      evolab::SocketTypes& types = locusGenes(g, 1)->socketTypes;
      types[arm0] = V;
      types[expected] = B;
      const evolab::SocketTypes before = types;
      evolab::GenomeCopyReport report;
      evolab::reseatMutatedJunctions(g, {}, &report);
      CHECK(report.bondsReseated == 1);
      CHECK(report.bondsFailed == 0);
      CHECK(socketAt(g, 1, 2) == expected);
      CHECK(locusGenes(g, 1)->socketTypes == swappedTypes(before, arm0, expected));
      CHECK(locusGenes(g, 1)->socketTypes[expected] == J);
      CHECK(locusGenes(g, 1)->socketTypes[arm0] == B);
    }
  }

  SECTION("the copy re-seats: every bond of a copied genome sits on a junction") {
    int failed = 0;
    int reseated = 0;
    int swapsChecked = 0;
    // 600 copies (was 400, D92): copies with a socket-count change are left out of the swap check
    // (their counts differ), which took its sample under the guard.
    for (int k = 0; k < 600; ++k) {
      evolab::Rng rng(static_cast<std::uint64_t>(8100 + k));
      evolab::GenomeCopyReport report;
      const Genome c = evolab::copyGenomeWithEntropy(
          germ, rng, evolab::worldCopyRates(evolab::kEntropyRate), {}, &report);
      failed += report.bondsFailed;
      reseated += report.bondsReseated;
      // The swap (D83): in a copy whose every type flip moved a bond (one flip per migration, no
      // locus or axon added or removed), every cell has the germ's multiset of socket types.
      if (report.bondsReseated > 0 && report.socketTypeFlips == report.bondsReseated &&
          !evolab::testsupport::anySocketListChanged(report) &&
          c.morphology.loci.size() == germ.morphology.loci.size() &&
          c.axons.size() == germ.axons.size() &&
          std::all_of(germ.loci.begin(), germ.loci.end(), [&](const evolab::LocusGenes& l) {
            return evolab::genomeLocusGenes(c, l.locusId) != nullptr;
          })) {
        ++swapsChecked;
        for (const evolab::LocusGenes& l : germ.loci) {
          CHECK(typeMultiset(evolab::genomeLocusGenes(c, l.locusId)->socketTypes) ==
                typeMultiset(l.socketTypes));
        }
      }
      for (const evolab::AxonGenes& a : c.axons) {
        if (a.srcLocusId == a.dstLocusId) {
          continue;
        }
        for (const bool src : {true, false}) {
          const std::uint32_t cell = src ? a.srcLocusId : a.dstLocusId;
          const std::uint8_t s = src ? a.srcSocket : a.dstSocket;
          const evolab::LocusGenes* l = evolab::genomeLocusGenes(c, cell);
          REQUIRE(l != nullptr);
          REQUIRE(s < l->socketTypes.size());
          CHECK(l->socketTypes[s] == J);
        }
      }
    }
    // Before 2026-11-27 (g) this asserted failed > 0 (gen-0 cells have no spare junction). Every
    // gen-0 cell has an empty socket, so a migrating bond always finds one.
    std::cout << "[socket 3] 600 gen-0 copies: bonds migrated " << reseated << ", failed " << failed
              << "; copies whose types are checked for the swap " << swapsChecked << '\n';
    CHECK(reseated > 0);
    CHECK(swapsChecked > 10);
    CHECK(failed == 0);
  }
}

TEST_CASE("socket 4: the seating of a copy uses the child's hand", "[socket-types][handedness][part][gate1]") {
  // Since 2026-11-27 (e) the hand's flip is drawn before the structural errors, so a new locus is
  // seated in the hand the child will have. With no jitter the genome the structural errors work
  // on is the germ with the child's hand, so the seat is what the same structural error gives
  // there. The gen-0 kite (D79, 2026-11-27) is wired every cell to every other with every bone
  // held, and a duplicate of any of its cells has a held bone across another cell from every
  // socket, so every duplication is lost (hand 2); this samples insertions (one bone, seated by the
  // same search). Until then it sampled the torpedo's duplicates.
  //
  // Since D98 each cell counts in its hand and the child of a flip is the mirror body, so the
  // seat is the same socket of the count in either hand, at the mirror place: this asserted that
  // the hand changed the seat (handMatters >= 1), and now asserts it does not, and that the new
  // cell sits at the mirror of where the parent's hand puts it.
  Room room;
  const Genome germ = evolab::extractGenome(*room.camper());
  const evolab::GenomeCopyRates rates{0.0f, evolab::misalignmentRate(evolab::kEntropyRate)};
  int checked = 0;
  int handMatters = 0;
  for (int k = 0; k < 40000 && checked < 6; ++k) {
    evolab::Rng rng(static_cast<std::uint64_t>(120000 + k));
    evolab::GenomeCopyReport report;
    const Genome c = evolab::copyGenomeWithEntropy(germ, rng, rates, {}, &report);
    if (c.organism.handedness == germ.organism.handedness ||
        c.morphology.loci.size() != germ.morphology.loci.size() + 1 ||
        report.bondsReseated > 0 || report.bondsFailed > 0 ||
        evolab::testsupport::anySocketListChanged(report)) {
      continue;  // (a re-seat after the type draws, or a socket-count error, D92, could move or
                 // renumber the seat)
    }
    const evolab::StemLocusSpec& added = c.morphology.loci.back();
    // An insertion: one bone, from the locus it was drawn on.
    std::uint32_t attach = 0;
    int wires = 0;
    for (const evolab::AxonGenes& a : c.axons) {
      if (a.srcLocusId == added.nodeId || a.dstLocusId == added.nodeId) {
        ++wires;
        attach = a.srcLocusId == added.nodeId ? a.dstLocusId : a.srcLocusId;
      }
    }
    if (attach == 0 || wires != 1) {
      continue;
    }
    Genome child = withHand(germ, c.organism.handedness);
    Genome parent = germ;
    evolab::Rng r1(1);
    evolab::Rng r2(1);
    REQUIRE(evolab::insertGenomeLocus(child, attach, r1));
    REQUIRE(evolab::insertGenomeLocus(parent, attach, r2));
    const std::uint32_t newId = child.morphology.loci.back().nodeId;
    const std::uint8_t expected = socketAt(child, attach, newId);
    const std::uint8_t seat = socketAt(c, attach, added.nodeId);
    INFO("attach " << attach);
    CHECK(seat == expected);
    handMatters += socketAt(parent, attach, parent.morphology.loci.back().nodeId) != seat ? 1 : 0;
    // The mirror place: the new cell's layout position relative to the first cell, x -> -x.
    evolab::Organism lc;
    evolab::Organism lp;
    REQUIRE(evolab::plannedLayout(child, child.fruiting.buildOrder.front(), lc));
    REQUIRE(evolab::plannedLayout(parent, parent.fruiting.buildOrder.front(), lp));
    REQUIRE(lc.findNode(newId) != nullptr);
    REQUIRE(lp.findNode(newId) != nullptr);
    CHECK(lc.findNode(newId)->worldX == Catch::Approx(-lp.findNode(newId)->worldX).margin(1.0e-4));
    CHECK(lc.findNode(newId)->worldZ == Catch::Approx(lp.findNode(newId)->worldZ).margin(1.0e-4));
    ++checked;
  }
  std::cout << "[socket 4] flipped copies with one insertion checked " << checked
            << ", seat differs from the parent's hand in " << handMatters << '\n';
  CHECK(checked >= 3);
  CHECK(handMatters == 0);
}

TEST_CASE("socket 5: push by type: an empty junction moves nothing, a vent emits, a flagellum "
          "spends; only a bud site fills a sac",
          "[socket-types][push][part][gate2]") {
  SECTION("unit: a drive of 1.0 on an empty socket of each type") {
    for (const SocketType type : {J, V, F, B}) {
      INFO("type " << static_cast<int>(type));
      evolab::Organism o;
      o.id = 1;
      o.alive = true;
      evolab::SkeletonNode a;
      a.id = 1;
      a.neuron = NeuronType::None;
      a.alive = true;
      a.store.assign(5000, evolab::kNeuronConfidenceNeutral);
      a.ledgerBirthIn = 5000;
      evolab::SkeletonNode b = a;
      b.id = 2;
      b.worldZ = 1.05f;
      b.store.clear();
      b.ledgerBirthIn = 0;
      o.nodes = {a, b};
      o.rootNodeId = 1;
      o.addNeuralAxon(evolab::makeDevelopmentalAxon(1, 2));  // in cell 1's socket 0
      REQUIRE(evolab::socketEmpty(o, 1, 3));
      o.findNode(1)->socketTypes[0] = J;
      o.findNode(1)->socketTypes[3] = type;
      RegisterTemplate t;  // D165: cares about no bit (a lone template wins anyway)
      t.drive[3] = evolab::valveLevel(1.0f);  // only the empty socket is driven
      o.findNode(1)->energyRegister.templates = {t};
      evolab::Rng rng(3);
      const std::int64_t before = evolab::stem::organismEnergy(o);
      for (std::uint64_t tick = 1; tick <= 20; ++tick) {
        evolab::stem::push(o, tick, evolab::kEntropyRate, rng);
      }
      CHECK(evolab::stem::organismEnergy(o) == before);
      CHECK(o.findNode(2)->store.empty());
      bool tape = false;
      bool stroke = false;
      for (const evolab::EmissionParcel& p : o.emissions) {
        tape = tape || (p.kind == evolab::EmissionKind::Tape && p.socket == 3);
        stroke = stroke || (p.kind == evolab::EmissionKind::Flagellum && p.socket == 3);
      }
      if (type == B) {
        REQUIRE(o.sacs.size() == 1);
        CHECK(o.sacs.front().socket == 3);
        CHECK(o.findNode(1)->store.size() < 5000u);
      } else if (type == J) {
        CHECK(o.sacs.empty());
        CHECK(o.findNode(1)->store.size() == 5000u);  // the energy stays with the sender
        CHECK(o.findNode(1)->ledgerAxonOut == 0u);
        CHECK(o.emissions.empty());
      } else {
        // D71/D73/D107 (a vent emits its tape, the dial's share entropy) and D74/D107 (a
        // flagellum spends its units as work, entropy), 2026-11-29: the energy leaves the cell
        // at the socket (was: a vent and a flagellum moved nothing).
        CHECK(o.sacs.empty());
        CHECK(o.findNode(1)->store.size() < 5000u);
        CHECK(o.findNode(1)->ledgerAxonOut == 5000u - o.findNode(1)->store.size());
        CHECK(tape == (type == V));
        CHECK(stroke == (type == F));
      }
    }
  }

  SECTION("unit: an axon carries its socket's drive whatever the socket's type") {
    for (const SocketType type : {J, V, F, B}) {
      evolab::Organism o;
      o.id = 1;
      o.alive = true;
      evolab::SkeletonNode a;
      a.id = 1;
      a.alive = true;
      a.store.assign(5000, evolab::kNeuronConfidenceNeutral);
      a.ledgerBirthIn = 5000;
      evolab::SkeletonNode b = a;
      b.id = 2;
      b.worldZ = 1.05f;
      b.store.clear();
      b.ledgerBirthIn = 0;
      o.nodes = {a, b};
      o.rootNodeId = 1;
      o.addNeuralAxon(evolab::makeDevelopmentalAxon(1, 2));
      const std::uint8_t s = o.neuralAxons.front().srcSocket;
      o.findNode(1)->socketTypes[s] = type;
      RegisterTemplate t;
      // D165: a lone template that cares about no bit (was expected 3.5, width 7)
      t.drive[s] = evolab::valveLevel(1.0f);
      o.findNode(1)->energyRegister.templates = {t};
      evolab::Rng rng(3);
      evolab::stem::push(o, 1, evolab::kEntropyRate, rng);
      CHECK(o.neuralAxons.front().lastCarriedBytes > 0u);
      CHECK(o.sacs.empty());
    }
  }

  SECTION("clean room: the computer's bud site made a junction moves no energy (the run is the "
          "control's, store for store); made a vent or a flagellum it sends energy out") {
    for (const SocketType type : {J, V, F}) {
      INFO("type " << static_cast<int>(type));
      Room room;
      Room control;
      const std::uint8_t site = evolab::testsupport::budSiteSocket(*room.camper(), C);
      REQUIRE(site != evolab::kNoSocket);  // gen-0: socket 2 (was a literal)
      room.camper()->findNode(C)->socketTypes[site] = type;
      driveSocket(*room.camper(), C, site, 1.0f);
      for (int t = 0; t < 300; ++t) {
        room.step();
        control.step();
        REQUIRE(room.camper()->sacs.empty());
        REQUIRE(room.camper()->buds.empty());
      }
      const evolab::Organism& x = *room.camper();
      const evolab::Organism& y = *control.camper();
      REQUIRE(x.nodes.size() == y.nodes.size());
      if (type == J) {
        for (std::size_t i = 0; i < x.nodes.size(); ++i) {
          CHECK(x.nodes[i].store.size() == y.nodes[i].store.size());
          CHECK(x.nodes[i].ledgerAxonOut == y.nodes[i].ledgerAxonOut);
        }
      } else {
        // The hub's pushes out are the control's and what it vented or spent at the site (was:
        // the control's, store for store, for all three types).
        CHECK(x.findNode(C)->ledgerAxonOut > y.findNode(C)->ledgerAxonOut);
        CHECK(x.ledgerEntropy > y.ledgerEntropy);
        if (type == V) {
          CHECK(x.ledgerReleasedToField > y.ledgerReleasedToField);
        }
      }
    }
  }

  SECTION("clean room: a sac forms only on a bud site") {
    Room room;
    // The computer drives every socket at 1.0, its empty ones included: of its empty sockets
    // only one is a bud site.
    for (std::uint8_t s = 0; s < evolab::kWorldHubSocketCount; ++s) {
      driveSocket(*room.camper(), C, s, 1.0f);
    }
    bool sacSeen = false;
    for (int t = 0; t < 50; ++t) {
      room.step();
      REQUIRE(room.camper() != nullptr);  // a lost body fails the test instead of crashing it
      const evolab::Organism& o = *room.camper();
      for (const evolab::BudSac& sac : o.sacs) {
        sacSeen = true;
        const evolab::SkeletonNode* cell = o.findNode(sac.cellId);
        REQUIRE(cell != nullptr);
        CHECK(cell->socketTypes[sac.socket] == B);
      }
      for (const evolab::BudState& bud : o.buds) {
        const evolab::NeuralAxon* cord = o.findNeuralAxonById(bud.cordAxonId);
        REQUIRE(cord != nullptr);
        if (bud.hubNodeId == C) {
          // Its bud site (D98: in its own count; was the literal 2).
          CHECK(cord->srcSocket == evolab::testsupport::budSiteSocket(o, C));
        }
      }
    }
    CHECK(sacSeen);
  }
}

TEST_CASE("socket 6: the placenta feeds only the child's first cell, once it exists, through the "
          "junction of its plan; the child's own axons feed the rest; the placenta never fruits",
          "[socket-types][fruiting][budding][part][.aspire]") {
  Room room;
  // The growth 2 fixture (mutant gene values): the computer drives its bud site, the bud's
  // computer starts with a small store, and the copy is exact.
  // The bud site and the placenta's plan, read off the genes (gen-0: bud site 2, placenta
  // junctions 2 and 6, feed drive on 2; were literals).
  const std::uint8_t site = evolab::testsupport::budSiteSocket(*room.camper(), C);
  REQUIRE(site != evolab::kNoSocket);
  const evolab::PlacentaSockets plan = evolab::testsupport::plannedPlacenta(*room.camper());
  REQUIRE(plan.feed != evolab::kNoSocket);
  driveSocket(*room.camper(), C, site, 1.0f);
  room.camper()->findNode(C)->startingStoreGene = 20000.0f;
  evolab::ParthenogenesisPassOptions options;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  room.population.setReproductionOptions(options);

  std::optional<std::uint64_t> bornAt;
  std::uint32_t placentaId = 0;
  std::map<std::uint32_t, std::uint64_t> builtAt;  // the parent's bud cells, by node id
  std::map<std::uint32_t, std::uint64_t> fedAt;    // first tick an axon into it carried
  std::uint8_t planned = evolab::kNoSocket;
  int placentaAxonsToLaterCells = 0;
  int placentaSacs = 0;
  int placentaBuds = 0;
  // "Once it exists": on every tick on which the child's first cell does not exist (not built
  // yet, or built and since dead), the placenta pushes nothing along any axon (its ledgerAxonOut
  // does not grow that tick: a drive on its planned feed junction, empty then, moves nothing).
  // Until 2026-11-28 this was a count of cells fed before the tick they were first seen, which
  // the loop recorded as "now" just before comparing with "now": it could not fail (audit
  // 2026-11-27).
  int placentaPushedBeforeFirstCell = 0;
  int ticksBeforeFirstCell = 0;
  int ticksWithoutFirstCell = 0;  // after it was built (it died)
  std::uint64_t placentaOutBefore = 0;
  bool firstExistedBefore = false;  // at the end of the last tick, i.e. when this tick's push ran
  int budCellSacsOnEmptyJunction = 0;
  std::int64_t auditDriftAbs = 0;  // the world ledger, every tick (was checked at the end only)
  int auditTicks = 0;
  for (int t = 0; t < 4000 && !bornAt; ++t) {
    room.step();
    auditDriftAbs += std::abs(room.population.energyAudit().drift());
    ++auditTicks;
    const evolab::Organism* o = room.camper();
    REQUIRE(o != nullptr);
    if (room.population.lastReproductionReport().births > 0) {
      bornAt = room.world.tickCount();
    }
    std::set<std::uint32_t> placentas;
    for (const evolab::BudState& bud : o->buds) {
      placentas.insert(bud.placentaNodeId);
    }
    for (const evolab::BudSac& sac : o->sacs) {
      placentaSacs += placentas.count(sac.cellId);
      const evolab::SkeletonNode* cell = o->findNode(sac.cellId);
      if (cell != nullptr && cell->socketTypes[sac.socket] == J) {
        ++budCellSacsOnEmptyJunction;
      }
    }
    for (const evolab::BudState& bud : o->buds) {
      placentaBuds += placentas.count(bud.hubNodeId);
    }
    const evolab::BudState* own = nullptr;
    for (const evolab::BudState& bud : o->buds) {
      own = bud.hubNodeId == C ? &bud : own;
    }
    if (own == nullptr) {
      continue;
    }
    if (placentaId == 0) {
      placentaId = own->placentaNodeId;
      planned = own->placentaFeedSocket;
      // The placenta as built: junctions on its cord's socket and its plan's one feed socket
      // (D89), no bud site, its hungry template driving the feed socket at 1.0. (Until D89: feed
      // sockets 2, 3, 4, 1 for M, A, P, C, all driven.)
      const evolab::SkeletonNode* placenta = o->findNode(placentaId);
      REQUIRE(placenta != nullptr);
      CHECK(planned == plan.feed);
      CHECK(placenta->socketTypes == evolab::testsupport::plannedPlacentaTypes(plan));
      CHECK(placenta->energyRegister.templates.at(0).drive ==
            evolab::testsupport::plannedPlacentaFeedDrive(plan));
    }
    if (own->placentaNodeId != placentaId) {
      continue;
    }
    const auto& loci = own->genome.morphology.loci;
    const std::uint32_t firstLocus = own->genome.fruiting.buildOrder.front();
    bool firstExists = false;
    for (std::size_t i = 0; i < loci.size(); ++i) {
      if (loci[i].nodeId == firstLocus && own->builtNodeIds[i] != 0) {
        const evolab::SkeletonNode* first = o->findNode(own->builtNodeIds[i]);
        firstExists = first != nullptr && first->alive;
      }
    }
    {
      const evolab::SkeletonNode* placenta = o->findNode(placentaId);
      REQUIRE(placenta != nullptr);
      // The push runs before the tick's deaths and build steps, so a cell that existed at the
      // end of the last tick could be fed this tick (and die after): the test is on the state the
      // push saw.
      if (!firstExists && !firstExistedBefore) {
        (builtAt.empty() ? ticksBeforeFirstCell : ticksWithoutFirstCell) += 1;
        placentaPushedBeforeFirstCell += placenta->ledgerAxonOut > placentaOutBefore ? 1 : 0;
      }
      placentaOutBefore = placenta->ledgerAxonOut;
      firstExistedBefore = firstExists;
    }
    for (std::size_t i = 0; i < loci.size(); ++i) {
      const std::uint32_t id = own->builtNodeIds[i];
      const bool first = loci[i].nodeId == firstLocus;
      if (id == 0) {
        // Not built yet: if it is the first cell, its planned socket at the placenta is an empty
        // junction; nothing moves there. (A cell that was built and died leaves its feed axon as
        // a stick until it is pruned, D55: not checked here.)
        if (first && own->nextStep == 0) {
          CHECK(evolab::socketEmpty(*o, placentaId, planned));
        }
        continue;
      }
      builtAt.emplace(id, room.world.tickCount());
      if (first) {
        // The one feed axon, seated at the plan's socket; no return axon (D89).
        const evolab::NeuralAxon* feed = o->findNeuralAxon(placentaId, id);
        REQUIRE(feed != nullptr);
        CHECK(feed->srcSocket == planned);
        CHECK(o->findNeuralAxon(id, placentaId) == nullptr);
      } else {
        placentaAxonsToLaterCells += (o->findNeuralAxon(placentaId, id) != nullptr ? 1 : 0) +
                                     (o->findNeuralAxon(id, placentaId) != nullptr ? 1 : 0);
      }
      // Fed: the placenta's feed axon into the first cell, the child's own axons into the rest.
      for (const evolab::NeuralAxon& a : o->neuralAxons) {
        if (a.dstNodeId == id && a.lastCarriedBytes > 0 && !fedAt.count(id)) {
          fedAt.emplace(id, room.world.tickCount());
        }
      }
    }
  }
  std::cout << "[socket 6] birth=" << (bornAt ? static_cast<long long>(*bornAt) : -1)
            << " cells built " << builtAt.size() << " fed " << fedAt.size();
  for (const auto& [id, at] : builtAt) {
    std::cout << " [" << id << " built " << at << " fed "
              << (fedAt.count(id) ? static_cast<long long>(fedAt[id]) : -1) << "]";
  }
  std::cout << " placentaSacs=" << placentaSacs << " placentaBuds=" << placentaBuds
            << " ticksBeforeFirstCell=" << ticksBeforeFirstCell
            << " ticksAfterFirstCellDied=" << ticksWithoutFirstCell
            << " placentaPushedBeforeFirstCell=" << placentaPushedBeforeFirstCell
            << " auditDrift=" << auditDriftAbs << " over " << auditTicks << " ticks\n";
  CHECK(auditDriftAbs == 0);
  CHECK(ticksBeforeFirstCell > 0);  // the placenta waited for its first cell at least one tick
  CHECK(placentaPushedBeforeFirstCell == 0);
  // The last cell is built and born in the same pass, so three of the four live in gestation.
  REQUIRE(builtAt.size() == 3);
  CHECK(fedAt.size() == 3);  // every child cell in gestation was fed (M by the placenta)
  CHECK(placentaAxonsToLaterCells == 0);
  CHECK(placentaSacs == 0);  // no runaway: the placenta has no bud site
  CHECK(placentaBuds == 0);
  CHECK(budCellSacsOnEmptyJunction == 0);
  CHECK(bornAt.has_value());
}

namespace {

// A limb in the genome (body-frame count, as `star`): X (locus 1) with an arm Y (2) on body-frame
// 0 and an arm W (4) on body-frame 4; Z (3) hangs off Y on the far side (body-frame 0 of Y). Each
// a nominal bone both ways. Build order X, Y, Z, W: Y and W hang off X, Z off Y.
Genome limb() {
  Genome g;
  g.morphology.loci = {{1, NeuronType::Computer},
                       {2, NeuronType::Mouth},
                       {3, NeuronType::Perceptor},
                       {4, NeuronType::Actuator}};
  for (const evolab::StemLocusSpec& locus : g.morphology.loci) {
    evolab::LocusGenes genes;
    genes.locusId = locus.nodeId;
    genes.startingStore = 0.0f;
    g.loci.push_back(genes);
  }
  const auto bond = [&](std::uint32_t from, std::uint32_t to, std::uint8_t bodySocket) {
    evolab::AxonGenes out = evolab::axonGenesAtSeed();
    out.srcLocusId = from;
    out.dstLocusId = to;
    out.boneAngle = normalizeAngle(evolab::hubSocketAngleRad(0.0f, bodySocket));
    out.srcSocket = bodySocket;
    out.dstSocket = static_cast<std::uint8_t>((bodySocket + 4) % 8);
    evolab::AxonGenes in = out;
    std::swap(in.srcLocusId, in.dstLocusId);
    std::swap(in.srcSocket, in.dstSocket);
    in.boneAngle = normalizeAngle(out.boneAngle + 3.14159265f);
    g.axons.push_back(out);
    g.axons.push_back(in);
  };
  bond(1, 2, 0);
  bond(2, 3, 0);
  bond(1, 4, 4);
  evolab::normaliseBuildOrder(g);
  evolab::normaliseSocketTypes(g);
  evolab::GenomeFrames authored;
  for (const evolab::StemLocusSpec& locus : g.morphology.loci) {
    authored.push_back(
        {locus.nodeId, 0u, evolab::SocketFrame{0.0f, evolab::testsupport::bodyFrameCountHand()}});
  }
  g.organism.handedness = Handedness::Right;
  evolab::reanchorGenome(g, authored);
  return g;
}

struct Xz {
  float x = 0.0f;
  float z = 0.0f;
};

std::map<std::uint32_t, Xz> layoutOf(const Genome& g) {
  evolab::Organism lay;
  REQUIRE(evolab::plannedLayout(g, 1, lay));
  std::map<std::uint32_t, Xz> out;
  for (const evolab::SkeletonNode& n : lay.nodes) {
    out[n.id] = {n.worldX, n.worldZ};
  }
  return out;
}

// `p` turned by `turn` (a link-frame turn: positive is north -> east) about `c`.
Xz turnedAbout(const Xz& p, const Xz& c, float turn) {
  const float dx = p.x - c.x;
  const float dz = p.z - c.z;
  // A direction atan2(dx, dz) gains `turn`.
  const float r = std::hypot(dx, dz);
  const float a = std::atan2(dx, dz) + turn;
  return {c.x + std::sin(a) * r, c.z + std::cos(a) * r};
}

}  // namespace

TEST_CASE("socket 7: a bond that migrates at an attachment socket swings the whole limb by one "
          "socket step (the cell's 0 follows its attachment bond)",
          "[socket-types][genome][handedness][part][gate1]") {
  // Paul, 2026-11-28 (the literal reading of D98): moving a cell's attachment bond rotates the cell
  // and everything hanging off it by the socket step, in the plan geometry. Before, the cell was
  // re-pointed and kept its geometry (its bond could end up in socket +-1).
  const Genome base = limb();
  {
    const evolab::GenomeFrames frames = evolab::genomeFrames(base);
    REQUIRE(evolab::findLocusFrame(frames, 2)->parentId == 1);
    REQUIRE(evolab::findLocusFrame(frames, 3)->parentId == 2);
    REQUIRE(evolab::findLocusFrame(frames, 4)->parentId == 1);
  }
  const float step = evolab::kWorldHubSocketSeparationRad;
  for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
    CAPTURE(static_cast<int>(hand));
    const Genome g0 = withHand(base, hand);
    const std::map<std::uint32_t, Xz> before = layoutOf(g0);
    const float sign = evolab::countSign(hand);

    SECTION("X's junction to Y (Y hangs off X): Y and Z swing about X by one step along X's count") {
      Genome g = g0;
      const std::uint8_t s = socketAt(g, 1, 2);
      locusGenes(g, 1)->socketTypes[s] = SocketType::Vent;
      evolab::GenomeCopyReport report;
      evolab::reseatMutatedJunctions(g, {}, &report);
      REQUIRE(report.bondsReseated == 1);
      CHECK(report.limbsSwung == 1);
      CHECK(report.lociRecounted.empty());
      CHECK(socketAt(g, 1, 2) == evolab::socketAlongCount(s, 1, evolab::kRegisterSocketCount));
      const std::map<std::uint32_t, Xz> after = layoutOf(g);
      for (const std::uint32_t id : {2u, 3u}) {
        CAPTURE(id);
        const Xz want = turnedAbout(before.at(id), before.at(1), sign * step);
        CHECK(std::fabs(after.at(id).x - want.x) < 1.0e-4f);
        CHECK(std::fabs(after.at(id).z - want.z) < 1.0e-4f);
      }
      CHECK(std::fabs(after.at(4).x - before.at(4).x) < 1.0e-5f);  // the other arm stays
      CHECK(std::fabs(after.at(4).z - before.at(4).z) < 1.0e-5f);
      // Y and Z keep every gene: the limb turned as one piece.
      for (const std::uint32_t id : {2u, 3u}) {
        CHECK(locusGenes(g, id)->socketTypes == locusGenes(const_cast<Genome&>(g0), id)->socketTypes);
      }
      CHECK(socketAt(g, 2, 1) == socketAt(g0, 2, 1));
      CHECK(socketAt(g, 2, 3) == socketAt(g0, 2, 3));
    }

    SECTION("Y's junction to X (its own attachment): Y turns in place, Z swings about Y by one "
            "step, and the bond stays in Y's socket 0") {
      Genome g = g0;
      const std::uint8_t s = socketAt(g, 2, 1);
      REQUIRE(s == 0);
      const evolab::SocketTypes typesBefore = locusGenes(g, 2)->socketTypes;
      locusGenes(g, 2)->socketTypes[s] = SocketType::Vent;
      evolab::GenomeCopyReport report;
      evolab::reseatMutatedJunctions(g, {}, &report);
      REQUIRE(report.bondsReseated == 1);
      CHECK(report.limbsSwung == 1);
      REQUIRE(report.lociRecounted.size() == 1);
      CHECK(report.lociRecounted.front() == 2u);
      // The cell's 0 follows its attachment bond: the bond is still in Y's socket 0, facing X.
      CHECK(socketAt(g, 2, 1) == 0);
      CHECK(locusGenes(g, 2)->socketTypes[0] == SocketType::Junction);
      // Y's rim turned by one step against its count (the socket after 0 came round to face X):
      // every socket's type moved back one along the count; Z's bond with it.
      CHECK(socketAt(g, 2, 3) == evolab::socketAlongCount(socketAt(g0, 2, 3), -1, evolab::kRegisterSocketCount));
      const std::map<std::uint32_t, Xz> after = layoutOf(g);
      for (const std::uint32_t id : {1u, 2u, 4u}) {
        CHECK(std::fabs(after.at(id).x - before.at(id).x) < 1.0e-4f);
        CHECK(std::fabs(after.at(id).z - before.at(id).z) < 1.0e-4f);
      }
      const Xz want = turnedAbout(before.at(3), before.at(2), -sign * step);
      CHECK(std::fabs(after.at(3).x - want.x) < 1.0e-4f);
      CHECK(std::fabs(after.at(3).z - want.z) < 1.0e-4f);
      CHECK(typeMultiset(locusGenes(g, 2)->socketTypes) == typeMultiset(typesBefore));
    }
  }
}
