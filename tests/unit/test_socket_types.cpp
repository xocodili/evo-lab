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
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/WorldConstants.hpp"

#include "engine/core/kinematics/Math.hpp"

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
  config.spawnRateMax = 0.0f;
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
  evolab::Organism* camper() { return population.findById(camperId); }
  void step() {
    world.tick();
    energon.tick(world, 1.0f, kCell, kHeight, 1);
    feedbag.supply(population, energon, kCell, world.tickCount());
    population.tick(world, energon, kCell, kHeight, 1.0f);
  }
};

void driveSocket(evolab::Organism& o, std::uint32_t cell, std::uint8_t socket, float drive) {
  for (RegisterTemplate& t : o.findNode(cell)->energyRegister.templates) {
    t.drive[socket] = drive;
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
  return g;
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

TEST_CASE("socket 1: gen-0 seeds: bonds are junctions, the computer's socket 2 its bud site, "
          "the actuator's socket 4 its flagellum, every other socket a vent",
          "[socket-types]") {
  Room room;
  const evolab::Organism& camper = *room.camper();
  // The gen-0 kite's socket table (D79, 2026-11-27): M: C 3, A 4, P 5; A: M 0, C 1, P 7 and its
  // flagellum on 4; P: M 1, C 2, A 3; C: bud site 2, A 5, P 6, M 7. (The torpedo's: M: P 4, C 3,
  // A 5; P: M 0, C 4, A 3; C: P 0, M 7, A 4; A: C 0, P 7, M 1; no flagellum.)
  const std::map<std::uint32_t, evolab::SocketTypes> expected = {
      {M, {V, V, V, J, J, J, V, V}},
      {A, {J, J, V, V, F, V, V, J}},
      {P, {V, J, J, J, V, V, V, V}},
      {C, {V, V, B, V, V, J, J, J}},
  };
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
  // The genome carries them, and a body built from it has them.
  const Genome g = evolab::extractGenome(camper);
  for (const evolab::LocusGenes& l : g.loci) {
    CHECK(l.socketTypes == expected.at(l.locusId));
  }
  const evolab::Organism built = evolab::buildBodyFromGenome(g);
  for (const auto& [id, types] : expected) {
    CHECK(built.findNode(id)->socketTypes == types);
  }
  // The placenta's seed (Question 12 revisited): its plan from the computer's bud site puts the
  // cord in its socket 6 and its one feed axon, into the child's first cell M (D89, 2026-11-27),
  // in 2, along the cord: junctions, the hungry template driving the feed junction at 1.0,
  // nothing else driven, no bud site. (Until D89 the placenta fed every cell: feed sockets 2, 3,
  // 4, 1 for M, A, P, C, all four driven.)
  evolab::PlacentaSockets planned;
  REQUIRE(evolab::plannedPlacentaSockets(g, 2, planned));
  CHECK(planned.cord == 6);
  CHECK(planned.feed == 2);
  const evolab::LocusGenes& placenta = g.fruiting.placenta.cell;
  CHECK(placenta.socketTypes == evolab::SocketTypes{V, V, J, V, V, V, J, V});
  CHECK(std::count(placenta.socketTypes.begin(), placenta.socketTypes.end(), B) == 0);
  const std::array<float, 8> hungry{0, 0, 1, 0, 0, 0, 0, 0};
  const std::array<float, 8> none{};
  CHECK(placenta.energyRegister.templates.at(0).drive == hungry);
  CHECK(placenta.energyRegister.templates.at(1).drive == none);
}

TEST_CASE("socket 2: socket types copy exactly with the entropy off, and flip at the entropy rate "
          "with equal odds with it on; their draws come last",
          "[socket-types][genome]") {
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
    constexpr int kCopies = 5000;
    // Only the socket types' entropy: no jitter (it moves no type) and the structural rate on.
    const evolab::GenomeCopyRates rates{0.0f, evolab::kMisalignmentRate};
    long sockets = 0;
    long flipped = 0;
    long reported = 0;
    long skippedBondSockets = 0;
    std::map<std::pair<int, int>, long> transitions;  // (from, to)
    std::map<int, long> fromCount;
    for (int k = 0; k < kCopies; ++k) {
      evolab::Rng rng(static_cast<std::uint64_t>(70000 + k));
      evolab::GenomeCopyReport report;
      const Genome c = evolab::copyGenomeWithEntropy(germ, rng, rates, {}, &report);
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
      // to were left out. The junctions counted are the placenta's (1, 2, 3, 4, 6), which hold
      // no planned bond.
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
      for (const evolab::LocusGenes& l : germ.loci) {
        for (const evolab::LocusGenes& m : c.loci) {
          if (m.locusId == l.locusId) {
            std::set<std::uint8_t> bondSockets = bondEnds(germ, l.locusId);
            for (const std::uint8_t e : bondEnds(c, l.locusId)) {
              bondSockets.insert(e);
            }
            count(l.socketTypes, m.socketTypes, bondSockets);
          }
        }
      }
      count(germ.fruiting.placenta.cell.socketTypes, c.fruiting.placenta.cell.socketTypes, {});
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
      const Genome a = evolab::copyGenomeWithEntropy(germ, r1, {}, {}, &ra);
      const Genome b = evolab::copyGenomeWithEntropy(flag, r2, {}, {}, &rb);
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
    evolab::copyGenomeWithEntropy(germ, r1, evolab::GenomeCopyRates{evolab::kChaosJitterRate, 0.0f});
    evolab::copyGenomeWithEntropy(flag, r2, evolab::GenomeCopyRates{evolab::kChaosJitterRate, 0.0f});
    CHECK(r1.unit() == r2.unit());
  }
}

TEST_CASE("socket 3: a mutated junction migrates to the nearest socket with room, of any type, "
          "around the clock in the hand's direction; the types swap; it fails only with no room "
          "anywhere",
          "[socket-types][genome][handedness]") {
  // Since 2026-11-27 (g) (Paul): the bond "wiggles about and finds its way to the next junction".
  // Before, it re-seated only onto an existing empty junction (and the expectations of the
  // bridge section and the torpedo case below were 6 / 2 and "fails"). D83, built in (h): the
  // first socket with room in the search is taken whatever its type, bud site included, and the
  // types swap (the taken socket becomes a junction, the vacated one takes its old type). From
  // (g) to (h) the vacated socket kept its mutated type (these sections asserted that) and the
  // cell's only bud site was passed over while another socket had room.
  Room room;
  const Genome germ = evolab::extractGenome(*room.camper());
  // The gen-0 kite's computer (D79, 2026-11-27): A 5, P 6, M 7, its bud site on 2. (The
  // torpedo's: P 0, M 7, A 4, and the cases below mutated its junction 0.)
  REQUIRE(socketAt(germ, C, P) == 6);
  REQUIRE(socketAt(germ, C, M) == 7);
  REQUIRE(socketAt(germ, C, A) == 5);
  REQUIRE(locusGenes(const_cast<Genome&>(germ), C)->socketTypes ==
          evolab::SocketTypes{V, V, B, V, V, J, J, J});
  constexpr std::uint8_t kMutated = 6;  // C's junction to P

  SECTION("a bond that closes a loop: its end takes the nearest empty socket of any type, which "
          "becomes a junction; the vacated socket takes its old type; its bones stay") {
    // C's junction to P (socket 6) mutated. Right-handed: 5 (A's, taken), then 4. Left-handed:
    // 7 (M's, taken), then 0. Whatever the spare sockets' type (junction, vent, flagellum) and
    // whatever 6 became. (Torpedo: socket 0; right 7 taken, then 6; left 1.)
    for (const SocketType spare : {J, V, F}) {
      for (const SocketType mutated : {V, F, B}) {
        for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
          CAPTURE(static_cast<int>(spare), static_cast<int>(mutated), static_cast<int>(hand));
          Genome g = withHand(germ, hand);
          evolab::SocketTypes& types = locusGenes(g, C)->socketTypes;
          types[kMutated] = mutated;
          types[4] = spare;
          types[0] = spare;
          const evolab::SocketTypes before = types;
          evolab::GenomeCopyReport report;
          evolab::reseatMutatedJunctions(g, {}, &report);
          CHECK(report.bondsReseated == 1);
          CHECK(report.bondsFailed == 0);
          const std::uint8_t expected = hand == Handedness::Right ? 4 : 0;
          CHECK(socketAt(g, C, P) == expected);
          CHECK(socketAt(g, P, C) == socketAt(germ, P, C));  // P's end keeps its socket
          CHECK(axonsBetween(g, C, P) == axonsBetween(germ, C, P));
          // The types swap: the socket it took is a junction, the vacated one has the taken
          // socket's old type (the mutation is discarded), every other socket of C (and every
          // other cell's) is as it was. C's multiset of types is the one before the mutation.
          const evolab::SocketTypes& after = locusGenes(g, C)->socketTypes;
          CHECK(after == swappedTypes(before, kMutated, expected));
          CHECK(after[expected] == J);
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
          // A second pass finds nothing to do: every bond sits on a junction.
          evolab::GenomeCopyReport again;
          evolab::reseatMutatedJunctions(g, {}, &again);
          CHECK(again.bondsReseated == 0);
          CHECK(again.bondsFailed == 0);
        }
      }
    }
  }

  SECTION("the gen-0 kite: a mutated junction's bond migrates; nothing fails") {
    // Gen-0 cells have no spare junction (before (g) this bond failed). Right: 5 taken, 4.
    // Left: 7 taken, 0. (Torpedo: right 7 taken, 6; left 1.)
    // The junction mutated to a flagellum; the taken socket (a vent in both hands) swaps its type
    // to 6, so the cell has its gen-0 types again, rotated.
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      Genome g = withHand(germ, hand);
      locusGenes(g, C)->socketTypes[kMutated] = F;
      const evolab::SocketTypes before = locusGenes(g, C)->socketTypes;
      evolab::GenomeCopyReport report;
      evolab::reseatMutatedJunctions(g, {}, &report);
      CHECK(report.bondsFailed == 0);
      CHECK(report.bondsReseated == 1);
      const std::uint8_t expected = hand == Handedness::Right ? 4 : 0;
      CHECK(socketAt(g, C, P) == expected);
      CHECK(locusGenes(g, C)->socketTypes == swappedTypes(before, kMutated, expected));
      CHECK(locusGenes(g, C)->socketTypes[expected] == J);
      CHECK(locusGenes(g, C)->socketTypes[kMutated] == V);
      CHECK(typeMultiset(locusGenes(g, C)->socketTypes) ==
            typeMultiset(locusGenes(const_cast<Genome&>(germ), C)->socketTypes));
      CHECK(locusGenes(g, C)->socketTypes[2] == B);  // the bud site is untouched
      CHECK(axonsBetween(g, C, P) == axonsBetween(germ, C, P));
      CHECK(bonePieces(evolab::buildBodyFromGenome(g)) == 1);
    }
  }

  SECTION("a bridge: the neighbour moves to the nearest socket with room, its bones along it") {
    // A computer with arms on 0 and 4; the arm on 0 hangs by that bond alone. Its junction 0 is
    // now a flagellum; no spare junction. Right: 7, left: 1 (both vents with room; the arm on 0
    // is left out of the layout it is judged on).
    const Genome base = star({0, 4});
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      Genome g = withHand(base, hand);
      evolab::SocketTypes& types = locusGenes(g, 1)->socketTypes;
      types[0] = F;
      types[7] = V;
      types[1] = V;
      const evolab::SocketTypes before = types;
      evolab::GenomeCopyReport report;
      evolab::reseatMutatedJunctions(g, {}, &report);
      CHECK(report.bondsReseated == 1);
      CHECK(report.bondsFailed == 0);
      const std::uint8_t expected = hand == Handedness::Right ? 7 : 1;
      CHECK(socketAt(g, 1, 2) == expected);
      CHECK(locusGenes(g, 1)->socketTypes == swappedTypes(before, 0, expected));
      CHECK(locusGenes(g, 1)->socketTypes[expected] == J);
      CHECK(locusGenes(g, 1)->socketTypes[0] == V);
      CHECK(typeMultiset(locusGenes(g, 1)->socketTypes) == unmutatedMultiset(before, 0));
      const float angle = evolab::hubSocketAngleRad(0.0f, expected);
      evolab::Organism lay;
      REQUIRE(evolab::plannedLayout(g, 1, lay));
      const evolab::SkeletonNode* arm = lay.findNode(2);
      REQUIRE(arm != nullptr);
      const float len = evolab::nominalBoneLength(kCell);
      CHECK(std::fabs(arm->worldX - std::sin(angle) * len) < 1.0e-3f);
      CHECK(std::fabs(arm->worldZ - std::cos(angle) * len) < 1.0e-3f);
      CHECK(evolab::newCellClear(lay, 2, kCell));
      for (const evolab::AxonGenes& a : g.axons) {
        if (a.srcLocusId == 1 && a.dstLocusId == 2) {
          CHECK(std::fabs(normalizeAngle(a.boneAngle - angle)) < 1.0e-5f);
        }
        if (a.srcLocusId == 2 && a.dstLocusId == 1) {
          CHECK(std::fabs(normalizeAngle(a.boneAngle - angle - 3.14159265f)) < 1.0e-5f);
        }
      }
    }
  }

  SECTION("a bridge with one socket with room, far along the search: the search reaches it") {
    // Arms on 0, 2 and 5. Without the arm on 0, only socket 7 is 90 degrees or more from every
    // other arm (1 and 3 are next to 2; 4 and 6 next to 5). Right-handed it is the first
    // candidate; left-handed the last (1, 3, 4, 6 have no room).
    const Genome base = star({0, 2, 5});
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      Genome g = withHand(base, hand);
      locusGenes(g, 1)->socketTypes[0] = F;
      locusGenes(g, 1)->socketTypes[7] = V;
      const evolab::SocketTypes before = locusGenes(g, 1)->socketTypes;
      evolab::GenomeCopyReport report;
      evolab::reseatMutatedJunctions(g, {}, &report);
      CHECK(report.bondsReseated == 1);
      CHECK(report.bondsFailed == 0);
      CHECK(socketAt(g, 1, 2) == 7);
      CHECK(locusGenes(g, 1)->socketTypes == swappedTypes(before, 0, 7));
      CHECK(locusGenes(g, 1)->socketTypes[7] == J);
      CHECK(locusGenes(g, 1)->socketTypes[0] == V);
    }
  }

  SECTION("no socket with room anywhere: the bond fails and the body is built without it") {
    // Arms on 0, 2, 4, 6; the junction on 0 mutated; 2, 4 and 6 are taken and 1, 3, 5, 7 have no
    // room (0.96 from two arms), whatever their type. The bond fails in both hands.
    const Genome base = star({0, 2, 4, 6});
    for (const SocketType spare : {J, V, F}) {
      for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
        Genome g = withHand(base, hand);
        evolab::SocketTypes& types = locusGenes(g, 1)->socketTypes;
        types[0] = V;
        for (const std::uint8_t s : {1, 3, 5, 7}) {
          types[s] = spare;
        }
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
        // Built without that axon and bone: the arm is a piece of its own (split at birth by the
        // existing rules).
        const evolab::Organism body = evolab::buildBodyFromGenome(g);
        CHECK(body.findNeuralAxon(1, 2) == nullptr);
        CHECK(body.findNeuralAxon(2, 1) == nullptr);
        CHECK(bonePieces(body) == 2);
      }
    }
  }

  SECTION("a bud site is taken like any other socket, in the search's order; the types swap, so "
          "the cell keeps its bud site") {
    // D83 (2026-11-27 (h)): no preference by type. The kite, C's junction to P (6) mutated (the
    // torpedo's cases mutated its junction 0). From (g) to (h) the only bud site was passed over
    // here and the expected types were the mutated ones with the taken socket a junction.
    struct Case {
      Handedness hand;
      evolab::SocketTypes types;  // C's, after the mutation of 6
      std::uint8_t expected;      // the first socket with room in the search
    };
    const Case cases[] = {
        // Right-handed the search runs 5 (taken), 4, ...: C's only bud site on 4 is taken.
        {Handedness::Right, {V, V, V, V, B, J, V, J}, 4},
        // The mutated socket itself became a bud site: 4 is taken; the mutation is discarded and
        // the cell has one bud site (on 6), as before the mutation.
        {Handedness::Right, {V, V, V, V, B, J, B, J}, 4},
        // A second bud site (on 2): 4 is taken as before.
        {Handedness::Right, {V, V, B, V, B, J, V, J}, 4},
        // Left-handed the search runs 7 (taken), 0, ...: the only bud site on 0 is taken.
        {Handedness::Left, {B, V, V, V, V, J, V, J}, 0},
    };
    for (const Case& k : cases) {
      CAPTURE(static_cast<int>(k.hand), static_cast<int>(k.expected));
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
      CHECK(socketAt(g, C, P) == k.expected);
      const evolab::SocketTypes& after = locusGenes(g, C)->socketTypes;
      CHECK(after == swappedTypes(k.types, kMutated, k.expected));
      CHECK(after[k.expected] == J);
      CHECK(after[kMutated] == k.types[k.expected]);
      CHECK(typeMultiset(after) == unmutatedMultiset(k.types, kMutated));
      // The bud sites the cell had before the mutation (6 was a junction): none lost or gained.
      CHECK(std::count(after.begin(), after.end(), B) == budSites);
    }
  }

  SECTION("a bridge: the only bud site, the only socket with room, is taken; it moves to the "
          "vacated socket") {
    // Arms on 0, 2, 5 (only socket 7 has room once the arm on 0 is lifted out), and 7 is the
    // computer's only bud site: the bond takes it in both hands; 0 becomes the bud site.
    const Genome base = star({0, 2, 5});
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      Genome g = withHand(base, hand);
      evolab::SocketTypes& types = locusGenes(g, 1)->socketTypes;
      types[0] = V;
      types[7] = B;
      const evolab::SocketTypes before = types;
      evolab::GenomeCopyReport report;
      evolab::reseatMutatedJunctions(g, {}, &report);
      CHECK(report.bondsReseated == 1);
      CHECK(report.bondsFailed == 0);
      CHECK(socketAt(g, 1, 2) == 7);
      CHECK(locusGenes(g, 1)->socketTypes == swappedTypes(before, 0, 7));
      CHECK(locusGenes(g, 1)->socketTypes[7] == J);
      CHECK(locusGenes(g, 1)->socketTypes[0] == B);
    }
  }

  SECTION("the copy re-seats: every bond of a copied genome sits on a junction") {
    int failed = 0;
    int reseated = 0;
    int swapsChecked = 0;
    for (int k = 0; k < 400; ++k) {
      evolab::Rng rng(static_cast<std::uint64_t>(8100 + k));
      evolab::GenomeCopyReport report;
      const Genome c = evolab::copyGenomeWithEntropy(germ, rng, {}, {}, &report);
      failed += report.bondsFailed;
      reseated += report.bondsReseated;
      // The swap (D83): in a copy whose every type flip moved a bond (one flip per migration, no
      // locus or axon added or removed), every cell has the germ's multiset of socket types.
      if (report.bondsReseated > 0 && report.socketTypeFlips == report.bondsReseated &&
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
          REQUIRE(s < evolab::kWorldHubSocketCount);
          CHECK(l->socketTypes[s] == J);
        }
      }
    }
    // Before 2026-11-27 (g) this asserted failed > 0 (gen-0 cells have no spare junction). Every
    // gen-0 cell has a socket with room, so a migrating bond always finds one.
    std::cout << "[socket 3] 400 gen-0 copies: bonds migrated " << reseated << ", failed " << failed
              << "; copies whose types are checked for the swap " << swapsChecked << '\n';
    CHECK(reseated > 0);
    CHECK(swapsChecked > 10);
    CHECK(failed == 0);
  }
}

TEST_CASE("socket 4: the seating of a copy uses the child's hand", "[socket-types][handedness]") {
  // Since 2026-11-27 (e) the hand's flip is drawn before the structural errors, so a new locus is
  // seated in the hand the child will have. With no jitter the genome the structural errors work
  // on is the germ with the child's hand, so the seat is what the same structural error gives
  // there. The gen-0 kite (D79, 2026-11-27) is wired every cell to every other with every bone
  // held, and a duplicate of any of its cells has a held bone across another cell from every
  // socket, so every duplication is lost (hand 2); this samples insertions (one bone, seated by the
  // same search). Until then it sampled the torpedo's duplicates.
  Room room;
  const Genome germ = evolab::extractGenome(*room.camper());
  const evolab::GenomeCopyRates rates{0.0f, evolab::kMisalignmentRate};
  int checked = 0;
  int handMatters = 0;
  for (int k = 0; k < 40000 && checked < 6; ++k) {
    evolab::Rng rng(static_cast<std::uint64_t>(120000 + k));
    evolab::GenomeCopyReport report;
    const Genome c = evolab::copyGenomeWithEntropy(germ, rng, rates, {}, &report);
    if (c.organism.handedness == germ.organism.handedness ||
        c.morphology.loci.size() != germ.morphology.loci.size() + 1 ||
        report.bondsReseated > 0 || report.bondsFailed > 0) {
      continue;  // (a re-seat after the type draws could move the seat)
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
    const bool parentSeats = evolab::insertGenomeLocus(parent, attach, r2);
    const std::uint8_t expected = socketAt(child, attach, child.morphology.loci.back().nodeId);
    const std::uint8_t seat = socketAt(c, attach, added.nodeId);
    INFO("attach " << attach);
    CHECK(seat == expected);
    if (parentSeats && socketAt(parent, attach, parent.morphology.loci.back().nodeId) != seat) {
      ++handMatters;
    }
    ++checked;
  }
  std::cout << "[socket 4] flipped copies with one insertion checked " << checked
            << ", seat differs from the parent's hand in " << handMatters << '\n';
  CHECK(checked >= 3);
  CHECK(handMatters >= 1);
}

TEST_CASE("socket 5: push by type: an empty junction, a vent and a flagellum move nothing; only a "
          "bud site fills a sac",
          "[socket-types][push]") {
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
      RegisterTemplate t;
      t.expected.fill(3.5f);
      t.width = 7.0f;
      t.drive[3] = 1.0f;  // only the empty socket is driven
      o.findNode(1)->energyRegister.templates = {t};
      evolab::Rng rng(3);
      const std::int64_t before = evolab::stem::organismEnergy(o);
      for (std::uint64_t tick = 1; tick <= 20; ++tick) {
        evolab::stem::push(o, tick, rng);
      }
      CHECK(evolab::stem::organismEnergy(o) == before);
      if (type == B) {
        REQUIRE(o.sacs.size() == 1);
        CHECK(o.sacs.front().socket == 3);
        CHECK(o.findNode(1)->store.size() < 5000u);
      } else {
        CHECK(o.sacs.empty());
        CHECK(o.findNode(1)->store.size() == 5000u);  // the energy stays with the sender
        CHECK(o.findNode(1)->ledgerAxonOut == 0u);
        CHECK(o.findNode(2)->store.empty());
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
      t.expected.fill(3.5f);
      t.width = 7.0f;
      t.drive[s] = 1.0f;
      o.findNode(1)->energyRegister.templates = {t};
      evolab::Rng rng(3);
      evolab::stem::push(o, 1, rng);
      CHECK(o.neuralAxons.front().lastCarriedBytes > 0u);
      CHECK(o.sacs.empty());
    }
  }

  SECTION("clean room: the computer's bud site made a junction, a vent or a flagellum moves no "
          "energy; the run is the control's, store for store") {
    for (const SocketType type : {J, V, F}) {
      INFO("type " << static_cast<int>(type));
      Room room;
      Room control;
      room.camper()->findNode(C)->socketTypes[2] = type;
      driveSocket(*room.camper(), C, 2, 1.0f);
      for (int t = 0; t < 300; ++t) {
        room.step();
        control.step();
        REQUIRE(room.camper()->sacs.empty());
        REQUIRE(room.camper()->buds.empty());
      }
      const evolab::Organism& x = *room.camper();
      const evolab::Organism& y = *control.camper();
      REQUIRE(x.nodes.size() == y.nodes.size());
      for (std::size_t i = 0; i < x.nodes.size(); ++i) {
        CHECK(x.nodes[i].store.size() == y.nodes[i].store.size());
        CHECK(x.nodes[i].ledgerAxonOut == y.nodes[i].ledgerAxonOut);
      }
    }
  }

  SECTION("clean room: a sac forms only on a bud site") {
    Room room;
    // The computer drives every socket at 1.0, its empty ones included: of its empty sockets
    // only socket 2 is a bud site.
    for (std::uint8_t s = 0; s < evolab::kWorldHubSocketCount; ++s) {
      driveSocket(*room.camper(), C, s, 1.0f);
    }
    bool sacSeen = false;
    for (int t = 0; t < 50; ++t) {
      room.step();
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
          CHECK(cord->srcSocket == 2);
        }
      }
    }
    CHECK(sacSeen);
  }
}

TEST_CASE("socket 6: the placenta feeds only the child's first cell, once it exists, through the "
          "junction of its plan; the child's own axons feed the rest; the placenta never fruits",
          "[socket-types][fruiting][budding]") {
  Room room;
  // The growth 2 fixture (mutant gene values): the computer drives its bud site, the bud's
  // computer starts with a small store, and the copy is exact.
  driveSocket(*room.camper(), C, 2, 1.0f);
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
  int carriedBeforeBuilt = 0;
  int budCellSacsOnEmptyJunction = 0;
  for (int t = 0; t < 4000 && !bornAt; ++t) {
    room.step();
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
      CHECK(planned == 2);
      CHECK(placenta->socketTypes == evolab::SocketTypes{V, V, J, V, V, V, J, V});
      CHECK(placenta->energyRegister.templates.at(0).drive ==
            std::array<float, 8>{0, 0, 1, 0, 0, 0, 0, 0});
    }
    if (own->placentaNodeId != placentaId) {
      continue;
    }
    const auto& loci = own->genome.morphology.loci;
    const std::uint32_t firstLocus = own->genome.fruiting.buildOrder.front();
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
          if (room.world.tickCount() < builtAt[id]) {
            ++carriedBeforeBuilt;
          }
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
  std::cout << " placentaSacs=" << placentaSacs << " placentaBuds=" << placentaBuds << '\n';
  // The last cell is built and born in the same pass, so three of the four live in gestation.
  REQUIRE(builtAt.size() == 3);
  CHECK(fedAt.size() == 3);  // every child cell in gestation was fed (M by the placenta)
  CHECK(placentaAxonsToLaterCells == 0);
  CHECK(carriedBeforeBuilt == 0);
  CHECK(placentaSacs == 0);  // no runaway: the placenta has no bud site
  CHECK(placentaBuds == 0);
  CHECK(budCellSacsOnEmptyJunction == 0);
  CHECK(bornAt.has_value());
  CHECK(room.population.energyAudit().drift() == 0);
}
