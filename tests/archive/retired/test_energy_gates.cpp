// Signal register and energy gates v1 (2026-11-25).
//
// Every cell (type-blind) holds one gate slot per neighbour cell, keyed by the neighbour's id. A
// slot reads the state byte that neighbour last delivered on its own axon to the cell and narrows
// the cell's passive outbound flow to that neighbour:
//   match = exp(-((S - T) / sigma)^2),  gate = sigmoid(sign * match + bias)
// A cell's template stack offers one slot per neighbour per template; the best-matching template
// (smallest |S - T| / sigma) sets the gate. Each slot of each template costs the world entropy
// rate per tick. Gen-0 seeds are only starting values; the register is inherited, jittered and
// structurally mutable like every other gene.
//
// [gates]: unit gates (gate shape, best match, mirror pair, convey, cost, inheritance).
// [.gates_experiment]: the experiment (hidden; run explicitly): clean-room plumbing fed every tick, and
// famine, with the measured values printed (not gated: the seeds are not tuned to an outcome).

#include "harness/FeedbagHarness.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using evolab::EnergyRegister;
using evolab::GateSlot;
using evolab::GateTemplate;
using evolab::NeuronType;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;

int envInt(const char* name, int fallback) {
  const char* value = std::getenv(name);
  return value != nullptr ? std::atoi(value) : fallback;
}

float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }

GateSlot slot(float t, float sigma, float s, float b, std::uint32_t id = 0) {
  GateSlot g;
  g.neighbourId = id;
  g.preferred = t;
  g.width = sigma;
  g.sign = s;
  g.bias = b;
  return g;
}

GateTemplate templ(const GateSlot& defaults) {
  GateTemplate t;
  t.defaults = defaults;
  return t;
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

bool seedOpenWaterCamper(evolab::CellPopulation& population, const evolab::BarrenWorld& world) {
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
  population.clear();
  return population.seedCamperAt(world, kCell, kHeight, bestX, bestZ, 42);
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

struct Room {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
  std::uint32_t camperId = 0;

  Room()
      : world(config.seed, config.resolution, evolab::Tide(stillWater())),
        energon(42, noSunfall()) {
    REQUIRE(seedOpenWaterCamper(population, world));
    camperId = population.organisms().front().id;
    population.findById(camperId)->disableTideAdvection = true;
  }
  evolab::Organism& camper() { return *population.findById(camperId); }
};

const char* cellName(std::uint32_t id) {
  switch (id) {
    case evolab::kCampPerceptorId:
      return "P";
    case evolab::kCampMouthId:
      return "M";
    case evolab::kCampComputerId:
      return "C";
    case evolab::kCampActuatorId:
      return "A";
    default:
      return "?";
  }
}

double fillOf(const evolab::Organism& o, std::uint32_t id) {
  const evolab::SkeletonNode* n = o.findNode(id);
  if (n == nullptr || !n->alive) {
    return 0.0;
  }
  const auto cap = evolab::capacity::storeCapacity(o, *n);
  return cap > 0 ? static_cast<double>(n->store.size()) / static_cast<double>(cap) : 0.0;
}

bool slotsEqual(const GateSlot& a, const GateSlot& b) {
  return a.neighbourId == b.neighbourId && a.preferred == b.preferred && a.width == b.width &&
         a.sign == b.sign && a.bias == b.bias;
}

bool registersEqual(const EnergyRegister& a, const EnergyRegister& b) {
  if (a.templates.size() != b.templates.size()) {
    return false;
  }
  for (std::size_t t = 0; t < a.templates.size(); ++t) {
    const GateTemplate& x = a.templates[t];
    const GateTemplate& y = b.templates[t];
    if (!slotsEqual(x.defaults, y.defaults) || x.slots.size() != y.slots.size()) {
      return false;
    }
    for (const GateSlot& s : x.slots) {
      const auto it = std::find_if(y.slots.begin(), y.slots.end(), [&](const GateSlot& o) {
        return o.neighbourId == s.neighbourId;
      });
      if (it == y.slots.end() || !slotsEqual(s, *it)) {
        return false;
      }
    }
  }
  return true;
}

void requireLocusGenesEqual(const evolab::Genome& a, const evolab::Genome& b) {
  REQUIRE(a.loci.size() == b.loci.size());
  for (const evolab::LocusGenes& la : a.loci) {
    const evolab::LocusGenes* lb = evolab::genomeLocusGenes(b, la.locusId);
    REQUIRE(lb != nullptr);
    CHECK(la.stemStateFuelWeight == lb->stemStateFuelWeight);
    CHECK(la.tasteRadiusFactor == lb->tasteRadiusFactor);
    CHECK(registersEqual(la.energyRegister, lb->energyRegister));
  }
}

}  // namespace

// --- 1. Unit: the gate ------------------------------------------------------------------------

TEST_CASE("gates 1a: one slot's gate is graded across the received byte range", "[gates]") {
  const GateSlot g = slot(128.0f, 64.0f, 1.0f, 0.0f);
  std::vector<float> gates;
  for (std::uint8_t byte = 0; byte <= evolab::kNeuronConfidenceMax; ++byte) {
    const float s = evolab::stem::gateInputOnTemplateScale(byte);
    const float gate = evolab::stem::gateSlotValue(g, s);
    const float match = std::exp(-std::pow((s - 128.0f) / 64.0f, 2.0f));
    CHECK(gate == Catch::Approx(sigmoid(match)).margin(1e-6));
    CHECK(gate > 0.0f);
    CHECK(gate < 1.0f);
    gates.push_back(gate);
  }
  // Byte 0 and byte 7 sit at the ends of the template scale.
  CHECK(evolab::stem::gateInputOnTemplateScale(0) == 0.0f);
  CHECK(evolab::stem::gateInputOnTemplateScale(evolab::kNeuronConfidenceMax) ==
        evolab::kGateByteScale);
  // Rises to the preferred byte (128 lies between bytes 3 and 4), then falls: graded, not a step.
  for (int i = 0; i < 3; ++i) {
    CHECK(gates[i] < gates[i + 1]);
  }
  for (int i = 4; i < 7; ++i) {
    CHECK(gates[i] > gates[i + 1]);
  }
  std::vector<float> distinct = gates;
  std::sort(distinct.begin(), distinct.end());
  distinct.erase(std::unique(distinct.begin(), distinct.end()), distinct.end());
  CHECK(distinct.size() >= 4);
  // An absent input is match 0: the gate sits at its bias-only value.
  CHECK(evolab::stem::gateSlotValue(g, std::nullopt) == Catch::Approx(0.5f));
  CHECK(evolab::stem::gateSlotValue(slot(128.0f, 64.0f, 1.0f, 2.0f), std::nullopt) ==
        Catch::Approx(sigmoid(2.0f)));
  // Inhibit closes on a match.
  const GateSlot inhibit = slot(128.0f, 64.0f, -1.0f, 0.0f);
  CHECK(evolab::stem::gateSlotValue(inhibit, 128.0f) == Catch::Approx(sigmoid(-1.0f)));
}

TEST_CASE("gates 1b: best match across a two-template stack picks the nearer template",
          "[gates]") {
  EnergyRegister reg;
  // Different widths so the choice is by |S - T| / sigma, not by |S - T|.
  reg.templates.push_back(templ(slot(32.0f, 32.0f, 1.0f, 0.0f)));
  reg.templates.push_back(templ(slot(224.0f, 128.0f, -1.0f, 0.5f)));
  const std::uint32_t nb = 7;
  for (std::uint8_t byte = 0; byte <= evolab::kNeuronConfidenceMax; ++byte) {
    const float s = evolab::stem::gateInputOnTemplateScale(byte);
    const float d0 = std::abs(s - 32.0f) / 32.0f;
    const float d1 = std::abs(s - 224.0f) / 128.0f;
    const GateSlot& expect = d0 <= d1 ? reg.templates[0].defaults : reg.templates[1].defaults;
    INFO("byte " << int(byte) << " d0=" << d0 << " d1=" << d1);
    CHECK(evolab::stem::registerGate(reg, nb, byte) ==
          Catch::Approx(evolab::stem::gateSlotValue(expect, s)));
  }
  // Byte 0 is nearer template 0 (d0 = 1.0, d1 = 1.75); byte 2 (72.9) already nearer template 1
  // by width (d0 = 1.28, d1 = 1.18).
  CHECK(evolab::stem::registerGate(reg, nb, 0) ==
        Catch::Approx(evolab::stem::gateSlotValue(reg.templates[0].defaults, 0.0f)));
  CHECK(evolab::stem::registerGate(reg, nb, 2) ==
        Catch::Approx(evolab::stem::gateSlotValue(reg.templates[1].defaults,
                                                  evolab::stem::gateInputOnTemplateScale(2))));
  // A slot for this neighbour overrides the template's defaults (slots key on neighbour id).
  reg.templates[0].slots.push_back(slot(0.0f, 32.0f, 1.0f, -3.0f, nb));
  CHECK(evolab::stem::registerGate(reg, nb, 0) == Catch::Approx(sigmoid(1.0f - 3.0f)));
  CHECK(evolab::stem::registerGate(reg, nb + 1, 0) ==
        Catch::Approx(evolab::stem::gateSlotValue(reg.templates[0].defaults, 0.0f)));
  // No input: first template, bias only.
  CHECK(evolab::stem::registerGate(reg, nb, std::nullopt) == Catch::Approx(sigmoid(-3.0f)));
  // An empty register does not gate.
  CHECK(evolab::stem::registerGate(EnergyRegister{}, nb, 3) == 1.0f);
}

TEST_CASE("gates 1c: the computer's seeded mirror pair opens for hungry, closes for full",
          "[gates]") {
  Room room;
  const evolab::SkeletonNode* hub = room.camper().findNode(room.camper().computerNodeId);
  REQUIRE(hub != nullptr);
  const EnergyRegister& reg = hub->energyRegister;
  REQUIRE(reg.templates.size() == 2);
  // Seeds within the gen-0 jitter.
  CHECK(reg.templates[0].defaults.preferred == Catch::Approx(32.0f).margin(0.03f * 255.0f + 1e-3));
  CHECK(reg.templates[1].defaults.preferred == Catch::Approx(224.0f).margin(0.03f * 255.0f + 1e-3));
  CHECK(reg.templates[0].defaults.sign > 0.9f);
  CHECK(reg.templates[1].defaults.sign < -0.9f);

  std::vector<float> g;
  for (std::uint8_t byte = 0; byte <= evolab::kNeuronConfidenceMax; ++byte) {
    g.push_back(evolab::stem::registerGate(reg, evolab::kCampMouthId, byte));
  }
  std::cout << "[gates 1c] computer gate by received byte 0..7:";
  for (float v : g) {
    std::cout << ' ' << v;
  }
  std::cout << '\n';
  // Hungry neighbour (low byte): open side; full neighbour (high byte): closed side.
  CHECK(g[0] > 0.6f);
  CHECK(g[1] > 0.6f);
  CHECK(g[6] < 0.4f);
  CHECK(g[7] < 0.4f);
  // In between: graded, falling from hungry to full.
  CHECK(g[1] > g[2]);
  CHECK(g[2] > g[3]);
  CHECK(g[3] > g[4]);
  CHECK(g[4] > g[5]);
  CHECK(g[5] > g[6]);
  CHECK(g[3] > 0.4f);
  CHECK(g[4] < 0.6f);
}

// --- 1. Unit: the gate in convey ----------------------------------------------------------------

namespace {

// A camper with one gradient (C half full, peripherals a quarter full, so they could send if a
// gate pushed) and a byte delivered on every axon, ready for one convey.
void prepareGradient(evolab::Organism& o) {
  for (evolab::SkeletonNode& n : o.nodes) {
    const std::size_t cap = evolab::capacity::storeCapacity(o, n);
    const std::size_t target = n.id == o.computerNodeId ? cap / 2 : cap / 4;
    n.store.assign(target, evolab::kNeuronConfidenceNeutral);
    n.ledgerBirthIn = target;
    n.ledgerIngested = n.ledgerAxonIn = n.ledgerAxonOut = n.ledgerSpent = 0;
    n.ledgerReleased = n.ledgerBirthOut = n.ledgerGraftIn = n.ledgerGraftOut = 0;
    n.ledgerDiscarded = 0;
  }
  for (evolab::NeuralAxon& a : o.neuralAxons) {
    a.lastReceived.valid = true;
    a.lastReceived.byte = 0;  // every neighbour reads as empty (hungry)
    a.lastReceived.tick = 1;
  }
}

std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> carriedByEdge(
    const evolab::Organism& o) {
  std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> out;
  for (const evolab::NeuralAxon& a : o.neuralAxons) {
    out[{a.srcNodeId, a.dstNodeId}] = a.lastCarriedBytes;
  }
  return out;
}

void setAllHubSlots(evolab::Organism& o, float bias) {
  evolab::SkeletonNode* hub = o.findNode(o.computerNodeId);
  hub->energyRegister.templates.clear();
  hub->energyRegister.templates.push_back(templ(slot(128.0f, 64.0f, 0.0f, bias)));
}

}  // namespace

TEST_CASE("gates 1d: a gate only narrows the passive flow, order-independently", "[gates]") {
  Room room;
  const evolab::Organism seeded = room.camper();
  const std::uint32_t C = evolab::kCampComputerId;

  auto run = [&](float hubBias, bool reverseAxons) {
    evolab::Organism o = seeded;
    prepareGradient(o);
    setAllHubSlots(o, hubBias);
    if (reverseAxons) {
      std::reverse(o.neuralAxons.begin(), o.neuralAxons.end());
    }
    evolab::Rng rng(5);
    evolab::stem::convey(o, rng);
    CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
    return std::make_pair(carriedByEdge(o), o);
  };

  const auto [open, openBody] = run(20.0f, false);    // gate ~1
  const auto [half, halfBody] = run(0.0f, false);     // sign 0: gate 0.5
  const auto [shut, shutBody] = run(-20.0f, false);   // gate ~0
  const auto [halfRev, halfRevBody] = run(0.0f, true);
  for (std::uint32_t nb : {evolab::kCampPerceptorId, evolab::kCampMouthId, evolab::kCampActuatorId}) {
    const auto out = std::make_pair(C, nb);
    const auto in = std::make_pair(nb, C);
    INFO("C>" << cellName(nb) << " open=" << open.at(out) << " half=" << half.at(out)
              << " shut=" << shut.at(out));
    CHECK(open.at(out) > 0u);
    CHECK(half.at(out) <= open.at(out));
    CHECK(half.at(out) > 0u);
    CHECK(shut.at(out) == 0u);
    // Against the gradient nothing moves, open or shut: a gate never pushes (the peripheral
    // holds energy and its own gate towards C is open).
    CHECK(seeded.findNode(nb)->energyRegister.templates.size() >= 1);
    CHECK(openBody.findNode(nb)->store.size() > 0u);
    CHECK(open.at(in) == 0u);
    CHECK(shut.at(in) == 0u);
    // Order independence: the same flows with the axon list reversed.
    CHECK(halfRev.at(out) == half.at(out));
    // The gate is recorded on the axon.
    const evolab::NeuralAxon* a = halfBody.findNeuralAxon(C, nb);
    REQUIRE(a != nullptr);
    CHECK(a->lastGate == Catch::Approx(0.5f));
  }
}

TEST_CASE("gates 1e: slots follow neighbour ids, skip cords, drop dead cells", "[gates]") {
  Room room;
  evolab::Organism o = room.camper();
  evolab::stem::syncEnergyRegisters(o);
  evolab::SkeletonNode* hub = o.findNode(o.computerNodeId);
  REQUIRE(hub->energyRegister.templates.size() == 2);
  for (const GateTemplate& t : hub->energyRegister.templates) {
    REQUIRE(t.slots.size() == 3);  // P, M, A
    for (const GateSlot& s : t.slots) {
      CHECK(slotsEqual(GateSlot{s.neighbourId, t.defaults.preferred, t.defaults.width,
                                t.defaults.sign, t.defaults.bias},
                       s));
    }
  }
  // A placenta on a cord: no slot for it (cords are not gated).
  evolab::SkeletonNode placenta;
  placenta.id = 50;
  placenta.alive = true;
  o.nodes.push_back(placenta);
  evolab::NeuralAxon cord;
  cord.srcNodeId = o.computerNodeId;
  cord.dstNodeId = 50;
  cord.cord = true;
  o.neuralAxons.push_back(cord);
  hub = o.findNode(o.computerNodeId);
  // A changed slot survives a sync (keyed by id, not position).
  hub->energyRegister.templates[0].slots[1].bias = 1.25f;
  const std::uint32_t changedId = hub->energyRegister.templates[0].slots[1].neighbourId;
  std::reverse(o.neuralAxons.begin(), o.neuralAxons.end());
  evolab::stem::syncEnergyRegisters(o);
  hub = o.findNode(o.computerNodeId);
  for (const GateTemplate& t : hub->energyRegister.templates) {
    CHECK(t.slots.size() == 3);
    for (const GateSlot& s : t.slots) {
      CHECK(s.neighbourId != 50u);
    }
  }
  const auto& slots0 = hub->energyRegister.templates[0].slots;
  const auto it = std::find_if(slots0.begin(), slots0.end(),
                               [&](const GateSlot& s) { return s.neighbourId == changedId; });
  REQUIRE(it != slots0.end());
  CHECK(it->bias == 1.25f);
  // The cord's flow is untouched by convey (its pump moves it).
  evolab::Rng rng(2);
  evolab::stem::convey(o, rng);
  CHECK(o.findNeuralAxon(o.computerNodeId, 50)->lastGate == 1.0f);
  // Duplicate axons from one neighbour: the reading is the mean of the latest deliveries,
  // whatever their order in the list.
  {
    evolab::Organism d = room.camper();
    const std::uint32_t C = d.computerNodeId;
    const std::uint32_t M = evolab::kCampMouthId;
    evolab::NeuralAxon* first = d.findNeuralAxon(M, C);
    REQUIRE(first != nullptr);
    first->lastReceived = {2, true, 9};
    evolab::NeuralAxon twin = *first;
    twin.lastReceived = {6, true, 9};
    d.neuralAxons.push_back(twin);
    const auto forward = evolab::stem::receivedFrom(d, C, M);
    std::reverse(d.neuralAxons.begin(), d.neuralAxons.end());
    const auto backward = evolab::stem::receivedFrom(d, C, M);
    REQUIRE(forward.has_value());
    CHECK(*forward == 4u);
    CHECK(backward == forward);
    // An older delivery does not count against a newer one.
    for (evolab::NeuralAxon& a : d.neuralAxons) {
      if (a.srcNodeId == M && a.dstNodeId == C && a.lastReceived.byte == 6) {
        a.lastReceived.tick = 8;
      }
    }
    CHECK(evolab::stem::receivedFrom(d, C, M) == std::optional<std::uint8_t>(2));
  }
  // A dead neighbour's slot is dropped.
  o.findNode(evolab::kCampActuatorId)->alive = false;
  evolab::stem::syncEnergyRegisters(o);
  hub = o.findNode(o.computerNodeId);
  for (const GateTemplate& t : hub->energyRegister.templates) {
    CHECK(t.slots.size() == 2);
  }
}

TEST_CASE("gates 1f: every slot of every template pays the entropy rate, booked as spend",
          "[gates]") {
  Room room;
  evolab::Organism o = room.camper();
  evolab::stem::syncEnergyRegisters(o);
  constexpr int kTicks = 4000;
  // Stores deep enough that no cell runs short (booked as a birth credit).
  for (evolab::SkeletonNode& n : o.nodes) {
    const std::size_t add = static_cast<std::size_t>(kTicks) * 8u;
    n.store.insert(n.store.end(), add, evolab::kNeuronConfidenceNeutral);
    n.ledgerBirthIn += add;
  }
  std::map<std::uint32_t, std::uint64_t> spentBefore;
  std::map<std::uint32_t, std::uint64_t> regBefore;
  std::map<std::uint32_t, std::uint64_t> tasteBefore;
  for (const evolab::SkeletonNode& n : o.nodes) {
    spentBefore[n.id] = n.ledgerSpent;
    regBefore[n.id] = n.registerUpkeepPaidTotal;
    tasteBefore[n.id] = n.tasteUpkeepPaidTotal;
  }
  const std::uint64_t heatBefore = o.ledgerHeat;
  evolab::Rng rng(11);
  for (int t = 0; t < kTicks; ++t) {
    evolab::stem::payUpkeep(o, room.energon, rng);
  }
  CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  std::uint64_t spentTotal = 0;
  for (const evolab::SkeletonNode& n : o.nodes) {
    if (!n.alive) {
      continue;
    }
    const std::size_t slots = evolab::stem::registerSlotCount(n.energyRegister);
    const double expected = static_cast<double>(slots) * evolab::kGateSlotUpkeepPerTick * kTicks;
    const double paid = static_cast<double>(n.registerUpkeepPaidTotal - regBefore[n.id]);
    std::size_t inbound = 0;
    for (const evolab::NeuralAxon& a : o.neuralAxons) {
      inbound += a.dstNodeId == n.id && a.uncappedNodeId == 0 ? 1 : 0;
    }
    const std::uint64_t spent = n.ledgerSpent - spentBefore[n.id];
    spentTotal += spent;
    INFO(cellName(n.id) << " slots=" << slots << " expected=" << expected << " paid=" << paid);
    CHECK(slots == n.energyRegister.templates.size() * 3);
    CHECK(std::abs(paid - expected) <= 0.15 * expected);
    // Booked as spend: basal + register + inbound axon upkeep + taste upkeep (D42, tasting
    // cells only; covered in [taste]), nothing else.
    CHECK(spent == static_cast<std::uint64_t>(kTicks) * (evolab::kStemCellBasalCostPerTick +
                                                         inbound *
                                                             evolab::kAxonTransitBasalCostPerTick) +
                       static_cast<std::uint64_t>(paid) +
                       (n.tasteUpkeepPaidTotal - tasteBefore[n.id]));
  }
  CHECK(o.ledgerHeat - heatBefore == spentTotal);
}

namespace {

std::size_t slotsFor(const evolab::SkeletonNode& n, std::uint32_t neighbourId) {
  std::size_t count = 0;
  for (const GateTemplate& t : n.energyRegister.templates) {
    for (const GateSlot& s : t.slots) {
      count += s.neighbourId == neighbourId ? 1 : 0;
    }
  }
  return count;
}

void eraseAxonsJoining(evolab::Organism& o, std::uint32_t a, std::uint32_t b) {
  o.neuralAxons.erase(std::remove_if(o.neuralAxons.begin(), o.neuralAxons.end(),
                                     [&](const evolab::NeuralAxon& x) {
                                       return (x.srcNodeId == a && x.dstNodeId == b) ||
                                              (x.srcNodeId == b && x.dstNodeId == a);
                                     }),
                      o.neuralAxons.end());
}

// Register upkeep paid by every live cell over `ticks` of payUpkeep (stores deep enough first).
std::map<std::uint32_t, std::uint64_t> registerUpkeepOver(evolab::Organism& o,
                                                          evolab::EnergonField& field, int ticks) {
  for (evolab::SkeletonNode& n : o.nodes) {
    const std::size_t add = static_cast<std::size_t>(ticks) * 8u;
    n.store.insert(n.store.end(), add, evolab::kNeuronConfidenceNeutral);
    n.ledgerBirthIn += add;
  }
  std::map<std::uint32_t, std::uint64_t> before;
  for (const evolab::SkeletonNode& n : o.nodes) {
    before[n.id] = n.registerUpkeepPaidTotal;
  }
  evolab::Rng rng(17);
  for (int t = 0; t < ticks; ++t) {
    evolab::stem::payUpkeep(o, field, rng);
  }
  std::map<std::uint32_t, std::uint64_t> paid;
  for (const evolab::SkeletonNode& n : o.nodes) {
    paid[n.id] = n.registerUpkeepPaidTotal - before[n.id];
  }
  return paid;
}

}  // namespace

// Review fix (2026-11-25, approved 2026-11-26): a slot is kept only while its neighbour is a live
// cell still joined by a capped, non-cord axon. A live but unwired neighbour (an axon lost to a
// deletion in the genome copy) no longer holds a dead gate that pays upkeep every tick.
TEST_CASE("gates 1g: a live neighbour no longer wired loses its slot, and its upkeep stops",
          "[gates]") {
  Room room;
  const std::uint32_t C = evolab::kCampComputerId;
  const std::uint32_t M = evolab::kCampMouthId;
  const std::uint32_t P = evolab::kCampPerceptorId;

  SECTION("in a body: both axons between two live cells removed") {
    evolab::Organism o = room.camper();
    evolab::stem::syncEnergyRegisters(o);
    evolab::SkeletonNode* hub = o.findNode(C);
    REQUIRE(slotsFor(*hub, M) == hub->energyRegister.templates.size());
    // Learned state of a slot that stays valid survives the sync.
    hub->energyRegister.templates[0].slots[0].bias = 1.75f;
    const std::uint32_t keptId = hub->energyRegister.templates[0].slots[0].neighbourId;
    REQUIRE(keptId != M);
    eraseAxonsJoining(o, C, M);
    REQUIRE(o.findNode(M)->alive);
    evolab::stem::syncEnergyRegisters(o);
    hub = o.findNode(C);
    CHECK(slotsFor(*hub, M) == 0);
    CHECK(slotsFor(*o.findNode(M), C) == 0);
    CHECK(slotsFor(*hub, P) == hub->energyRegister.templates.size());
    const auto& slots0 = hub->energyRegister.templates[0].slots;
    const auto it = std::find_if(slots0.begin(), slots0.end(),
                                 [&](const GateSlot& g) { return g.neighbourId == keptId; });
    REQUIRE(it != slots0.end());
    CHECK(it->bias == 1.75f);
  }

  // Review fix (2026-11-26): a slot gates only the cell's own outbound flow, so it is kept only
  // for a neighbour the cell still has an outbound axon to. An inbound-only neighbour (C -> M
  // deleted, M -> C surviving) leaves C with no slot for M, while M keeps its slot for C.
  SECTION("in a body: only C -> M removed: C drops its slot for M, M keeps its slot for C") {
    evolab::Organism o = room.camper();
    evolab::stem::syncEnergyRegisters(o);
    REQUIRE(slotsFor(*o.findNode(C), M) == o.findNode(C)->energyRegister.templates.size());
    o.neuralAxons.erase(std::remove_if(o.neuralAxons.begin(), o.neuralAxons.end(),
                                       [&](const evolab::NeuralAxon& x) {
                                         return x.srcNodeId == C && x.dstNodeId == M;
                                       }),
                        o.neuralAxons.end());
    REQUIRE(o.findNeuralAxon(M, C) != nullptr);  // the reverse axon survives
    evolab::stem::syncEnergyRegisters(o);
    const evolab::SkeletonNode& hub = *o.findNode(C);
    const evolab::SkeletonNode& mouth = *o.findNode(M);
    CHECK(slotsFor(hub, M) == 0);
    CHECK(slotsFor(hub, P) == hub.energyRegister.templates.size());
    CHECK(slotsFor(mouth, C) == mouth.energyRegister.templates.size());
    CHECK(evolab::stem::registerSlotCount(hub.energyRegister) ==
          hub.energyRegister.templates.size() * 2);
    // Its upkeep stops: C pays for its two wired slots per template, not three.
    constexpr int kTicks = 4000;
    const auto paid = registerUpkeepOver(o, room.energon, kTicks);
    const double expected =
        static_cast<double>(evolab::stem::registerSlotCount(o.findNode(C)->energyRegister)) *
        evolab::kGateSlotUpkeepPerTick * kTicks;
    INFO("C paid=" << paid.at(C) << " expected=" << expected);
    CHECK(std::abs(static_cast<double>(paid.at(C)) - expected) <= 0.15 * expected);
    CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  }

  SECTION("through the genome: a child built without the axons pays no upkeep for the slot") {
    evolab::Organism parent = room.camper();
    evolab::stem::syncEnergyRegisters(parent);
    evolab::Genome genome = evolab::extractGenome(parent);
    // As a deletion in the copy would leave it: the axons are gone, the register slots are not.
    genome.axons.erase(std::remove_if(genome.axons.begin(), genome.axons.end(),
                                      [&](const evolab::AxonGenes& a) {
                                        return (a.srcLocusId == C && a.dstLocusId == M) ||
                                               (a.srcLocusId == M && a.dstLocusId == C);
                                      }),
                       genome.axons.end());
    evolab::Organism child = evolab::buildBodyFromGenome(genome);
    REQUIRE(slotsFor(*child.findNode(C), M) > 0);  // the dead gate as built
    evolab::stem::syncEnergyRegisters(child);
    for (const evolab::SkeletonNode& n : child.nodes) {
      INFO(cellName(n.id));
      const std::size_t wired = (n.id == C || n.id == M) ? 2 : 3;
      CHECK(evolab::stem::registerSlotCount(n.energyRegister) ==
            n.energyRegister.templates.size() * wired);
    }
    CHECK(slotsFor(*child.findNode(C), M) == 0);
    CHECK(slotsFor(*child.findNode(M), C) == 0);
    // Upkeep is paid for the wired slots only (1.5x more would mean the dead gate still paid).
    constexpr int kTicks = 4000;
    const auto paid = registerUpkeepOver(child, room.energon, kTicks);
    for (const evolab::SkeletonNode& n : child.nodes) {
      const double expected = static_cast<double>(evolab::stem::registerSlotCount(n.energyRegister)) *
                              evolab::kGateSlotUpkeepPerTick * kTicks;
      INFO(cellName(n.id) << " paid=" << paid.at(n.id) << " expected=" << expected);
      CHECK(std::abs(static_cast<double>(paid.at(n.id)) - expected) <= 0.15 * expected);
    }
    CHECK(evolab::stem::ledgerImbalancedNodes(child) == 0);
  }
}

// Twins (2026-11-26): two axons on the same (src, dst) are legitimate (duplication drives
// evolution) and each is its own wire, with its own id. Gate slots are keyed by neighbour, so
// both twins are gated by the sender's one slot for that neighbour (one slot, one upkeep).
TEST_CASE("gates 1h: twin axons are built, carry energy and are erased one at a time",
          "[gates][twins]") {
  Room room;
  const std::uint32_t C = evolab::kCampComputerId;
  const std::uint32_t M = evolab::kCampMouthId;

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
    evolab::Genome genome = evolab::extractGenome(room.camper());
    const auto cm = std::find_if(genome.axons.begin(), genome.axons.end(),
                                 [&](const evolab::AxonGenes& a) {
                                   return a.srcLocusId == C && a.dstLocusId == M;
                                 });
    REQUIRE(cm != genome.axons.end());
    evolab::AxonGenes twin = *cm;
    twin.feedWeightGene = 0.61f;  // tell the twins apart
    const float firstGene = cm->feedWeightGene;
    genome.axons.push_back(twin);
    const std::size_t axonCount = genome.axons.size();

    const evolab::Organism body = evolab::buildBodyFromGenome(genome);
    const auto built = twinsOf(body, C, M);
    REQUIRE(built.size() == 2);
    CHECK(built[0]->id != built[1]->id);
    CHECK(built[0]->id != 0);
    CHECK(built[0]->feedWeightGene == firstGene);
    CHECK(built[1]->feedWeightGene == 0.61f);
    CHECK(body.neuralAxons.size() == axonCount);

    const evolab::Genome extracted = evolab::extractGenome(body);
    CHECK(extracted.axons.size() == axonCount);
    evolab::Rng rng(3);
    const evolab::Genome copy =
        evolab::copyGenomeWithEntropy(extracted, rng, evolab::GenomeCopyRates{0.0f, 0.0f});
    const evolab::Organism again = evolab::buildBodyFromGenome(copy);
    const auto rebuilt = twinsOf(again, C, M);
    REQUIRE(rebuilt.size() == 2);
    CHECK(rebuilt[0]->feedWeightGene == firstGene);
    CHECK(rebuilt[1]->feedWeightGene == 0.61f);
  }

  SECTION("both twins carry energy, gated by the sender's one slot for the receiver") {
    evolab::Organism o = room.camper();
    evolab::NeuralAxon copy = *o.findNeuralAxon(C, M);
    o.addNeuralAxon(copy);  // a fresh id: its own wire
    prepareGradient(o);
    setAllHubSlots(o, 0.0f);  // gate 0.5 on every neighbour, so a gate is visible on both twins
    evolab::Rng rng(5);
    evolab::stem::convey(o, rng);
    const auto twins = twinsOf(o, C, M);
    REQUIRE(twins.size() == 2);
    CHECK(twins[0]->id != twins[1]->id);
    for (const evolab::NeuralAxon* a : twins) {
      CHECK(a->lastCarriedBytes > 0u);
      CHECK(a->lastGate == Catch::Approx(0.5f));
    }
    CHECK(twins[0]->lastGate == twins[1]->lastGate);
    // One slot per neighbour, whatever the number of wires to it.
    for (const evolab::SkeletonNode& n : o.nodes) {
      CHECK(slotsFor(*o.findNode(C), n.id) <= o.findNode(C)->energyRegister.templates.size());
    }
    CHECK(slotsFor(*o.findNode(M), C) == o.findNode(M)->energyRegister.templates.size());
    CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  }

  SECTION("erasing one twin keeps the other") {
    evolab::Organism o = room.camper();
    evolab::NeuralAxon copy = *o.findNeuralAxon(C, M);
    const std::uint32_t keptId = o.findNeuralAxon(C, M)->id;
    const std::uint32_t goneId = o.addNeuralAxon(copy).id;
    REQUIRE(keptId != goneId);
    // Pruning (unpaid upkeep) acts on one wire.
    o.findNeuralAxonById(goneId)->transitArrearsTicks =
        static_cast<std::uint16_t>(evolab::kNeuronBasalGraceTicks);
    o.pruneNeuralAxons();
    const auto left = twinsOf(o, C, M);
    REQUIRE(left.size() == 1);
    CHECK(left[0]->id == keptId);
    CHECK(o.findNeuralAxonById(goneId) == nullptr);
    // The pair is still wired, so the slots stay.
    evolab::stem::syncEnergyRegisters(o);
    CHECK(slotsFor(*o.findNode(C), M) == o.findNode(C)->energyRegister.templates.size());
  }

  SECTION("ids: placed directly, copied or missing, they are made unique once") {
    evolab::Organism o = room.camper();
    o.neuralAxons.push_back(o.neuralAxons.front());  // a copy carrying the same id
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
    const std::vector<std::uint32_t> before = ids;
    o.ensureUniqueAxonIds();  // idempotent
    ids.clear();
    for (const evolab::NeuralAxon& a : o.neuralAxons) {
      ids.push_back(a.id);
    }
    std::sort(ids.begin(), ids.end());
    CHECK(ids == before);
  }
}

// --- 2. Genome round trip -------------------------------------------------------------------

TEST_CASE("gates 2: the register and per-cell fuel weight are inherited", "[gates]") {
  Room room;
  evolab::Organism& parent = room.camper();
  // Gen-0 seeds per cell (within the gen-0 jitter).
  for (const evolab::SkeletonNode& n : parent.nodes) {
    const float seed = n.neuron == NeuronType::Perceptor ? evolab::kStemStateFuelWeightSeedPerceptor
                                                         : evolab::kStemStateFuelWeightSeed;
    CHECK(n.stemStateFuelWeight >= seed * (1.0f - evolab::kChaosJitterRate) - 1e-5f);
    CHECK(n.stemStateFuelWeight <= seed * (1.0f + evolab::kChaosJitterRate) + 1e-5f);
    const std::size_t expectTemplates = n.neuron == NeuronType::Computer ? 2 : 1;
    CHECK(n.energyRegister.templates.size() == expectTemplates);
  }
  evolab::stem::syncEnergyRegisters(parent);
  // Give every slot its own value, so a mix-up of neighbours or templates shows.
  {
    float v = 0.0f;
    for (evolab::SkeletonNode& n : parent.nodes) {
      for (GateTemplate& t : n.energyRegister.templates) {
        for (GateSlot& s : t.slots) {
          v += 1.0f;
          s.preferred = std::fmod(s.preferred + 7.0f * v, 255.0f);
          s.bias += 0.01f * v;
        }
      }
    }
  }
  const evolab::Genome germline = evolab::extractGenome(parent);
  REQUIRE(germline.loci.size() == 4);
  for (const evolab::LocusGenes& locus : germline.loci) {
    const evolab::SkeletonNode* n = parent.findNode(locus.locusId);
    CHECK(locus.stemStateFuelWeight == n->stemStateFuelWeight);
    CHECK(registersEqual(locus.energyRegister, n->energyRegister));
    for (const GateTemplate& t : locus.energyRegister.templates) {
      CHECK(t.slots.size() == 3);
    }
  }

  SECTION("entropy off: copy, built body and a born child carry the same register") {
    const evolab::GenomeCopyRates off{0.0f, 0.0f};
    evolab::Rng rng(1);
    const evolab::Genome copy = evolab::copyGenomeWithEntropy(germline, rng, off);
    requireLocusGenesEqual(germline, copy);
    const evolab::Organism body = evolab::buildBodyFromGenome(copy);
    requireLocusGenesEqual(germline, evolab::extractGenome(body));

    // Through the real bud build (cells get other ids while attached) and abscission.
    evolab::ParthenogenesisPassOptions options;
    options.copyRates = off;
    evolab::Organism mother = parent;
    evolab::Rng buildRng(3);
    REQUIRE(evolab::initiateBud(mother, mother.computerNodeId, kCell, 1, buildRng, options));
    evolab::SkeletonNode* placenta = mother.findNode(mother.buds.front().placentaNodeId);
    placenta->store.assign(evolab::kParthenogenesisChildEndowmentBytes + 10000u,
                           evolab::kNeuronConfidenceNeutral);
    placenta->ledgerBirthIn += placenta->store.size();
    while (!evolab::budPlanComplete(mother.buds.front())) {
      REQUIRE(evolab::tryBuildStep(mother, 0, buildRng));
    }
    // While attached, every bud cell's slots name bud cells (their ids in the mother's body).
    const evolab::BudState& bud = mother.buds.front();
    for (std::size_t i = 0; i < bud.builtNodeIds.size(); ++i) {
      const evolab::SkeletonNode* cell = mother.findNode(bud.builtNodeIds[i]);
      REQUIRE(cell != nullptr);
      for (const GateTemplate& t : cell->energyRegister.templates) {
        CHECK(t.slots.size() == 3);
        for (const GateSlot& s : t.slots) {
          CHECK(std::find(bud.builtNodeIds.begin(), bud.builtNodeIds.end(), s.neighbourId) !=
                bud.builtNodeIds.end());
        }
      }
    }
    // A sync while attached (as a tick would) adds the placenta and keeps the rest.
    evolab::stem::syncEnergyRegisters(mother);
    std::vector<evolab::Organism> newborns;
    std::uint32_t nextId = 500;
    const evolab::BudReleaseResult result = evolab::releaseBud(
        mother, 0, newborns, room.energon, room.world, kCell, kHeight, 1, nextId, buildRng);
    REQUIRE(result.born);
    REQUIRE(newborns.size() == 1);
    requireLocusGenesEqual(germline, evolab::extractGenome(newborns.front()));
    for (const evolab::SkeletonNode& n : newborns.front().nodes) {
      const evolab::LocusGenes* g = evolab::genomeLocusGenes(germline, n.id);
      REQUIRE(g != nullptr);
      CHECK(registersEqual(n.energyRegister, g->energyRegister));
    }
    requireLocusGenesEqual(germline, evolab::extractGenome(mother));
  }

  SECTION("entropy on: every register gene varies, and only within the jitter bounds") {
    const float r = evolab::kChaosJitterRate;
    const evolab::GenomeCopyRates jitterOnly{r, 0.0f};
    int varied = 0;
    int outOfBounds = 0;
    const float eps = 1.0e-4f;
    for (int i = 0; i < 200; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 7);
      const evolab::Genome c = evolab::copyGenomeWithEntropy(germline, rng, jitterOnly);
      REQUIRE(c.loci.size() == germline.loci.size());
      for (std::size_t k = 0; k < c.loci.size(); ++k) {
        const evolab::LocusGenes& q = c.loci[k];
        const evolab::LocusGenes& p = germline.loci[k];
        outOfBounds += q.stemStateFuelWeight >= p.stemStateFuelWeight * (1 - r) - eps &&
                               q.stemStateFuelWeight <= p.stemStateFuelWeight * (1 + r) + eps
                           ? 0
                           : 1;
        varied += q.stemStateFuelWeight != p.stemStateFuelWeight ? 1 : 0;
        REQUIRE(q.energyRegister.templates.size() == p.energyRegister.templates.size());
        for (std::size_t t = 0; t < q.energyRegister.templates.size(); ++t) {
          const GateTemplate& qt = q.energyRegister.templates[t];
          const GateTemplate& pt = p.energyRegister.templates[t];
          REQUIRE(qt.slots.size() == pt.slots.size());
          std::vector<std::pair<const GateSlot*, const GateSlot*>> pairs{{&qt.defaults, &pt.defaults}};
          for (std::size_t s = 0; s < qt.slots.size(); ++s) {
            pairs.emplace_back(&qt.slots[s], &pt.slots[s]);
          }
          for (const auto& [a, b] : pairs) {
            CHECK(a->neighbourId == b->neighbourId);
            outOfBounds += std::abs(a->preferred - b->preferred) <= r * 255.0f + eps ? 0 : 1;
            outOfBounds += a->width >= b->width * (1 - r) - eps && a->width <= b->width * (1 + r) + eps
                               ? 0
                               : 1;
            outOfBounds += std::abs(a->sign - b->sign) <= r + eps ? 0 : 1;
            outOfBounds += std::abs(a->bias - b->bias) <= r + eps ? 0 : 1;
            varied += a->preferred != b->preferred ? 1 : 0;
            varied += a->width != b->width ? 1 : 0;
            varied += a->sign != b->sign ? 1 : 0;
            varied += a->bias != b->bias ? 1 : 0;
          }
        }
      }
    }
    INFO("varied=" << varied);
    CHECK(outOfBounds == 0);
    CHECK(varied > 5000);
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
          continue;  // a duplicated / inserted locus
        }
        const std::size_t np = p->energyRegister.templates.size();
        const std::size_t nq = q.energyRegister.templates.size();
        grew += nq > np ? 1 : 0;
        shrank += nq < np ? 1 : 0;
        if (np == 2 && nq == 2 &&
            slotsEqual(q.energyRegister.templates[0].defaults,
                       q.energyRegister.templates[1].defaults)) {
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

// --- 3./4. The experiment (hidden) ------------------------------------------------------------

namespace {

double meanOf(const std::vector<double>& v, std::size_t from) {
  double s = 0.0;
  for (std::size_t i = from; i < v.size(); ++i) {
    s += v[i];
  }
  return v.size() > from ? s / static_cast<double>(v.size() - from) : 0.0;
}

void runGatesPlumbing(int maxTicks) {
  using namespace evolab;
  Room room;
  harness::FeedbagHarness feedbag(harness::FoodSchedule{});
  feedbag.attach(room.camperId);
  const std::uint32_t C = kCampComputerId;
  const std::size_t cCap = capacity::storeCapacity(room.camper(), *room.camper().findNode(C));

  std::vector<double> cFill, mFill, pFill, aFill;
  std::optional<int> cFullTick, firstBud, deathTick;
  std::vector<int> buildStepTicks;
  int budsStarted = 0, births = 0, released = 0, failedCuts = 0, ledgerBad = 0, ticksRun = 0;
  std::uint64_t pumped = 0;
  std::vector<std::pair<std::string, int>> cellDeaths;
  std::vector<bool> wasAlive(5, true);
  std::vector<std::uint32_t> childIds;
  double cMax = 0.0;
  std::uint64_t ingested = 0;

  // Tail (last 10%) accumulators at the hub.
  std::map<std::string, double> carriedTail, gateTail, byteTail;
  std::map<std::string, int> byteTailN;
  int tailTicks = 0;
  std::uint64_t cSpent0 = 0, cSpent1 = 0, cReg0 = 0, cReg1 = 0, ing0 = 0, ing1 = 0;
  std::uint64_t cOut0 = 0, cOut1 = 0, cIn0 = 0, cIn1 = 0;

  for (int t = 1; t <= maxTicks; ++t) {
    room.world.tick();
    room.energon.tick(room.world, 1.0f, kCell, kHeight, 1);
    feedbag.supply(room.population, room.energon, kCell, room.world.tickCount());
    room.population.tick(room.world, room.energon, kCell, kHeight, 1.0f);

    const ReproductionPassReport& rep = room.population.lastReproductionReport();
    if (rep.budsStarted > 0 && !firstBud.has_value()) {
      firstBud = t;
    }
    budsStarted += rep.budsStarted;
    births += rep.births;
    released += rep.budsReleased;
    failedCuts += rep.failedCuts;
    pumped += rep.pumpedBytes;
    for (int k = 0; k < rep.buildSteps; ++k) {
      buildStepTicks.push_back(t);
    }
    for (const Organism& o : room.population.organisms()) {
      ledgerBad += stem::ledgerImbalancedNodes(o);
      if (o.id != room.camperId && o.createdAtTick == room.world.tickCount() &&
          std::find(childIds.begin(), childIds.end(), o.id) == childIds.end()) {
        childIds.push_back(o.id);
        std::cout << "  [gates birth] t=" << t << " child=" << o.id << '\n';
      }
    }

    const Organism* camper = room.population.findById(room.camperId);
    if (camper == nullptr || !camper->alive) {
      deathTick = t;
      break;
    }
    ++ticksRun;
    for (const SkeletonNode& n : camper->nodes) {
      if (n.id >= 1 && n.id <= 4) {
        if (wasAlive[n.id] && !n.alive) {
          cellDeaths.emplace_back(cellName(n.id), t);
        }
        wasAlive[n.id] = n.alive;
      }
    }
    const SkeletonNode* c = camper->findNode(C);
    if (c != nullptr && c->alive && !cFullTick.has_value() &&
        c->store.size() >= capacity::storeCapacity(*camper, *c)) {
      cFullTick = t;
    }
    cFill.push_back(fillOf(*camper, C));
    mFill.push_back(fillOf(*camper, kCampMouthId));
    pFill.push_back(fillOf(*camper, kCampPerceptorId));
    aFill.push_back(fillOf(*camper, kCampActuatorId));
    cMax = std::max(cMax, cFill.back());
    ingested = 0;
    for (const SkeletonNode& n : camper->nodes) {
      ingested += n.ledgerIngested;
    }
    const bool inTail = t > maxTicks - maxTicks / 10;
    if (inTail && c != nullptr) {
      if (tailTicks == 0) {
        cSpent0 = c->ledgerSpent;
        cReg0 = c->registerUpkeepPaidTotal;
        ing0 = ingested;
        cOut0 = c->ledgerAxonOut;
        cIn0 = c->ledgerAxonIn;
      }
      cSpent1 = c->ledgerSpent;
      cReg1 = c->registerUpkeepPaidTotal;
      ing1 = ingested;
      cOut1 = c->ledgerAxonOut;
      cIn1 = c->ledgerAxonIn;
      ++tailTicks;
      for (const NeuralAxon& a : camper->neuralAxons) {
        if (a.cord || (a.srcNodeId != C && a.dstNodeId != C)) {
          continue;
        }
        const std::string key = std::string(cellName(a.srcNodeId)) + ">" + cellName(a.dstNodeId);
        carriedTail[key] += a.lastCarriedBytes;
        gateTail[key] += a.lastGate;
        if (a.lastReceived.valid) {
          byteTail[key] += a.lastReceived.byte;
          ++byteTailN[key];
        }
      }
    }
    if (t == 1 || t % std::max(1, maxTicks / 10) == 0) {
      std::cout << "  [gates t=" << t << "] C=" << cFill.back() << " M=" << mFill.back()
                << " P=" << pFill.back() << " A=" << aFill.back() << " buds=" << camper->buds.size();
      for (const BudState& bud : camper->buds) {
        const SkeletonNode* placenta = camper->findNode(bud.placentaNodeId);
        std::cout << " placenta=" << (placenta != nullptr ? placenta->store.size() : 0)
                  << "/" << (placenta != nullptr ? capacity::storeCapacity(*camper, *placenta) : 0)
                  << " step=" << bud.nextStep << "/" << bud.genome.morphology.loci.size()
                  << " need=" << nextBuildStepNeed(*camper, bud);
      }
      std::cout << " organisms=" << room.population.organisms().size() << '\n';
    }
  }

  const std::size_t tail = cFill.size() - cFill.size() / 10;
  const double ticks = std::max(1, ticksRun);
  const double tt = std::max(1, tailTicks - 1);
  std::cout << "[gates plumbing] ticks=" << ticksRun << " Ccap=" << cCap
            << " Cplateau(tail mean)=" << meanOf(cFill, tail) << " Cmax=" << cMax << " Cfull="
            << (cFullTick ? std::to_string(*cFullTick) : std::string("never"))
            << " PmeanTail=" << meanOf(pFill, tail) << " MmeanTail=" << meanOf(mFill, tail)
            << " AmeanTail=" << meanOf(aFill, tail)
            << " intake/tick(all)=" << static_cast<double>(ingested) / ticks
            << " intake/tick(tail)=" << static_cast<double>(ing1 - ing0) / tt
            << " death=" << (deathTick ? std::to_string(*deathTick) : std::string("none"))
            << " cellDeaths=";
  for (const auto& [name, tick] : cellDeaths) {
    std::cout << name << '@' << tick << ' ';
  }
  std::cout << " ledgerBad=" << ledgerBad << '\n';
  std::cout << "[gates bud] started=" << budsStarted
            << " firstBud=" << (firstBud ? std::to_string(*firstBud) : std::string("none"))
            << " buildSteps=" << buildStepTicks.size() << " (ticks:";
  for (int s : buildStepTicks) {
    std::cout << ' ' << s;
  }
  std::cout << ") births=" << births << " released=" << released << " failedCuts=" << failedCuts
            << " pumped=" << pumped << " childrenAliveAtEnd=";
  int alive = 0;
  for (std::uint32_t id : childIds) {
    const Organism* child = room.population.findById(id);
    alive += child != nullptr && child->alive ? 1 : 0;
  }
  std::cout << alive << "/" << childIds.size() << '\n';
  std::cout << "[gates hub tail /tick]";
  for (const auto& [key, sum] : carriedTail) {
    std::cout << ' ' << key << " carried=" << sum / std::max(1, tailTicks)
              << " gate=" << gateTail[key] / std::max(1, tailTicks) << " byte="
              << (byteTailN[key] > 0 ? byteTail[key] / byteTailN[key] : -1.0) << ';';
  }
  const double spent = static_cast<double>(cSpent1 - cSpent0) / tt;
  const double reg = static_cast<double>(cReg1 - cReg0) / tt;
  std::cout << " C_axonIn(delivered)=" << static_cast<double>(cIn1 - cIn0) / tt
            << " C_axonOut(incl. cord)=" << static_cast<double>(cOut1 - cOut0) / tt
            << " C_spent=" << spent << " (own upkeep excl. register=" << spent - reg
            << ", template cost=" << reg << ")\n";
}

void runGatesFamine(int maxTicks) {
  using namespace evolab;
  Room room;
  const std::uint32_t C = kCampComputerId;
  std::vector<bool> wasAlive(5, true);
  std::optional<int> deathTick;
  int ledgerBad = 0;
  for (int t = 1; t <= maxTicks; ++t) {
    room.world.tick();
    room.energon.tick(room.world, 1.0f, kCell, kHeight, 1);
    room.population.tick(room.world, room.energon, kCell, kHeight, 1.0f);
    const Organism* camper = room.population.findById(room.camperId);
    if (camper == nullptr || !camper->alive) {
      deathTick = t;
      break;
    }
    ledgerBad += stem::ledgerImbalancedNodes(*camper);
    for (const SkeletonNode& n : camper->nodes) {
      if (n.id >= 1 && n.id <= 4) {
        if (wasAlive[n.id] && !n.alive) {
          std::cout << "  [gates famine] " << cellName(n.id) << " died t=" << t
                    << " hubFill=" << fillOf(*camper, C) << '\n';
        }
        wasAlive[n.id] = n.alive;
      }
    }
    if (t % 2000 == 0) {
      std::cout << "  [gates famine t=" << t << "] C=" << fillOf(*camper, C)
                << " M=" << fillOf(*camper, kCampMouthId) << " P=" << fillOf(*camper, kCampPerceptorId)
                << " A=" << fillOf(*camper, kCampActuatorId) << '\n';
    }
  }
  std::cout << "[gates famine] organismDeath="
            << (deathTick ? std::to_string(*deathTick) : std::string("none"))
            << " ledgerBad=" << ledgerBad << '\n';
}

}  // namespace

TEST_CASE("gates experiment: clean-room plumbing fed every tick, and famine", "[.gates_experiment]") {
  runGatesPlumbing(envInt("EVOLAB_GATES_TICKS", 18000));
  runGatesFamine(envInt("EVOLAB_FAMINE_MAX_TICKS", 60000));
  SUCCEED();
}
