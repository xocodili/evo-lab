// HGT is fusion (D259, Paul 2026-12-19; spec SPEC-hgt-fusion): a loose axon tip of body A that
// touches a free junction socket (a receptor) on a live cell of body B docks into it at the dock
// rate, and A and B become one body, C. No cell moves between bodies. It replaced the one-cell
// graft (D22, D24).
//
// Two (or three) gen-0 kites in a still, unfed world (supply 0). The loose axon is laid by hand
// (an open axon of A's outermost cell, its free tip pointing away from A) and B is moved so its
// nearest cell sits just past the tip; that cell is given a free junction (a vent made a junction:
// a gen-0 kite has none free). Built by the opt-in target evo-lab-placenta-tests
// (EVOLAB_PLACENTA_TESTS, tests/archive/placenta/CMakeLists.txt).

#include "support/BudProgram.hpp"

#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/Identity.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace {

using namespace evolab;

constexpr float kCell = kWorldCellSize;
constexpr float kHeight = kTerrainHeightScale;

TideConfig stillWater() {
  TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

EnergonConfig noSupply() {
  EnergonConfig config;
  config.supply = 0.0f;
  return config;
}

float angleGap(float a, float b) {
  return std::abs(std::remainder(a - b, 6.2831853f));
}

// Bytes put into a store by hand, booked as eaten so the cell's ledger balances.
void fill(SkeletonNode& cell, std::size_t bytes) {
  cell.store.insert(cell.store.end(), bytes, std::uint8_t{0x5A});
  cell.ledgerIngested += bytes;
}

std::int64_t totalEnergy(const std::vector<Organism>& population) {
  std::int64_t sum = 0;
  for (const Organism& o : population) {
    sum += stem::organismEnergy(o);
  }
  return sum;
}

std::set<std::uint64_t> cellUids(const Organism& o) {
  std::set<std::uint64_t> uids;
  for (const SkeletonNode& n : o.nodes) {
    uids.insert(n.uid);
  }
  return uids;
}

const Organism* findOrganism(const std::vector<Organism>& population, std::uint32_t id) {
  for (const Organism& o : population) {
    if (o.id == id && o.alive) {
      return &o;
    }
  }
  return nullptr;
}

int liveOrganisms(const std::vector<Organism>& population) {
  return static_cast<int>(std::count_if(population.begin(), population.end(),
                                        [](const Organism& o) { return o.alive; }));
}

struct Pond {
  BarrenWorld world{42, 128, Tide(stillWater())};
  EnergonField field{42, noSupply()};
  std::vector<Organism> population;
  std::uint32_t nextId = 1000;
  float siteX = 0.0f;
  float siteZ = 0.0f;

  // `bodies` gen-0 kites at the first wet site with a clear 12-cell disc around it, each 5 cells
  // east of the last (moved into contact by the tests).
  explicit Pond(int bodies = 2) {
    const int res = world.heightmap().resolution;
    const float half = static_cast<float>(res - 1) * kCell * 0.5f;
    CellPopulation seeded;
    bool placed = false;
    for (float x = -half + 20.0f; x <= half - 20.0f && !placed; x += kCell * 2.0f) {
      for (float z = -half + 20.0f; z <= half - 20.0f && !placed; z += kCell * 2.0f) {
        bool clear = world.isWetWorld(x, z, kCell);
        for (int i = 0; i < 24 && clear; ++i) {
          const float a = static_cast<float>(i) * 6.2831853f / 24.0f;
          for (float r : {4.0f, 8.0f, 12.0f}) {
            clear = clear && world.isWetWorld(x + std::sin(a) * r * kCell,
                                              z + std::cos(a) * r * kCell, kCell);
          }
        }
        if (clear) {
          placed = true;
          siteX = x;
          siteZ = z;
        }
      }
    }
    REQUIRE(placed);
    for (int b = 0; b < bodies; ++b) {
      REQUIRE(seeded.seedCamperAt(world, kCell, kHeight, siteX + 5.0f * kCell * static_cast<float>(b), siteZ,
                                  42 + static_cast<std::uint64_t>(b)));
    }
    population = seeded.organisms();
    REQUIRE(population.size() == static_cast<std::size_t>(bodies));
    // Every cell a store to pay with (the bond's price is paid by the arriving cell).
    for (Organism& o : population) {
      for (SkeletonNode& n : o.nodes) {
        fill(n, 2000);
      }
    }
  }

  HgtDockPassReport pass(float rate = 1.0f, std::uint64_t tick = 1) {
    HgtDockPassOptions options;
    options.dockRateOverride = rate;
    return tickHgtDockPass(population, field, world, kCell, kHeight, tick, nextId, options);
  }
};

void centroid(const Organism& o, float& x, float& z) {
  x = 0.0f;
  z = 0.0f;
  for (const SkeletonNode& n : o.nodes) {
    x += n.worldX;
    z += n.worldZ;
  }
  x /= static_cast<float>(o.nodes.size());
  z /= static_cast<float>(o.nodes.size());
}

// A loose axon of `o`: from its cell furthest along (ux, uz), its free tip one nominal bone length
// out along that direction. Returns its id; the tip in (tipX, tipZ).
std::uint32_t layLooseAxon(Organism& o, float ux, float uz, float& tipX, float& tipZ) {
  const SkeletonNode* from = &o.nodes.front();
  for (const SkeletonNode& n : o.nodes) {
    if (n.worldX * ux + n.worldZ * uz > from->worldX * ux + from->worldZ * uz) {
      from = &n;
    }
  }
  NeuralAxon axon = makeDevelopmentalAxon(from->id, o.freshNodeId());
  axon.uncappedNodeId = axon.dstNodeId;
  axon.boneRestLength = nominalBoneLength(kCell);
  const float linkTurn = worldDirectionToFrameTurn(o, from->id, std::atan2(ux, uz));
  axon.boneAngle = linkToLocalTurn(cellSocketFrame(*from), linkTurn);
  const std::uint32_t id = o.addNeuralAxon(axon).id;
  updateFreeBoneTips(o);
  const NeuralAxon* laid = o.findNeuralAxonById(id);
  REQUIRE(laid != nullptr);
  REQUIRE(axonIsDangling(*laid));
  REQUIRE(freeBoneTipPose(o, *laid, tipX, tipZ));
  return id;
}

// Move `b` (rigidly, no turn) so its cell furthest back along (ux, uz) sits just past the tip.
// Returns that cell's id.
std::uint32_t placeTouching(Organism& b, const BarrenWorld& world, float tipX, float tipZ,
                            float ux, float uz) {
  const SkeletonNode* back = &b.nodes.front();
  for (const SkeletonNode& n : b.nodes) {
    if (n.worldX * ux + n.worldZ * uz < back->worldX * ux + back->worldZ * uz) {
      back = &n;
    }
  }
  const float dx = tipX + ux * 0.25f * kCell - back->worldX;
  const float dz = tipZ + uz * 0.25f * kCell - back->worldZ;
  const std::uint32_t id = back->id;
  for (SkeletonNode& n : b.nodes) {
    n.worldX += dx;
    n.worldZ += dz;
  }
  b.adoptKinematicStateFromWorldPose(world, kCell, kHeight);
  return id;
}

int freeJunctions(const Organism& o, const SkeletonNode& cell) {
  int free = 0;
  for (std::size_t s = 0; s < cell.socketTypes.size(); ++s) {
    free += cell.socketTypes[s] == SocketType::Junction &&
            socketEmpty(o, cell.id, static_cast<std::uint8_t>(s));
  }
  return free;
}

// Give `cellId` of `o` a free junction: its first empty vent becomes a junction.
void openReceptor(Organism& o, std::uint32_t cellId) {
  SkeletonNode* cell = o.findNode(cellId);
  REQUIRE(cell != nullptr);
  for (std::size_t s = 0; s < cell->socketTypes.size(); ++s) {
    if (cell->socketTypes[s] == SocketType::Vent &&
        socketEmpty(o, cellId, static_cast<std::uint8_t>(s))) {
      cell->socketTypes[s] = SocketType::Junction;
      return;
    }
  }
  FAIL("no empty vent to make a junction");
}

// A and B in contact: A's loose axon east, B's westmost cell just past its tip.
struct Contact {
  std::uint32_t axonId = 0;
  std::uint32_t touchedId = 0;
  std::uint32_t liveId = 0;
  float tipX = 0.0f;
  float tipZ = 0.0f;
};

Contact touch(Pond& p, std::size_t ia, std::size_t ib, float ux, float uz, bool receptor = true) {
  Contact c;
  c.axonId = layLooseAxon(p.population[ia], ux, uz, c.tipX, c.tipZ);
  c.liveId = axonLiveEndNodeId(p.population[ia],
                               *p.population[ia].findNeuralAxonById(c.axonId));
  c.touchedId = placeTouching(p.population[ib], p.world, c.tipX, c.tipZ, ux, uz);
  if (receptor) {
    openReceptor(p.population[ib], c.touchedId);
  }
  return c;
}

}  // namespace

TEST_CASE("fusion 1: a loose tip fuses only into a free junction socket",
          "[fusion][part][gate1]") {
  SECTION("no free junction on the touched cell: nothing happens, nothing is paid") {
    Pond p;
    const Contact c = touch(p, 0, 1, 1.0f, 0.0f, false);
    const Organism& b = p.population[1];
    REQUIRE(freeJunctions(b, *b.findNode(c.touchedId)) == 0);  // a gen-0 kite has none free
    const std::vector<Organism> before = p.population;
    const HgtDockPassReport r = p.pass();
    CHECK(r.fusionEvents == 1);
    CHECK(r.fusionNoSocket == 1);
    CHECK(r.fusions == 0);
    REQUIRE(p.population.size() == 2);
    for (std::size_t i = 0; i < 2; ++i) {
      CHECK(p.population[i].id == before[i].id);
      CHECK(p.population[i].nodes.size() == before[i].nodes.size());
      CHECK(stem::organismEnergy(p.population[i]) == stem::organismEnergy(before[i]));
    }
    CHECK(axonIsDangling(*p.population[0].findNeuralAxonById(c.axonId)));
  }
  SECTION("a free junction: the tip docks into it and A and B are one body") {
    Pond p;
    const Contact c = touch(p, 0, 1, 1.0f, 0.0f);
    const HgtDockPassReport r = p.pass();
    CHECK(r.fusionEvents == 1);
    CHECK(r.fusions == 1);
    CHECK(liveOrganisms(p.population) == 1);
  }
}

TEST_CASE("fusion 2: fusion happens at the dock rate", "[fusion][part][gate1]") {
  Pond p;
  (void)touch(p, 0, 1, 1.0f, 0.0f);
  const std::vector<Organism> start = p.population;
  const float rate = axonDockRate(p.world.entropyRate());
  REQUIRE(rate > 0.0f);
  const int trials = 2000;
  int fused = 0;
  int fired = 0;
  for (int t = 0; t < trials; ++t) {
    p.population = start;
    p.world.reseedRandom(1000 + static_cast<std::uint64_t>(t));
    const HgtDockPassReport r = p.pass(-1.0f, 1);  // the world's rate
    fused += r.fusions;
    fired += r.fusionEvents;
  }
  const double mean = static_cast<double>(trials) * rate;
  const double sd = std::sqrt(mean * (1.0 - rate));
  INFO("rate " << rate << " fused " << fused << " expected " << mean << " sd " << sd);
  std::cout << "[fusion 2] rate " << rate << ": " << fused << " fusions in " << trials
            << " ticks of contact (expected " << mean << ", sd " << sd << ")\n";
  CHECK(fused == fired);  // every fired draw fuses here: the socket and the room are there
  CHECK(std::abs(static_cast<double>(fused) - mean) <= 4.0 * sd);
  CHECK(fused > 0);
}

TEST_CASE("fusion 3: C holds every cell of A and B, B's ids remapped, no cell moves",
          "[fusion][part][gate1]") {
  Pond p;
  const Contact c = touch(p, 0, 1, 1.0f, 0.0f);
  const Organism a = p.population[0];
  const Organism b = p.population[1];
  const std::int64_t energyBefore = totalEnergy(p.population);

  const HgtDockPassReport r = p.pass(1.0f, 77);
  REQUIRE(r.fusions == 1);
  REQUIRE(liveOrganisms(p.population) == 1);
  const Organism& fused = *std::find_if(p.population.begin(), p.population.end(),
                                        [](const Organism& o) { return o.alive; });

  // Identity (D129): a new id, both parents, origin fusion, its own books.
  CHECK(fused.id == 1000);
  CHECK(p.nextId == 1001);
  CHECK(fused.parentOrganismId == a.id);
  CHECK(fused.fusionParentOrganismId == b.id);
  CHECK(fused.origin == OrganismOrigin::Fusion);
  CHECK(fused.originTick == 77);
  CHECK(fused.createdAtTick == 77);
  CHECK(fused.ledgerEntropy == 0);
  CHECK(fused.ledgerEndowment == 0);
  CHECK(r.endedBooks.endowment == a.ledgerEndowment + b.ledgerEndowment);
  CHECK(r.endedBooks.entropy == a.ledgerEntropy + b.ledgerEntropy);

  // Every cell of both, each keeping its world id (uid), and nothing else.
  REQUIRE(fused.nodes.size() == a.nodes.size() + b.nodes.size());
  std::set<std::uint64_t> both = cellUids(a);
  const std::set<std::uint64_t> bUids = cellUids(b);
  both.insert(bUids.begin(), bUids.end());
  REQUIRE(both.size() == fused.nodes.size());  // uids are world-unique
  CHECK(cellUids(fused) == both);

  // A's ids are kept; B's are moved up past A's, one shift for all of them.
  std::map<std::uint64_t, const SkeletonNode*> byUid;
  for (const SkeletonNode& n : fused.nodes) {
    byUid[n.uid] = &n;
  }
  std::map<std::uint32_t, std::uint32_t> bId;  // B's id -> its id in C
  for (const SkeletonNode& n : a.nodes) {
    CHECK(byUid.at(n.uid)->id == n.id);
  }
  for (const SkeletonNode& n : b.nodes) {
    bId[n.id] = byUid.at(n.uid)->id;
  }
  const std::uint32_t shift = bId.begin()->second - bId.begin()->first;
  CHECK(shift >= a.freshNodeId() - 1);
  for (const auto& [from, to] : bId) {
    CHECK(to == from + shift);
  }
  std::set<std::uint32_t> ids;
  for (const SkeletonNode& n : fused.nodes) {
    CHECK(ids.insert(n.id).second);  // ids unique in C
  }

  // No cell moves: every cell where it was, with its store, plan and frame facing the same way
  // in the world. Only the arriving cell (A's, the loose axon's live end) paid the bond's bone
  // (D145 as amended 2026-12-06); the touched cell paid nothing.
  for (const Organism* src : {&a, &b}) {
    for (const SkeletonNode& n : src->nodes) {
      const SkeletonNode& m = *byUid.at(n.uid);
      CHECK(m.worldX == n.worldX);
      CHECK(m.worldZ == n.worldZ);
      CHECK(m.plan == n.plan);
      CHECK(m.neuron == n.neuron);
      // Its socket 0 faces the same way in the world (D98: the frame turn is from the link frame).
      // A cell's link-to-world turn is measured, the mean over its tree bones (AxonBones.cpp), so
      // the touched cell's moves by a hair with the bond among them (the bodies flex).
      CHECK(angleGap(frameTurnToWorldDirection(fused, m.id, m.socketFrameTurn),
                     frameTurnToWorldDirection(*src, n.id, n.socketFrameTurn)) < 0.02f);
      if (src == &a && n.id == c.liveId) {
        CHECK(m.store.size() < n.store.size());
      } else {
        CHECK(m.store.size() == n.store.size());
        CHECK(m.debtBytes == n.debtBytes);
      }
    }
  }

  // Every axon of both: B's under ids moved past A's, every end remapped; uids kept.
  REQUIRE(fused.neuralAxons.size() == a.neuralAxons.size() + b.neuralAxons.size());
  std::map<std::uint64_t, const NeuralAxon*> axonByUid;
  for (const NeuralAxon& x : fused.neuralAxons) {
    if (x.uid != 0) {
      axonByUid[x.uid] = &x;
    }
  }
  for (const NeuralAxon& x : b.neuralAxons) {
    const NeuralAxon& y = *axonByUid.at(x.uid);
    CHECK(y.srcNodeId == bId.at(x.srcNodeId));
    CHECK(y.dstNodeId == bId.at(x.dstNodeId));
    CHECK(y.srcSocket == x.srcSocket);
    CHECK(y.dstSocket == x.dstSocket);
    CHECK(y.boneAngle == x.boneAngle);  // in its source cell's own frame
    CHECK(y.id > a.lastAxonId);
  }
  std::set<std::uint32_t> axonIds;
  for (const NeuralAxon& x : fused.neuralAxons) {
    CHECK(axonIds.insert(x.id).second);
  }

  // The bond: A's loose axon, now from its live cell into the touched cell's free junction, its
  // bone the distance it spans (D205), passive, an ordinary axon.
  const NeuralAxon* bond = fused.findNeuralAxonById(c.axonId);
  REQUIRE(bond != nullptr);
  CHECK_FALSE(axonIsDangling(*bond));
  CHECK(bond->srcNodeId == c.liveId);
  CHECK(bond->dstNodeId == bId.at(c.touchedId));
  const SkeletonNode& touched = *fused.findNode(bId.at(c.touchedId));
  const SkeletonNode& live = *fused.findNode(c.liveId);
  REQUIRE(bond->dstSocket < touched.socketTypes.size());
  CHECK(touched.socketTypes[bond->dstSocket] == SocketType::Junction);
  CHECK(std::abs(bond->boneRestLength -
                 std::hypot(touched.worldX - live.worldX, touched.worldZ - live.worldZ)) < 1.0e-4f);
  CHECK_FALSE(bond->boneMuscle);
  CHECK_FALSE(bond->placentaJoin);
  CHECK(bond->structuralMass > 0);
  CHECK(freeJunctions(fused, touched) == 0);
  // One body by its bones: the bond joins A's piece to B's.
  bool joined = false;
  for (const SkeletonLink& link : fused.skeletonLinks()) {
    joined = joined || (std::min(link.parentNodeId, link.childNodeId) == c.liveId &&
                        std::max(link.parentNodeId, link.childNodeId) == bId.at(c.touchedId));
  }
  CHECK(joined);
  // The root by the existing rule: A's mouth (A's cells come first).
  CHECK(fused.rootNodeId == a.rootNodeId);
  CHECK(fused.computerNodeId == a.computerNodeId);

  // Ledger: nothing made or lost.
  CHECK(r.energyDrift == 0);
  CHECK(totalEnergy(p.population) + r.endedBooks.energy() == energyBefore);
  CHECK(stem::ledgerImbalancedNodes(fused) == 0);
}

TEST_CASE("fusion 4: a pregnant mother fusing keeps her bud intact, and both plans bud",
          "[fusion][part][gate1]") {
  Pond p;
  // B is the mother: a bud on her computer, two cells grown.
  {
    Organism& mother = p.population[1];
    SkeletonNode* hub = mother.findNode(mother.computerNodeId);
    fill(*hub, placentaBuildBytes(mother.fruiting, p.world.entropyRate()) + 64);
    ParthenogenesisPassOptions options;
    options.copyRates = GenomeCopyRates(0.0f, 0.0f);
    Rng rng(11);
    REQUIRE(initiateBud(mother, mother.computerNodeId, kCell, 1, p.world.entropyRate(), rng,
                        options));
    fill(*mother.findNode(mother.buds.front().placentaNodeId), 300000);
    REQUIRE(testsupport::growNextBudCell(mother, 0, p.world.entropyRate(), Rng(5)));
    REQUIRE(testsupport::growNextBudCell(mother, 0, p.world.entropyRate(), Rng(6)));
  }
  // The two bodies carry different plans (D123): B's is a copy with another plan id.
  {
    auto other = std::make_shared<Genome>(*p.population[1].nodes.front().plan);
    other->lineage.planId = 0xB0B;
    const std::vector<std::uint32_t> inBud = budNodeIds(p.population[1]);
    for (SkeletonNode& n : p.population[1].nodes) {
      if (std::find(inBud.begin(), inBud.end(), n.id) == inBud.end()) {
        n.plan = other;
      }
    }
    auto mine = std::make_shared<Genome>(*p.population[0].nodes.front().plan);
    mine->lineage.planId = 0xA0A;
    for (SkeletonNode& n : p.population[0].nodes) {
      n.plan = mine;
    }
  }
  // A touches the mother from the west (her westmost cell; not her bud, which is grown off her
  // computer).
  (void)touch(p, 0, 1, 1.0f, 0.0f);
  const auto uidOf = [](const Organism& o, std::uint32_t id) {
    const SkeletonNode* n = o.findNode(id);
    return n != nullptr ? n->uid : 0;
  };
  const auto axonUidOf = [](const Organism& o, std::uint32_t id) {
    const NeuralAxon* x = o.findNeuralAxonById(id);
    return x != nullptr ? x->uid : 0;
  };
  // The identity pass gives the bud's new cells and axons their world ids (as the tick's end does).
  {
    IdentityCounters counters;
    counters.nextCellUid = 100000;
    counters.nextAxonUid = 100000;
    counters.nextPlanId = 100000;
    stampIdentities(p.population, counters);
  }
  const Organism stamped = p.population[1];
  const BudState& bud0 = stamped.buds.front();
  REQUIRE(uidOf(stamped, bud0.placentaNodeId) != 0);
  REQUIRE(bud0.cordAxonId != 0);

  const HgtDockPassReport r = p.pass();
  REQUIRE(r.fusions == 1);
  REQUIRE(r.energyDrift == 0);
  Organism* fusedPtr = nullptr;
  for (Organism& o : p.population) {
    if (o.alive) {
      fusedPtr = &o;
    }
  }
  REQUIRE(fusedPtr != nullptr);
  Organism& fused = *fusedPtr;

  // The bud went into C whole: the same hub, placenta, cells, join and cord (by world id), still
  // joined, its head where it was.
  REQUIRE(fused.buds.size() == 1);
  const BudState& bud = fused.buds.front();
  CHECK(uidOf(fused, bud.hubNodeId) == uidOf(stamped, bud0.hubNodeId));
  CHECK(uidOf(fused, bud.placentaNodeId) == uidOf(stamped, bud0.placentaNodeId));
  REQUIRE(bud.builtNodeIds.size() == bud0.builtNodeIds.size());
  for (std::size_t i = 0; i < bud.builtNodeIds.size(); ++i) {
    CHECK(uidOf(fused, bud.builtNodeIds[i]) == uidOf(stamped, bud0.builtNodeIds[i]));
  }
  CHECK(axonUidOf(fused, bud.joinAxonId) == axonUidOf(stamped, bud0.joinAxonId));
  CHECK(axonUidOf(fused, bud.cordAxonId) == axonUidOf(stamped, bud0.cordAxonId));
  CHECK(uidOf(fused, bud.builder.head.cursor) == uidOf(stamped, bud0.builder.head.cursor));
  CHECK(bud.nextStep == bud0.nextStep);
  CHECK(bud.plan == bud0.plan);
  const NeuralAxon* join = fused.findNeuralAxonById(bud.joinAxonId);
  REQUIRE(join != nullptr);
  CHECK(join->placentaJoin);
  CHECK(join->srcNodeId == bud.hubNodeId);
  CHECK(join->dstNodeId == bud.placentaNodeId);
  const NeuralAxon* cord = fused.findNeuralAxonById(bud.cordAxonId);
  REQUIRE(cord != nullptr);
  CHECK(cord->srcNodeId == bud.placentaNodeId);
  CHECK_FALSE(axonIsDangling(*cord));
  // Its head goes on building in C.
  CHECK(testsupport::growNextBudCell(fused, 0, p.world.entropyRate(), Rng(9)));
  CHECK(fused.buds.front().nextStep == bud0.nextStep + 1);

  // Both plans bud: each computer copies its own plan (D123). A's computer has no bud yet.
  SkeletonNode* hubA = fused.findNode(fused.computerNodeId);
  REQUIRE(hubA != nullptr);
  REQUIRE(hubA->plan->lineage.planId == 0xA0A);
  fill(*hubA, placentaBuildBytes(hubA->plan->fruiting, p.world.entropyRate()) + 64);
  ParthenogenesisPassOptions options;
  options.copyRates = GenomeCopyRates(0.0f, 0.0f);
  Rng rng(12);
  REQUIRE(initiateBud(fused, hubA->id, kCell, 2, p.world.entropyRate(), rng, options));
  REQUIRE(fused.buds.size() == 2);
  CHECK(fused.buds.back().genome.lineage.parentPlanId == 0xA0A);
  CHECK(fused.buds.front().genome.lineage.parentPlanId != 0xA0A);  // the mother's: her own plan
  // B's cells keep B's plan (fusion 5 has each computer bud from its own).
  int bCells = 0;
  for (const SkeletonNode& n : fused.nodes) {
    if (n.plan != nullptr && n.plan->lineage.planId == 0xB0B) {
      ++bCells;
      CHECK(n.uid != 0);
    }
  }
  CHECK(bCells == 4);
  CHECK(stem::ledgerImbalancedNodes(fused) == 0);
}

TEST_CASE("fusion 5: both plans bud, each computer from its own", "[fusion][part][gate1]") {
  Pond p;
  auto planA = std::make_shared<Genome>(*p.population[0].nodes.front().plan);
  planA->lineage.planId = 0xA0A;
  auto planB = std::make_shared<Genome>(*p.population[1].nodes.front().plan);
  planB->lineage.planId = 0xB0B;
  for (SkeletonNode& n : p.population[0].nodes) {
    n.plan = planA;
  }
  for (SkeletonNode& n : p.population[1].nodes) {
    n.plan = planB;
  }
  const Contact c = touch(p, 0, 1, 1.0f, 0.0f);
  (void)c;
  const std::uint32_t computerB = p.population[1].computerNodeId;
  const std::uint64_t computerBUid = p.population[1].findNode(computerB)->uid;
  REQUIRE(p.pass().fusions == 1);
  Organism* fusedPtr = nullptr;
  for (Organism& o : p.population) {
    if (o.alive) {
      fusedPtr = &o;
    }
  }
  REQUIRE(fusedPtr != nullptr);
  Organism& fused = *fusedPtr;
  std::vector<std::uint32_t> computers;
  for (const SkeletonNode& n : fused.nodes) {
    if (n.alive && n.neuron == NeuronType::Computer) {
      computers.push_back(n.id);
    }
  }
  REQUIRE(computers.size() == 2);
  ParthenogenesisPassOptions options;
  options.copyRates = GenomeCopyRates(0.0f, 0.0f);
  std::set<std::uint64_t> parents;
  for (const std::uint32_t hubId : computers) {
    SkeletonNode* hub = fused.findNode(hubId);
    fill(*hub, placentaBuildBytes(hub->plan->fruiting, p.world.entropyRate()) + 64);
    Rng rng(13 + hubId);
    REQUIRE(initiateBud(fused, hubId, kCell, 2, p.world.entropyRate(), rng, options));
    const BudState& bud = fused.buds.back();
    CHECK(bud.hubNodeId == hubId);
    const SkeletonNode* builtFrom = fused.findNode(hubId);
    CHECK(bud.genome.lineage.parentPlanId == builtFrom->plan->lineage.planId);
    if (builtFrom->uid == computerBUid) {
      CHECK(bud.genome.lineage.parentPlanId == 0xB0B);
    } else {
      CHECK(bud.genome.lineage.parentPlanId == 0xA0A);
    }
    parents.insert(bud.genome.lineage.parentPlanId);
  }
  CHECK(parents == std::set<std::uint64_t>{0xA0A, 0xB0B});
}

TEST_CASE("fusion 6: C splits again when the bond shears", "[fusion][part][gate1]") {
  Pond p;
  const Contact c = touch(p, 0, 1, 1.0f, 0.0f);
  const std::set<std::uint64_t> uidsA = cellUids(p.population[0]);
  const std::set<std::uint64_t> uidsB = cellUids(p.population[1]);
  REQUIRE(p.pass().fusions == 1);
  Organism* fusedPtr = nullptr;
  for (Organism& o : p.population) {
    if (o.alive) {
      fusedPtr = &o;
    }
  }
  REQUIRE(fusedPtr != nullptr);
  const std::uint32_t fusedId = fusedPtr->id;
  // The bond breaks as a shear breaks an axon (D124, D204): its structure into the water, the
  // axon deleted.
  {
    Organism& fused = *fusedPtr;
    Rng rng(7);
    for (NeuralAxon& x : fused.neuralAxons) {
      if (x.id == c.axonId) {
        stem::releaseAxonStructure(fused, x, p.field, p.world.entropyRate(), rng);
      }
    }
    fused.neuralAxons.erase(std::remove_if(fused.neuralAxons.begin(), fused.neuralAxons.end(),
                                           [&](const NeuralAxon& x) { return x.id == c.axonId; }),
                            fused.neuralAxons.end());
    fused.kinematicsSkeletonScratchValid_ = false;
  }
  p.population.erase(std::remove_if(p.population.begin(), p.population.end(),
                                    [](const Organism& o) { return !o.alive; }),
                     p.population.end());
  const std::int64_t before = totalEnergy(p.population);
  const TissueDisposalPassReport d =
      disposeDeadTissuePass(p.population, p.field, p.world, kCell, kHeight, 3, p.nextId);
  CHECK(d.piecesSplit == 1);
  CHECK(d.energyDrift == 0);
  CHECK(totalEnergy(p.population) + d.endedBooks.energy() == before);
  REQUIRE(liveOrganisms(p.population) == 2);
  std::vector<std::set<std::uint64_t>> pieces;
  for (const Organism& o : p.population) {
    CHECK(o.origin == OrganismOrigin::Split);
    CHECK(o.parentOrganismId == fusedId);
    CHECK(o.id != fusedId);
    pieces.push_back(cellUids(o));
  }
  CHECK(((pieces[0] == uidsA && pieces[1] == uidsB) || (pieces[0] == uidsB && pieces[1] == uidsA)));
}

TEST_CASE("fusion 7: chains in one pass resolve in (organism id, axon id) order",
          "[fusion][part][gate1]") {
  // Three kites in a row: A's tip touches B from the west, E's touches B from the east. A (the
  // lower id) fuses first; E's contact then finds B inside C and fuses into it.
  const auto run = [](bool reversed) {
    Pond p(3);
    Contact ab = touch(p, 0, 1, 1.0f, 0.0f);
    const std::uint32_t idA = p.population[0].id;
    const std::uint32_t idE = p.population[2].id;
    // E's loose axon west, and E moved so its tip sits just west of... B's eastmost cell.
    Organism& b = p.population[1];
    const SkeletonNode* east = &b.nodes.front();
    for (const SkeletonNode& n : b.nodes) {
      if (n.worldX > east->worldX) {
        east = &n;
      }
    }
    const std::uint32_t eastId = east->id;
    const float ex = east->worldX;
    const float ez = east->worldZ;
    float tipX = 0.0f;
    float tipZ = 0.0f;
    Organism& e = p.population[2];
    const std::uint32_t eAxon = layLooseAxon(e, -1.0f, 0.0f, tipX, tipZ);
    const float dx = ex + 0.25f * kCell - tipX;
    const float dz = ez - tipZ;
    for (SkeletonNode& n : e.nodes) {
      n.worldX += dx;
      n.worldZ += dz;
    }
    e.adoptKinematicStateFromWorldPose(p.world, kCell, kHeight);
    openReceptor(b, eastId);
    (void)eAxon;
    (void)ab;
    const std::set<std::uint64_t> all = [&] {
      std::set<std::uint64_t> u;
      for (const Organism& o : p.population) {
        const std::set<std::uint64_t> s = cellUids(o);
        u.insert(s.begin(), s.end());
      }
      return u;
    }();
    if (reversed) {
      std::reverse(p.population.begin(), p.population.end());
    }
    const std::int64_t before = totalEnergy(p.population);
    const HgtDockPassReport r = p.pass();
    CHECK(r.fusionEvents == 2);
    CHECK(r.fusions == 2);
    CHECK(r.energyDrift == 0);
    CHECK(totalEnergy(p.population) + r.endedBooks.energy() == before);
    REQUIRE(liveOrganisms(p.population) == 1);
    const Organism* c = nullptr;
    for (const Organism& o : p.population) {
      if (o.alive) {
        c = &o;
      }
    }
    CHECK(cellUids(*c) == all);
    CHECK(c->nodes.size() == 12);
    CHECK(c->origin == OrganismOrigin::Fusion);
    CHECK(c->id == 1001);  // A + B took 1000, then (A + B) + E 1001
    CHECK(stem::ledgerImbalancedNodes(*c) == 0);
    std::vector<std::pair<std::uint64_t, std::uint32_t>> ids;
    for (const SkeletonNode& n : c->nodes) {
      ids.emplace_back(n.uid, n.id);
    }
    std::sort(ids.begin(), ids.end());
    // The second fusion is E's loose axon docking into C (A + B): E is its first parent.
    CHECK(c->parentOrganismId == idE);
    CHECK(c->fusionParentOrganismId == 1000);
    CHECK(idA < idE);
    return std::make_tuple(c->parentOrganismId, c->fusionParentOrganismId, c->rootNodeId, ids);
  };
  const auto forward = run(false);
  const auto backward = run(true);
  CHECK(forward == backward);
}
