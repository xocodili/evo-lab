// Signals on 64 levels and the price of change (D60/D62/D69, 2026-11-28).
//
// A cell's signal level is 6 bits of a byte, 0..63, below the 0xA0 tag space. Every transmission
// arrives with the 3% signal loss: with probability kEntropyRate the delivered level moves one
// level, down or up with equal chance, reflecting at 0 and 63. A cell pays kEntropyRate per bit
// its level flips (popcount(old XOR new)) and per valve whose setting changes when its winning
// template switches, by stochastic rounding, as heat; a steady cell pays nothing extra.
//
// The gen-0 register seeds were written on the old 0..7 scale and are carried over times 63 / 7
// = 9 (Genome.cpp, levelSeed). "signals 6" checks that on the patterns the gen-0 kite's computer
// met in the cornucopia tank before the change (recorded from the 0..7 build, 2026-11-28), the
// rescaled genome picks the same winners with the same matches and drives.

#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"
#include "support/CleanTank.hpp"
#include "support/GenomeDerived.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace {

using evolab::NeuronType;
using evolab::RegisterTemplate;

constexpr double kSigmas = 5.0;  // every statistical bound is 5 sigma

evolab::EnergonConfig noSunfall() {
  evolab::EnergonConfig config;
  config.supply = 0.0f;
  return config;
}

// An undifferentiated cell that neither tastes nor holds a register: it pays basal and its
// socket rent, nothing else, unless a test gives it more.
evolab::SkeletonNode plainCell(std::uint32_t id, float x, float z, std::size_t store,
                               std::uint32_t capacity) {
  evolab::SkeletonNode node;
  node.id = id;
  node.neuron = NeuronType::None;
  node.alive = true;
  node.worldX = x;
  node.worldZ = z;
  node.tasteRadiusFactor = 0.0f;
  node.stemStoreCapacity = capacity;
  node.store.assign(store, evolab::kNeuronConfidenceNeutral);
  node.ledgerBirthIn = store;
  node.socketFrameTurn = 0.0f;
  node.socketHand = evolab::testsupport::bodyFrameCountHand();
  return node;
}

evolab::Organism body(const std::vector<evolab::SkeletonNode>& cells,
                      const std::vector<std::pair<std::uint32_t, std::uint32_t>>& axons) {
  evolab::Organism o;
  o.id = 1;
  o.alive = true;
  o.nodes = cells;
  o.rootNodeId = cells.front().id;
  for (const auto& [src, dst] : axons) {
    o.addNeuralAxon(evolab::makeDevelopmentalAxon(src, dst));
  }
  return o;
}

// The mean price of change paid by cell `id` when payUpkeep charges its pending counts, over
// `trials` fresh copies of `o` (stream seed = trial), and the bound (kSigmas standard errors of a
// stochastic rounding of `expected`: frac(expected) x (1 - frac(expected)) per draw).
struct MeanPaid {
  double mean = 0.0;
  double bound = 0.0;
  int ledgerOff = 0;
  std::int64_t driftOff = 0;
};
MeanPaid meanChangePaid(const evolab::Organism& o, std::uint32_t id, double expected, int trials) {
  evolab::EnergonField field(42, noSunfall());
  MeanPaid out;
  double sum = 0.0;
  for (int k = 0; k < trials; ++k) {
    evolab::Organism copy = o;
    evolab::Rng rng(static_cast<std::uint64_t>(k) + 1);
    const std::int64_t before = evolab::stem::organismEnergy(copy);
    evolab::stem::payUpkeep(copy, field, evolab::kEntropyRate, rng);
    sum += static_cast<double>(copy.findNode(id)->changeCostPaidTotal);
    out.ledgerOff += evolab::stem::ledgerImbalancedNodes(copy);
    // Everything paid is heat: the organism's energy (stores + heat + releases) is unchanged.
    out.driftOff += std::abs(evolab::stem::organismEnergy(copy) - before);
  }
  out.mean = sum / trials;
  const double frac = expected - std::floor(expected);
  out.bound = kSigmas * std::sqrt(frac * (1.0 - frac) / trials) + 1.0e-12;
  return out;
}

}  // namespace

TEST_CASE("signals 1: levels span 0..63, 6 bits below the tag space; a cell's level covers the "
          "whole span",
          "[signal][part][gate1]") {
  STATIC_REQUIRE(evolab::kSignalLevelBits == 6u);
  STATIC_REQUIRE(evolab::kSignalLevelMax == 63u);
  STATIC_REQUIRE(evolab::kSignalLevelMax < evolab::kSignalTagReservedMin);
  CHECK(evolab::isNeuronConfidenceByte(0));
  CHECK(evolab::isNeuronConfidenceByte(63));
  CHECK_FALSE(evolab::isNeuronConfidenceByte(64));
  CHECK_FALSE(evolab::isNeuronConfidenceByte(evolab::kSignalTagReservedMin));
  {
    // A byte off the alphabet is not sent.
    evolab::NeuralAxon axon;
    evolab::writeAxonConfidence(axon, 64, 1);
    CHECK_FALSE(axon.lastReceived.valid);
  }
  // A cell whose level is its fill (fuel weight 1): empty 0, full 63, and every level between.
  constexpr std::uint32_t kCap = 6300;
  std::set<int> levels;
  for (std::uint32_t fill = 0; fill <= kCap; fill += 25) {
    evolab::Organism o = body({plainCell(1, 0, 0, fill, kCap)}, {});
    o.findNode(1)->stemStateFuelWeight = 1.0f;
    const int level = evolab::stem::stemStateByte(o, *o.findNode(1));
    CHECK(level <= 63);
    levels.insert(level);
  }
  CHECK(*levels.begin() == 0);
  CHECK(*levels.rbegin() == 63);
  CHECK(levels.size() == 64u);

  // The gen-0 kite in the cornucopia tank: every level emitted and delivered is on the alphabet,
  // and the body uses more than the old 8 levels.
  evolab::Genome genome;
  std::string error;
  REQUIRE(evolab::loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json",
                                 genome, &error));
  evolab::testsupport::CleanTank tank;
  const std::uint32_t id = tank.seedGenome(genome, 42);
  REQUIRE(id != 0);
  tank.feedbag.attach(id);
  std::set<int> seen;
  int offAlphabet = 0;
  for (int t = 0; t < 600; ++t) {
    tank.step();
    const evolab::Organism* kite = tank.population.findById(id);
    REQUIRE(kite != nullptr);
    for (const evolab::SkeletonNode& node : kite->nodes) {
      offAlphabet += node.lastEmittedByte > 63 ? 1 : 0;
      seen.insert(node.lastEmittedByte);
    }
    for (const evolab::NeuralAxon& axon : kite->neuralAxons) {
      offAlphabet += axon.lastReceived.valid && axon.lastReceived.byte > 63 ? 1 : 0;
    }
  }
  std::cout << "[signals 1] the kite's cells emitted " << seen.size()
            << " distinct levels over 600 cornucopia ticks (lowest " << *seen.begin()
            << ", highest " << *seen.rbegin() << ")\n";
  CHECK(offAlphabet == 0);
  CHECK(seen.size() > 8u);
  CHECK(tank.auditBadTicks == 0u);
  CHECK(tank.ledgerBadCellTicks == 0u);
}

TEST_CASE("signals 2: the 3% signal loss: a delivered level moves one level with probability "
          "kEntropyRate, either way alike, and reflects at 0 and 63",
          "[signal][part][gate1]") {
  constexpr int kDraws = 200000;
  const double p = evolab::kEntropyRate;
  const double eventBound = kSigmas * std::sqrt(kDraws * p * (1.0 - p));
  const auto measure = [&](std::uint8_t level, std::uint64_t seed) {
    evolab::Rng rng(seed);
    long events = 0;
    long up = 0;
    long bigger = 0;
    for (int k = 0; k < kDraws; ++k) {
      const std::uint8_t out = evolab::jitterSignalLevel(level, evolab::kEntropyRate, rng);
      if (out != level) {
        ++events;
        up += out > level ? 1 : 0;
        bigger += std::abs(static_cast<int>(out) - static_cast<int>(level)) != 1 ? 1 : 0;
      }
      bigger += out > 63 ? 1 : 0;
    }
    return std::array<long, 3>{events, up, bigger};
  };
  for (const std::uint8_t level : {std::uint8_t{31}, std::uint8_t{0}, std::uint8_t{63}}) {
    INFO("level " << static_cast<int>(level));
    const auto [events, up, bigger] = measure(level, 100u + level);
    std::cout << "[signals 2] level " << static_cast<int>(level) << ": " << events << " of "
              << kDraws << " moved (expected " << p * kDraws << " +- " << eventBound << "), "
              << up << " up\n";
    CHECK(std::abs(static_cast<double>(events) - p * kDraws) <= eventBound);
    CHECK(bigger == 0);  // every event moves exactly one level, never off the alphabet
    if (level == 0) {
      CHECK(up == events);  // reflected: a step below 0 lands on 1
    } else if (level == 63) {
      CHECK(up == 0);  // reflected: a step above 63 lands on 62
    } else {
      const double half = 0.5 * static_cast<double>(events);
      CHECK(std::abs(static_cast<double>(up) - half) <= kSigmas * std::sqrt(events * 0.25));
    }
  }
  // Through an axon at rest (short-term plasticity passes the level unchanged): the loss is what
  // arrives; the sent level is kept.
  long moved = 0;
  evolab::Rng rng(7);
  for (int k = 0; k < kDraws; ++k) {
    evolab::NeuralAxon axon;
    evolab::transmitSignalLevel(axon, 40, 1, evolab::kEntropyRate, rng);
    CHECK(axon.lastSentByte == 40);
    moved += axon.lastReceived.byte != 40 ? 1 : 0;
  }
  CHECK(std::abs(static_cast<double>(moved) - p * kDraws) <= eventBound);
}

TEST_CASE("signals 3: a level change costs 0.03 per bit flipped: 0->63 and 31->32 cost 6 x 0.03 "
          "in the mean, 0->1 costs 0.03, paid by the changing cell as heat",
          "[signal][cost][part][gate1]") {
  CHECK(evolab::signalBitsFlipped(0, 63) == 6);
  CHECK(evolab::signalBitsFlipped(31, 32) == 6);
  CHECK(evolab::signalBitsFlipped(0, 1) == 1);
  CHECK(evolab::signalBitsFlipped(17, 17) == 0);
  constexpr std::uint32_t kCap = 6300;
  constexpr int kTrials = 20000;
  struct Case {
    std::uint8_t from;
    std::uint8_t to;
    int bits;
  };
  for (const Case c : {Case{0, 63, 6}, Case{31, 32, 6}, Case{0, 1, 1}}) {
    INFO(static_cast<int>(c.from) << " -> " << static_cast<int>(c.to));
    // The level is the fill (fuel weight 1): the store that emits `to` (lround(fill x 63)).
    const auto store = static_cast<std::size_t>(std::lround(c.to * kCap / 63.0));
    evolab::Organism o = body({plainCell(1, 0, 0, store, kCap)}, {});
    evolab::SkeletonNode& cell = *o.findNode(1);
    cell.stemStateFuelWeight = 1.0f;
    cell.lastEmittedByte = c.from;
    evolab::Rng emitRng(3);
    evolab::stem::emitSignals(o, 1, evolab::kEntropyRate, emitRng);
    REQUIRE(cell.lastEmittedByte == c.to);
    CHECK(cell.levelBitsFlipped == c.bits);
    const double expected = c.bits * static_cast<double>(evolab::kEntropyRate);
    CHECK(std::abs(evolab::stem::changeCostThisTick(cell, evolab::kEntropyRate) - expected) <
          1.0e-6);
    const MeanPaid paid = meanChangePaid(o, 1, expected, kTrials);
    std::cout << "[signals 3] " << static_cast<int>(c.from) << " -> " << static_cast<int>(c.to)
              << ": mean paid " << paid.mean << " (expected " << expected << " +- "
              << paid.bound << ")\n";
    CHECK(std::abs(paid.mean - expected) <= paid.bound);
    CHECK(paid.ledgerOff == 0);
    CHECK(paid.driftOff == 0);
    // Emitting the same level again flips nothing.
    evolab::stem::emitSignals(o, 2, evolab::kEntropyRate, emitRng);
    CHECK(cell.levelBitsFlipped == 0);
  }
  // Unpaid, it is debt: a cell with nothing in store owes it (with its basal).
  evolab::Organism broke = body({plainCell(1, 0, 0, 0, kCap)}, {});
  broke.findNode(1)->levelBitsFlipped = 6;
  evolab::EnergonField field(42, noSunfall());
  std::uint64_t debt = 0;
  std::uint64_t basalOnly = 0;
  for (int k = 0; k < 2000; ++k) {
    evolab::Organism a = broke;
    evolab::Organism b = broke;
    b.findNode(1)->levelBitsFlipped = 0;
    evolab::Rng ra(static_cast<std::uint64_t>(k) + 1);
    evolab::Rng rb(static_cast<std::uint64_t>(k) + 1);
    evolab::stem::payUpkeep(a, field, evolab::kEntropyRate, ra);
    evolab::stem::payUpkeep(b, field, evolab::kEntropyRate, rb);
    debt += a.findNode(1)->debtBytes;
    basalOnly += b.findNode(1)->debtBytes;
  }
  CHECK(debt > basalOnly);
}

TEST_CASE("signals 4: a template switch costs 0.03 per valve bit it flips (popcount of old XOR new "
          "level, D116); the same winner again costs nothing",
          "[signal][cost][part][gate1]") {
  // X at the centre, Y north (X's socket 0); they send to each other.
  constexpr std::uint32_t kCap = 200000;
  evolab::Organism o =
      body({plainCell(1, 0, 0, 5000, kCap), plainCell(2, 0, 1.05f, 5000, kCap)}, {{1, 2}, {2, 1}});
  REQUIRE(o.findNeuralAxon(1, 2)->srcSocket == 0);
  RegisterTemplate low;  // sized for the base cell: 1 + 8 slots, 8 drives
  RegisterTemplate high;
  low.expected.fill(0.0f);
  high.expected.fill(63.0f);
  low.width = high.width = 9.0f;
  // Valves are 6-bit levels (D116); a switch pays per bit flipped, plain binary (was: 0.03 per
  // valve whose drive differs, 3 valves here).
  low.drive.fill(0);
  high.drive.fill(0);
  low.drive[0] = 63;                    // 63 -> 0: 6 bits
  high.drive[2] = 63;                   // 0 -> 63: 6 bits
  low.drive[4] = 31;                    // 31 -> 32 (011111 -> 100000): one level, 6 bits
  high.drive[4] = 32;
  low.drive[5] = 1;                     // 1 -> 3 (01 -> 11): two levels, 1 bit
  high.drive[5] = 3;
  low.drive[6] = high.drive[6] = 16;    // the same in both: no change
  evolab::SkeletonNode& x = *o.findNode(1);
  x.energyRegister.templates = {low, high};
  CHECK(evolab::stem::valveBitsFlipped(x.energyRegister, 0, 1, evolab::kRegisterSocketCount) ==
        19u);
  CHECK(evolab::stem::valveBitsFlipped(x.energyRegister, 1, 0, evolab::kRegisterSocketCount) ==
        19u);
  CHECK(evolab::stem::valveBitsFlipped(x.energyRegister, 1, 1, evolab::kRegisterSocketCount) ==
        0u);
  // From no winner (every valve closed, level 0) to `low`: the bits set in its levels,
  // 63 (6) + 31 (5) + 1 (1) + 16 (1).
  CHECK(evolab::stem::valveBitsFlipped(x.energyRegister, -1, 0, evolab::kRegisterSocketCount) ==
        13u);

  // Last tick `low` won; now X and Y read high levels, so `high` wins.
  x.lastTemplate = 0;
  x.lastEmittedByte = 60;
  o.findNeuralAxon(2, 1)->lastReceived = {60, true, 7};
  evolab::Rng rng(1);
  evolab::Organism switched = o;
  evolab::stem::push(switched, 7, evolab::kEntropyRate, rng);
  REQUIRE(switched.findNode(1)->lastTemplate == 1);
  CHECK(switched.findNode(1)->valveBitsFlipped == 19);
  CHECK(switched.findNode(2)->valveBitsFlipped == 0);  // an empty register routes nothing
  const double expected = 19.0 * evolab::kEntropyRate;
  const MeanPaid paid = meanChangePaid(switched, 1, expected, 20000);
  std::cout << "[signals 4] a switch flipping 19 valve bits: mean paid " << paid.mean << " (expected "
            << expected << " +- " << paid.bound << ")\n";
  CHECK(std::abs(paid.mean - expected) <= paid.bound);
  CHECK(paid.ledgerOff == 0);
  CHECK(paid.driftOff == 0);
  // The same winner on the next tick: no valve changes.
  evolab::Organism again = switched;
  evolab::stem::push(again, 8, evolab::kEntropyRate, rng);
  REQUIRE(again.findNode(1)->lastTemplate == 1);
  CHECK(again.findNode(1)->valveBitsFlipped == 0);
}

TEST_CASE("signals 5: a steady cell pays nothing beyond its rent, though the loss jitters what "
          "it receives",
          "[signal][cost][part][gate1]") {
  // X and Y emit a constant level 0 (fuel weight 0, no sense); X's `low` template wins by far
  // whatever the loss does to the levels it receives.
  constexpr std::uint32_t kCap = 200000;
  evolab::Organism o = body({plainCell(1, 0, 0, 150000, kCap), plainCell(2, 0, 1.05f, 150000, kCap)},
                            {{1, 2}, {2, 1}});
  RegisterTemplate low;
  RegisterTemplate high;
  low.expected.fill(0.0f);
  high.expected.fill(63.0f);
  low.width = high.width = 9.0f;
  low.drive.fill(0);
  high.drive.fill(0);
  low.drive[0] = evolab::valveLevel(0.5f);  // level 32: one bit set
  high.drive[0] = evolab::valveLevel(1.0f);
  o.findNode(1)->energyRegister.templates = {low, high};
  for (evolab::SkeletonNode& n : o.nodes) {
    n.stemStateFuelWeight = 0.0f;
  }
  evolab::EnergonField field(42, noSunfall());
  std::uint64_t paidAfterFirst = 0;
  std::uint64_t paidFirst = 0;
  int jittered = 0;
  int flips = 0;
  for (std::uint64_t t = 1; t <= 2000; ++t) {
    evolab::Rng rng(1000 + t);
    evolab::stem::emitSignals(o, t, evolab::kEntropyRate, rng);
    jittered += o.findNeuralAxon(2, 1)->lastReceived.byte != 0 ? 1 : 0;
    evolab::stem::push(o, t, evolab::kEntropyRate, rng);
    flips += o.findNode(1)->lastTemplate != 0 ? 1 : 0;
    if (t > 1) {
      CHECK(o.findNode(1)->levelBitsFlipped == 0);
      CHECK(o.findNode(1)->valveBitsFlipped == 0);
    }
    const std::uint64_t before = o.findNode(1)->changeCostPaidTotal;
    evolab::stem::payUpkeep(o, field, evolab::kEntropyRate, rng);
    (t == 1 ? paidFirst : paidAfterFirst) += o.findNode(1)->changeCostPaidTotal - before;
  }
  std::cout << "[signals 5] 2,000 steady ticks: " << jittered
            << " deliveries jittered by the loss, template flips " << flips
            << ", price of change paid after the first tick " << paidAfterFirst << "\n";
  CHECK(flips == 0);
  CHECK(jittered > 0);
  CHECK(paidAfterFirst == 0u);
  CHECK(paidFirst <= 1u);  // the first tick opens a level-32 valve from closed: 1 bit (0.03 mean)
  CHECK(o.findNode(2)->changeCostPaidTotal == 0u);
  CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
}

TEST_CASE("signals 6: gen-0 register behaviour is unchanged by the rescale: on the computer's "
          "recorded patterns the same templates win, with the same matches and drives",
          "[signal][genome][part][gate1]") {
  // The 22 distinct register inputs the gen-0 kite's computer met over 5,400 cornucopia ticks
  // before the change (0..7 levels: own, then sockets 0..7; -1 = no slot), with the template that
  // won and its match, recorded from the 0..7 build on 2026-11-28 (seed 42).
  struct Recorded {
    std::array<int, 9> inputs;
    int winner;
    float match;
  };
  const std::vector<Recorded> fixture = {
      {{2, 1, 1, 1, -1, -1, -1, -1, -1}, 0, 0.870105267f},
      {{2, 1, 1, 2, -1, -1, -1, -1, -1}, 0, 0.822350144f},
      {{2, 1, 1, 3, -1, -1, -1, -1, -1}, 0, 0.689032793f},
      {{2, 1, 1, 4, -1, -1, -1, -1, -1}, 0, 0.511824667f},
      {{2, 2, 1, 1, -1, -1, -1, -1, -1}, 0, 0.813497484f},
      {{2, 2, 1, 2, -1, -1, -1, -1, -1}, 0, 0.768849194f},
      {{2, 2, 1, 3, -1, -1, -1, -1, -1}, 0, 0.644205332f},
      {{2, 2, 1, 4, -1, -1, -1, -1, -1}, 0, 0.478526115f},
      {{2, 2, 1, 5, -1, -1, -1, -1, -1}, 1, 0.408037215f},
      {{2, 3, 2, 4, -1, -1, -1, -1, -1}, 1, 0.691495657f},
      {{2, 3, 3, 1, -1, -1, -1, -1, -1}, 1, 0.556602418f},
      {{2, 3, 3, 3, -1, -1, -1, -1, -1}, 1, 0.804120362f},
      {{2, 3, 3, 4, -1, -1, -1, -1, -1}, 1, 0.800528824f},
      {{2, 3, 3, 5, -1, -1, -1, -1, -1}, 1, 0.702875137f},
      {{2, 3, 4, 1, -1, -1, -1, -1, -1}, 1, 0.568300307f},
      {{2, 3, 4, 2, -1, -1, -1, -1, -1}, 1, 0.727349699f},
      {{2, 3, 4, 3, -1, -1, -1, -1, -1}, 1, 0.821020305f},
      {{2, 3, 4, 4, -1, -1, -1, -1, -1}, 1, 0.817353308f},
      {{2, 4, 3, 3, -1, -1, -1, -1, -1}, 1, 0.803923905f},
      {{2, 4, 4, 3, -1, -1, -1, -1, -1}, 1, 0.820819676f},
      {{2, 4, 4, 4, -1, -1, -1, -1, -1}, 1, 0.817153573f},
      {{2, 4, 4, 5, -1, -1, -1, -1, -1}, 1, 0.717471898f},
  };
  // The computer's two templates as the 0..7 gen-0 file held them (seed 42), drives as they were.
  const std::array<float, 9> oldHungryExpected = {3.5163078f, 0.9414039f, 1.0845481f,
                                                  1.0312773f, 0.92557055f, 0.8145427f,
                                                  1.190466f,  0.9053036f, 1.0944557f};
  const std::array<float, 9> oldFullExpected = {3.60134f,   3.4980545f, 3.6655736f,
                                                3.4643645f, 3.569207f,  3.4232955f,
                                                3.313849f,  3.447295f,  3.5962691f};
  const float oldHungryWidth = 2.0375993f;
  const float oldFullWidth = 1.9950831f;
  const std::array<float, 8> oldHungryDrive = {0.9900603f, 1.0f, 0.98466766f, 0, 0, 0, 0, 0};

  evolab::Genome genome;
  std::string error;
  REQUIRE(evolab::loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json",
                                 genome, &error));
  const evolab::LocusGenes* c = nullptr;
  for (const evolab::LocusGenes& l : genome.loci) {
    if (l.locusId == evolab::kCampComputerId) {
      c = &l;
    }
    if (l.locusId != evolab::kCampComputerId && l.locusId != 0) {
      // One template: it always wins, on any pattern.
      CHECK(l.energyRegister.templates.size() <= 1u);
    }
  }
  REQUIRE(c != nullptr);
  const evolab::EnergyRegister& reg = c->energyRegister;
  REQUIRE(reg.templates.size() == 2u);
  // The mapping: every expected value and width is the old one times 9; drives are the seeds'
  // levels, within the spawn jitter's one level (D116; fx 2026-11-30: the spawn jitter is the
  // copy's, one level at the dial, where it was the old x 1 +- 3% of the old drives, rounded).
  for (std::size_t k = 0; k < 9; ++k) {
    CHECK(std::abs(reg.templates[0].expected[k] - 9.0f * oldHungryExpected[k]) < 1.0e-4f);
    CHECK(std::abs(reg.templates[1].expected[k] - 9.0f * oldFullExpected[k]) < 1.0e-4f);
  }
  CHECK(std::abs(reg.templates[0].width - 9.0f * oldHungryWidth) < 1.0e-4f);
  CHECK(std::abs(reg.templates[1].width - 9.0f * oldFullWidth) < 1.0e-4f);
  for (std::size_t s = 0; s < 8; ++s) {
    const int seedLevel = evolab::valveLevel(oldHungryDrive[s] > 0.0f ? 1.0f : 0.0f);
    CHECK(std::abs(static_cast<int>(reg.templates[0].drive[s]) - seedLevel) <= 1);
    CHECK(reg.templates[1].drive[s] <= 1);
  }
  // Every recorded pattern, each old level b read as the new level 9b.
  int same = 0;
  for (const Recorded& r : fixture) {
    evolab::stem::RegisterInputs inputs(9);
    for (std::size_t k = 0; k < 9; ++k) {
      if (r.inputs[k] >= 0) {
        inputs[k] = static_cast<std::uint8_t>(9 * r.inputs[k]);
      }
    }
    float match = 0.0f;
    const int best = evolab::stem::bestTemplate(reg, inputs, &match);
    INFO("pattern " << r.inputs[0] << "," << r.inputs[1] << "," << r.inputs[2] << ","
                    << r.inputs[3]);
    CHECK(best == r.winner);
    CHECK(std::abs(match - r.match) < 1.0e-5f);
    same += best == r.winner ? 1 : 0;
  }
  std::cout << "[signals 6] " << same << " of " << fixture.size()
            << " recorded computer patterns pick the same template after the rescale\n";
}

TEST_CASE("signals 7: the gen-0 kite in the cornucopia tank pays the price of change, and the "
          "world ledger drifts 0 on every tick",
          "[signal][cost][part][gate1]") {
  evolab::Genome genome;
  std::string error;
  REQUIRE(evolab::loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json",
                                 genome, &error));
  evolab::testsupport::CleanTank tank;
  const std::uint32_t id = tank.seedGenome(genome, 42);
  REQUIRE(id != 0);
  tank.feedbag.attach(id);
  constexpr int kTicks = 900;
  std::array<int, 5> switches{};
  int prev = -2;
  for (int t = 0; t < kTicks; ++t) {
    tank.step();
    const evolab::Organism* kite = tank.population.findById(id);
    REQUIRE(kite != nullptr);
    const int now = kite->findNode(evolab::kCampComputerId)->lastTemplate;
    switches[evolab::kCampComputerId] += prev != -2 && now != prev ? 1 : 0;
    prev = now;
  }
  const evolab::Organism* kite = tank.population.findById(id);
  for (const evolab::SkeletonNode& node : kite->nodes) {
    std::cout << "[signals 7] cell " << node.id << ": price of change paid "
              << node.changeCostPaidTotal << " over " << kTicks << " ticks ("
              << static_cast<double>(node.changeCostPaidTotal) / kTicks << " a tick)\n";
  }
  std::cout << "[signals 7] the computer switched template " << switches[evolab::kCampComputerId]
            << " times\n";
  CHECK(tank.auditBadTicks == 0u);
  CHECK(tank.ledgerBadCellTicks == 0u);
  for (const evolab::SkeletonNode& node : kite->nodes) {
    CHECK(node.alive);
  }
}
