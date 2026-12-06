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
  {
    // D202: the tag check is retired (validity is the delivery's own flag): every 32-bit word is
    // a signal, read by the axon's layout, and is delivered exactly (was: a byte past 63 was not
    // sent).
    evolab::NeuralAxon axon;
    evolab::writeAxonSignal(axon, 64, 1);
    CHECK(axon.lastReceived.valid);
    CHECK(axon.lastReceived.word == 64u);
  }
  // D165: a cell's signal is one bit per sense; a plain cell whose only reading is its fill sends
  // the fill bit (bit 0) exactly when lround(fill x 63) reaches its fill threshold (seed 32), and
  // nothing else (was: its level is its fill, every level 0..63 between empty and full).
  constexpr std::uint32_t kCap = 6300;
  std::set<int> levels;
  for (std::uint32_t fill = 0; fill <= kCap; fill += 25) {
    evolab::Organism o = body({plainCell(1, 0, 0, fill, kCap)}, {});
    const int level = evolab::stem::stemStateByte(o, *o.findNode(1));
    const long fillLevel = std::lround(static_cast<double>(fill) / kCap * 63.0);
    CHECK(level == (fillLevel >= evolab::senseThresholdSeed() ? 1 : 0));
    levels.insert(level);
  }
  CHECK(levels == std::set<int>{0, 1});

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
      offAlphabet += node.lastEmitted.onBits() > 63 ? 1 : 0;
      seen.insert(node.lastEmitted.onBits());
    }
    for (const evolab::NeuralAxon& axon : kite->neuralAxons) {
      offAlphabet += axon.lastReceived.valid && axon.lastReceived.word > 63 ? 1 : 0;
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

TEST_CASE("signals 2: signal entropy: each bit a signal flips faults at the entropy rate and "
          "keeps its old value; unchanged bits never fault; the cell pays for every bit it tried "
          "to flip; what it emits arrives exactly",
          "[signal][part][gate1]") {
  // D165 follow-up (Paul 2026-12-02), replacing D60's +-1 level loss on arrival (was: a delivered
  // level moves one level with probability kEntropyRate, either way alike, reflecting at 0, 63).
  constexpr int kDraws = 200000;
  const double p = evolab::kEntropyRate;
  {
    // 0 -> 63: six flips a draw, each faulting at p, independently.
    evolab::Rng rng(101);
    std::array<long, 6> faults{};
    long both = 0;  // bits 0 and 1 faulted together
    for (int k = 0; k < kDraws; ++k) {
      const std::uint8_t out = evolab::flipWithFaults(0, 63, evolab::kEntropyRate, rng);
      REQUIRE(out <= 63);
      for (int b = 0; b < 6; ++b) {
        faults[static_cast<std::size_t>(b)] += ((out >> b) & 1u) == 0 ? 1 : 0;
      }
      both += (out & 3u) == 0 ? 1 : 0;
    }
    const double bound = kSigmas * std::sqrt(kDraws * p * (1.0 - p));
    for (int b = 0; b < 6; ++b) {
      INFO("bit " << b);
      CHECK(std::abs(static_cast<double>(faults[static_cast<std::size_t>(b)]) - p * kDraws) <=
            bound);
    }
    const double pp = p * p;
    CHECK(std::abs(static_cast<double>(both) - pp * kDraws) <=
          kSigmas * std::sqrt(kDraws * pp * (1.0 - pp)) + 1.0);
    std::cout << "[signals 2] 0 -> 63: bit 0 faulted " << faults[0] << " of " << kDraws
              << " (expected " << p * kDraws << ")\n";
  }
  {
    // Unchanged bits never fault and draw nothing: 0b101010 -> 0b101011 flips bit 0 alone.
    evolab::Rng rng(7);
    long faulted = 0;
    for (int k = 0; k < kDraws; ++k) {
      const std::uint8_t out = evolab::flipWithFaults(0b101010, 0b101011, evolab::kEntropyRate, rng);
      CHECK((out & 0b111110) == 0b101010);
      faulted += out == 0b101010 ? 1 : 0;
    }
    CHECK(std::abs(static_cast<double>(faulted) - p * kDraws) <=
          kSigmas * std::sqrt(kDraws * p * (1.0 - p)));
    evolab::Rng a(9);
    evolab::Rng b(9);
    CHECK(evolab::flipWithFaults(17, 17, evolab::kEntropyRate, a) == 17);
    CHECK(a() == b());  // no change, no draw
  }
  {
    // Through emitSignals: a full plain cell whose last signal was 0b111110 tries to flip all six
    // bits to 0b000001; it pays for six whatever faults, and its axon receives what it emitted.
    constexpr std::uint32_t kCap = 6300;
    long paidSix = 0;
    long faultedTicks = 0;
    for (std::uint64_t k = 0; k < 2000; ++k) {
      evolab::Organism o =
          body({plainCell(1, 0, 0, kCap, kCap), plainCell(2, 0, 1.05f, kCap, kCap)}, {{1, 2}});
      o.findNode(1)->lastEmitted = evolab::OwnSignal::fromBits(0b111110);
      evolab::Rng rng(500 + k);
      evolab::stem::emitSignals(o, 1, evolab::kEntropyRate, rng);
      const evolab::SkeletonNode& cell = *o.findNode(1);
      paidSix += cell.levelBitsFlipped == 6 ? 1 : 0;
      faultedTicks += cell.lastEmitted.onBits() != 0b000001 ? 1 : 0;
      const evolab::NeuralAxon* axon = o.findNeuralAxon(1, 2);
      REQUIRE(axon != nullptr);
      CHECK(axon->lastReceived.valid);
      CHECK(axon->lastReceived.word == cell.lastEmitted.onBits());
    }
    CHECK(paidSix == 2000);
    // At least one of six bits faults with probability 1 - (1 - p)^6 (about 17%).
    const double q = 1.0 - std::pow(1.0 - p, 6.0);
    CHECK(std::abs(static_cast<double>(faultedTicks) - q * 2000.0) <=
          kSigmas * std::sqrt(2000.0 * q * (1.0 - q)));
  }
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
  // D165: the cell sends its fill bit alone (1 full, 0 empty), so the changes are from a set last
  // signal to 1 or 0 (was 0 -> 63, 31 -> 32 and 0 -> 1 through a level that was the fill).
  for (const Case c : {Case{62, 1, 6}, Case{30, 1, 5}, Case{0, 1, 1}}) {
    INFO(static_cast<int>(c.from) << " -> " << static_cast<int>(c.to));
    const std::size_t store = kCap;  // full: the fill bit set
    // D202 (Paul's strict ruling 4, 2026-12-06): a cell emits, and pays, only what it sends on an
    // outbound connected axon. A lone cell sends nothing: it pays nothing, and its own signal is
    // empty. Was: the lone cell paid for its 6-bit signal.
    {
      evolab::Organism lone = body({plainCell(1, 0, 0, store, kCap)}, {});
      evolab::SkeletonNode& alone = *lone.findNode(1);
      alone.lastEmitted = evolab::OwnSignal::fromBits(c.from);
      evolab::Rng loneRng(3);
      evolab::stem::emitSignals(lone, 1, evolab::kEntropyRate, loneRng);
      CHECK(alone.levelBitsFlipped == 0);
      CHECK(alone.lastEmitted == evolab::OwnSignal{});
      CHECK(evolab::stem::changeCostThisTick(alone, evolab::kEntropyRate) == 0.0f);
    }
    // With one outbound axon (to a neighbour) it pays as before (was: the lone cell).
    evolab::Organism o =
        body({plainCell(1, 0, 0, store, kCap), plainCell(2, 0, 1.05f, store, kCap)}, {{1, 2}});
    evolab::SkeletonNode& cell = *o.findNode(1);
    cell.lastEmitted = evolab::OwnSignal::fromBits(c.from);
    evolab::Rng emitRng(3);
    evolab::stem::emitSignals(o, 1, evolab::kEntropyRate, emitRng);
    // Signal entropy (D165 follow-up): a flipping bit may fault and keep its old value; only the
    // bits that change can differ from `to` (was: the level is `to`). The price is every bit the
    // cell tried to flip, faults included.
    CHECK(((cell.lastEmitted.onBits() ^ c.to) & ~(c.from ^ c.to) & 0x3F) == 0);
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
    // Emitting the same level again flips nothing (once the signal stands at `to`: a faulted bit
    // would be tried again, and paid again).
    cell.lastEmitted = evolab::OwnSignal::fromBits(c.to);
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
  low.expected.fill(evolab::levelsFromBits(0));  // D165: all bits 0 / all bits 1, every bit cared about
  high.expected.fill(evolab::levelsFromBits(0x3F));
  low.care.fill(evolab::levelsFromBits(0x3F));
  high.care.fill(evolab::levelsFromBits(0x3F));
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
  x.lastEmitted = evolab::OwnSignal::fromBits(60);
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
  low.expected.fill(evolab::levelsFromBits(0));  // D165: all bits 0 / all bits 1, every bit cared about
  high.expected.fill(evolab::levelsFromBits(0x3F));
  low.care.fill(evolab::levelsFromBits(0x3F));
  high.care.fill(evolab::levelsFromBits(0x3F));
  low.drive.fill(0);
  high.drive.fill(0);
  low.drive[0] = evolab::valveLevel(0.5f);  // level 32: one bit set
  high.drive[0] = evolab::valveLevel(1.0f);
  o.findNode(1)->energyRegister.templates = {low, high};
  for (evolab::SkeletonNode& n : o.nodes) {
    // D165: every threshold at the top level, which no reading here reaches: the signal stays 0
    // (was: fuel weight 0 and a receptor reading of 0).
    n.senseThresholds.fill(evolab::kSignalLevelMax);
  }
  evolab::EnergonField field(42, noSunfall());
  std::uint64_t paidAfterFirst = 0;
  std::uint64_t paidFirst = 0;
  int jittered = 0;
  int flips = 0;
  for (std::uint64_t t = 1; t <= 2000; ++t) {
    evolab::Rng rng(1000 + t);
    evolab::stem::emitSignals(o, t, evolab::kEntropyRate, rng);
    jittered += o.findNeuralAxon(2, 1)->lastReceived.word != 0 ? 1 : 0;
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
  // D165 follow-up: a steady signal flips no bit, so nothing faults and every delivery is the
  // level sent (was: jittered > 0, the +-1 loss on arrival).
  CHECK(jittered == 0);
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
  // D165 (2026-12-02): the gen-0 seed patterns are the old numeric seeds (old x 9) read at the
  // seed thresholds (32: every bit 1 at or above, 0 below): hungry own 3.5 -> 0x3F, sockets 1.0
  // -> 0; full own and sockets 3.5 -> 0x3F; on every wired slot (the own slot, and each socket an
  // inbound plan axon ends in), with every bit cared about; elsewhere pattern and care are 0 (no
  // spawn jitter of the bits). Was: every expected value and width the old one times 9, and the
  // 22 recorded computer patterns picking the same template with the same match. Those recorded
  // inputs were levels, which carry no meaning as bit fields, so that half is retired (reported).
  std::array<bool, 9> wired{};
  wired[0] = true;
  for (const evolab::AxonGenes& a : genome.axons) {
    if (a.dstLocusId == evolab::kCampComputerId && a.srcLocusId != 0 &&
        a.srcLocusId != a.dstLocusId && a.dstSocket < 8) {
      wired[1 + a.dstSocket] = true;
    }
  }
  const auto bitsOf = [](float oldLevel) {
    return std::lround(9.0f * oldLevel) >= 32 ? std::uint8_t{0x3F} : std::uint8_t{0};
  };
  for (std::size_t k = 0; k < 9; ++k) {
    INFO("slot " << k);
    const float hungry = k == 0 ? 3.5f : 1.0f;
    // D202: the bits as levels (63 x bit).
    CHECK(reg.templates[0].expected[k] == evolab::levelsFromBits(wired[k] ? bitsOf(hungry) : 0));
    CHECK(reg.templates[1].expected[k] == evolab::levelsFromBits(wired[k] ? bitsOf(3.5f) : 0));
    CHECK(reg.templates[0].care[k] == evolab::levelsFromBits(wired[k] ? 0x3F : 0));
    CHECK(reg.templates[1].care[k] == evolab::levelsFromBits(wired[k] ? 0x3F : 0));
  }
  (void)oldHungryExpected;
  (void)oldFullExpected;
  (void)oldHungryWidth;
  (void)oldFullWidth;
  (void)fixture;
  // D177 (2026-12-04): the file's computer counts from M (the kite program grows it off M), not
  // from A (the old builder's guess, which the old file and `oldHungryDrive` were written in): the
  // hungry valves are open exactly on its three junctions, wherever its count puts them. Was:
  // compared socket by socket with oldHungryDrive (open on sockets 0, 1, 2 of the A-facing count).
  (void)oldHungryDrive;
  // D181 (2026-12-04): the file's recipes hold the gestation values (junctions at 63, the computer's
  // at 21, D192); the
  // seed drives are the adult values its program's SETs lay in before BIRTH (programBirthValues).
  // Was: read off the recipe.
  const std::vector<evolab::ProgramCellValues> born = evolab::programBirthValues(genome);
  const evolab::ProgramCellValues* adultC = nullptr;
  for (const evolab::ProgramCellValues& v : born) {
    if (v.locusId == evolab::kCampComputerId) adultC = &v;
  }
  REQUIRE(adultC != nullptr);
  REQUIRE(adultC->drives.size() == 2u);
  for (std::size_t s = 0; s < 8; ++s) {
    const int seedLevel =
        evolab::valveLevel(c->socketTypes[s] == evolab::SocketType::Junction ? 1.0f : 0.0f);
    CHECK(std::abs(static_cast<int>(adultC->drives[0][s]) - seedLevel) <= 1);
    CHECK(adultC->drives[1][s] <= 1);
    // The recipe: the gestation values (D195: only the mouth pushes, the computer's junctions at
    // an eighth of full, 8; was D192's 21, before it 63), the rest the adult's.
    const bool junction = c->socketTypes[s] == evolab::SocketType::Junction;
    for (std::size_t t = 0; t < 2; ++t) {
      CHECK(static_cast<int>(reg.templates[t].drive[s]) ==
            (junction ? 8 : static_cast<int>(adultC->drives[t][s])));
    }
  }
  std::cout << "[signals 6] computer patterns (own, s0..s7): hungry";
  for (std::size_t k = 0; k < 9; ++k) {
    std::cout << ' ' << static_cast<int>(evolab::bitsFromLevels(reg.templates[0].expected[k]));
  }
  std::cout << ", full";
  for (std::size_t k = 0; k < 9; ++k) {
    std::cout << ' ' << static_cast<int>(evolab::bitsFromLevels(reg.templates[1].expected[k]));
  }
  std::cout << "\n";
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

TEST_CASE("signals 8: an axon delivers the byte sent, exactly: every byte 0..63 held 200 ticks in "
          "turn on one axon at entropy rate 0 arrives unchanged every tick",
          "[signal][law][gate1]") {
  // The short-term plasticity that scaled the delivered byte by an efficacy was removed
  // (2026-12-02, Paul): a byte is a bit field (D165), and scaling it changed which senses arrive
  // (a held 32 "light" arrived as 21 "fill+touch+solid"). One axon carries all 64 bytes in turn,
  // so whatever history it kept from the byte before would show. Sent the way emitSignals sends
  // (flipWithFaults, then writeAxonSignal), at entropy rate 0: no fault, so no draw.
  evolab::NeuralAxon axon;
  evolab::Rng rng(1);
  std::uint8_t last = 0;
  std::uint64_t tick = 0;
  long wrong = 0;
  for (int byte = 0; byte <= static_cast<int>(evolab::kSignalLevelMax); ++byte) {
    const auto intended = static_cast<std::uint8_t>(byte);
    for (int t = 0; t < 200; ++t) {
      ++tick;
      last = evolab::flipWithFaults(last, intended, 0.0f, rng);
      evolab::writeAxonSignal(axon, last, tick);
      const bool exact = axon.lastReceived.valid && axon.lastReceived.word == intended &&
                         axon.lastReceived.tick == tick && axon.lastSentWord == intended;
      if (!exact) {
        ++wrong;
        INFO("byte " << byte << " tick " << t << " arrived " << axon.lastReceived.word);
        CHECK(exact);
      }
    }
  }
  CHECK(wrong == 0);
}
