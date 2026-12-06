// Register push v2 (D57, 2026-11-26, approved by Paul).
//
// Each cell matches a pattern and pushes energy according to it. Its input pattern is its own
// state byte plus the byte last received on each of its 8 sockets (empty sockets left out). Each
// template of its heritable stack holds an expected pattern with one width and a routing vector
// (a drive per socket); the best-matching template wins the tick:
//   match = exp(-mean over present slots of ((S - T) / sigma)^2)
// Every outbound axon in socket s carries drive[s] x its own bandwidth (twins each their own),
// the fill gradient ignored, limited by the sender's spendable store and the receiver's room, all
// from start-of-phase stores; each hop pays the world entropy rate. A drive on an empty socket
// pushes into a bud sac there; a sac that holds the placenta's build cost builds the placenta,
// cord axon and cord bone at that socket (fruiting); a sac left unfed decays.
//
// [push]: unit gates. [push][cleanroom]: the clean-room measurement with the gen-0 seeds (fed
// every tick, and fed half the time); the numbers are printed, only physics is gated.

#include "support/BudProgram.hpp"
#include "harness/FeedbagHarness.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/WorldConstants.hpp"
#include "support/GenomeDerived.hpp"

#include "engine/core/kinematics/Math.hpp"
#include "support/BuildProvision.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <vector>

namespace {

using evolab::NeuronType;
using evolab::RegisterTemplate;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr std::uint32_t P = evolab::kCampPerceptorId;
constexpr std::uint32_t M = evolab::kCampMouthId;
constexpr std::uint32_t C = evolab::kCampComputerId;
constexpr std::uint32_t A = evolab::kCampActuatorId;

// --- Stem-cell bodies (undifferentiated cells: capacity kStemCellStorageMaxBytes each) --------

evolab::SkeletonNode stemCell(std::uint32_t id, float x, float z, std::size_t store) {
  evolab::SkeletonNode node;
  node.id = id;
  node.neuron = NeuronType::None;
  node.alive = true;
  node.worldX = x;
  node.worldZ = z;
  node.store.assign(store, evolab::kNeuronConfidenceNeutral);
  node.ledgerBirthIn = store;
  // Its store arrives with the tank that holds it (D157, as an endowed cell's, D117), so bytes
  // landing on it pay only for growth beyond it (2026-12-02: a store above its tank now pays to
  // cover itself when bytes land).
  evolab::stem::growTankTo(node, store);
  return node;
}

// Cells at the given positions; axons added through addNeuralAxon, so each end is seated in the
// socket of its bone's direction (e.g. a cell 1.05 north of another sits in its socket 0, east 2).
evolab::Organism stemBody(const std::vector<evolab::SkeletonNode>& cells,
                          const std::vector<std::pair<std::uint32_t, std::uint32_t>>& axons) {
  evolab::Organism o;
  o.id = 1;
  o.alive = true;
  o.nodes = cells;
  // These hand-built cells grew from nothing, so their frames are the fixture's choice (D98): each
  // counts from the body's forward in the body frame's count (socket k at k x 45 degrees from
  // north, north -> east: bodyFrameCountHand), the count the cases below are written in (Y north
  // of X is X's socket 0, Z east of it X's socket 2).
  for (evolab::SkeletonNode& cell : o.nodes) {
    cell.socketFrameTurn = 0.0f;
    cell.socketHand = evolab::testsupport::bodyFrameCountHand();
  }
  o.rootNodeId = cells.front().id;
  for (const auto& [src, dst] : axons) {
    o.addNeuralAxon(evolab::makeDevelopmentalAxon(src, dst));
  }
  return o;
}

RegisterTemplate anyPattern(const std::array<float, evolab::kRegisterSocketCount>& drive) {
  RegisterTemplate t;  // D165: "any pattern" is a template that cares about no bit
  t.expected.fill(evolab::levelsFromBits(0));
  t.care.fill(evolab::levelsFromBits(0));
  for (std::size_t k = 0; k < drive.size() && k < t.drive.size(); ++k) {
    t.drive[k] = evolab::valveLevel(drive[k]);  // each drive rounded to its level (D116)
  }
  return t;
}

void route(evolab::Organism& o, std::uint32_t id,
           const std::array<float, evolab::kRegisterSocketCount>& drive) {
  evolab::SkeletonNode* node = o.findNode(id);
  REQUIRE(node != nullptr);
  node->energyRegister.templates = {anyPattern(drive)};
}

std::array<float, evolab::kRegisterSocketCount> drives(std::initializer_list<std::pair<int, float>> d) {
  std::array<float, evolab::kRegisterSocketCount> out{};
  for (const auto& [s, v] : d) {
    out[static_cast<std::size_t>(s)] = v;
  }
  return out;
}

std::uint32_t carriedOn(const evolab::Organism& o, std::uint32_t src, std::uint32_t dst) {
  std::uint32_t total = 0;
  for (const evolab::NeuralAxon& a : o.neuralAxons) {
    if (a.srcNodeId == src && a.dstNodeId == dst) {
      total += a.lastCarriedBytes;
    }
  }
  return total;
}

const evolab::NeuralAxon* axonFrom(const evolab::Organism& o, std::uint32_t src, std::uint32_t dst) {
  return o.findNeuralAxon(src, dst);
}

// --- Clean room (as in test_single_camper_plumbing.cpp) --------------------------------------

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

struct Room {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
  evolab::harness::FeedbagHarness feedbag;
  std::uint32_t camperId = 0;

  explicit Room(evolab::harness::FoodSchedule schedule = {})
      : world(config.seed, config.resolution, evolab::Tide(stillWater())),
        energon(42, noSunfall()),
        feedbag(schedule) {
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

double fillOf(const evolab::Organism& o, std::uint32_t id) {
  const evolab::SkeletonNode* n = o.findNode(id);
  if (n == nullptr || !n->alive) {
    return 0.0;
  }
  const auto cap = evolab::capacity::storeCapacity(o, *n);
  return cap > 0 ? static_cast<double>(n->store.size()) / static_cast<double>(cap) : 0.0;
}

bool templatesEqual(const RegisterTemplate& a, const RegisterTemplate& b) {
  return a.expected == b.expected && a.care == b.care && a.drive == b.drive;
}

bool registersEqual(const evolab::EnergyRegister& a, const evolab::EnergyRegister& b) {
  if (a.templates.size() != b.templates.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.templates.size(); ++i) {
    if (!templatesEqual(a.templates[i], b.templates[i])) {
      return false;
    }
  }
  return true;
}

}  // namespace

// --- 1. The match ------------------------------------------------------------------------------

TEST_CASE("push 1: the best-matching template wins and its routing is applied", "[push][part][gate1]") {
  using evolab::stem::RegisterInputs;
  SECTION("the match formula (D165: agreeing cared bits / cared bits), absent slots left out") {
    RegisterTemplate t;
    t.expected[evolab::kRegisterOwnSlot] = evolab::levelsFromBits(0b000101);
    t.care[evolab::kRegisterOwnSlot] = evolab::levelsFromBits(0b000111);
    t.expected[1 + 2] = evolab::levelsFromBits(0b100000);
    t.care[1 + 2] = evolab::levelsFromBits(0b110000);
    RegisterInputs in(evolab::kRegisterInputSlots);
    in[evolab::kRegisterOwnSlot] = 0b000111;  // bits 0, 2 agree, bit 1 does not: 2 of 3
    in[1 + 2] = 0b110000;                     // socket 2: bit 5 agrees, bit 4 does not: 1 of 2
    CHECK(evolab::stem::templateMatch(t, in) == Catch::Approx(3.0f / 5.0f));
    // Bits it does not care about do not matter.
    in[evolab::kRegisterOwnSlot] = 0b111111;
    CHECK(evolab::stem::templateMatch(t, in) == Catch::Approx(3.0f / 5.0f));
    // What a template expects on an absent slot does not matter.
    t.expected[1 + 5] = evolab::levelsFromBits(0b111111);
    t.care[1 + 7] = evolab::levelsFromBits(0b111111);
    CHECK(evolab::stem::templateMatch(t, in) == Catch::Approx(3.0f / 5.0f));
    in.assign(evolab::kRegisterInputSlots, std::nullopt);
    CHECK(evolab::stem::templateMatch(t, in) == 0.0f);
  }

  SECTION("best match, ties to the earlier template, empty register") {
    RegisterTemplate low = anyPattern(drives({{0, 1.0f}}));
    RegisterTemplate high = anyPattern(drives({{1, 1.0f}}));
    // D165: every bit cared about; low expects all bits 0, high all bits 1.
    low.expected.fill(evolab::levelsFromBits(0));
    high.expected.fill(evolab::levelsFromBits(0x3F));
    low.care.fill(evolab::levelsFromBits(0x3F));
    high.care.fill(evolab::levelsFromBits(0x3F));
    evolab::EnergyRegister reg;
    reg.templates = {low, high};
    RegisterInputs in(evolab::kRegisterInputSlots);
    in[0] = 0b111101;
    in[1] = 0b111111;
    CHECK(evolab::stem::bestTemplate(reg, in) == 1);
    in[0] = 0b000001;
    in[1] = 0;
    CHECK(evolab::stem::bestTemplate(reg, in) == 0);
    in[0] = 0b000111;  // three bits each way: the earlier wins
    in[1] = std::nullopt;
    CHECK(evolab::stem::bestTemplate(reg, in) == 0);
    CHECK(evolab::stem::bestTemplate(evolab::EnergyRegister{}, in) == -1);
  }

  SECTION("in a body: the winner's drives set which sockets carry") {
    // X at the centre, Y north (X's socket 0), Z east (X's socket 2); both send to X too.
    evolab::Organism o = stemBody({stemCell(1, 0, 0, 5000), stemCell(2, 0, 1.05f, 100),
                                   stemCell(3, 1.05f, 0, 100)},
                                  {{1, 2}, {1, 3}, {2, 1}, {3, 1}});
    REQUIRE(axonFrom(o, 1, 2)->srcSocket == 0);
    REQUIRE(axonFrom(o, 1, 3)->srcSocket == 2);
    RegisterTemplate feedNorth = anyPattern(drives({{0, 1.0f}}));
    RegisterTemplate feedEast = anyPattern(drives({{2, 1.0f}}));
    // D165: feedNorth expects a signal of bit 0 only, feedEast of bits 1 and 2 (levels 1 and 6),
    // every bit cared about.
    feedNorth.expected.fill(evolab::levelsFromBits(1));
    feedEast.expected.fill(evolab::levelsFromBits(6));
    feedNorth.care.fill(evolab::levelsFromBits(0x3F));
    feedEast.care.fill(evolab::levelsFromBits(0x3F));
    o.findNode(1)->energyRegister.templates = {feedNorth, feedEast};
    o.findNode(1)->lastEmitted = evolab::OwnSignal::fromBits(1);
    // What X received last on each socket.
    for (evolab::NeuralAxon& a : o.neuralAxons) {
      if (a.dstNodeId == 1) {
        a.lastReceived = {1, true, 7};
      }
    }
    evolab::Rng rng(1);
    evolab::stem::push(o, 7, evolab::kEntropyRate, rng);
    CHECK(o.findNode(1)->lastTemplate == 0);
    CHECK(carriedOn(o, 1, 2) == 21u);  // drive 1 x bandwidth 21 (feed weight 0.33 x 64)
    CHECK(carriedOn(o, 1, 3) == 0u);
    CHECK(axonFrom(o, 1, 2)->lastDrive == 1.0f);
    CHECK(axonFrom(o, 1, 3)->lastDrive == 0.0f);
    for (evolab::NeuralAxon& a : o.neuralAxons) {
      if (a.dstNodeId == 1) {
        a.lastReceived = {6, true, 8};
      }
    }
    o.findNode(1)->lastEmitted = evolab::OwnSignal::fromBits(6);
    evolab::stem::push(o, 8, evolab::kEntropyRate, rng);
    CHECK(o.findNode(1)->lastTemplate == 1);
    CHECK(carriedOn(o, 1, 2) == 0u);
    CHECK(carriedOn(o, 1, 3) > 0u);
    CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  }
}

// --- 2.-7. The push --------------------------------------------------------------------------

TEST_CASE("push 2: the fill gradient is ignored: a cell pushes into a fuller one", "[push][part][gate1]") {
  const std::size_t full = evolab::kStemCellStorageMaxBytes - 1000;
  evolab::Organism o = stemBody({stemCell(1, 0, 0, 200), stemCell(2, 0, 1.05f, full)}, {{1, 2}});
  route(o, 1, drives({{0, 1.0f}}));
  route(o, 2, drives({}));  // the fuller cell pushes nothing back
  const std::int64_t before = evolab::stem::organismEnergy(o);
  evolab::Rng rng(2);
  evolab::stem::push(o, 1, evolab::kEntropyRate, rng);
  const evolab::NeuralAxon* a = axonFrom(o, 1, 2);
  CHECK(a->lastCarriedBytes == 21u);  // up the gradient, the full drive x bandwidth
  CHECK(o.findNode(1)->store.size() == 200u - 21u);
  CHECK(o.findNode(2)->store.size() > full);
  CHECK(evolab::stem::organismEnergy(o) == before);
  CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  // A drive of 0.5: half the bandwidth, on average (stochastic rounding of 10.5). From a fresh
  // body: the push above moved the feed weight (Hebbian bandwidth learning).
  o = stemBody({stemCell(1, 0, 0, 200), stemCell(2, 0, 1.05f, full)}, {{1, 2}});
  route(o, 1, drives({{0, 0.5f}}));
  route(o, 2, drives({}));
  std::uint64_t sum = 0;
  constexpr int kTicks = 400;
  for (int t = 0; t < kTicks; ++t) {
    evolab::Organism c = o;
    evolab::Rng r(static_cast<std::uint64_t>(t) + 100);
    evolab::stem::push(c, 2, evolab::kEntropyRate, r);
    const std::uint32_t carried = axonFrom(c, 1, 2)->lastCarriedBytes;
    CHECK((carried == 10u || carried == 11u));
    sum += carried;
  }
  CHECK(static_cast<double>(sum) / kTicks == Catch::Approx(10.5).margin(0.25));
}

TEST_CASE("push 3: the push is limited by the sender's spendable store and the receiver's room",
          "[push][part][gate1]") {
  SECTION("spendable: held less the sender's own one-tick upkeep, shared in proportion") {
    // X holds 10 and has no inbound axon; its one-tick reserve is its whole upkeep a tick (D150,
    // cellUpkeepPerTick: its basal with its socket rent, D96, its register slots and its sense),
    // wanted 21 + 21: each gets half of 10 less that reserve.
    evolab::Organism o = stemBody({stemCell(1, 0, 0, 10), stemCell(2, 0, 1.05f, 0),
                                   stemCell(3, 1.05f, 0, 0)},
                                  {{1, 2}, {1, 3}});
    route(o, 1, drives({{0, 1.0f}, {2, 1.0f}}));
    const double reserve =
        evolab::stem::cellUpkeepPerTick(o, *o.findNode(1), evolab::kEntropyRate);
    const double half = (10.0 - reserve) / 2.0;
    const auto lo = static_cast<std::uint32_t>(std::floor(half));
    const auto hi = static_cast<std::uint32_t>(std::ceil(half));
    std::cout << "[push 3] reserve " << reserve << ", each flow " << half << '\n';
    std::uint64_t sum = 0;
    for (int t = 0; t < 200; ++t) {
      evolab::Organism c = o;
      evolab::Rng r(static_cast<std::uint64_t>(t) + 5);
      evolab::stem::push(c, 1, evolab::kEntropyRate, r);
      const std::uint32_t a = carriedOn(c, 1, 2);
      const std::uint32_t b = carriedOn(c, 1, 3);
      CHECK((a == lo || a == hi));  // stochastic rounding of half each
      CHECK((b == lo || b == hi));
      CHECK(a + b <= 10u);  // never past what it holds
      sum += a + b;
      CHECK(evolab::stem::ledgerImbalancedNodes(c) == 0);
    }
    CHECK(static_cast<double>(sum) / 200.0 == Catch::Approx(10.0 - reserve).margin(0.3));
  }

  SECTION("room: a receiver near its capacity takes only its room") {
    const std::size_t cap = evolab::kStemCellStorageMaxBytes;
    evolab::Organism o = stemBody({stemCell(1, 0, 0, 5000), stemCell(2, 0, 1.05f, cap - 5),
                                   stemCell(3, 1.05f, 0, 0)},
                                  {{1, 2}, {3, 2}});
    route(o, 1, drives({{0, 1.0f}}));
    o.findNode(3)->store.assign(5000, evolab::kNeuronConfidenceNeutral);
    o.findNode(3)->ledgerBirthIn = 5000;
    REQUIRE(axonFrom(o, 3, 2)->srcSocket == 7);  // Y is north-west of Z
    route(o, 3, drives({{7, 1.0f}}));
    evolab::Rng rng(3);
    evolab::stem::push(o, 1, evolab::kEntropyRate, rng);
    // Room 5 shared by two senders wanting 21 each: 2.5 each, never past the room.
    CHECK(carriedOn(o, 1, 2) + carriedOn(o, 3, 2) <= 5u);
    CHECK(carriedOn(o, 1, 2) >= 2u);
    CHECK(carriedOn(o, 3, 2) >= 2u);
    CHECK(o.findNode(2)->store.size() <= cap);
    CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  }
}

TEST_CASE("push 4: the push is order-independent", "[push][law][gate1]") {
  // A gen-0 camper with routings that drive every wired socket, from deep stores.
  Room room;
  evolab::Organism o = *room.camper();
  for (evolab::SkeletonNode& n : o.nodes) {
    n.store.resize(std::min<std::size_t>(evolab::capacity::storeCapacity(o, n) / 2 + 10,
                                         n.store.size() + 100000),
                   evolab::kNeuronConfidenceNeutral);
    n.ledgerBirthIn = n.store.size();
    n.ledgerIngested = n.ledgerAxonIn = n.ledgerAxonOut = n.ledgerSpent = 0;
    n.ledgerBuiltOut = n.ledgerReleased = n.ledgerDiscarded = 0;
    route(o, n.id, drives({{0, 0.9f}, {1, 0.6f}, {3, 0.4f}, {4, 1.0f}, {5, 0.3f}, {7, 0.7f}}));
  }
  evolab::Organism reversed = o;
  std::reverse(reversed.neuralAxons.begin(), reversed.neuralAxons.end());
  evolab::Rng r1(9);
  evolab::Rng r2(9);
  evolab::stem::push(o, 1, evolab::kEntropyRate, r1);
  evolab::stem::push(reversed, 1, evolab::kEntropyRate, r2);
  int flowing = 0;
  for (const evolab::NeuralAxon& a : o.neuralAxons) {
    const evolab::NeuralAxon* b = reversed.findNeuralAxonById(a.id);
    REQUIRE(b != nullptr);
    INFO("axon " << a.id << " " << a.srcNodeId << "->" << a.dstNodeId);
    CHECK(a.lastCarriedBytes == b->lastCarriedBytes);
    flowing += a.lastCarriedBytes > 0 ? 1 : 0;
  }
  CHECK(flowing > 4);
  for (const evolab::SkeletonNode& n : o.nodes) {
    CHECK(n.store.size() == reversed.findNode(n.id)->store.size());
  }
  CHECK(o.ledgerEntropy == reversed.ledgerEntropy);
}

TEST_CASE("push 5: twins share their socket's drive, each carrying drive x its own bandwidth",
          "[push][twins][part][gate1]") {
  evolab::Organism o = stemBody({stemCell(1, 0, 0, 5000), stemCell(2, 0, 1.05f, 0)},
                                {{1, 2}, {1, 2}, {2, 1}});
  std::vector<evolab::NeuralAxon*> twins;
  for (evolab::NeuralAxon& a : o.neuralAxons) {
    if (a.srcNodeId == 1) {
      twins.push_back(&a);
    }
  }
  REQUIRE(twins.size() == 2);
  CHECK(twins[0]->id != twins[1]->id);
  // Twins and the reverse axon sit in the neighbour's one socket at each end.
  CHECK(twins[0]->srcSocket == 0);
  CHECK(twins[1]->srcSocket == 0);
  CHECK(axonFrom(o, 2, 1)->dstSocket == 0);
  CHECK(twins[0]->dstSocket == axonFrom(o, 2, 1)->srcSocket);
  // Their own bandwidths: 0.33 -> 21 bytes, 0.75 -> 48.
  twins[1]->feedWeight = 0.75f;
  twins[1]->feedWeightGene = 0.75f;
  route(o, 1, drives({{0, 0.5f}}));
  const float kHalf = evolab::valveDrive(evolab::valveLevel(0.5f));
  std::uint64_t sumA = 0;
  std::uint64_t sumB = 0;
  constexpr int kTicks = 300;
  for (int t = 0; t < kTicks; ++t) {
    evolab::Organism c = o;
    evolab::Rng r(static_cast<std::uint64_t>(t) + 1);
    evolab::stem::push(c, 1, evolab::kEntropyRate, r);
    const evolab::NeuralAxon* a = c.findNeuralAxonById(twins[0]->id);
    const evolab::NeuralAxon* b = c.findNeuralAxonById(twins[1]->id);
    // The drive 0.5 is valve level 32 (D116), 32 / 63 = 0.508 (was exactly 0.5: 10 or 11 of 21
    // with mean 10.5, and exactly 24 of 48).
    CHECK(a->lastDrive == kHalf);
    CHECK(b->lastDrive == kHalf);
    CHECK((a->lastCarriedBytes == 10u || a->lastCarriedBytes == 11u));  // 0.508 x 21 = 10.67
    CHECK((b->lastCarriedBytes == 24u || b->lastCarriedBytes == 25u));  // 0.508 x 48 = 24.38
    sumA += a->lastCarriedBytes;
    sumB += b->lastCarriedBytes;
  }
  CHECK(static_cast<double>(sumA) / kTicks == Catch::Approx(21.0 * kHalf).margin(0.3));
  CHECK(static_cast<double>(sumB) / kTicks == Catch::Approx(48.0 * kHalf).margin(0.3));
}

TEST_CASE("push 6: the ledger balances and every hop loses exactly its wire's hop loss (the world "
          "entropy rate per nominal bone of length, D86)",
          "[push][heat][part][gate1]") {
  // The cells are 1.05 apart, not the nominal 1.26: each hop loses 0.03 x 1.05 / 1.26 (D86,
  // 2026-11-27; before, a flat 0.03 whatever the length).
  evolab::Organism o = stemBody({stemCell(1, 0, 0, 200000), stemCell(2, 0, 1.05f, 1000),
                                 stemCell(3, 1.05f, 0, 1000)},
                                {{1, 2}, {1, 3}, {2, 1}});
  for (evolab::NeuralAxon& a : o.neuralAxons) {
    a.feedWeight = a.feedWeightGene = 1.0f;  // 64 bytes per hop
  }
  route(o, 1, drives({{0, 1.0f}, {2, 1.0f}}));
  route(o, 2, drives({{4, 1.0f}}));
  route(o, 3, drives({}));
  const std::int64_t before = evolab::stem::organismEnergy(o);
  std::uint64_t carriedTotal = 0;
  std::uint64_t deliveredTotal = 0;
  double roundingVariance = 0.0;  // of the delivered total, from each hop's stochastic rounding
  evolab::Rng rng(4);
  for (int t = 1; t <= 500; ++t) {
    std::map<std::uint32_t, std::uint64_t> inBefore;
    for (const evolab::SkeletonNode& n : o.nodes) {
      inBefore[n.id] = n.ledgerAxonIn;
    }
    const std::uint64_t heatBefore = o.ledgerEntropy;
    evolab::stem::push(o, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
    std::uint64_t carried = 0;
    for (const evolab::NeuralAxon& a : o.neuralAxons) {
      carried += a.lastCarriedBytes;
      // Each hop: delivered is the carried bytes x (1 - its hop loss), rounded (floor or ceiling).
      if (a.lastCarriedBytes > 0) {
        const std::uint64_t got = o.findNode(a.dstNodeId)->ledgerAxonIn - inBefore[a.dstNodeId];
        const double exact = a.lastCarriedBytes *
                             (1.0 - static_cast<double>(evolab::stem::hopLossRate(
                                        evolab::stem::axonBoneLength(a), evolab::kEntropyRate)));
        // (Node 1 receives from one axon only, the others from one too.)
        CHECK(static_cast<double>(got) >= std::floor(exact));
        CHECK(static_cast<double>(got) <= std::ceil(exact));
        roundingVariance += (exact - std::floor(exact)) * (1.0 - (exact - std::floor(exact)));
      }
    }
    std::uint64_t delivered = 0;
    for (const evolab::SkeletonNode& n : o.nodes) {
      delivered += n.ledgerAxonIn - inBefore[n.id];
    }
    CHECK(o.ledgerEntropy - heatBefore == carried - delivered);  // the loss is heat, paid by the sender
    carriedTotal += carried;
    deliveredTotal += delivered;
  }
  CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  CHECK(evolab::stem::organismEnergy(o) == before);
  const double loss = 1.0 - static_cast<double>(deliveredTotal) / static_cast<double>(carriedTotal);
  std::cout << "[push 6] carried=" << carriedTotal << " delivered=" << deliveredTotal
            << " loss=" << loss << '\n';
  for (const evolab::NeuralAxon& a : o.neuralAxons) {
    CHECK(evolab::stem::axonBoneLength(a) == Catch::Approx(1.05f).margin(1e-5));
  }
  // Within four standard deviations of the hops' stochastic rounding (the old fixed 2e-4 was two
  // of them at a 3% loss, where 64 x 0.97 has a fraction of 0.08; at 1.05 the fraction is 0.4).
  const double sigma = std::sqrt(roundingVariance) / static_cast<double>(carriedTotal);
  std::cout << "[push 6] expected loss " << evolab::stem::hopLossRate(1.05f, evolab::kEntropyRate)
            << " sigma " << sigma << '\n';
  CHECK(loss == Catch::Approx(evolab::kEntropyRate * 1.05 / evolab::nominalBoneLength(kCell))
                    .margin(4.0 * sigma));
}

TEST_CASE("push 7: routing through a middle cell pays the hop loss twice", "[push][heat][part][gate1]") {
  // X -> Y -> Z in a line; Y passes on all it holds above its upkeep.
  evolab::Organism o = stemBody({stemCell(1, 0, 0, 0), stemCell(2, 0, 1.05f, 0),
                                 stemCell(3, 0, 2.10f, 0)},
                                {{1, 2}, {2, 3}});
  for (evolab::NeuralAxon& a : o.neuralAxons) {
    a.feedWeight = a.feedWeightGene = 1.0f;
  }
  route(o, 1, drives({{0, 1.0f}}));
  route(o, 2, drives({{0, 1.0f}}));
  route(o, 3, drives({}));
  // Each sender keeps its one-tick reserve, its whole upkeep a tick (D150, cellUpkeepPerTick):
  // X holds kSent plus the whole bytes of its reserve, so it sends exactly kSent (the last
  // fraction of a byte above the reserve rounds up once, then nothing is above it); Y holds the
  // whole bytes of its own reserve, so it passes on what arrives.
  const auto reserveX = static_cast<std::size_t>(
      std::floor(evolab::stem::cellUpkeepPerTick(o, *o.findNode(1), evolab::kEntropyRate)));
  const auto reserveY = static_cast<std::size_t>(
      std::floor(evolab::stem::cellUpkeepPerTick(o, *o.findNode(2), evolab::kEntropyRate)));
  constexpr std::size_t kSent = 10000;
  o.findNode(1)->store.assign(kSent + reserveX, evolab::kNeuronConfidenceNeutral);
  o.findNode(1)->ledgerBirthIn = kSent + reserveX;
  o.findNode(2)->store.assign(reserveY, evolab::kNeuronConfidenceNeutral);
  o.findNode(2)->ledgerBirthIn = reserveY;
  evolab::Rng rng(6);
  for (int t = 1; t <= 600; ++t) {
    evolab::stem::push(o, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
  }
  const evolab::SkeletonNode& x = *o.findNode(1);
  const evolab::SkeletonNode& z = *o.findNode(3);
  std::cout << "[push 7] reserves X " << reserveX << " Y " << reserveY << " sent=" << x.ledgerAxonOut << " arrived=" << z.ledgerAxonIn << " ratio="
            << static_cast<double>(z.ledgerAxonIn) / static_cast<double>(x.ledgerAxonOut) << '\n';
  CHECK(x.ledgerAxonOut == kSent);
  // Each 1.05 hop keeps 1 - 0.03 x 1.05 / 1.26 (D86).
  const double eta =
      1.0 - static_cast<double>(evolab::stem::hopLossRate(1.05f, evolab::kEntropyRate));
  CHECK(static_cast<double>(z.ledgerAxonIn) / static_cast<double>(kSent) ==
        Catch::Approx(eta * eta).margin(1.5e-3));
  CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
}

// --- 8.-9. Fruiting = a push into an empty socket ----------------------------------------------

TEST_CASE("push 8: an empty-socket drive fills a sac, builds a placenta at that socket, and the "
          "factory completes a child when fed",
          "[push][fruiting][part][.aspire]") {
  Room room;
  evolab::Organism& parent = *room.camper();
  evolab::SkeletonNode& hub = *parent.findNode(C);
  // Gen-0 does not fruit: every drive on an empty socket is 0.
  for (std::uint8_t s = 0; s < evolab::kWorldHubSocketCount; ++s) {
    if (!evolab::socketEmpty(parent, C, s)) {
      continue;
    }
    for (const RegisterTemplate& t : hub.energyRegister.templates) {
      CHECK(t.drive[s] == 0);
    }
  }
  // Mutant gene values (not tuned constants): the computer drives its empty socket 2 in both
  // templates, and the bud's computer starts with a smaller store (the gen-0 seed, 172,737, is
  // more than this parent's surplus can send down the cord: see the research log, 2026-11-26 (i)).
  // Socket 2, perpendicular to the body: socket 1 has no room for a placenta (0.96 from P) since
  // the availability rule (2026-11-27, GrowthPlacement.hpp), so a drive there fills no sac.
  // The bud site, read off the computer's socket types (gen-0: socket 2; was a literal 2).
  const std::uint8_t kSocket = evolab::testsupport::budSiteSocket(parent, C);
  REQUIRE(kSocket != evolab::kNoSocket);
  REQUIRE(evolab::socketEmpty(parent, C, kSocket));
  for (RegisterTemplate& t : hub.energyRegister.templates) {
    t.drive[kSocket] = evolab::valveLevel(1.0f);
  }
  hub.startingStoreGene = 20000.0f;
  const std::uint64_t builtOutBefore = hub.ledgerBuiltOut;

  std::optional<std::uint64_t> sacSeen;
  std::optional<std::uint64_t> placentaBuilt;
  std::optional<std::uint64_t> born;
  int ledgerBad = 0;
  std::int64_t passDrift = 0;
  std::int64_t auditDrift = 0;
  std::uint32_t childId = 0;
  for (int t = 0; t < 4000 && !born; ++t) {
    room.step();
    evolab::Organism* o = room.camper();
    INFO("tick " << t << " sac " << (sacSeen ? static_cast<long long>(*sacSeen) : -1)
                 << " placenta " << (placentaBuilt ? static_cast<long long>(*placentaBuilt) : -1));
    REQUIRE(o != nullptr);
    ledgerBad += evolab::stem::ledgerImbalancedNodes(*o);
    passDrift += std::abs(room.population.lastReproductionReport().energyDrift);
    auditDrift += std::abs(room.population.energyAudit().drift());
    if (!sacSeen && !o->sacs.empty()) {
      sacSeen = room.world.tickCount();
      CHECK(o->sacs.front().cellId == C);
      CHECK(o->sacs.front().socket == kSocket);
      // Not yet the build cost (D146: laid down as tissue, below the placenta's price).
      CHECK(o->sacs.front().built + o->sacs.front().store.size() <
            evolab::placentaBuildBytes(evolab::cellFruitingGenes(*o, *o->findNode(C)),
                                       room.world.entropyRate()));
    }
    if (!placentaBuilt && !o->buds.empty()) {
      placentaBuilt = room.world.tickCount();
      const evolab::BudState& bud = o->buds.front();
      CHECK(bud.hubNodeId == C);
      const evolab::NeuralAxon* cord = o->findNeuralAxonById(bud.cordAxonId);
      REQUIRE(cord != nullptr);
      CHECK(cord->cord);
      CHECK(cord->srcSocket == kSocket);  // built at the driven socket
      // Its bone runs along that socket, in the hub's own frame (D98; was the body-frame turn).
      CHECK(cord->boneAngle == Catch::Approx(evolab::socketLocalTurn(kSocket, evolab::kRegisterSocketCount)));
      // D84: the cord axon and its bone, each 8 x the cord's length / 1.26 (16 at 1.26), whole
      // bytes by stochastic rounding.
      const float cordCost = 2.0f * evolab::stem::lengthBuildCost(evolab::stem::axonBoneLength(*cord));
      CHECK(static_cast<float>(cord->structuralMass) >= std::floor(cordCost));
      CHECK(static_cast<float>(cord->structuralMass) <= std::ceil(cordCost));
      const evolab::SkeletonNode* placenta = o->findNode(bud.placentaNodeId);
      REQUIRE(placenta != nullptr);
      // Its step cost and its capacities (D128), with any tissue the sac laid beyond the drawn
      // price (D146; was a pinned 8 for the step alone).
      CHECK(placenta->structuralMass >= evolab::kParthenogenesisStepBasalCost);
      CHECK(placenta->structuralMass + cord->structuralMass <=
            std::max(evolab::placentaBuildBytes(evolab::cellFruitingGenes(*o, *o->findNode(C)),
                                                room.world.entropyRate()),
                     evolab::placentaBuildBytes(bud.genome.fruiting, room.world.entropyRate())) +
                2u);
      // The sac paid the build, not the hub: the rest of the sac is the placenta's store.
      CHECK(o->findNode(C)->ledgerBuiltOut == builtOutBefore);
      CHECK(placenta->ledgerBirthIn > 0u);
      CHECK(o->sacs.empty());
      // The placenta is fed by the hub's drive down the cord from now on.
    }
    const evolab::ReproductionPassReport& rep = room.population.lastReproductionReport();
    if (rep.births > 0) {
      born = room.world.tickCount();
      for (const evolab::Organism& other : room.population.organisms()) {
        if (other.id != room.camperId && other.createdAtTick == *born) {
          childId = other.id;
        }
      }
    }
  }
  std::cout << "[push 8] sac=" << (sacSeen ? static_cast<long long>(*sacSeen) : -1)
            << " placenta=" << (placentaBuilt ? static_cast<long long>(*placentaBuilt) : -1)
            << " birth=" << (born ? static_cast<long long>(*born) : -1)
            << " ledgerBad=" << ledgerBad << " passDrift=" << passDrift
            << " auditDrift=" << auditDrift << '\n';
  REQUIRE(sacSeen.has_value());
  REQUIRE(placentaBuilt.has_value());
  CHECK(*placentaBuilt > *sacSeen);
  REQUIRE(born.has_value());
  const evolab::Organism* child = room.population.findById(childId);
  REQUIRE(child != nullptr);
  CHECK(evolab::organismHasCampNeuronFloor(*child));
  CHECK(evolab::countDanglingAxons(*child) == 0);
  // Not weaker: the child's computer was dereferenced unchecked, which crashed the suite (SIGSEGV)
  // when the organism picked had none; a missing computer is now a failure.
  REQUIRE(child->findNode(C) != nullptr);
  CHECK_FALSE(child->findNode(C)->energyRegister.templates.empty());  // inherited (with entropy)
  CHECK(ledgerBad == 0);
  CHECK(passDrift == 0);
  CHECK(auditDrift == 0);
}

TEST_CASE("push 9: a drive that stops leaves the sac to leak away into the water (D70)",
          "[push][fruiting][part][.aspire]") {
  // D146 (Paul 2026-11-30, refines D70; B with resorption): the bytes pushed into a bud site are
  // laid down as placenta tissue as they arrive (less the conversion's entropy share); the tissue
  // is structure and does not leak. It pays the placenta's upkeep x the fraction built, first from
  // that tick's inflow into the sac, and what the inflow does not cover it takes from itself (it
  // digests itself, the value leaving as entropy); the budding cell is not charged. Only loose
  // bytes (beyond the placenta's price) leak. So once the drive stops the tissue wastes away.
  // (Until D146 this case showed the whole sac leaking away once the drive stopped.)
  SECTION("unit: fed, the sac lays tissue down; unfed, the tissue digests itself, the cell pays "
          "nothing") {
    evolab::Organism o = stemBody({stemCell(1, 0, 0, 5000), stemCell(2, 0, 1.05f, 0)}, {{1, 2}});
    route(o, 1, drives({{3, 0.5f}}));  // socket 3 is empty
    REQUIRE(evolab::socketEmpty(o, 1, 3));
    // Socket types (D71, 2026-11-27): a sac forms only on a bud site; a cell nothing seeded has
    // vents only. A mutant gene value: socket 3 is a bud site.
    o.findNode(1)->socketTypes[3] = evolab::SocketType::BudSite;
    evolab::Rng rng(8);
    const std::int64_t before = evolab::stem::organismEnergy(o);
    const std::uint64_t heat0 = o.ledgerEntropy;
    for (std::uint64_t t = 1; t <= 10; ++t) {
      evolab::stem::push(o, t, evolab::kEntropyRate, rng);
    }
    REQUIRE(o.sacs.size() == 1);
    CHECK(o.sacs.front().socket == 3);
    CHECK(o.sacs.front().lastFedTick == 10u);
    const std::uint64_t built = o.sacs.front().built;
    // ~10.2 a tick arrive (10.5 less the hop loss), 97% of it laid down: about 99 in 10 ticks
    // (was: about 89 loose, leaking 3% a tick).
    CHECK(built > 85u);
    CHECK(built < 110u);
    CHECK(built < evolab::placentaBuildBytes(o.fruiting, evolab::kEntropyRate));
    CHECK(o.sacs.front().store.empty());  // nothing loose below the price
    CHECK(o.lastSacLeakUnits == 0u);
    CHECK(o.ledgerEntropy > heat0);  // the conversion's share, and the tissue's upkeep
    CHECK(evolab::stem::organismEnergy(o) == before);  // the tissue is counted
    CHECK(o.findNode(1)->ledgerSpent == 0u);  // the budding cell paid nothing (B)
    CHECK(o.findNode(1)->debtBytes == 0u);
    route(o, 1, drives({}));  // the drive stops
    const std::int64_t energy0 = evolab::stem::organismEnergy(o);
    const std::uint64_t heat1 = o.ledgerEntropy;
    const std::size_t store0 = o.findNode(1)->store.size();
    const double price = evolab::placentaBuildBytes(o.fruiting, evolab::kEntropyRate);
    const double upkeep = evolab::placentaUpkeepPerTick(o.fruiting, evolab::kEntropyRate);
    double due = 0.0;
    std::uint64_t last = built;
    for (std::uint64_t t = 11; t < 400; ++t) {
      due += std::min(1.0, static_cast<double>(o.sacs.front().built) / price) * upkeep;
      evolab::stem::push(o, t, evolab::kEntropyRate, rng);
      REQUIRE(o.sacs.size() == 1);
      CHECK(o.sacs.front().built <= last);  // no inflow: the tissue only shrinks
      CHECK(o.sacs.front().store.empty());
      CHECK(o.lastSacLeakUnits == 0u);       // the tissue does not leak
      last = o.sacs.front().built;
    }
    // Its upkeep, x the fraction built, came out of the tissue (stochastic rounding: the mean),
    // as heat; the budding cell's store and debt are untouched.
    const double digested = static_cast<double>(built - o.sacs.front().built);
    std::cout << "[push 9] tissue " << built << " digested " << digested
              << " over 389 unfed ticks (mean " << due << ")\n";
    CHECK(digested == Catch::Approx(due).margin(std::max(3.0, 4.0 * std::sqrt(due))));
    CHECK(static_cast<double>(o.ledgerEntropy - heat1) == digested);  // it left as heat
    CHECK(evolab::stem::organismEnergy(o) == energy0);                  // ledger exact
    CHECK(o.findNode(1)->store.size() == store0);
    CHECK(o.findNode(1)->ledgerSpent == 0u);
    CHECK(o.findNode(1)->debtBytes == 0u);
    CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  }

  SECTION("unit: a weak push shrinks the tissue back to what its inflow keeps") {
    // A sac given a whole placenta's worth of tissue (booked as endowment) fed below its upkeep
    // shrinks toward the fraction its inflow pays for: inflow = fraction x upkeep, so the tissue
    // tends to price x inflow / upkeep, from above (the tissue's own upkeep, no rule of its own).
    evolab::Organism o = stemBody({stemCell(1, 0, 0, 200000), stemCell(2, 0, 1.05f, 0)}, {{1, 2}});
    o.findNode(1)->socketTypes[3] = evolab::SocketType::BudSite;
    const std::uint32_t price = evolab::placentaBuildBytes(o.fruiting, evolab::kEntropyRate);
    const double upkeep = evolab::placentaUpkeepPerTick(o.fruiting, evolab::kEntropyRate);
    evolab::BudSac sac;
    sac.cellId = 1;
    sac.socket = 3;
    sac.built = price - 1;  // just below the price: everything that arrives is upkeep or tissue
    o.sacs.push_back(sac);
    o.ledgerEndowment += sac.built;
    const std::int64_t drift0 = evolab::stem::organismLedgerDrift(o);
    route(o, 1, drives({{3, evolab::valveDrive(1)}}));  // the weakest open valve (D116)
    const double inflow =
        static_cast<double>(evolab::valveDrive(1)) * evolab::stem::sacFeedBandwidth(o) *
        (1.0 - evolab::stem::hopLossRate(evolab::placentaBoneLength(o), evolab::kEntropyRate));
    REQUIRE(inflow < upkeep);  // the premise: a weak push
    const double keep = static_cast<double>(price) * inflow / upkeep;
    evolab::Rng rng(9);
    constexpr int kTicks = 4000;
    for (int t = 1; t <= kTicks; ++t) {
      evolab::stem::push(o, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
    }
    REQUIRE(o.sacs.size() == 1);
    // The tissue's excess over what the inflow keeps decays as exp(-u t / P) (the excess pays
    // its own upkeep out of itself).
    const double expected =
        keep + (static_cast<double>(price - 1) - keep) *
                   std::exp(-upkeep * static_cast<double>(kTicks) / static_cast<double>(price));
    std::cout << "[push 9] weak push: inflow " << inflow << " upkeep " << upkeep << " keeps "
              << keep << "; tissue " << price - 1 << " -> " << o.sacs.front().built
              << " (expected " << expected << ")\n";
    CHECK(o.sacs.front().built < price - 1);
    CHECK(static_cast<double>(o.sacs.front().built) > keep);
    CHECK(static_cast<double>(o.sacs.front().built) == Catch::Approx(expected).epsilon(0.02));
    CHECK(o.sacs.front().store.empty());
    CHECK(o.findNode(1)->ledgerSpent == 0u);
    CHECK(evolab::stem::organismLedgerDrift(o) == drift0);  // heat is booked: exact
  }

  SECTION("clean room: a short drive, then none: the tissue wastes away by its own upkeep") {
    Room room;
    evolab::Organism& o = *room.camper();
    // The computer's bud site, read off the body (was the literal 2: the body-frame count).
    const std::uint8_t site = evolab::testsupport::budSiteSocket(o, C);
    REQUIRE(site != evolab::kNoSocket);
    for (RegisterTemplate& t : o.findNode(C)->energyRegister.templates) {
      // Drive 0.3 (level 19, D116), ~6 bytes a tick: under the build cost after one tick (its bud
      // site: the first with room for a placenta, 2026-11-27).
      t.drive[site] = evolab::valveLevel(0.3f);
    }
    room.step();
    REQUIRE(room.camper()->sacs.size() == 1);
    const std::uint64_t built = room.camper()->sacs.front().built;
    const evolab::FruitingGenes& factory =
        evolab::cellFruitingGenes(*room.camper(), *room.camper()->findNode(C));
    const double price = evolab::placentaBuildBytes(factory, room.world.entropyRate());
    const double upkeep = evolab::placentaUpkeepPerTick(factory, room.world.entropyRate());
    CHECK(built > 0u);
    CHECK(static_cast<double>(built) < price);
    CHECK(room.camper()->sacs.front().store.empty());
    for (RegisterTemplate& t : room.camper()->findNode(C)->energyRegister.templates) {
      t.drive[site] = 0;
    }
    int dissolved = 0;
    std::int64_t auditDrift = 0;
    std::uint64_t last = built;
    double due = 0.0;
    for (int t = 1; t <= 2000; ++t) {
      if (!room.camper()->sacs.empty()) {
        due += std::min(1.0, static_cast<double>(room.camper()->sacs.front().built) / price) *
               upkeep;
      }
      room.step();
      auditDrift += std::abs(room.population.energyAudit().drift());
      dissolved += room.population.lastReproductionReport().sacsDecayed;
      CHECK(room.camper()->buds.empty());
      // Nothing more arrives and nothing leaks: the tissue only shrinks, by its own upkeep, and a
      // sac goes only when its tissue is spent.
      const std::uint64_t now =
          room.camper()->sacs.empty() ? 0u : room.camper()->sacs.front().built;
      CHECK(now <= last);
      CHECK((!room.camper()->sacs.empty() || now == 0u));
      last = now;
    }
    const double digested = static_cast<double>(built - last);
    std::cout << "[push 9] clean room tissue " << built << " -> " << last << " in 2000 ticks "
              << "(digested " << digested << ", mean " << due << ")\n";
    CHECK(digested == Catch::Approx(due).margin(std::max(3.0, 4.0 * std::sqrt(due))));
    CHECK(dissolved == 0);
    CHECK(auditDrift == 0);
  }
}

// --- 10. Inheritance --------------------------------------------------------------------------

TEST_CASE("push 10: register templates are inherited: exact without entropy, jittered with it",
          "[push][genome][part][gate1]") {
  Room room;
  evolab::Organism parent = *room.camper();
  // Every template its own values, so a mix-up of cells or templates shows.
  {
    float v = 0.0f;
    for (evolab::SkeletonNode& n : parent.nodes) {
      for (RegisterTemplate& t : n.energyRegister.templates) {
        // D165: patterns and care masks are bits (was expected levels and a width).
        for (std::size_t k = 0; k < t.expected.size(); ++k) {
          v += 1.0f;
          t.expected[k] = evolab::levelsFromBits(static_cast<std::uint8_t>(static_cast<int>(v * 7.0f) & 0x3F));
          t.care[k] = evolab::levelsFromBits(static_cast<std::uint8_t>(static_cast<int>(v * 13.0f) & 0x3F));
        }
        for (std::size_t s = 0; s < t.drive.size(); ++s) {
          t.drive[s] = evolab::valveLevel(std::fmod(0.13f * (v + static_cast<float>(s)), 1.0f));
        }
      }
    }
  }
  evolab::testsupport::writeBodyIntoPlan(parent);  // the edits are the plan's (D53)
  const evolab::Genome germline = evolab::extractGenome(parent);
  // Read in the parent's own cell frames (D98: the read genome may count P or C from A, which
  // re-indexes their registers; was compared index by index as read).
  const evolab::Genome germInBody = evolab::testsupport::inBodyFrames(germline, parent);
  for (const evolab::LocusGenes& locus : germInBody.loci) {
    CHECK(registersEqual(locus.energyRegister, parent.findNode(locus.locusId)->energyRegister));
  }

  SECTION("entropy off: copy, built body and a born child carry the same templates and sockets") {
    const evolab::GenomeCopyRates off{0.0f, 0.0f};
    evolab::Rng rng(1);
    const evolab::Genome copy = evolab::copyGenomeWithEntropy(germline, rng, off);
    const evolab::Organism body = evolab::buildBodyFromGenome(copy);
    for (const evolab::LocusGenes& locus : germline.loci) {
      CHECK(registersEqual(locus.energyRegister, evolab::genomeLocusGenes(copy, locus.locusId)->energyRegister));
      CHECK(registersEqual(locus.energyRegister, body.findNode(locus.locusId)->energyRegister));
    }
    for (std::size_t k = 0; k < germline.axons.size(); ++k) {
      CHECK(copy.axons[k].srcSocket == germline.axons[k].srcSocket);
      CHECK(copy.axons[k].dstSocket == germline.axons[k].dstSocket);
    }
    // Through the real bud build (other ids while attached) and abscission.
    evolab::ParthenogenesisPassOptions options;
    options.copyRates = off;
    evolab::Organism mother = parent;
    evolab::Rng buildRng(3);
    REQUIRE(evolab::initiateBud(mother, mother.computerNodeId, kCell, 1, evolab::kEntropyRate,
                                buildRng, options));
    evolab::SkeletonNode* placenta = mother.findNode(mother.buds.front().placentaNodeId);
    placenta->store.assign(evolab::kParthenogenesisChildEndowmentBytes +
        evolab::testsupport::provisionForBuild(mother),
        evolab::kNeuronConfidenceNeutral);
    placenta->ledgerBirthIn += placenta->store.size();
    while (!evolab::budPlanComplete(mother.buds.front())) {
      REQUIRE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, buildRng));
    }
    REQUIRE(evolab::testsupport::buildBudToLaunch(mother, 0, evolab::kEntropyRate, buildRng));  // D177: wired by its program
    std::vector<evolab::Organism> newborns;
    std::uint32_t nextId = 500;
    evolab::BudReleaseResult result;
    for (std::uint64_t seed = 1; seed < 200 && !result.born; ++seed) {
      evolab::Organism attempt = mother;
      newborns.clear();
      evolab::Rng r(seed);
      result = evolab::releaseBud(attempt, 0, newborns, room.energon, room.world, kCell, kHeight,
                                  1, nextId, r);
    }
    REQUIRE(result.born);
    const evolab::Organism& child = newborns.front();
    for (const evolab::SkeletonNode& n : child.nodes) {
      const evolab::LocusGenes* g = evolab::genomeLocusGenes(germline, n.id);
      REQUIRE(g != nullptr);
      CHECK(registersEqual(n.energyRegister, g->energyRegister));
    }
    // The child's axons sit in the sockets of its genome, which are the parent's read in the
    // parent's own cell frames (D98: the genome may count P or C from A; was compared with the
    // parent's sockets index by index).
    for (const evolab::NeuralAxon& a : child.neuralAxons) {
      const evolab::NeuralAxon* pa = parent.findNeuralAxon(a.srcNodeId, a.dstNodeId);
      REQUIRE(pa != nullptr);
      for (std::size_t k = 0; k < germline.axons.size(); ++k) {
        const evolab::AxonGenes& g = germline.axons[k];
        if (g.srcLocusId == a.srcNodeId && g.dstLocusId == a.dstNodeId) {
          CHECK(a.srcSocket == g.srcSocket);
          CHECK(a.dstSocket == g.dstSocket);
          CHECK(germInBody.axons[k].srcSocket == pa->srcSocket);
          CHECK(germInBody.axons[k].dstSocket == pa->dstSocket);
        }
      }
    }
  }

  SECTION("entropy on: patterns and widths jittered every copy, valves by rare one-level events "
          "on 0..63") {
    const float r = evolab::chaosJitterRate(evolab::kEntropyRate);
    const evolab::GenomeCopyRates jitterOnly{r, 0.0f};
    int varied = 0;
    int drivesVaried = 0;
    int outOfBounds = 0;
    int zeroMoved = 0;
    const float eps = 1.0e-4f;
    evolab::Genome zeros = germline;  // every drive 0, as on a gen-0 empty socket
    for (evolab::LocusGenes& l : zeros.loci) {
      for (RegisterTemplate& t : l.energyRegister.templates) {
        t.drive.fill(0);
      }
    }
    for (int i = 0; i < 200; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 7);
      // Read in the germline's frames (D98: a copy that re-hangs P or C re-counts it).
      const evolab::Genome c = evolab::testsupport::inSourceFrames(
          evolab::copyGenomeWithEntropy(germline, rng, jitterOnly), germline);
      for (std::size_t k = 0; k < c.loci.size(); ++k) {
        const auto& q = c.loci[k].energyRegister.templates;
        const auto& p = germline.loci[k].energyRegister.templates;
        REQUIRE(q.size() == p.size());
        for (std::size_t t = 0; t < q.size(); ++t) {
          for (std::size_t s = 0; s < q[t].expected.size(); ++s) {
            // D165: bits flip (was: an expected level moved by up to r of the scale, a width by
            // up to r of itself); a copy stays on the 6-bit register (D202: every level 0..63).
            for (std::size_t b = 0; b < evolab::kSignalBits; ++b) {
              outOfBounds += q[t].expected[s][b] <= evolab::kSignalLevelMax ? 0 : 1;
              outOfBounds += q[t].care[s][b] <= evolab::kSignalLevelMax ? 0 : 1;
            }
            varied += q[t].expected[s] != p[t].expected[s] || q[t].care[s] != p[t].care[s] ? 1 : 0;
          }
          for (std::size_t s = 0; s < q[t].drive.size(); ++s) {
            // A valve moves one level at most (D116; was by up to r on [0, 1]).
            const int step = static_cast<int>(q[t].drive[s]) - static_cast<int>(p[t].drive[s]);
            outOfBounds += std::abs(step) <= 1 ? 0 : 1;
            outOfBounds += q[t].drive[s] <= evolab::kSignalLevelMax ? 0 : 1;
            drivesVaried += q[t].drive[s] != p[t].drive[s] ? 1 : 0;
          }
        }
      }
      evolab::Rng zr(static_cast<std::uint64_t>(i) + 70000);
      const evolab::Genome z = evolab::copyGenomeWithEntropy(zeros, zr, jitterOnly);
      for (const evolab::LocusGenes& l : z.loci) {
        for (const RegisterTemplate& t : l.energyRegister.templates) {
          for (std::uint8_t d : t.drive) {
            zeroMoved += d > 0 ? 1 : 0;
            outOfBounds += d <= 1 ? 0 : 1;  // a closed valve opens one level (was: by up to r)
          }
        }
      }
    }
    INFO("varied=" << varied << " drivesVaried=" << drivesVaried << " zeroMoved=" << zeroMoved);
    CHECK(outOfBounds == 0);
    // D165: per input slot (5 templates x 9 slots x 200 copies = 9,000), the pattern or the care
    // mask moved when one of their 12 bits flipped, each at r: 1 - (1 - r)^12 of them, within
    // 5 sd (was: patterns and widths, 10,000 genes, nearly all moved).
    {
      const double p = 1.0 - std::pow(1.0 - static_cast<double>(r), 12.0);
      const double n = 9000.0;
      const double sd = std::sqrt(n * p * (1.0 - p));
      CHECK(std::abs(static_cast<double>(varied) - n * p) <= 5.0 * sd);
    }
    // Drives (5 x 8 x 200 = 8,000): a mutation event in about the rate of them (240), see push 15.
    CHECK(drivesVaried > 120);
    CHECK(drivesVaried < 400);
    CHECK(zeroMoved > 120);  // a drive of 0 can still open, by a rare event (about 240 here)
    CHECK(zeroMoved < 400);
  }

  SECTION("gen-0 spawn: every empty-socket and emission valve moves at most one level, by a "
          "mutation event at the dial (D116)") {
    // Was "empty-socket drives stay exactly 0 (gen-0 does not fruit)" under the multiplicative
    // spawn jitter (x 1 +- 3%, rounded): fx 2026-11-30 (QA 2026-11-29 minor 7) gave the spawn the
    // copy's valve rule, one level up or down at kEntropyRate per valve, reflecting at 0 and 63,
    // so an empty socket's valve opens to level 1 at the dial and a gen-0 kite can fruit.
    const double r = evolab::chaosJitterRate(evolab::kEntropyRate);
    long valves = 0;
    long moved = 0;
    for (int i = 0; i < 50; ++i) {
      evolab::Organism o = evolab::makeCamperOrganism(
          1, 0.0f, 0.0f, 1.0f, 0, 0,
          evolab::nominalBoneLength(evolab::kWorldCellSize));  // D177: a 1.0 side has no room
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 501);
      o.finalizeSpawn(evolab::kEntropyRate, rng);
      for (const evolab::SkeletonNode& n : o.nodes) {
        for (std::uint8_t s = 0; s < evolab::kWorldHubSocketCount; ++s) {
          const std::uint8_t seed = evolab::testsupport::gen0EmissionSeedDrive(n.id, s);
          if (seed == 0 && !evolab::socketEmpty(o, n.id, s)) {
            continue;
          }
          for (const RegisterTemplate& t : n.energyRegister.templates) {
            ++valves;
            CHECK(std::abs(static_cast<int>(t.drive[s]) - static_cast<int>(seed)) <= 1);
            moved += t.drive[s] != seed ? 1 : 0;
          }
        }
      }
    }
    const double frac = static_cast<double>(moved) / static_cast<double>(valves);
    const double sd = std::sqrt(r * (1.0 - r) / static_cast<double>(valves));
    std::cout << "[push 15] gen-0 spawn valves=" << valves << " moved=" << moved << " (" << frac
              << ", expected " << r << " +- " << sd << ")\n";
    CHECK(std::abs(frac - r) < 4.0 * sd);
  }

  SECTION("structure: templates duplicate, delete, insert and copy; a stack never empties") {
    const evolab::GenomeCopyRates structuralOnly{0.0f, 0.5f};
    int grew = 0;
    int shrank = 0;
    int converted = 0;
    for (int i = 0; i < 400; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 4242);
      const evolab::Genome c = evolab::copyGenomeWithEntropy(germline, rng, structuralOnly);
      for (const evolab::LocusGenes& q : c.loci) {
        REQUIRE_FALSE(q.energyRegister.templates.empty());
        const evolab::LocusGenes* p = evolab::genomeLocusGenes(germline, q.locusId);
        if (p == nullptr) {
          continue;  // a duplicated or inserted locus
        }
        const std::size_t np = p->energyRegister.templates.size();
        const std::size_t nq = q.energyRegister.templates.size();
        grew += nq > np ? 1 : 0;
        shrank += nq < np ? 1 : 0;
        if (np == 2 && nq == 2 &&
            templatesEqual(q.energyRegister.templates[0], q.energyRegister.templates[1])) {
          ++converted;
        }
      }
    }
    INFO("grew=" << grew << " shrank=" << shrank << " converted=" << converted);
    CHECK(grew > 0);
    CHECK(shrank > 0);
    CHECK(converted > 0);
  }
}

// --- 11. Sockets ------------------------------------------------------------------------------

TEST_CASE("push 11: every axon end sits in a socket, deterministically from its bone", "[push][part][gate1]") {
  Room room;
  const evolab::Organism& o = *room.camper();
  SECTION("gen-0 kite: the batch rule (shortest bone first, ties along the count)") {
    // cell -> {neighbour -> socket}: the kite's socket map (D79, 2026-11-27), drawn in the body
    // frame's count: M: C 3, A 4, P 5; A: M 0, C 1, P 7; P: M 1, C 2, A 3; C: A 5, P 6, M 7. Each
    // end sits in its cell's own count (D98) at the socket pointing that way (derived through the
    // cell's frame, socketFacing; the local table itself is pinned by kite 1).
    const std::map<std::uint32_t, std::map<std::uint32_t, int>> bodyFrame = {
        {M, {{C, 3}, {A, 4}, {P, 5}}},
        {A, {{M, 0}, {C, 1}, {P, 7}}},
        {P, {{M, 1}, {C, 2}, {A, 3}}},
        {C, {{A, 5}, {P, 6}, {M, 7}}}};
    std::map<std::uint32_t, std::map<std::uint32_t, int>> expected;
    for (const auto& [cell, neighbours] : bodyFrame) {
      for (const auto& [nb, socket] : neighbours) {
        expected[cell][nb] = evolab::testsupport::socketFacing(o, cell, static_cast<std::uint8_t>(socket));
      }
    }
    for (const evolab::NeuralAxon& a : o.neuralAxons) {
      INFO(a.srcNodeId << "->" << a.dstNodeId);
      CHECK(static_cast<int>(a.srcSocket) == expected.at(a.srcNodeId).at(a.dstNodeId));
      CHECK(static_cast<int>(a.dstSocket) == expected.at(a.dstNodeId).at(a.srcNodeId));
    }
    // Gen-0 routing seeds read those sockets: the mouth to C 0.67, to A and P 0.17 (each now
    // direct, D79); P and A to C; the computer's hungry template to every neighbour (within the
    // gen-0 spawn jitter). (Body-frame sockets before D98: mouth 3, 4, 5; P 2; A 1; C 5, 6, 7.)
    // Indices derived from the table above (they are the local sockets of those directions).
    const auto at = [&](std::uint32_t cell, std::uint32_t nb) {
      return static_cast<std::size_t>(expected.at(cell).at(nb));
    };
    // Valves are levels (D116): read as drives, level / 63, the margins one level wider than
    // the spawn jitter's (the seed rounded to its level, then x 1 +- 3% and rounded again).
    const auto& mouth = o.findNode(M)->energyRegister.templates.front().drive;
    const auto driveOf = [](std::uint8_t level) { return evolab::valveDrive(level); };
    const float level = 1.0f / static_cast<float>(evolab::kSignalLevelMax);
    CHECK(driveOf(mouth[at(M, C)]) == Catch::Approx(0.67f).margin(0.03f + level));
    CHECK(driveOf(mouth[at(M, A)]) == Catch::Approx(0.17f).margin(0.01f + level));
    CHECK(driveOf(mouth[at(M, P)]) == Catch::Approx(0.17f).margin(0.01f + level));
    CHECK(driveOf(o.findNode(P)->energyRegister.templates.front().drive[at(P, C)]) ==
          Catch::Approx(1.0f).margin(0.031f + level));
    CHECK(driveOf(o.findNode(A)->energyRegister.templates.front().drive[at(A, C)]) ==
          Catch::Approx(1.0f).margin(0.031f + level));
    const auto& hub = o.findNode(C)->energyRegister.templates;
    REQUIRE(hub.size() == 2);
    for (std::size_t s : {at(C, M), at(C, P), at(C, A)}) {
      CHECK(driveOf(hub[0].drive[static_cast<std::size_t>(s)]) ==
            Catch::Approx(1.0f).margin(0.031f + level));
      CHECK(hub[1].drive[static_cast<std::size_t>(s)] == 0);
    }
  }

  SECTION("a new end: its neighbour's socket if it has one, else the nearest free one") {
    evolab::Organism b = o;
    // The socket of a cell pointing along a link-frame turn, in its own count (D98).
    const auto toward = [&](std::uint32_t cell, float linkTurn) {
      return evolab::nearestFreeSocket(
          evolab::linkToLocalTurn(evolab::cellSocketFrame(*b.findNode(cell)), linkTurn), evolab::kRegisterSocketCount, nullptr);
    };
    // A twin of C -> M takes M's socket at both ends.
    const evolab::NeuralAxon& twin = b.addNeuralAxon(*b.findNeuralAxon(C, M));
    CHECK(twin.srcSocket == 0);  // C's socket 0 holds M, the cell it grows from (was 7)
    CHECK(twin.dstSocket == evolab::testsupport::socketFacing(o, M, 3));  // M's socket toward C
    // An unseated axon from C to a new cell to its east: C's east socket (its bud site, empty) is
    // free.
    b.nodes.push_back([&] {
      evolab::SkeletonNode n = *b.findNode(C);
      n.id = 9;
      return n;
    }());
    evolab::NeuralAxon fresh = evolab::makeDevelopmentalAxon(C, 9);
    fresh.boneRestLength = 1.0f;
    fresh.boneAngle = evolab::axonBoneFromLinkTurn(b, fresh, 3.14159265f / 2.0f);  // east
    const evolab::NeuralAxon& placed = b.addNeuralAxon(fresh);
    CHECK(placed.srcSocket == toward(C, 3.14159265f / 2.0f));    // was 2
    CHECK(placed.dstSocket == toward(9, -3.14159265f / 2.0f));   // its west socket (was 6)
    // Another one along C's socket toward M (north-west): that socket (M) and the next one along
    // the count (P, west) are taken, the one back (north) is free, so north. (Body frame: 7 (M)
    // and 6 (P) taken, so 0. The torpedo's case: along the body axis, 0 (P) and 7 (M) taken, so
    // 1; the kite's C holds three.)
    evolab::NeuralAxon ahead = evolab::makeDevelopmentalAxon(C, 9);
    b.nodes.back().id = 10;
    ahead.dstNodeId = 10;
    ahead.boneRestLength = 1.0f;
    ahead.boneAngle = evolab::axonBoneFromLinkTurn(b, ahead, -3.14159265f / 4.0f);
    const std::uint8_t north = toward(C, 0.0f);
    CHECK(b.addNeuralAxon(ahead).srcSocket == north);
    CHECK_FALSE(evolab::socketEmpty(b, C, north));
    CHECK(evolab::socketEmpty(b, C, toward(C, 3.14159265f / 4.0f)));  // north-east still free
  }

  SECTION("genome: a duplicated locus's new ends take free sockets at its neighbours") {
    evolab::Genome g = evolab::extractGenome(o);
    for (int i = 0; i < 400; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 31);
      const evolab::Genome c =
          evolab::copyGenomeWithEntropy(g, rng, evolab::GenomeCopyRates{0.0f, 0.5f});
      // No two neighbours of one cell share a socket (the gen-0 cells have at most 8; a cell's
      // count is its own since D92).
      for (const evolab::StemLocusSpec& l : c.morphology.loci) {
        std::map<int, std::uint32_t> holder;
        const std::size_t count = evolab::genomeLocusGenes(c, l.nodeId)->socketTypes.size();
        for (const evolab::AxonGenes& a : c.axons) {
          for (const bool src : {true, false}) {
            if ((src ? a.srcLocusId : a.dstLocusId) != l.nodeId) {
              continue;
            }
            const std::uint32_t other = src ? a.dstLocusId : a.srcLocusId;
            const int socket = src ? a.srcSocket : a.dstSocket;
            REQUIRE(socket < static_cast<int>(count));
            const auto it = holder.find(socket);
            if (it == holder.end()) {
              holder[socket] = other;
            } else if (holder.size() < count) {
              CHECK(it->second == other);
            }
          }
        }
      }
    }
  }
}

// --- 12. Register upkeep ----------------------------------------------------------------------

TEST_CASE("push 12: every template pays the entropy rate per wired socket, booked as spend",
          "[push][part][gate1]") {
  Room room;
  evolab::Organism o = *room.camper();
  // 20,000 ticks (was 4,000) so the derived bound below is tight enough to see a bias of a few
  // percent.
  constexpr int kTicks = 20000;
  for (evolab::SkeletonNode& n : o.nodes) {
    const std::size_t add = static_cast<std::size_t>(kTicks) * 8u;
    n.store.insert(n.store.end(), add, evolab::kNeuronConfidenceNeutral);
    n.ledgerBirthIn += add;
  }
  std::map<std::uint32_t, std::uint64_t> regBefore;
  for (const evolab::SkeletonNode& n : o.nodes) {
    regBefore[n.id] = n.registerUpkeepPaidTotal;
  }
  evolab::Rng rng(11);
  for (int t = 0; t < kTicks; ++t) {
    evolab::stem::payUpkeep(o, room.energon, evolab::kEntropyRate, rng);
  }
  CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  // The due per tick is slots x rate charged by stochastic rounding: its whole part every tick,
  // plus one with probability f, its fractional part. So over N ticks the paid total is the
  // expected total plus a binomial deviation of standard deviation sqrt(N f (1 - f)). Until
  // 2026-11-28 the bound was a flat 15% over 4,000 ticks, about 3 sigma, and the case failed or
  // passed by the seed (QA 2026-11-27 minor 3: 3 of 800 seeded cells outside, mean 1.001x). Now
  // each cell, and the four pooled, must lie within 5 sigma of the expectation (a chance under
  // 1e-6 per check for an unbiased charge), plus one unit for float rounding of the expectation.
  double pooledPaid = 0.0;
  double pooledExpected = 0.0;
  double pooledVar = 0.0;
  for (const evolab::SkeletonNode& n : o.nodes) {
    const std::size_t slots = evolab::stem::registerSlotCount(o, n);
    const double perTick = static_cast<double>(
        static_cast<float>(slots) * evolab::registerSlotUpkeepPerTick(evolab::kEntropyRate));
    const double expected = perTick * kTicks;
    const double f = perTick - std::floor(perTick);
    const double sigma = std::sqrt(static_cast<double>(kTicks) * f * (1.0 - f));
    const double paid = static_cast<double>(n.registerUpkeepPaidTotal - regBefore[n.id]);
    INFO(n.id << " slots=" << slots << " expected=" << expected << " paid=" << paid
              << " sigma=" << sigma);
    CHECK(slots == n.energyRegister.templates.size() * 3);  // three wired sockets each
    CHECK(std::abs(paid - expected) <= 5.0 * sigma + 1.0);
    pooledPaid += paid;
    pooledExpected += expected;
    pooledVar += static_cast<double>(kTicks) * f * (1.0 - f);
  }
  INFO("pooled paid=" << pooledPaid << " expected=" << pooledExpected
                      << " sigma=" << std::sqrt(pooledVar));
  CHECK(std::abs(pooledPaid - pooledExpected) <= 5.0 * std::sqrt(pooledVar) + 1.0);
  // A socket that loses its outbound axon stops paying (C -> M removed; M -> C stays).
  o.neuralAxons.erase(std::remove_if(o.neuralAxons.begin(), o.neuralAxons.end(),
                                     [](const evolab::NeuralAxon& x) {
                                       return x.srcNodeId == C && x.dstNodeId == M;
                                     }),
                      o.neuralAxons.end());
  CHECK(evolab::stem::registerSlotCount(o, *o.findNode(C)) == 2u * 2u);
  CHECK(evolab::stem::registerSlotCount(o, *o.findNode(M)) == 1u * 3u);
}

// --- 13. Twins as wires (from the retired gates 1h) -------------------------------------------

TEST_CASE("push 13: twin axons are built, round-tripped and erased one at a time",
          "[push][twins][part][gate1]") {
  Room room;
  const auto twinsOf = [](const evolab::Organism& o, std::uint32_t src, std::uint32_t dst) {
    std::vector<const evolab::NeuralAxon*> out;
    for (const evolab::NeuralAxon& a : o.neuralAxons) {
      if (a.srcNodeId == src && a.dstNodeId == dst) {
        out.push_back(&a);
      }
    }
    return out;
  };

  SECTION("a genome with a duplicated axon builds both twins, and the round trip keeps both") {
    evolab::Genome genome = evolab::extractGenome(*room.camper());
    const auto cm = std::find_if(genome.axons.begin(), genome.axons.end(),
                                 [&](const evolab::AxonGenes& a) {
                                   return a.srcLocusId == C && a.dstLocusId == M;
                                 });
    REQUIRE(cm != genome.axons.end());
    evolab::AxonGenes twin = *cm;
    twin.feedWeightGene = 0.61f;
    const float firstGene = cm->feedWeightGene;
    genome.axons.push_back(twin);
    const std::size_t axonCount = genome.axons.size();
    const evolab::Organism body = evolab::buildBodyFromGenome(genome);
    const auto built = twinsOf(body, C, M);
    REQUIRE(built.size() == 2);
    CHECK(built[0]->id != built[1]->id);
    CHECK(built[0]->feedWeightGene == firstGene);
    CHECK(built[1]->feedWeightGene == 0.61f);
    CHECK(built[0]->srcSocket == built[1]->srcSocket);
    CHECK(body.neuralAxons.size() == axonCount);
    evolab::Rng rng(3);
    const evolab::Genome copy = evolab::copyGenomeWithEntropy(evolab::extractGenome(body), rng,
                                                              evolab::GenomeCopyRates{0.0f, 0.0f});
    const auto rebuilt = twinsOf(evolab::buildBodyFromGenome(copy), C, M);
    CHECK(rebuilt.size() == 2);
  }

  SECTION("erasing one twin keeps the other") {
    evolab::Organism o = *room.camper();
    evolab::NeuralAxon copy = *o.findNeuralAxon(C, M);
    const std::uint32_t keptId = o.findNeuralAxon(C, M)->id;
    const std::uint32_t goneId = o.addNeuralAxon(copy).id;
    REQUIRE(keptId != goneId);
    o.findNeuralAxonById(goneId)->transitArrearsTicks =
        static_cast<std::uint16_t>(evolab::kNeuronBasalGraceTicks);
    o.pruneNeuralAxons();
    const auto left = twinsOf(o, C, M);
    REQUIRE(left.size() == 1);
    CHECK(left[0]->id == keptId);
  }

  SECTION("ids: placed directly, copied or missing, they are made unique once") {
    evolab::Organism o = *room.camper();
    o.neuralAxons.push_back(o.neuralAxons.front());
    evolab::NeuralAxon bare = o.neuralAxons.back();
    bare.id = 0;
    o.neuralAxons.push_back(bare);
    o.ensureUniqueAxonIds();
    std::vector<std::uint32_t> ids;
    for (const evolab::NeuralAxon& a : o.neuralAxons) {
      CHECK(a.id != 0u);
      ids.push_back(a.id);
    }
    std::sort(ids.begin(), ids.end());
    CHECK(std::adjacent_find(ids.begin(), ids.end()) == ids.end());
  }
}

// --- 14. Clean-room measurement with the gen-0 seeds ------------------------------------------

namespace {

struct CleanRoomResult {
  int ticks = 0;
  std::optional<int> deathTick;
  double hubPlateau = 0.0;  // mean hub fill over the last 10% of the run
  double hubMax = 0.0;
  double hubEnd = 0.0;
  double pMean = 0.0;
  double mMean = 0.0;
  double aMean = 0.0;
  std::int64_t storeStart = 0;
  std::int64_t storeEnd = 0;
  int ledgerBad = 0;
  std::int64_t auditDriftAbs = 0;
  int auditTicks = 0;  // ticks on which the world audit was checked
  int cellDeaths = 0;
  int sacTicks = 0;
  int budsStarted = 0;
  double hungryShare = 0.0;  // the hub's "hungry" template won, last 10%
};

CleanRoomResult runCleanRoom(evolab::harness::FoodSchedule schedule, int ticks) {
  Room room(schedule);
  CleanRoomResult r;
  // The world audit is checked on every tick of the run, after a death too (the audit keeps what
  // a dead organism booked): until 2026-11-28 the run stopped at a death, so the drift gate
  // covered only the ticks before it, and nothing said how many those were (audit 2026-11-27).
  for (const evolab::SkeletonNode& n : room.camper()->nodes) {
    r.storeStart += static_cast<std::int64_t>(n.store.size());
  }
  double hubSum = 0.0;
  double pSum = 0.0;
  double mSum = 0.0;
  double aSum = 0.0;
  int tail = 0;
  int hungry = 0;
  for (int t = 1; t <= ticks; ++t) {
    room.step();
    r.auditDriftAbs += std::abs(room.population.energyAudit().drift());
    ++r.auditTicks;
    r.budsStarted += room.population.lastReproductionReport().budsStarted;
    const evolab::Organism* o = room.camper();
    if (o == nullptr || !o->alive) {
      r.deathTick = r.deathTick ? r.deathTick : std::optional<int>(t);
      continue;
    }
    ++r.ticks;
    r.ledgerBad += evolab::stem::ledgerImbalancedNodes(*o);
    r.sacTicks += o->sacs.empty() ? 0 : 1;
    const double hub = fillOf(*o, C);
    r.hubMax = std::max(r.hubMax, hub);
    r.hubEnd = hub;
    if (t > ticks - ticks / 10) {
      hubSum += hub;
      pSum += fillOf(*o, P);
      mSum += fillOf(*o, M);
      aSum += fillOf(*o, A);
      const evolab::SkeletonNode* c = o->findNode(C);
      hungry += c != nullptr && c->lastTemplate == 0 ? 1 : 0;
      ++tail;
    }
    r.storeEnd = 0;
    for (const evolab::SkeletonNode& n : o->nodes) {
      r.storeEnd += static_cast<std::int64_t>(n.store.size());
    }
    r.cellDeaths = 0;
    for (const evolab::SkeletonNode& n : o->nodes) {
      r.cellDeaths += n.alive ? 0 : 1;
    }
    r.cellDeaths += 4 - static_cast<int>(o->nodes.size());
  }
  if (tail > 0) {
    r.hubPlateau = hubSum / tail;
    r.pMean = pSum / tail;
    r.mMean = mSum / tail;
    r.aMean = aSum / tail;
    r.hungryShare = static_cast<double>(hungry) / tail;
  }
  return r;
}

void printCleanRoom(const char* label, const CleanRoomResult& r) {
  std::cout << "[push cleanroom " << label << "] ticks=" << r.ticks << " death="
            << (r.deathTick ? std::to_string(*r.deathTick) : std::string("none"))
            << " hubPlateau=" << r.hubPlateau << " hubMax=" << r.hubMax << " hubEnd=" << r.hubEnd
            << " P=" << r.pMean << " M=" << r.mMean << " A=" << r.aMean
            << " hungryShare=" << r.hungryShare << " store=" << r.storeStart << "->" << r.storeEnd
            << " net/tick="
            << (r.ticks > 0 ? static_cast<double>(r.storeEnd - r.storeStart) / r.ticks : 0.0)
            << " cellDeaths=" << r.cellDeaths << " ledgerBad=" << r.ledgerBad
            << " auditDrift=" << r.auditDriftAbs << " over " << r.auditTicks
            << " ticks sacTicks=" << r.sacTicks
            << " buds=" << r.budsStarted << '\n';
}

}  // namespace

TEST_CASE("push 14: clean room with the gen-0 seeds, fed every tick and fed half the time",
          "[push][cleanroom][part][.measure]") {
  constexpr int kTicks = 20000;
  const CleanRoomResult fed = runCleanRoom(evolab::harness::FoodSchedule{}, kTicks);
  printCleanRoom("fed every tick", fed);
  evolab::harness::FoodSchedule half;
  half.onTicks = 300;
  half.offTicks = 300;
  const CleanRoomResult pulsed = runCleanRoom(half, kTicks);
  printCleanRoom("fed half the time (300 on / 300 off)", pulsed);
  // Physics only: ledgers and the world ledger balance; gen-0 does not fruit.
  for (const CleanRoomResult* r : {&fed, &pulsed}) {
    CHECK(r->auditTicks == kTicks);  // the world ledger is checked on every tick of the run
    CHECK(r->ledgerBad == 0);
    CHECK(r->auditDriftAbs == 0);
    CHECK(r->sacTicks == 0);
    CHECK(r->budsStarted == 0);
  }
}

// --- 15. Drives (valves) copy exactly, with rare mutation ---------------------------------------
//
// Paul, 2026-11-27: a closed socket is part of the inherited geometry. A valve copies exactly
// unless a mutation event fires (probability = the copy's jitter rate, kEntropyRate by default,
// per valve per copy). Since D116 (2026-11-29) a valve is a 6-bit register, a level 0..63, and the
// event moves it one level up or down with equal chance, reflecting at 0 and 63 (0 -> 1,
// 63 -> 62): the signal-level jitter (until D116: a uniform step in [-rate, rate) on [0, 1],
// reflected off 0 and 1). One draw per valve either way, so the other genes' draws do not move.

namespace {

// Every valve of every template in the genome set to `value` (a level, D116).
evolab::Genome withDrives(evolab::Genome g, std::uint8_t value) {
  for (evolab::LocusGenes& l : g.loci) {
    for (RegisterTemplate& t : l.energyRegister.templates) {
      t.drive.fill(value);
    }
  }
  return g;
}

template <typename F>
void forEachDrivePair(const evolab::Genome& copy, const evolab::Genome& source, F&& f) {
  REQUIRE(copy.loci.size() == source.loci.size());
  for (std::size_t k = 0; k < copy.loci.size(); ++k) {
    const auto& q = copy.loci[k].energyRegister.templates;
    const auto& p = source.loci[k].energyRegister.templates;
    REQUIRE(q.size() == p.size());
    for (std::size_t t = 0; t < q.size(); ++t) {
      for (std::size_t s = 0; s < q[t].drive.size(); ++s) {
        f(q[t].drive[s], p[t].drive[s]);
      }
    }
  }
}

// The genome with every drive removed from view (for comparing the other genes).
evolab::Genome drivesBlanked(evolab::Genome g) {
  g = withDrives(std::move(g), 0);
  g.fruiting.placenta.cell.energyRegister.templates.clear();
  return g;
}

bool sameExceptDrives(const evolab::Genome& a, const evolab::Genome& b) {
  const evolab::Genome x = drivesBlanked(a);
  const evolab::Genome y = drivesBlanked(b);
  if (x.loci.size() != y.loci.size() || x.axons.size() != y.axons.size()) {
    return false;
  }
  for (std::size_t k = 0; k < x.loci.size(); ++k) {
    const evolab::LocusGenes& p = x.loci[k];
    const evolab::LocusGenes& q = y.loci[k];
    if (p.locusId != q.locusId || p.activationBias != q.activationBias ||
        p.senseThresholds != q.senseThresholds ||
        p.tasteRadiusFactor != q.tasteRadiusFactor || p.startingStore != q.startingStore ||
        !registersEqual(p.energyRegister, q.energyRegister)) {
      return false;
    }
  }
  for (std::size_t k = 0; k < x.axons.size(); ++k) {
    const evolab::AxonGenes& p = x.axons[k];
    const evolab::AxonGenes& q = y.axons[k];
    if (p.srcLocusId != q.srcLocusId || p.dstLocusId != q.dstLocusId ||
        p.feedWeightGene != q.feedWeightGene || p.ruleA != q.ruleA || p.ruleD != q.ruleD ||
        p.boneRestLength != q.boneRestLength ||
        p.srcSocket != q.srcSocket || p.dstSocket != q.dstSocket) {  // D185: no angle gene
      return false;
    }
  }
  const evolab::OrganismGenes& p = x.organism;
  const evolab::OrganismGenes& q = y.organism;
  return p.hubStoreCapFactor == q.hubStoreCapFactor && p.forgetTicks == q.forgetTicks &&
         p.tumbleChiralityBias == q.tumbleChiralityBias &&
         x.fruiting.cord.restLength == y.fruiting.cord.restLength &&
         x.fruiting.cord.exitSocket == y.fruiting.cord.exitSocket &&
         x.fruiting.placenta.storeCapacity == y.fruiting.placenta.storeCapacity &&
         x.fruiting.placenta.feedAxon.feedWeightGene == y.fruiting.placenta.feedAxon.feedWeightGene &&
         x.fruiting.buildOrder == y.fruiting.buildOrder;
}

}  // namespace

TEST_CASE("push 15: valves copy exactly unless a rare mutation event fires; then they move one "
          "level, reflecting at 0 and 63",
          "[push][genome][part][gate1]") {
  Room room;
  const evolab::Genome gen0 = evolab::extractGenome(*room.camper());
  const float r = evolab::kEntropyRate;
  REQUIRE(evolab::chaosJitterRate(evolab::kEntropyRate) ==
          r);  // the copy's default jitter rate is the entropy dial
  const evolab::GenomeCopyRates jitterOnly{r, 0.0f};
  std::size_t drivesPerCopy = 0;
  for (const evolab::LocusGenes& l : gen0.loci) {
    drivesPerCopy += l.energyRegister.templates.size() * evolab::kRegisterSocketCount;
  }
  REQUIRE(drivesPerCopy == 40);  // M, P, A one template each, C two: 5 x 8

  SECTION("entropy off: every valve (0, 63 and between) is an exact copy") {
    evolab::Genome g = gen0;
    int v = 0;
    for (evolab::LocusGenes& l : g.loci) {
      for (RegisterTemplate& t : l.energyRegister.templates) {
        for (std::uint8_t& d : t.drive) {
          d = v % 3 == 0 ? 0 : (v % 3 == 1 ? evolab::kSignalLevelMax : evolab::valveLevel(0.37f));
          ++v;
        }
      }
    }
    for (int i = 0; i < 50; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 11);
      const evolab::Genome c = evolab::copyGenomeWithEntropy(g, rng, evolab::GenomeCopyRates{0.0f, 0.0f});
      int differ = 0;
      forEachDrivePair(c, g, [&](int q, int p) { differ += q != p ? 1 : 0; });
      CHECK(differ == 0);
    }
  }

  SECTION("entropy on: about the rate of valves change per copy; a closed valve stays closed") {
    constexpr int kCopies = 4000;
    const evolab::Genome mid = withDrives(gen0, evolab::valveLevel(0.5f));  // level 32
    const evolab::Genome zero = withDrives(gen0, 0);
    long changed = 0;
    long up = 0;
    long badStep = 0;
    long zeroStayed = 0;
    long zeroMoved = 0;
    long zeroBad = 0;
    int zeroMax = 0;
    for (int i = 0; i < kCopies; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 9001);
      const evolab::Genome c = evolab::copyGenomeWithEntropy(mid, rng, jitterOnly);
      forEachDrivePair(c, mid, [&](int q, int p) {
        if (q != p) {
          ++changed;
          up += q > p ? 1 : 0;
          badStep += std::abs(q - p) == 1 ? 0 : 1;  // exactly one level (D116)
        }
      });
      evolab::Rng zr(static_cast<std::uint64_t>(i) + 19001);
      const evolab::Genome z = evolab::copyGenomeWithEntropy(zero, zr, jitterOnly);
      forEachDrivePair(z, zero, [&](int q, int) {
        if (q == 0) {
          ++zeroStayed;
          return;
        }
        ++zeroMoved;
        zeroMax = std::max(zeroMax, q);
        zeroBad += q == 1 ? 0 : 1;  // reflected at 0: a closed valve opens to level 1
      });
    }
    const double n = static_cast<double>(kCopies) * static_cast<double>(drivesPerCopy);  // 160,000
    const double changedFrac = static_cast<double>(changed) / n;
    const double zeroStayFrac = static_cast<double>(zeroStayed) / n;
    std::cout << "[push 15] copies=" << kCopies << " drives=" << n
              << " changedFraction=" << changedFrac << " zeroStayedFraction=" << zeroStayFrac
              << " zeroMoved=" << zeroMoved << " zeroMax=" << zeroMax << " up=" << up << "\n";
    // Binomial sd of the fraction: sqrt(0.03 x 0.97 / 160,000) = 0.00043; bounds about 5 sd.
    CHECK(changedFrac == Catch::Approx(r).margin(0.0025));
    CHECK(zeroStayFrac == Catch::Approx(1.0 - r).margin(0.0025));
    // A fair coin for the direction: sd sqrt(changed / 4), about 35 at 4,800 events; 5 sd.
    CHECK(std::abs(2.0 * static_cast<double>(up) - static_cast<double>(changed)) <=
          5.0 * std::sqrt(static_cast<double>(changed)));
    CHECK(badStep == 0);
    CHECK(zeroBad == 0);
    CHECK(zeroMoved + zeroStayed == static_cast<long>(n));
  }

  SECTION("near 63: valves reflect down from 63, never exceed it, and move at the rate there") {
    // Was "near 1" on drives in [0, 1] (start 1 and 0.99, a clamp would pile moved drives on 1).
    // On levels (D116) the bound's rule is the reflection itself: from 63 every event goes to 62
    // (so the event rate at the bound is the rate, not half of it), and from 62 it goes to 61 or 63
    // with equal odds.
    constexpr int kCopies = 4000;
    const int top = evolab::kSignalLevelMax;
    for (const int start : {top, top - 1}) {
      const evolab::Genome g = withDrives(gen0, static_cast<std::uint8_t>(start));
      long moved = 0;
      long above = 0;
      long atTop = 0;
      long outside = 0;
      for (int i = 0; i < kCopies; ++i) {
        evolab::Rng rng(static_cast<std::uint64_t>(i) + 31001);
        const evolab::Genome c = evolab::copyGenomeWithEntropy(g, rng, jitterOnly);
        forEachDrivePair(c, g, [&](int q, int p) {
          above += q > top ? 1 : 0;
          if (q == p) {
            return;
          }
          ++moved;
          atTop += q == top ? 1 : 0;
          outside += std::abs(q - start) == 1 && q <= top ? 0 : 1;
        });
      }
      std::cout << "[push 15] start=" << start << " moved=" << moved << " atTop=" << atTop << "\n";
      CHECK(above == 0);
      CHECK(outside == 0);
      // About 0.03 x 160,000 = 4,800 at either start (sd 68; 5 sd).
      CHECK(std::abs(static_cast<double>(moved) - r * 160000.0) <= 5.0 * std::sqrt(r * 160000.0));
      if (start == top) {
        CHECK(atTop == 0);  // every event from 63 reflects to 62
      } else {
        CHECK(std::abs(2.0 * static_cast<double>(atTop) - static_cast<double>(moved)) <=
              5.0 * std::sqrt(static_cast<double>(moved)));
      }
    }
  }

  SECTION("no upward drift: a mid-range valve's mean stays put over many generations") {
    constexpr int kLineages = 500;
    constexpr int kGenerations = 600;
    const std::uint8_t start = evolab::valveLevel(0.5f);  // level 32
    double sum = 0.0;
    long count = 0;
    long outside = 0;
    for (int lineage = 0; lineage < kLineages; ++lineage) {
      evolab::Genome g = withDrives(gen0, start);
      evolab::Rng rng(static_cast<std::uint64_t>(lineage) + 41001);
      for (int gen = 0; gen < kGenerations; ++gen) {
        g = evolab::copyGenomeWithEntropy(g, rng, jitterOnly);
      }
      forEachDrivePair(g, gen0, [&](int q, int) {
        sum += q;
        ++count;
        outside += q >= 0 && q <= evolab::kSignalLevelMax ? 0 : 1;
      });
    }
    const double mean = sum / static_cast<double>(count);
    std::cout << "[push 15] lineages=" << kLineages << " generations=" << kGenerations
              << " valves=" << count << " meanLevel=" << mean << " (start " << int{start}
              << ")\n";
    // Per valve: variance r (one level, with probability r) per generation, so sd
    // sqrt(600 x 0.03) = 4.2 levels after 600 (the bounds 0 and 63 are 7 sd away); the mean of
    // 20,000 independent valves has sd 0.03 levels. Bound 5 sd (was 0.0025 in drive units, 0.16
    // levels).
    CHECK(outside == 0);
    CHECK(mean == Catch::Approx(static_cast<double>(start)).margin(0.15));
  }

  SECTION("draw order: the other genes copy the same whatever the valves are") {
    const evolab::Genome a = withDrives(gen0, 0);
    const evolab::Genome b = withDrives(gen0, evolab::valveLevel(0.5f));
    for (int i = 0; i < 200; ++i) {
      const evolab::GenomeCopyRates rates =
          evolab::worldCopyRates(evolab::kEntropyRate);  // the world's, structural errors included
      evolab::Rng ra(static_cast<std::uint64_t>(i) + 51001);
      evolab::Rng rb(static_cast<std::uint64_t>(i) + 51001);
      const evolab::Genome ca = evolab::copyGenomeWithEntropy(a, ra, rates);
      const evolab::Genome cb = evolab::copyGenomeWithEntropy(b, rb, rates);
      REQUIRE(sameExceptDrives(ca, cb));
      CHECK(ra() == rb());  // both streams made the same number of draws
    }
  }

  SECTION("gen-0 bud copies: a positive empty-socket drive only by a rare event") {
    constexpr int kCopies = 2000;
    long withPositive = 0;
    long emptyDrives = 0;
    // The spawned gen-0 body's own empty-socket drives at 0: since its spawn jitter is the copy's
    // (D116, fx 2026-11-30), a few already sit at level 1 and are not counted (was: every one 0).
    const evolab::Organism source = evolab::buildBodyFromGenome(gen0);
    for (int i = 0; i < kCopies; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 1000);
      const evolab::Genome c = evolab::copyGenomeWithEntropy(gen0, rng, jitterOnly);
      const evolab::Organism b = evolab::buildBodyFromGenome(c);
      REQUIRE(b.nodes.size() == source.nodes.size());
      bool any = false;
      for (std::size_t k = 0; k < b.nodes.size(); ++k) {
        const evolab::SkeletonNode& n = b.nodes[k];
        const evolab::SkeletonNode& was = source.nodes[k];
        REQUIRE(n.energyRegister.templates.size() == was.energyRegister.templates.size());
        for (std::uint8_t s = 0; s < evolab::kWorldHubSocketCount; ++s) {
          // The gen-0 emission sockets are driven at their seed (D74, D107): not an empty-socket
          // drive of 0.
          if (!evolab::socketEmpty(b, n.id, s) ||
              evolab::testsupport::gen0EmissionSeedDrive(n.id, s) > 0.0f) {
            continue;
          }
          for (std::size_t t = 0; t < n.energyRegister.templates.size(); ++t) {
            if (was.energyRegister.templates[t].drive[s] != 0) {
              continue;
            }
            ++emptyDrives;
            any = any || n.energyRegister.templates[t].drive[s] > 0.0f;
          }
        }
      }
      withPositive += any ? 1 : 0;
    }
    // Every counted empty-socket drive is 0, so a copy has none positive with probability
    // (1 - r)^z for its z empty-socket drives (the old jitter: every copy had some).
    const double z = static_cast<double>(emptyDrives) / kCopies;
    const double expected = 1.0 - std::pow(1.0 - r, z);
    const double frac = static_cast<double>(withPositive) / kCopies;
    std::cout << "[push 15] gen-0 bud copies=" << kCopies << " emptySocketDrivesPerCopy=" << z
              << " withPositiveEmptySocketDrive=" << withPositive << " (" << frac
              << ", expected " << expected << ")\n";
    // Binomial sd of the fraction about 0.011 here; bound about 4 sd.
    CHECK(frac == Catch::Approx(expected).margin(0.045));
    CHECK(withPositive < kCopies);
  }
}

// --- 16. Power-up (D120, 2026-11-29, Paul) ----------------------------------------------------
//
// A cell built by a placenta switches on from dark (level 0) and closed (every valve 0): its first
// level and first valves are a change it pays for once, per bit flipped (D62, D116). A gen-0 body
// is spawned, not built: it starts as if born, already switched on (stem::switchOnAtSpawn), so
// its first tick pays only for what differs from the state it was spawned in.

namespace {

int levelBits(std::uint8_t level) { return std::popcount(static_cast<unsigned>(level)); }

int valveBitsOf(const evolab::SkeletonNode& n, int winner) {
  if (winner < 0) {
    return 0;
  }
  int bits = 0;
  for (std::uint8_t v : n.energyRegister.templates.at(static_cast<std::size_t>(winner)).drive) {
    bits += levelBits(v);
  }
  return bits;
}

}  // namespace

TEST_CASE("push 16: power-up: a gen-0 cell starts switched on and pays nothing for it; a "
          "placenta-built cell pays its power-up once",
          "[push][signal][cost][part][gate1]") {
  Room room;
  SECTION("gen-0: spawned switched on; its first tick pays only for what changed") {
    const evolab::Organism spawned = *room.camper();
    evolab::Organism o = spawned;
    int wouldHavePaid = 0;
    for (const evolab::SkeletonNode& n : o.nodes) {
      if (!n.alive) {
        continue;
      }
      INFO("cell " << n.id);
      // The spawn state is the cell's seeded first state: the level it secretes, and a winner
      // (the template that wins with every cell lit so, switchOnAtSpawn).
      CHECK(n.lastEmitted.onBits() == evolab::stem::stemStateByte(o, n));
      CHECK(n.lastTemplate >= 0);
      wouldHavePaid += levelBits(n.lastEmitted.onBits()) + valveBitsOf(n, n.lastTemplate);
    }
    evolab::Rng rng(1);
    evolab::stem::emitSignals(o, 1, evolab::kEntropyRate, rng);
    evolab::stem::push(o, 1, evolab::kEntropyRate, rng);
    int sameLevel = 0;
    int sameWinner = 0;
    double paid = 0.0;
    for (const evolab::SkeletonNode& n : o.nodes) {
      if (!n.alive) {
        continue;
      }
      const evolab::SkeletonNode& s = *spawned.findNode(n.id);
      INFO("cell " << n.id << " level " << int{s.lastEmitted.onBits()} << " -> " << int{n.lastEmitted.onBits()}
                   << " winner " << s.lastTemplate << " -> " << n.lastTemplate);
      if (n.lastEmitted.onBits() == s.lastEmitted.onBits()) {
        ++sameLevel;
        CHECK(n.levelBitsFlipped == 0);
      } else {
        CHECK(n.levelBitsFlipped == levelBits(n.lastEmitted.onBits() ^ s.lastEmitted.onBits()));
      }
      if (n.lastTemplate == s.lastTemplate) {
        ++sameWinner;
        CHECK(n.valveBitsFlipped == 0);
      }
      if (n.lastEmitted.onBits() == s.lastEmitted.onBits() && n.lastTemplate == s.lastTemplate) {
        CHECK(evolab::stem::changeCostThisTick(n, evolab::kEntropyRate) == 0.0f);
      }
      paid += evolab::stem::changeCostThisTick(n, evolab::kEntropyRate);
    }
    std::cout << "[push 16] gen-0 first tick: " << sameLevel << " cells at their spawn level, "
              << sameWinner << " at their spawn winner; price of change " << paid
              << " (from dark and closed it would be " << wouldHavePaid * evolab::kEntropyRate
              << ")\n";
    CHECK(sameLevel >= 1);
    CHECK(sameWinner >= 1);
    CHECK(wouldHavePaid > 0);
  }

  SECTION("placenta-built: switches on from dark and closed, paying once") {
    evolab::Organism mother = *room.camper();
    evolab::ParthenogenesisPassOptions options;
    options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
    evolab::Rng buildRng(3);
    REQUIRE(evolab::initiateBud(mother, mother.computerNodeId, kCell, 1, evolab::kEntropyRate,
                                buildRng, options));
    evolab::SkeletonNode* placenta = mother.findNode(mother.buds.front().placentaNodeId);
    placenta->store.assign(evolab::kParthenogenesisChildEndowmentBytes +
        evolab::testsupport::provisionForBuild(mother),
        evolab::kNeuronConfidenceNeutral);
    placenta->ledgerBirthIn += placenta->store.size();
    std::vector<std::uint32_t> before;
    for (const evolab::SkeletonNode& n : mother.nodes) {
      before.push_back(n.id);
    }
    REQUIRE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, buildRng));
    std::uint32_t built = 0;
    for (const evolab::SkeletonNode& n : mother.nodes) {
      if (n.alive && std::find(before.begin(), before.end(), n.id) == before.end()) {
        built = n.id;
      }
    }
    REQUIRE(built != 0);
    CHECK(mother.findNode(built)->lastEmitted.onBits() == 0);  // dark
    CHECK(mother.findNode(built)->lastTemplate == -1);    // every valve closed
    evolab::Rng rng(1);
    evolab::stem::emitSignals(mother, 1, evolab::kEntropyRate, rng);
    evolab::stem::push(mother, 1, evolab::kEntropyRate, rng);
    const evolab::SkeletonNode first = *mother.findNode(built);
    const int powerUp = levelBits(first.lastEmitted.onBits()) + valveBitsOf(first, first.lastTemplate);
    std::cout << "[push 16] placenta-built cell " << built << ": level "
              << int{first.lastEmitted.onBits()} << ", winner " << first.lastTemplate
              << ", power-up " << powerUp << " bits (" << powerUp * evolab::kEntropyRate << ")\n";
    CHECK(first.levelBitsFlipped == levelBits(first.lastEmitted.onBits()));
    CHECK(first.valveBitsFlipped == valveBitsOf(first, first.lastTemplate));
    CHECK(powerUp > 0);
    // The next tick changes from that state, not from dark and closed again.
    evolab::stem::emitSignals(mother, 2, evolab::kEntropyRate, rng);
    evolab::stem::push(mother, 2, evolab::kEntropyRate, rng);
    const evolab::SkeletonNode& second = *mother.findNode(built);
    CHECK(second.levelBitsFlipped == levelBits(second.lastEmitted.onBits() ^ first.lastEmitted.onBits()));
    CHECK(second.valveBitsFlipped ==
          evolab::stem::valveBitsFlipped(second.energyRegister, first.lastTemplate,
                                         second.lastTemplate, evolab::socketCount(second)));
  }
}
