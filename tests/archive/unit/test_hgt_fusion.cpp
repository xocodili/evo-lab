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
#include "sim/BuildProgram.hpp"
#include "sim/CamperCheckpoint.hpp"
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
constexpr float kRate = 0.03f;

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

TEST_CASE("fusion 1b: a placenta's free junction takes a stranger like any cell's (Paul 2026-12-24)",
          "[fusion][part][gate1]") {
  Pond p;
  // B carries a bud, its cord socket still empty (no GROW yet).
  Organism& b = p.population[1];
  SkeletonNode* hub = b.findNode(b.computerNodeId);
  REQUIRE(hub != nullptr);
  fill(*hub, placentaBuildBytes(b.fruiting, kRate) + 64);
  ParthenogenesisPassOptions options;
  options.copyRates = GenomeCopyRates(0.0f, 0.0f);
  options.forceBudStart = true;
  Rng rng(11);
  REQUIRE(initiateBud(b, b.computerNodeId, kCell, 1, kRate, rng, options));
  const std::uint32_t placentaId = b.buds.front().placentaNodeId;
  const SkeletonNode& placenta = *b.findNode(placentaId);
  hub = b.findNode(b.computerNodeId);
  float ux = hub->worldX - placenta.worldX;
  float uz = hub->worldZ - placenta.worldZ;
  const float r = std::hypot(ux, uz);
  ux /= r;
  uz /= r;
  // A's loose axon runs at the placenta from outside; B is moved so the placenta sits at its tip.
  Contact c;
  c.axonId = layLooseAxon(p.population[0], ux, uz, c.tipX, c.tipZ);
  c.touchedId = placeTouching(p.population[1], p.world, c.tipX, c.tipZ, ux, uz);
  REQUIRE(c.touchedId == placentaId);
  const std::uint8_t cordSocket = p.population[1].buds.front().placentaFeedSocket;
  REQUIRE(socketEmpty(p.population[1], placentaId, cordSocket));
  SECTION("alive: they fuse, the stranger's axon in the cord's socket, and GROW then fizzles") {
    const HgtDockPassReport report = p.pass();
    REQUIRE(report.fusions == 1);
    const Organism* fused = nullptr;
    for (const Organism& o : p.population) {
      if (o.alive) fused = &o;
    }
    REQUIRE(fused != nullptr);
    REQUIRE(fused->buds.size() == 1);
    const NeuralAxon* bond = fused->findNeuralAxonById(c.axonId);
    REQUIRE(bond != nullptr);
    CHECK(bond->dstNodeId == fused->buds.front().placentaNodeId);
    CHECK(bond->dstSocket == cordSocket);
    CHECK(isPlacenta(*fused->findNode(bond->dstNodeId)));
    Organism body = *fused;
    fill(*body.findNode(body.buds.front().placentaNodeId), 200000);
    int cells = 0;
    bool fizzled = false;
    for (int i = 0; i < 40; ++i) {
      const build::BudStep s = build::stepBud(body, 0, kRate, Rng(5));
      if (s.op == build::Op::Grow && s.outcome == build::StepOutcome::Executed) {
        fizzled = fizzled || s.fizzled;
        cells += s.fizzled ? 0 : 1;
      }
    }
    CHECK(fizzled);
    CHECK(cells == 0);  // no child's cell is ever built
  }
  SECTION("dead: no target") {
    Organism& carrier = p.population[1];
    Rng killRng(3);
    stem::killCell(carrier, *carrier.findNode(placentaId), p.field, kRate, killRng);
    const HgtDockPassReport report = p.pass();
    CHECK(report.fusions == 0);
  }
}

namespace {

// A bud on the computer of `o`, its placenta's store filled by `bytes`.
BudState budOn(Pond& p, Organism& o, std::size_t bytes) {
  fill(*o.findNode(o.computerNodeId), placentaBuildBytes(o.fruiting, kRate) + 64);
  ParthenogenesisPassOptions options;
  options.copyRates = GenomeCopyRates(0.0f, 0.0f);
  options.forceBudStart = true;
  Rng rng(11);
  REQUIRE(initiateBud(o, o.computerNodeId, kCell, 1, kRate, rng, options));
  fill(*o.findNode(o.buds.front().placentaNodeId), bytes);
  IdentityCounters counters;
  counters.nextCellUid = 100000;
  counters.nextAxonUid = 100000;
  counters.nextPlanId = 100000;
  stampIdentities(p.population, counters);
  return o.buds.front();
}

// Every id of `o` once, and every record of it naming something that is there. An end that is not
// there is allowed where the axon is open at it (a loose tip).
void checkRecords(const Organism& o) {
  std::set<std::uint32_t> cells, axons;
  std::set<std::uint64_t> uids;
  for (const SkeletonNode& n : o.nodes) {
    CHECK(cells.insert(n.id).second);
    if (n.uid != 0) CHECK(uids.insert(n.uid).second);
  }
  for (const NeuralAxon& a : o.neuralAxons) {
    CHECK(axons.insert(a.id).second);
    CHECK((cells.count(a.srcNodeId) == 1 || a.uncappedNodeId == a.srcNodeId));
    CHECK((cells.count(a.dstNodeId) == 1 || a.uncappedNodeId == a.dstNodeId));
    CHECK((a.uncappedNodeId == 0 || a.uncappedNodeId == a.srcNodeId ||
           a.uncappedNodeId == a.dstNodeId));
  }
  for (const BudState& b : o.buds) {
    CHECK(cells.count(b.hubNodeId) == 1);
    CHECK(cells.count(b.placentaNodeId) == 1);
    CHECK(axons.count(b.joinAxonId) == 1);
    CHECK((b.cordAxonId == 0 || axons.count(b.cordAxonId) == 1));
  }
  CHECK(stem::ledgerImbalancedNodes(o) == 0);
}

}  // namespace

TEST_CASE("fusion 1c: a dying placenta's join never docks", "[fusion][part][gate1]") {
  // B's placenta is dying, so its join is open; a cell of A with a free junction is put at that tip
  // (beside the dying cell: head on, the dying cell itself leaves the bond's bone no room). Wherever
  // the same axon would dock as any other loose end, the join does not.
  Pond p;
  Organism& b = p.population[1];
  const BudState bud = budOn(p, b, 1000);
  Rng rng(3);
  stem::killCell(b, *b.findNode(bud.placentaNodeId), p.field, kRate, rng);
  const NeuralAxon* join = b.findNeuralAxonById(bud.joinAxonId);
  REQUIRE(join != nullptr);
  REQUIRE(join->placentaJoin);
  REQUIRE(axonIsDangling(*join));
  float x0 = 0.0f, z0 = 0.0f, x1 = 0.0f, z1 = 0.0f;
  REQUIRE(openBoneEndSegment(b, *join, x0, z0, x1, z1));
  const float length = std::hypot(x1 - x0, z1 - z0);
  const float ux = (x1 - x0) / length;
  const float uz = (z1 - z0) / length;
  const std::vector<Organism> start = p.population;
  for (const float side : {-0.5f, 0.5f}) {
    for (const float along : {-0.3f, -0.25f}) {
      // A lies off to that side of the join, its nearest cell there.
      const float sx = side < 0.0f ? uz : -uz;
      const float sz = side < 0.0f ? -ux : ux;
      const float off = (std::abs(side) - 0.25f) * kCell;  // placeTouching adds the quarter cell
      const auto passWith = [&](bool isJoin) {
        p.population = start;
        openReceptor(p.population[0],
                     placeTouching(p.population[0], p.world, x1 + ux * along * kCell + sx * off,
                                   z1 + uz * along * kCell + sz * off, sx, sz));
        p.population[1].findNeuralAxonById(bud.joinAxonId)->placentaJoin = isJoin;
        return p.pass();
      };
      REQUIRE(passWith(false).fusions == 1);
      const HgtDockPassReport report = passWith(true);
      CHECK(report.candidates == 0);
      CHECK(report.fusions == 0);
      CHECK(liveOrganisms(p.population) == 2);
    }
  }
}

TEST_CASE("fusion 1d: two bodies fuse while a placenta is dying: books, ids and records hold",
          "[fusion][part][gate1]") {
  for (const std::size_t pregnant : {std::size_t{0}, std::size_t{1}}) {  // the taken or the taker
    for (const bool ended : {true, false}) {  // its pregnancy over, or not yet looked at
      INFO("pregnant " << pregnant << " ended " << ended);
      Pond p;
      Organism& m = p.population[pregnant];
      const BudState bud = budOn(p, m, 1000);
      Rng rng(3);
      stem::killCell(m, *m.findNode(bud.placentaNodeId), p.field, kRate, rng);
      std::uint64_t t = 1;
      if (ended) {
        const ReproductionPassReport r = tickParthenogenesisPass(
            p.population, p.field, p.world, kCell, kHeight, t++, p.nextId);
        REQUIRE(r.budEnds.size() == 1);
        REQUIRE(p.population[pregnant].buds.empty());
      }
      REQUIRE(p.population.size() == 2);
      const std::uint64_t placentaUid = p.population[pregnant].findNode(bud.placentaNodeId)->uid;
      const std::uint64_t joinUid =
          p.population[pregnant].findNeuralAxonById(bud.joinAxonId)->uid;
      REQUIRE(placentaUid != 0);
      REQUIRE(joinUid != 0);
      std::set<std::uint64_t> before = cellUids(p.population[0]);
      for (const std::uint64_t uid : cellUids(p.population[1])) before.insert(uid);
      // On the side away from the bud: the two mother bodies touch, not the placenta.
      (void)touch(p, 0, 1, 1.0f, 0.0f);
      const std::int64_t energy = totalEnergy(p.population);
      const HgtDockPassReport report = p.pass(1.0f, t++);
      REQUIRE(report.fusions == 1);
      CHECK(report.energyDrift == 0);
      CHECK(totalEnergy(p.population) + report.endedBooks.energy() == energy);
      const auto fused = [&]() -> Organism& {
        for (Organism& o : p.population) {
          if (o.alive) return o;
        }
        FAIL("no body");
        return p.population.front();
      };
      CHECK(cellUids(fused()) == before);
      checkRecords(fused());
      const auto placentaOf = [&]() -> const SkeletonNode* {
        for (const SkeletonNode& n : fused().nodes) {
          if (n.uid == placentaUid) return &n;
        }
        return nullptr;
      };
      const auto joinOf = [&]() -> const NeuralAxon* {
        for (const NeuralAxon& a : fused().neuralAxons) {
          if (a.uid == joinUid) return &a;
        }
        return nullptr;
      };
      REQUIRE(placentaOf() != nullptr);
      REQUIRE(joinOf() != nullptr);
      CHECK(placentaOf()->deathStage == CellDeathStage::Dying);
      CHECK(joinOf()->placentaJoin);
      CHECK(joinOf()->uncappedNodeId == placentaOf()->id);
      const std::uint32_t hubId = joinOf()->srcNodeId;
      const std::uint8_t site = joinOf()->srcSocket;
      // Its death goes on in the fused body, by the world's passes.
      const std::uint64_t until = t + 5000;
      while (placentaOf() != nullptr && t < until) {
        stem::push(fused(), t, kRate, rng);
        const TissueDisposalPassReport d =
            disposeDeadTissuePass(p.population, p.field, p.world, kCell, kHeight, t, p.nextId);
        REQUIRE(d.energyDrift == 0);
        const ReproductionPassReport r = tickParthenogenesisPass(
            p.population, p.field, p.world, kCell, kHeight, t, p.nextId);
        REQUIRE(r.energyDrift == 0);
        REQUIRE(liveOrganisms(p.population) == 1);
        ++t;
      }
      CHECK(placentaOf() == nullptr);
      CHECK(joinOf() == nullptr);
      CHECK(fused().buds.empty());
      CHECK(socketEmpty(fused(), hubId, site));
      checkRecords(fused());
    }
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

// --- Pedigree (D263, Paul 2026-12-21): credit follows the budding computer ----------------------

namespace {

// The live organism of `population` holding the cell with world id `uid`.
Organism* holderOf(std::vector<Organism>& population, std::uint64_t uid) {
  for (Organism& o : population) {
    if (!o.alive) {
      continue;
    }
    for (const SkeletonNode& n : o.nodes) {
      if (n.uid == uid) {
        return &o;
      }
    }
  }
  return nullptr;
}

std::uint32_t idByUid(const Organism& o, std::uint64_t uid) {
  for (const SkeletonNode& n : o.nodes) {
    if (n.uid == uid) {
      return n.id;
    }
  }
  return 0;
}

// Start a bud on `hubId` of `o` (copied without entropy) and pay its head's instructions.
void startBudOn(Organism& o, std::uint32_t hubId, float rate) {
  SkeletonNode* hub = o.findNode(hubId);
  REQUIRE(hub != nullptr);
  const FruitingGenes& fruiting = hub->plan != nullptr ? hub->plan->fruiting : o.fruiting;
  fill(*hub, placentaBuildBytes(fruiting, rate) + 64);
  ParthenogenesisPassOptions options;
  options.copyRates = GenomeCopyRates(0.0f, 0.0f);
  Rng rng(11 + hubId);
  REQUIRE(initiateBud(o, hubId, kCell, 2, rate, rng, options));
  SkeletonNode* placenta = o.findNode(o.buds.back().placentaNodeId);
  REQUIRE(placenta != nullptr);
  fill(*placenta, 300000);
}

// Build the last bud of the body holding `hubUid` to its launch and release it as a birth (the
// first stream seed whose cut holds). The child in `child`; the mother's id at the birth returned.
std::uint32_t birthFrom(Pond& p, std::uint64_t hubUid, Organism& child) {
  const float rate = p.world.entropyRate();
  for (std::uint64_t seed = 1; seed < 40; ++seed) {
    std::vector<Organism> population = p.population;
    std::uint32_t nextId = p.nextId;
    Organism* mother = holderOf(population, hubUid);
    REQUIRE(mother != nullptr);
    startBudOn(*mother, idByUid(*mother, hubUid), rate);
    const std::size_t b = mother->buds.size() - 1;
    REQUIRE(testsupport::buildBudToLaunch(*mother, b, rate, Rng(5)));
    std::vector<Organism> newborns;
    Rng rng(seed);
    const BudReleaseResult r = releaseBud(*mother, b, newborns, p.field, p.world, kCell, kHeight,
                                          9, nextId, rng, nullptr, BudEndReason::Birth);
    if (r.cutFailed) {
      continue;
    }
    REQUIRE(r.born);
    REQUIRE(newborns.size() == 1);
    child = newborns.front();
    return mother->id;
  }
  FAIL("no seed gave a clean cut");
  return 0;
}

// A and B fused into C (B's west cell touched by A's loose axon). Their ids and computers' uids.
struct Fused {
  std::uint32_t idA = 0;
  std::uint32_t idB = 0;
  std::uint32_t idC = 0;
  std::uint64_t computerA = 0;
  std::uint64_t computerB = 0;
};

Fused fuse(Pond& p) {
  Fused f;
  f.idA = p.population[0].id;
  f.idB = p.population[1].id;
  f.computerA = p.population[0].findNode(p.population[0].computerNodeId)->uid;
  f.computerB = p.population[1].findNode(p.population[1].computerNodeId)->uid;
  REQUIRE(f.computerA != 0);
  REQUIRE(f.computerB != 0);
  (void)touch(p, 0, 1, 1.0f, 0.0f);
  REQUIRE(p.pass().fusions == 1);
  const Organism* c = holderOf(p.population, f.computerA);
  REQUIRE(c != nullptr);
  REQUIRE(holderOf(p.population, f.computerB) == c);
  f.idC = c->id;
  return f;
}

}  // namespace

TEST_CASE("pedigree 1: a seeded body's cells carry its id; fusion keeps each cell's creature",
          "[fusion][pedigree][gate1]") {
  Pond p;
  for (const Organism& o : p.population) {
    for (const SkeletonNode& n : o.nodes) {
      CHECK(n.lineageOrganismId == o.id);  // the identity pass at seeding
    }
    CHECK(o.pedigreeParentOrganismId == 0);
  }
  const Organism a = p.population[0];
  const Organism b = p.population[1];
  const Fused f = fuse(p);
  const Organism& c = *holderOf(p.population, f.computerA);
  CHECK(c.parentOrganismId == f.idA);
  CHECK(c.fusionParentOrganismId == f.idB);
  CHECK(c.pedigreeParentOrganismId == 0);
  for (const SkeletonNode& n : a.nodes) {
    CHECK(c.findNode(idByUid(c, n.uid))->lineageOrganismId == f.idA);
  }
  for (const SkeletonNode& n : b.nodes) {
    CHECK(c.findNode(idByUid(c, n.uid))->lineageOrganismId == f.idB);
  }
}

TEST_CASE("pedigree 2: a fused body's child is credited to the creature whose computer budded",
          "[fusion][pedigree][gate1]") {
  SECTION("B's computer buds: the pedigree parent is B") {
    Pond p;
    const Fused f = fuse(p);
    Organism child;
    const std::uint32_t motherId = birthFrom(p, f.computerB, child);
    CHECK(motherId == f.idC);
    CHECK(child.origin == OrganismOrigin::Birth);
    CHECK(child.parentOrganismId == f.idC);  // unchanged: the body the child left
    CHECK(child.pedigreeParentOrganismId == f.idB);
    for (const SkeletonNode& n : child.nodes) {
      CHECK(n.lineageOrganismId == child.id);  // a child's cells are its own
    }
  }
  SECTION("A's computer buds: the pedigree parent is A") {
    Pond p;
    const Fused f = fuse(p);
    Organism child;
    (void)birthFrom(p, f.computerA, child);
    CHECK(child.parentOrganismId == f.idC);
    CHECK(child.pedigreeParentOrganismId == f.idA);
  }
  SECTION("an unfused mother: the pedigree parent is the mother") {
    Pond p;
    const std::uint32_t idB = p.population[1].id;
    const std::uint64_t hub = p.population[1].findNode(p.population[1].computerNodeId)->uid;
    Organism child;
    (void)birthFrom(p, hub, child);
    CHECK(child.parentOrganismId == idB);
    CHECK(child.pedigreeParentOrganismId == idB);
  }
  SECTION("B's computer, released early (torn cord): the pedigree parent is B") {
    Pond p;
    const Fused f = fuse(p);
    const float rate = p.world.entropyRate();
    Organism* c = holderOf(p.population, f.computerB);
    startBudOn(*c, idByUid(*c, f.computerB), rate);
    const std::size_t b = c->buds.size() - 1;
    REQUIRE(testsupport::growNextBudCell(*c, b, rate, Rng(5)));
    REQUIRE(testsupport::growNextBudCell(*c, b, rate, Rng(6)));
    std::vector<Organism> newborns;
    Rng rng(3);
    const BudReleaseResult r = releaseBud(*c, b, newborns, p.field, p.world, kCell, kHeight, 9,
                                          p.nextId, rng, nullptr, BudEndReason::CordTorn);
    CHECK(r.releasedEarly);
    REQUIRE(newborns.size() == 1);
    CHECK(newborns.front().parentOrganismId == f.idC);
    CHECK(newborns.front().pedigreeParentOrganismId == f.idB);
  }
}

TEST_CASE("pedigree 3: a split piece's bud is credited to the original creature",
          "[fusion][pedigree][gate1]") {
  Pond p;
  // The loose axon that becomes the bond, by id (fuse() lays it).
  const std::uint32_t idA = p.population[0].id;
  const std::uint32_t idB = p.population[1].id;
  const std::uint64_t computerA = p.population[0].findNode(p.population[0].computerNodeId)->uid;
  const std::uint64_t computerB = p.population[1].findNode(p.population[1].computerNodeId)->uid;
  const Contact contact = touch(p, 0, 1, 1.0f, 0.0f);
  REQUIRE(p.pass().fusions == 1);
  Organism* fused = holderOf(p.population, computerA);
  REQUIRE(fused != nullptr);
  const std::uint32_t idC = fused->id;
  // The bond shears (fusion 6): C falls into two pieces, each a new organism.
  {
    Rng rng(7);
    for (NeuralAxon& x : fused->neuralAxons) {
      if (x.id == contact.axonId) {
        stem::releaseAxonStructure(*fused, x, p.field, p.world.entropyRate(), rng);
      }
    }
    fused->neuralAxons.erase(
        std::remove_if(fused->neuralAxons.begin(), fused->neuralAxons.end(),
                       [&](const NeuralAxon& x) { return x.id == contact.axonId; }),
        fused->neuralAxons.end());
    fused->kinematicsSkeletonScratchValid_ = false;
  }
  p.population.erase(std::remove_if(p.population.begin(), p.population.end(),
                                    [](const Organism& o) { return !o.alive; }),
                     p.population.end());
  const TissueDisposalPassReport d =
      disposeDeadTissuePass(p.population, p.field, p.world, kCell, kHeight, 3, p.nextId);
  REQUIRE(d.piecesSplit == 1);
  const Organism* pieceA = holderOf(p.population, computerA);
  const Organism* pieceB = holderOf(p.population, computerB);
  REQUIRE(pieceA != nullptr);
  REQUIRE(pieceB != nullptr);
  REQUIRE(pieceA != pieceB);
  CHECK(pieceA->origin == OrganismOrigin::Split);
  CHECK(pieceA->parentOrganismId == idC);
  CHECK(pieceB->parentOrganismId == idC);
  const std::uint32_t pieceBId = pieceB->id;
  Organism childB;
  CHECK(birthFrom(p, computerB, childB) == pieceBId);
  CHECK(childB.parentOrganismId == pieceBId);
  CHECK(childB.pedigreeParentOrganismId == idB);
  Organism childA;
  (void)birthFrom(p, computerA, childA);
  CHECK(childA.pedigreeParentOrganismId == idA);
}

TEST_CASE("pedigree 4: a checkpoint round trip keeps both fields", "[fusion][pedigree][gate1]") {
  BarrenWorld world{42, 128, Tide(stillWater())};
  CellPopulation population;
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * kCell * 0.5f;
  int seeded = 0;
  for (float x = -half + 10.0f; x <= half - 10.0f && seeded < 2; x += kCell * 8.0f) {
    for (float z = -half + 10.0f; z <= half - 10.0f && seeded < 2; z += kCell * 8.0f) {
      if (population.seedCamperAt(world, kCell, kHeight, x, z, 42 + seeded)) {
        ++seeded;
      }
    }
  }
  REQUIRE(seeded == 2);
  const std::uint32_t id0 = population.organisms()[0].id;
  const std::uint32_t id1 = population.organisms()[1].id;
  // Values no pass would give, so a load that dropped them shows.
  {
    Organism* o = population.findById(id1);
    o->pedigreeParentOrganismId = 777;
    o->nodes.front().lineageOrganismId = 4242;
  }
  const std::string text = campersToJson(population, world, nullptr);
  CHECK(text.find("evolab.campers/6") != std::string::npos);
  CHECK(text.find("\"lineageOrganismId\"") != std::string::npos);
  CHECK(text.find("\"pedigreeParentOrganismId\"") != std::string::npos);
  CellPopulation loaded;
  CheckpointInfo info;
  std::string error;
  REQUIRE(campersFromJson(text, loaded, &info, &error));
  const Organism* l0 = loaded.findById(id0);
  const Organism* l1 = loaded.findById(id1);
  REQUIRE(l0 != nullptr);
  REQUIRE(l1 != nullptr);
  CHECK(l0->pedigreeParentOrganismId == 0);
  CHECK(l1->pedigreeParentOrganismId == 777);
  CHECK(l1->nodes.front().lineageOrganismId == 4242);
  for (std::size_t i = 1; i < l1->nodes.size(); ++i) {
    CHECK(l1->nodes[i].lineageOrganismId == id1);
  }
  for (const SkeletonNode& n : l0->nodes) {
    CHECK(n.lineageOrganismId == id0);
  }
  CHECK(campersToJson(loaded, world, nullptr) == text);
  // An older format is refused.
  std::string old = text;
  old.replace(old.find("evolab.campers/6"), 16, "evolab.campers/4");
  CellPopulation refused;
  CHECK_FALSE(campersFromJson(old, refused, &info, &error));
}
