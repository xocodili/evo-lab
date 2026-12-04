// Dying cells recycle themselves (D35, 2026-11-25).
//
// A dying cell's last act, in the same tick and before its axons are detached: it passes its
// store to its live neighbours over its connected axons (either direction), per axon at most
// that axon's bandwidth and at most the receiver's room, shared fairly; each passed byte pays
// the hop loss as heat. Only what cannot be passed bursts into the field. Gates are physics:
// every ledger balances and cells + field releases + heat is exactly conserved.

#include "support/BudProgram.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"
#include "support/BuildProvision.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <vector>

namespace {

using evolab::NeuronType;

evolab::EnergonConfig noSunfall() {
  evolab::EnergonConfig config;
  config.supply = 0.0f;
  return config;
}

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

// A gen-0 camper (all twelve developmental axons, seeded genes) at the origin.
// The side was 1.0 until 2026-12-04: under a cell diameter, no room for the program's GROW (D177).
evolab::Organism makeCamper(std::uint32_t id, std::uint64_t seed,
                           float boneLength = evolab::nominalBoneLength(evolab::kWorldCellSize)) {
  evolab::Organism organism = evolab::makeCamperOrganism(id, 0.0f, 0.0f, 1.0f, 0, 0, boneLength);
  evolab::Rng rng(seed);
  organism.finalizeSpawn(evolab::kEntropyRate, rng);
  organism.alive = true;
  return organism;
}

void resetLedger(evolab::SkeletonNode& node) {
  node.ledgerIngested = 0;
  node.ledgerAxonIn = 0;
  node.ledgerAxonOut = 0;
  node.ledgerSpent = 0;
  node.ledgerReleased = 0;
  node.ledgerBirthIn = 0;
  node.ledgerBirthOut = 0;
  node.ledgerGraftIn = 0;
  node.ledgerGraftOut = 0;
  node.ledgerDiscarded = 0;
}

// Fixture: give a cell exactly `units` of store, booked as a birth credit (ledger balances).
void setStore(evolab::SkeletonNode& node, std::size_t units) {
  resetLedger(node);
  node.store.assign(units, evolab::kNeuronConfidenceNeutral);
  node.ledgerBirthIn = units;
  // With the tank that holds it (D157; 2026-12-02: a store above its tank pays to cover itself
  // when bytes land, which would move this fixture's numbers).
  evolab::stem::growTankTo(node, units);
}

// Stores + structural mass (D55) + heat + releases.
std::int64_t organismEnergy(const evolab::Organism& organism) {
  return evolab::stem::organismEnergy(organism);
}

struct Snapshot {
  std::map<std::uint32_t, std::uint64_t> axonIn;
  std::map<std::uint32_t, std::uint64_t> axonOut;
  std::map<std::uint32_t, std::size_t> store;
  std::map<std::uint32_t, std::uint64_t> builtOut;  // D157: what arriving bytes paid for the tank
  std::map<std::uint32_t, std::uint32_t> tank;
  std::uint64_t heat = 0;
  std::uint64_t toField = 0;
};

Snapshot snap(const evolab::Organism& organism) {
  Snapshot s;
  for (const evolab::SkeletonNode& node : organism.nodes) {
    s.axonIn[node.id] = node.ledgerAxonIn;
    s.axonOut[node.id] = node.ledgerAxonOut;
    s.store[node.id] = node.store.size();
    s.builtOut[node.id] = node.ledgerBuiltOut;
    s.tank[node.id] = node.tankBytes;
  }
  s.heat = organism.ledgerEntropy;
  s.toField = organism.ledgerReleasedToField;
  return s;
}

// Per live neighbour of `dyingId`: summed bandwidth of the connected axons joining them.
std::map<std::uint32_t, std::uint64_t> neighbourBandwidth(const evolab::Organism& organism,
                                                          std::uint32_t dyingId) {
  std::map<std::uint32_t, std::uint64_t> out;
  for (const evolab::NeuralAxon& axon : organism.neuralAxons) {
    if (axon.uncappedNodeId != 0 || (axon.srcNodeId != dyingId && axon.dstNodeId != dyingId)) {
      continue;
    }
    const std::uint32_t other = axon.srcNodeId == dyingId ? axon.dstNodeId : axon.srcNodeId;
    const evolab::SkeletonNode* node = organism.findNode(other);
    if (node != nullptr && node->alive) {
      out[other] += static_cast<std::uint64_t>(evolab::stem::axonFeedBandwidth(axon));
    }
  }
  return out;
}

std::size_t roomOf(const evolab::Organism& organism, const evolab::SkeletonNode& node) {
  const std::size_t cap = evolab::capacity::storeCapacity(organism, node);
  return cap > node.store.size() ? cap - node.store.size() : 0;
}

}  // namespace

TEST_CASE("recycle a: a dying peripheral passes its store to live neighbours, the rest to the field",
          "[recycle][part][gate1]") {
  evolab::EnergonField field(42, noSunfall());
  evolab::Organism camper = makeCamper(1, 7);
  std::uint32_t dyingId = evolab::kCampPerceptorId;
  bool expectAllRoomFilled = false;

  SECTION("peripheral, store-limited: neighbours have room, it passes everything it holds") {
    for (evolab::SkeletonNode& node : camper.nodes) {
      setStore(node, node.id == dyingId ? evolab::capacity::storeCapacity(camper, node) : 0);
    }
  }
  SECTION("peripheral, room-limited: neighbours almost full, the remainder goes to the field") {
    for (evolab::SkeletonNode& node : camper.nodes) {
      const std::size_t cap = evolab::capacity::storeCapacity(camper, node);
      if (node.id == dyingId) {
        setStore(node, cap);
      } else if (node.id == evolab::kCampMouthId) {
        setStore(node, cap - 2);
      } else if (node.id == evolab::kCampComputerId) {
        setStore(node, cap - 3);
      } else {
        setStore(node, cap);  // the actuator has no room at all
      }
    }
    expectAllRoomFilled = true;
  }
  SECTION("hub, a big store: each neighbour's axons or room are the limit") {
    dyingId = evolab::kCampComputerId;
    for (evolab::SkeletonNode& node : camper.nodes) {
      setStore(node, node.id == dyingId ? 5000 : 0);
    }
  }
  REQUIRE(evolab::stem::ledgerImbalancedNodes(camper) == 0);

  evolab::SkeletonNode* dying = camper.findNode(dyingId);
  REQUIRE(dying != nullptr);
  const std::size_t storeBefore = dying->store.size();
  const auto bandwidth = neighbourBandwidth(camper, dyingId);
  REQUIRE(bandwidth.size() == 3);  // the other three cells
  std::uint64_t totalBandwidth = 0;
  std::map<std::uint32_t, std::size_t> room;
  for (const auto& [id, b] : bandwidth) {
    totalBandwidth += b;
    room[id] = roomOf(camper, *camper.findNode(id));
  }
  Snapshot before = snap(camper);
  const std::int64_t energyBefore = organismEnergy(camper);
  const std::size_t blobsBefore = field.blobs().size();

  evolab::Rng rng(99);
  evolab::stem::killCell(camper, *dying, field, evolab::kEntropyRate, rng);
  Snapshot after = snap(camper);

  REQUIRE_FALSE(dying->alive);
  REQUIRE(camper.alive);
  const std::uint64_t passed = after.axonOut[dyingId] - before.axonOut[dyingId];
  std::uint64_t delivered = 0;
  for (const auto& [id, b] : bandwidth) {
    const std::uint64_t got = after.axonIn[id] - before.axonIn[id];
    INFO("neighbour " << id << " got=" << got << " bandwidth=" << b << " room=" << room[id]);
    CHECK(got <= b);
    CHECK(got <= room[id]);
    // D157: what lands beyond a neighbour's tank grows it and pays its price from itself; the
    // rest is in its store.
    const std::uint64_t tankPrice = after.builtOut[id] - before.builtOut[id];
    CHECK(tankPrice == evolab::stem::tankStructure(after.tank[id]) -
                           evolab::stem::tankStructure(before.tank[id]));
    CHECK(after.store[id] - before.store[id] == got - tankPrice);
    delivered += got;
  }
  const std::uint64_t released = dying->ledgerReleased;
  const std::uint64_t hopHeat = passed - delivered;
  const std::uint64_t toField = after.toField - before.toField;
  const std::uint64_t heat = after.heat - before.heat;
  std::cout << "[recycle a] store=" << storeBefore << " bandwidth=" << totalBandwidth
            << " passed=" << passed << " delivered=" << delivered << " hopHeat=" << hopHeat
            << " released=" << released << " toField=" << toField << " heat=" << heat
            << " rooms=";
  for (const auto& [id, r] : room) {
    std::cout << id << ':' << r << ' ';
  }
  std::cout << '\n';

  CHECK(passed > 0);
  CHECK(passed <= totalBandwidth);
  if (expectAllRoomFilled) {
    std::uint64_t totalRoom = 0;
    for (const auto& [id, r] : room) {
      totalRoom += r;
    }
    CHECK(passed == totalRoom);  // every byte of room was offered, none was refused
    CHECK(released > 0);
  }
  // Exact share: per neighbour, the smaller of its axons' bandwidth and its room; never more
  // than the dying cell holds. Nothing that could be passed is left for the field.
  std::uint64_t passable = 0;
  for (const auto& [id, b] : bandwidth) {
    passable += std::min<std::uint64_t>(b, room[id]);
  }
  CHECK(passed == std::min<std::uint64_t>(storeBefore, passable));
  CHECK(passed <= storeBefore);
  CHECK(delivered <= passed);
  // Hop loss on the passed bytes is heat; the rest of the store burst into the field.
  CHECK(passed + released == storeBefore);
  CHECK(dying->store.empty());
  CHECK(toField <= released);
  CHECK(heat == hopHeat + (released - toField));
  if (toField > 0) {
    CHECK(field.blobs().size() > blobsBefore);  // the burst release still happens
  }
  // Recycling happened before the axons were detached; afterwards they follow the death rules.
  CHECK(evolab::countDanglingAxons(camper) == 6);
  CHECK(evolab::stem::ledgerImbalancedNodes(camper) == 0);
  CHECK(organismEnergy(camper) == energyBefore);
}

TEST_CASE("recycle b: a dying cell with no live neighbour (or no room) releases everything",
          "[recycle][part][gate1]") {
  evolab::EnergonField field(42, noSunfall());
  evolab::Organism camper = makeCamper(2, 8);
  for (evolab::SkeletonNode& node : camper.nodes) {
    setStore(node, 500);
  }
  evolab::Rng rng(5);

  SECTION("a lone ghost hub") {
    // P, M and A die first (they recycle into the hub while it lives).
    for (std::uint32_t id :
         {evolab::kCampPerceptorId, evolab::kCampMouthId, evolab::kCampActuatorId}) {
      evolab::stem::killCell(camper, *camper.findNode(id), field, evolab::kEntropyRate, rng);
    }
    REQUIRE(camper.alive);
    evolab::SkeletonNode* hub = camper.findNode(evolab::kCampComputerId);
    REQUIRE(hub->alive);
    REQUIRE(hub->store.size() > 500);  // it received what its dying neighbours passed
    REQUIRE(neighbourBandwidth(camper, hub->id).empty());
    const std::size_t store = hub->store.size();
    const std::uint64_t outBefore = hub->ledgerAxonOut;
    const std::int64_t energyBefore = organismEnergy(camper);
    const std::uint64_t fieldBefore = camper.ledgerReleasedToField;
    const std::uint64_t heatBefore = camper.ledgerEntropy;
    // The organism dies with its last cell: its structural mass goes to the water too (D55).
    const std::uint64_t structure = evolab::stem::organismStructuralMass(camper);
    // At least the hub's own step cost (D117: gen-0 holds its build price, cells and axons).
    REQUIRE(structure >= evolab::kParthenogenesisStepBasalCost);
    evolab::stem::killCell(camper, *hub, field, evolab::kEntropyRate, rng);
    std::cout << "[recycle b ghost] store=" << store
              << " toField=" << camper.ledgerReleasedToField - fieldBefore
              << " heat=" << camper.ledgerEntropy - heatBefore << '\n';
    CHECK(hub->ledgerAxonOut == outBefore);  // nothing passed
    CHECK(hub->ledgerReleased == store);     // everything released
    CHECK(camper.ledgerReleasedToField - fieldBefore + camper.ledgerEntropy - heatBefore ==
          store + structure);
    CHECK(evolab::stem::organismStructuralMass(camper) == 0u);
    CHECK_FALSE(camper.alive);
    CHECK(evolab::stem::ledgerImbalancedNodes(camper) == 0);
    CHECK(organismEnergy(camper) == energyBefore);
  }

  SECTION("live neighbours, but all full") {
    for (evolab::SkeletonNode& node : camper.nodes) {
      setStore(node, evolab::capacity::storeCapacity(camper, node));
    }
    evolab::SkeletonNode* dying = camper.findNode(evolab::kCampPerceptorId);
    const std::size_t store = dying->store.size();
    const std::int64_t energyBefore = organismEnergy(camper);
    evolab::stem::killCell(camper, *dying, field, evolab::kEntropyRate, rng);
    CHECK(dying->ledgerAxonOut == 0);
    CHECK(dying->ledgerReleased == store);
    CHECK(evolab::stem::ledgerImbalancedNodes(camper) == 0);
    CHECK(organismEnergy(camper) == energyBefore);
  }

  SECTION("two neighbours dying together do not pass to each other") {
    // Simultaneous death (as in one upkeep phase): P and M each pass only to C and A.
    for (evolab::SkeletonNode& node : camper.nodes) {
      setStore(node, node.id == evolab::kCampPerceptorId || node.id == evolab::kCampMouthId
                         ? 500
                         : 0);
    }
    const std::int64_t energyBefore = organismEnergy(camper);
    evolab::stem::killCells(camper, {evolab::kCampPerceptorId, evolab::kCampMouthId}, field,
                            evolab::kEntropyRate, rng);
    const evolab::SkeletonNode* p = camper.findNode(evolab::kCampPerceptorId);
    const evolab::SkeletonNode* m = camper.findNode(evolab::kCampMouthId);
    CHECK(p->ledgerAxonIn == 0);
    CHECK(m->ledgerAxonIn == 0);
    CHECK(p->ledgerAxonOut > 0);
    CHECK(m->ledgerAxonOut > 0);
    CHECK(camper.findNode(evolab::kCampComputerId)->ledgerAxonIn > 0);
    CHECK(camper.findNode(evolab::kCampActuatorId)->ledgerAxonIn > 0);
    CHECK(evolab::stem::ledgerImbalancedNodes(camper) == 0);
    CHECK(organismEnergy(camper) == energyBefore);
  }
}

TEST_CASE("recycle c: a bud aborting while attached recycles into the parent, not straight to the field",
          "[recycle][budding][part][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  evolab::EnergonField field(42, noSunfall());
  // Laid out at rest, on bones of the world's nominal length: since 2026-11-27 a new cell is
  // placed only where the body has room (GrowthPlacement.hpp). The factory leaves every cell on
  // one point, and a 1.0 bone (under the 1.2 cell diameter) gives a plan whose cells overlap, so
  // no step could ever be built.
  evolab::Organism parent =
      makeCamper(3, 9, evolab::nominalBoneLength(evolab::kWorldCellSize));
  evolab::layoutNodesFromSkeletonLinks(parent);
  // The hub has room to take some back; the rest of the body is half full.
  for (evolab::SkeletonNode& node : parent.nodes) {
    setStore(node, evolab::capacity::storeCapacity(parent, node) / 2);
  }
  evolab::Rng rng(31);
  evolab::ParthenogenesisPassOptions options;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, 1.0f, 0, evolab::kEntropyRate, rng,
                              options));
  evolab::BudState& bud = parent.buds.front();
  evolab::SkeletonNode* placenta = parent.findNode(bud.placentaNodeId);
  REQUIRE(placenta != nullptr);
  placenta->store.assign(evolab::kParthenogenesisChildEndowmentBytes +
      evolab::testsupport::provisionForBuild(parent),
      evolab::kNeuronConfidenceNeutral);
  placenta->ledgerBirthIn += placenta->store.size();
  // Two of the plan's four cells built: the bud is mid-gestation (not viable if released now).
  REQUIRE(evolab::testsupport::growNextBudCell(parent, 0, evolab::kEntropyRate, rng));
  REQUIRE(evolab::testsupport::growNextBudCell(parent, 0, evolab::kEntropyRate, rng));
  REQUIRE(!evolab::budPlanComplete(parent.buds.front()));
  REQUIRE(evolab::stem::ledgerImbalancedNodes(parent) == 0);

  const std::uint32_t hubId = parent.computerNodeId;
  const std::uint32_t placentaId = parent.buds.front().placentaNodeId;
  std::vector<std::uint32_t> budCells;
  std::size_t budStore = 0;
  for (std::uint32_t id : parent.buds.front().builtNodeIds) {
    if (id != 0) {
      budCells.push_back(id);
      budStore += parent.findNode(id)->store.size();
    }
  }
  REQUIRE(budCells.size() == 2);
  const std::size_t placentaStore = parent.findNode(placentaId)->store.size();
  const std::uint64_t hubInBefore = parent.findNode(hubId)->ledgerAxonIn;
  const std::size_t hubStoreBefore = parent.findNode(hubId)->store.size();
  const std::uint64_t placentaInBefore = parent.findNode(placentaId)->ledgerAxonIn;
  const std::int64_t energyBefore = organismEnergy(parent);
  const std::uint64_t fieldBefore = parent.ledgerReleasedToField;
  const std::uint64_t structureBefore = evolab::stem::organismStructuralMass(parent);

  // The first stage of the abort on its own (a copy): the bud's cells die together and pass
  // what they hold to their live neighbour, the placenta (not to each other).
  {
    evolab::Organism stage = parent;
    evolab::EnergonField scratch(43, noSunfall());
    evolab::Rng stageRng(32);
    const std::int64_t stageBefore = organismEnergy(stage);
    evolab::stem::killCells(stage, budCells, scratch, evolab::kEntropyRate, stageRng);
    const evolab::SkeletonNode* p = stage.findNode(placentaId);
    std::uint64_t budOut = 0;
    for (std::uint32_t id : budCells) {
      budOut += stage.findNode(id)->ledgerAxonOut;
      CHECK(stage.findNode(id)->ledgerAxonIn == parent.findNode(id)->ledgerAxonIn);
    }
    std::cout << "[recycle c stage 1] budOut=" << budOut
              << " placentaGot=" << p->ledgerAxonIn - placentaInBefore << '\n';
    CHECK(p->alive);
    CHECK(p->ledgerAxonIn > placentaInBefore);
    CHECK(budOut > 0);
    CHECK(evolab::stem::ledgerImbalancedNodes(stage) == 0);
    CHECK(organismEnergy(stage) == stageBefore);
  }

  std::vector<evolab::Organism> newborns;
  std::uint32_t nextId = 100;
  const evolab::BudReleaseResult result = evolab::releaseBud(
      parent, 0, newborns, field, world, 1.0f, evolab::kTerrainHeightScale, 1, nextId, rng);
  REQUIRE_FALSE(result.born);
  REQUIRE(newborns.empty());
  REQUIRE(parent.buds.empty());

  const evolab::SkeletonNode* hub = parent.findNode(hubId);
  REQUIRE(hub != nullptr);
  REQUIRE(hub->alive);
  const std::uint64_t hubGot = hub->ledgerAxonIn - hubInBefore;
  const std::uint64_t toField = parent.ledgerReleasedToField - fieldBefore;
  const evolab::SkeletonNode* deadPlacenta = parent.findNode(placentaId);  // only if the cut failed
  const std::uint64_t placentaGot =
      deadPlacenta != nullptr ? deadPlacenta->ledgerAxonIn - placentaInBefore : 0;
  std::cout << "[recycle c] budStore=" << budStore << " placentaStore=" << placentaStore
            << " hubGot=" << hubGot << " hubStore " << hubStoreBefore << "->" << hub->store.size()
            << " toField=" << toField << " cutFailed=" << result.cutFailed
            << " placentaGot(if kept)=" << placentaGot << '\n';
  // The parent got energy back up the cord from the dying bud (not everything went to the field).
  CHECK(hubGot > 0);
  CHECK(hub->store.size() == hubStoreBefore + hubGot);
  // What went to the field is the stores less what was passed, plus the structural mass of the
  // tissue removed (D55: the bud's cells, the placenta and their axons), less entropy.
  const std::uint64_t structureReleased =
      structureBefore - evolab::stem::organismStructuralMass(parent);
  CHECK(structureReleased > 0u);
  CHECK(toField < budStore + placentaStore + structureReleased);
  CHECK(evolab::stem::ledgerImbalancedNodes(parent) == 0);
  CHECK(organismEnergy(parent) == energyBefore);
  for (std::uint32_t id : budCells) {
    CHECK(parent.findNode(id) == nullptr);  // no bud cell id is left behind
  }
  // Clean or failed cut, the dead placenta is reabsorbed (2026-11-26): no open end, no node.
  CHECK(evolab::countDanglingAxons(parent) == 0);
  CHECK(parent.findNode(placentaId) == nullptr);
}
