// Emission physics (venting rework, 2026-11-29): costs are entropy; what leaves the body leaves
// through its sockets.
//
//   D107  every cost and every conversion's dial loss leaves the ledger as entropy (one line, no
//         carrier); entropy applies to every operation, emission included (kEntropyRate of what
//         an emission moves). There is no excretion at the cell.
//   D71   a vent with drive d moves d x kAxonChannelCapacity units of its cell's store a tick; a
//         closed vent (drive 0) is sealed; an axon in the socket carries the drive instead.
//   D73   the units leave as bytes in the winning template's 3-byte emission pattern, cyclically
//         from where the cell's last emission left off; their value is the units' value exactly
//         (stochastically rounded). A vent's tick of tape leaves as compact pellets of up to
//         kEnergonMaxBytesPerBlob (64) bytes, each one byte pitch long whatever its byte count,
//         the first at the socket point, each further one a pitch further out. Gen-0 (1, 1, 1).
//   D70   a sac has no wall: it leaks kEntropyRate of its contents a tick at its socket.
//   D74   a flagellum spends d x kAxonChannelCapacity units as work (entropy); 2% of them is
//   D103  thrust away from the socket while wet, and the wake parcel behind the socket takes the
//         equal and opposite impulse (the free strings there move with it). No energon wake.
//   D101  an open axon is an open pipe: what is pushed into it pays its length's hop loss and the
//   D102  emission's dial, and leaves at its tip as tape (no thrust).
//   D108  every free string decays at one rate, whatever made it; a byte that rots to 0 no longer
//   D139  exists and splits its string there. The rot (2026-11-30): every tick every byte of every
//         free string, wet or dry, loses max(1, kEntropyRate of its value): exactly 1 at or
//         below 1 / kEntropyRate, the share stochastically rounded above it.

#include "sim/AxonBones.hpp"
#include "sim/AxonGrowth.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonInformation.hpp"
#include "sim/EnergonString.hpp"
#include "sim/Genome.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemBinding.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"
#include "support/GenomeDerived.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <optional>
#include <vector>

namespace {

using evolab::EmissionKind;
using evolab::EmissionParcel;
using evolab::NeuronType;
using evolab::RegisterTemplate;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
const double kU0 = static_cast<double>(evolab::kStorageUnitFieldValue);

evolab::EnergonConfig noSupply() {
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

// An undifferentiated cell at (x, z), counting from north (frame turn 0, right-handed), every
// socket a vent, no taste.
evolab::SkeletonNode cellAt(std::uint32_t id, float x, float z, std::size_t store) {
  evolab::SkeletonNode node;
  node.id = id;
  node.neuron = NeuronType::None;
  node.alive = true;
  node.worldX = x;
  node.worldZ = z;
  node.tasteRadiusFactor = 0.0f;
  node.socketTypes = evolab::allVents();
  node.stemStoreCapacity = 1000000;
  node.store.assign(store, evolab::kNeuronConfidenceNeutral);
  node.ledgerBirthIn = store;
  return node;
}

evolab::Organism bodyOf(const std::vector<evolab::SkeletonNode>& cells) {
  evolab::Organism o;
  o.id = 1;
  o.alive = true;
  o.nodes = cells;
  o.rootNodeId = cells.front().id;
  for (const evolab::SkeletonNode& n : o.nodes) {
    o.ledgerEndowment += n.store.size();
  }
  return o;
}

// One template that always wins, driving the given sockets, with the given emission pattern.
RegisterTemplate venting(std::initializer_list<std::pair<int, float>> drives,
                         std::array<float, evolab::kEmissionPatternBytes> pattern) {
  RegisterTemplate t;
  t.care.fill(evolab::levelsFromBits(0));  // D165: cares about no bit (a lone template wins anyway)
  for (const auto& [s, d] : drives) {
    t.drive[static_cast<std::size_t>(s)] = evolab::valveLevel(d);  // its level (D116)
  }
  t.emission = pattern;
  return t;
}

std::vector<const EmissionParcel*> parcelsOf(const evolab::Organism& o, EmissionKind kind) {
  std::vector<const EmissionParcel*> out;
  for (const EmissionParcel& p : o.emissions) {
    if (p.kind == kind) {
      out.push_back(&p);
    }
  }
  return out;
}

std::uint64_t sumOf(const std::vector<std::uint8_t>& bytes) {
  std::uint64_t v = 0;
  for (std::uint8_t b : bytes) {
    v += b;
  }
  return v;
}

// A wet site with open water all round (or a dry one), in a still world.
std::optional<std::pair<float, float>> findSite(const evolab::BarrenWorld& world, bool wet,
                                                float clearance) {
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * kCell * 0.5f;
  for (float x = -half + clearance; x <= half - clearance; x += kCell) {
    for (float z = -half + clearance; z <= half - clearance; z += kCell) {
      bool ok = true;
      for (int i = 0; i < 16 && ok; ++i) {
        const float a = static_cast<float>(i) * 6.2831853f / 16.0f;
        for (float r = 0.0f; r <= clearance && ok; r += 0.5f * kCell) {
          ok = world.isWetWorld(x + std::sin(a) * r, z + std::cos(a) * r, kCell) == wet;
        }
      }
      if (ok) {
        return std::make_pair(x, z);
      }
    }
  }
  return std::nullopt;
}

evolab::SkeletonNode& actuatorOf(evolab::Organism& o) {
  for (evolab::SkeletonNode& n : o.nodes) {
    if (n.neuron == NeuronType::Actuator) {
      return n;
    }
  }
  FAIL("no actuator");
  return o.nodes.front();
}

// A gen-0 kite at (x, z) facing `yaw`, every template's drives zero but the actuator's flagellum
// socket at `flagellumDrive`; returns the flagellum socket (read off its socket types).
std::uint8_t kiteDrivingOnlyItsFlagellum(evolab::Organism& kite, const evolab::BarrenWorld& world,
                                         float x, float z, float yaw, float flagellumDrive) {
  evolab::Rng rng = evolab::chaosSpawnRng(7, evolab::kChaosSaltCamper);
  kite = evolab::makeCamperOrganism(1, x, z, 0.0f, 4000, world.tickCount(),
                                    evolab::nominalBoneLength(kCell), yaw);
  kite.finalizeSpawn(evolab::kEntropyRate, rng);
  evolab::initializeArticulatedSpawnPose(kite, world, kCell, kHeight, yaw);
  kite.disableTideAdvection = true;
  std::uint8_t flagellum = evolab::kNoSocket;
  for (evolab::SkeletonNode& n : kite.nodes) {
    for (RegisterTemplate& t : n.energyRegister.templates) {
      t.drive.fill(0.0f);
    }
    if (n.neuron != NeuronType::Actuator) {
      continue;
    }
    // The actuator holds plenty (booked as endowment, so the ledger balances).
    n.store.insert(n.store.end(), 2000, evolab::kNeuronConfidenceNeutral);
    n.ledgerBirthIn += 2000;
    kite.ledgerEndowment += 2000;
    for (std::size_t s = 0; s < n.socketTypes.size(); ++s) {
      if (n.socketTypes[s] == evolab::SocketType::Flagellum) {
        flagellum = static_cast<std::uint8_t>(s);
      }
    }
    REQUIRE(flagellum != evolab::kNoSocket);
    for (RegisterTemplate& t : n.energyRegister.templates) {
      t.drive[flagellum] = evolab::valveLevel(flagellumDrive);  // its level (D116)
    }
  }
  return flagellum;
}

}  // namespace

TEST_CASE("emission 1: a vent moves drive x bandwidth units, pays the dial as entropy, and the "
          "rest leaves as tape in the pattern, its value the units' value exactly",
          "[emission][vent][part][gate1]") {
  evolab::SimConfig config;
  const evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const std::array<float, 3> pattern{60.0f, 120.0f, 200.0f};
  const std::array<std::uint8_t, 3> bytes{60, 120, 200};
  evolab::Organism o = bodyOf({cellAt(1, 0.0f, 0.0f, 200000)});
  constexpr int kSocket = 2;  // east, in the fixture's own count
  const float drive = 0.25f;
  // The valve is a level (D116): 0.25 is level 16, a drive of 16 / 63 = 0.254.
  const float applied = evolab::valveDrive(evolab::valveLevel(drive));
  o.nodes.front().energyRegister.templates = {venting({{kSocket, drive}}, pattern)};
  evolab::EnergonField field(3, noSupply());
  evolab::Rng rng(5);
  const std::int64_t energy0 = evolab::stem::organismEnergy(o);
  std::uint64_t movedTotal = 0;
  std::uint64_t dialTotal = 0;
  constexpr int kTicks = 400;
  for (int t = 1; t <= kTicks; ++t) {
    const std::uint8_t phase = o.nodes.front().emissionPhase;
    const std::size_t store = o.nodes.front().store.size();
    const std::uint64_t entropy = o.ledgerEntropy;
    evolab::stem::push(o, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
    const auto tapes = parcelsOf(o, EmissionKind::Tape);
    REQUIRE(tapes.size() == 1);  // one tape a tick for the one vent
    const EmissionParcel& tape = *tapes.front();
    CHECK(tape.socket == kSocket);
    const std::uint64_t moved = store - o.nodes.front().store.size();
    const std::uint64_t dial = o.ledgerEntropy - entropy;
    // What left the cell is the dial's share (entropy) plus the tape's units.
    CHECK(moved == dial + tape.units);
    CHECK(static_cast<double>(dial) >=
          std::floor(static_cast<double>(moved) * evolab::kEntropyRate));
    CHECK(static_cast<double>(dial) <=
          std::ceil(static_cast<double>(moved) * evolab::kEntropyRate));
    // Value is energy, exactly: the bytes' sum is the units' value, rounded either way.
    const double value = static_cast<double>(tape.units) * kU0;
    const double sum = static_cast<double>(sumOf(tape.tape));
    CHECK(sum >= std::floor(value));
    CHECK(sum <= std::ceil(value));
    // In pattern order, from where the last tick's tape ended; only the last byte may be cut.
    for (std::size_t i = 0; i < tape.tape.size(); ++i) {
      const std::uint8_t p = bytes[(phase + i) % 3];
      if (i + 1 < tape.tape.size()) {
        CHECK(tape.tape[i] == p);
      } else {
        CHECK(tape.tape[i] >= 1);
        CHECK(tape.tape[i] <= p);
      }
    }
    CHECK(o.nodes.front().emissionPhase == (phase + tape.tape.size()) % 3);
    movedTotal += moved;
    dialTotal += dial;
    // Into the water: the bytes as strings from the socket outward, value for value.
    const std::uint64_t valueBefore = field.freeValue();
    const std::uint64_t toFieldBefore = o.ledgerReleasedToField;
    const float yaw = tape.yaw;
    const auto expectedTape = tape.tape;
    const std::uint64_t units = tape.units;
    evolab::stem::releaseEmissions(o, world, field, rng);
    CHECK(o.emissions.empty());
    CHECK(o.ledgerReleasedToField - toFieldBefore == units);
    CHECK(field.freeValue() - valueBefore == sumOf(expectedTape));
    REQUIRE(!field.blobs().empty());
    const evolab::EnergonBlob& first = field.blobs().front();
    CHECK(first.tailX == Catch::Approx(std::sin(yaw) * 0.5f * kCell).margin(1e-4));
    CHECK(first.tailZ == Catch::Approx(std::cos(yaw) * 0.5f * kCell).margin(1e-4));
    CHECK(((first.headX - first.tailX) * std::sin(yaw) + (first.headZ - first.tailZ) * std::cos(yaw)) >
          0.0f);  // outward
    field.clear();
  }
  const double perTick = static_cast<double>(movedTotal) / kTicks;
  const double dialRate = static_cast<double>(dialTotal) / static_cast<double>(movedTotal);
  std::cout << "[emission 1] drive=" << drive << " units/tick=" << perTick
            << " expected=" << applied * evolab::kAxonChannelCapacity << " dial=" << dialRate << '\n';
  CHECK(perTick == Catch::Approx(applied * evolab::kAxonChannelCapacity).margin(0.25));
  CHECK(dialRate == Catch::Approx(evolab::kEntropyRate).margin(0.005));
  CHECK(evolab::stem::organismEnergy(o) == energy0);
  CHECK(evolab::stem::organismLedgerDrift(o) == 0);
  CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);

  SECTION("a vent's tape leaves as compact pellets: up to 64 bytes each, one pitch long, each "
          "further one a pitch further out") {
    evolab::Organism big = bodyOf({cellAt(1, 0.0f, 0.0f, 200000)});
    // A dim pattern lays many bytes: 62 units x 14.2 of value in bytes of 2, 4 and 6 (~220).
    big.nodes.front().energyRegister.templates = {venting({{kSocket, 1.0f}}, {2, 4, 6})};
    evolab::EnergonField water(3, noSupply());
    evolab::stem::push(big, 1, evolab::kEntropyRate, rng);
    const auto tapes = parcelsOf(big, EmissionKind::Tape);
    REQUIRE(tapes.size() == 1);
    const std::vector<std::uint8_t> tape = tapes.front()->tape;
    const float yaw = tapes.front()->yaw;
    const float sx = tapes.front()->x;
    const float sz = tapes.front()->z;
    REQUIRE(tape.size() > 3u * static_cast<std::size_t>(evolab::kEnergonMaxBytesPerBlob));
    evolab::stem::releaseEmissions(big, world, water, rng);
    std::size_t matched = 0;
    std::vector<const evolab::EnergonBlob*> pellets;
    for (const evolab::EnergonBlob& blob : water.blobs()) {
      const std::size_t n = static_cast<std::size_t>(blob.remaining);
      REQUIRE(matched + n <= tape.size());
      CHECK(std::equal(blob.bytes, blob.bytes + n,
                       tape.begin() + static_cast<std::ptrdiff_t>(matched)));
      pellets.push_back(&blob);
      matched += n;
    }
    CHECK(matched == tape.size());
    REQUIRE(pellets.size() == 4);
    const float pitch = kCell * evolab::kEnergonSegmentUnitFactor;
    CHECK(pellets[0]->tailX == Catch::Approx(sx).margin(1e-4));
    CHECK(pellets[0]->tailZ == Catch::Approx(sz).margin(1e-4));
    for (std::size_t i = 0; i < pellets.size(); ++i) {
      INFO("pellet " << i);
      CHECK(pellets[i]->remaining ==
            (i + 1 < pellets.size() ? evolab::kEnergonMaxBytesPerBlob
                                    : static_cast<int>(tape.size()) - 3 * evolab::kEnergonMaxBytesPerBlob));
      const float hx = pellets[i]->headX - pellets[i]->tailX;
      const float hz = pellets[i]->headZ - pellets[i]->tailZ;
      CHECK(std::hypot(hx, hz) == Catch::Approx(pitch).margin(1e-4));  // whatever its byte count
      CHECK(hx * std::sin(yaw) + hz * std::cos(yaw) == Catch::Approx(pitch).margin(1e-4));  // outward
      if (i > 0) {
        CHECK(pellets[i]->tailX == Catch::Approx(pellets[i - 1]->headX).margin(1e-4));
        CHECK(pellets[i]->tailZ == Catch::Approx(pellets[i - 1]->headZ).margin(1e-4));
      }
    }
    // Full pellets touch end to end but cannot ligate (together they would pass the cap).
    CHECK(water.ligateTouchingStrings(kCell) == 0);
  }

  SECTION("gen-0 (1, 1, 1): the darkest grey that exists, about 14 bytes per unit, no zero") {
    evolab::Organism grey = bodyOf({cellAt(1, 0.0f, 0.0f, 200000)});
    grey.nodes.front().energyRegister.templates = {venting({{kSocket, 0.25f}}, {1, 1, 1})};
    std::uint64_t units = 0;
    std::uint64_t count = 0;
    for (int t = 1; t <= 50; ++t) {
      evolab::stem::push(grey, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
      for (const EmissionParcel* p : parcelsOf(grey, EmissionKind::Tape)) {
        units += p->units;
        count += p->tape.size();
        for (std::uint8_t b : p->tape) {
          CHECK(b == 1);
        }
        CHECK(p->tape.size() == sumOf(p->tape));
      }
      grey.emissions.clear();
    }
    const double perUnit = static_cast<double>(count) / static_cast<double>(units);
    std::cout << "[emission 1] gen-0 grey: bytes/unit=" << perUnit << " (units x " << kU0 << ")\n";
    CHECK(perUnit == Catch::Approx(kU0).margin(0.05));
  }
}

TEST_CASE("emission 2: a sealed vent emits nothing; an axon in a vent carries the drive instead",
          "[emission][vent][part][gate1]") {
  evolab::Organism o = bodyOf({cellAt(1, 0.0f, 0.0f, 5000)});
  o.nodes.front().energyRegister.templates = {venting({}, {200, 200, 200})};
  evolab::Rng rng(3);
  for (int t = 1; t <= 50; ++t) {
    evolab::stem::push(o, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
  }
  CHECK(o.emissions.empty());
  CHECK(o.nodes.front().store.size() == 5000u);
  CHECK(o.ledgerEntropy == 0u);

  // Two cells, the axon 1 -> 2 out of 1's socket 0 (north), a vent by type: the drive on it goes
  // along the axon (D71: an axon in a socket carries the drive whatever the type), not out.
  evolab::Organism pair = bodyOf({cellAt(1, 0.0f, 0.0f, 5000), cellAt(2, 0.0f, 1.05f, 0)});
  evolab::NeuralAxon axon = evolab::makeDevelopmentalAxon(1, 2);
  axon.srcSocket = 0;
  axon.dstSocket = 4;
  axon.feedWeight = axon.feedWeightGene = 0.5f;
  pair.addNeuralAxon(axon);
  REQUIRE(pair.findNode(1)->socketTypes[0] == evolab::SocketType::Vent);
  pair.findNode(1)->energyRegister.templates = {venting({{0, 1.0f}}, {200, 200, 200})};
  evolab::stem::push(pair, 1, evolab::kEntropyRate, rng);
  CHECK(parcelsOf(pair, EmissionKind::Tape).empty());
  CHECK(pair.neuralAxons.front().lastCarriedBytes > 0u);
}

TEST_CASE("emission 3: a leaky sac loses kEntropyRate of its contents a tick at its socket",
          "[emission][sac][part][gate1]") {
  evolab::SimConfig config;
  const evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  evolab::Organism o = bodyOf({cellAt(1, 0.0f, 0.0f, 100)});
  o.nodes.front().socketTypes[3] = evolab::SocketType::BudSite;
  o.nodes.front().energyRegister.templates = {venting({}, {1, 1, 1})};
  evolab::BudSac sac;
  sac.cellId = 1;
  sac.socket = 3;
  sac.store.assign(1000, evolab::kNeuronConfidenceNeutral);
  o.sacs.push_back(sac);
  o.ledgerEndowment += 1000;
  REQUIRE(evolab::stem::organismLedgerDrift(o) == 0);
  evolab::Rng rng(1);
  evolab::stem::push(o, 1, evolab::kEntropyRate, rng);
  REQUIRE(o.sacs.size() == 1);
  CHECK(o.sacs.front().store.size() == 970u);  // 3% of 1000
  CHECK(o.lastSacLeakUnits == 30u);
  const auto leaks = parcelsOf(o, EmissionKind::SacLeak);
  REQUIRE(leaks.size() == 1);
  CHECK(leaks.front()->units == 30u);
  CHECK(leaks.front()->socket == 3);
  // At the socket on the cell's surface.
  const float yaw = evolab::stem::socketWorldYaw(o, o.nodes.front(), 3);
  CHECK(leaks.front()->x == Catch::Approx(std::sin(yaw) * 0.5f * kCell).margin(1e-4));
  CHECK(leaks.front()->z == Catch::Approx(std::cos(yaw) * 0.5f * kCell).margin(1e-4));
  CHECK(evolab::stem::organismLedgerDrift(o) == 0);
  // Released as every release is: hot bytes (255) and one partial byte, the units' value by
  // stochastic rounding (stem::unitsToFieldValue; fx 2026-11-30: was the floor, the remainder
  // booked as entropy).
  evolab::EnergonField water(3, noSupply());
  evolab::stem::releaseEmissions(o, world, water, rng);
  std::vector<std::uint8_t> released;
  for (const evolab::EnergonBlob& b : water.blobs()) {
    released.insert(released.end(), b.bytes, b.bytes + b.remaining);
  }
  std::cout << "[emission 3] a leak of 30 units released as bytes:";
  for (std::uint8_t b : released) {
    std::cout << ' ' << static_cast<int>(b);
  }
  std::cout << '\n';
  CHECK((sumOf(released) == static_cast<std::uint64_t>(std::floor(30.0 * kU0)) ||
         sumOf(released) == static_cast<std::uint64_t>(std::ceil(30.0 * kU0))));
  // As pellets (Paul 2026-11-29: the shape only): one byte pitch each, the first at the socket.
  {
    const float pitch = kCell * evolab::kEnergonSegmentUnitFactor;
    REQUIRE(!water.blobs().empty());
    CHECK(water.blobs().front().tailX == Catch::Approx(std::sin(yaw) * 0.5f * kCell).margin(1e-4));
    CHECK(water.blobs().front().tailZ == Catch::Approx(std::cos(yaw) * 0.5f * kCell).margin(1e-4));
    for (const evolab::EnergonBlob& b : water.blobs()) {
      CHECK(std::hypot(b.headX - b.tailX, b.headZ - b.tailZ) == Catch::Approx(pitch).margin(1e-4));
    }
  }
  CHECK(evolab::stem::organismLedgerDrift(o) == 0);

  // D146 (2026-11-30): a trickle is laid down as placenta tissue as it arrives (less the
  // conversion's entropy share) and does not leak; it no longer settles at 0.97 d / 0.03 loose.
  // Below the placenta's price nothing is loose. The tissue pays its upkeep x the fraction built
  // first from the inflow (B with resorption), so it grows as db/dt = 0.97 (d - u b / P).
  evolab::Organism fed = bodyOf({cellAt(1, 0.0f, 0.0f, 400000)});
  fed.nodes.front().socketTypes[3] = evolab::SocketType::BudSite;
  fed.fruiting.placenta.storeCapacity = 1.0e6f;
  fed.nodes.front().energyRegister.templates = {venting({{3, 0.25f}}, {1, 1, 1})};
  for (int t = 1; t <= 600; ++t) {
    evolab::stem::push(fed, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
    fed.emissions.clear();  // the water is not the point here
  }
  REQUIRE(fed.sacs.size() == 1);
  // The drive as its valve level gives it (D116: 0.25 is level 16, 16 / 63).
  const double inflow = static_cast<double>(evolab::valveDrive(evolab::valveLevel(0.25f))) *
                        evolab::stem::sacFeedBandwidth(fed);
  const double delivered =
      inflow *
      (1.0 - evolab::stem::hopLossRate(evolab::placentaBoneLength(fed), evolab::kEntropyRate));
  const std::uint32_t price = evolab::placentaBuildBytes(fed.fruiting, evolab::kEntropyRate);
  std::cout << "[emission 3] trickle " << delivered << "/tick: tissue " << fed.sacs.front().built
            << " loose " << fed.sacs.front().store.size() << " of a placenta price " << price
            << '\n';
  const double upkeep = evolab::placentaUpkeepPerTick(fed.fruiting, evolab::kEntropyRate);
  const double keep = static_cast<double>(price) * delivered / upkeep;  // where it would settle
  const double expected =
      keep * (1.0 - std::exp(-(1.0 - evolab::kEntropyRate) * upkeep * 600.0 /
                             static_cast<double>(price)));
  std::cout << "[emission 3] expected tissue " << expected << " (upkeep " << upkeep << ")\n";
  REQUIRE(fed.sacs.front().built < price);
  CHECK(fed.sacs.front().store.empty());
  CHECK(static_cast<double>(fed.sacs.front().built) == Catch::Approx(expected).epsilon(0.02));
  CHECK(fed.nodes.front().ledgerSpent == 0u);  // the budding cell does not pay the upkeep
}

TEST_CASE("emission 4: every cost is entropy, not excretion; the world: both ledgers exact every "
          "tick, vents in, decay out",
          "[emission][ledger][law][gate1]") {
  SECTION("unit: a kite's upkeep is entropy and leaves nothing in the water") {
    evolab::Rng spawn = evolab::chaosSpawnRng(7, evolab::kChaosSaltCamper);
    evolab::Organism kite = evolab::makeCamperOrganism(1, 0.0f, 0.0f, 0.0f, 4000, 0,
                                                       evolab::nominalBoneLength(kCell), 0.0f);
    kite.finalizeSpawn(evolab::kEntropyRate, spawn);
    evolab::EnergonField field(3, noSupply());
    evolab::Rng rng(2);
    std::uint64_t spentBefore = 0;
    for (const evolab::SkeletonNode& n : kite.nodes) {
      spentBefore += n.ledgerSpent;
    }
    const std::uint64_t entropy = kite.ledgerEntropy;
    evolab::stem::payUpkeep(kite, field, evolab::kEntropyRate, rng);
    std::uint64_t spent = 0;
    for (const evolab::SkeletonNode& n : kite.nodes) {
      spent += n.ledgerSpent;
    }
    CHECK(spent > spentBefore);
    CHECK(kite.ledgerEntropy - entropy == spent - spentBefore);
    CHECK(kite.emissions.empty());       // no excretion at the cell (D107)
    CHECK(field.activeCount() == 0);
    CHECK(evolab::stem::organismLedgerDrift(kite) == 0);
  }

  SECTION("world: 12 gen-0 campers, 600 ticks: both ledgers exact every tick") {
    evolab::SimConfig config;
    config.seed = 7;
    config.camperCount = 12;
    evolab::BarrenWorld world(config.seed, config.resolution, evolab::makeTideFromConfig(config));
    evolab::DayCycle dayCycle(static_cast<float>(evolab::kTicksPerDay));
    evolab::EnergonConfig ec;
    ec.supply = evolab::kSupplySeed;
    ec.maxBytes = evolab::energonByteCap(4000);
    evolab::EnergonField energon(config.seed, ec);
    evolab::CellPopulation cells;
    cells.seedCampers(world, kCell, kHeight, config.camperCount, config.seed);
    const std::uint64_t value0 = energon.freeValue();
    int driftTicks = 0;
    int fieldTicks = 0;
    int pendingTicks = 0;
    std::uint64_t vented = 0;
    for (int t = 0; t < 600; ++t) {
      world.tick();
      const float sun = dayCycle.sunIntensity(world.tickCount());
      energon.tick(world, kCell, kHeight);
      cells.tick(world, energon, kCell, kHeight, sun);
      driftTicks += cells.energyAudit().drift() == 0 ? 0 : 1;
      const auto& l = energon.valueLedger();
      fieldTicks += energon.freeValue() + l.bittenOut + l.decayedOut ==
                            value0 + l.ventIn + l.injectedIn
                        ? 0
                        : 1;
      for (const evolab::Organism& o : cells.organisms()) {
        pendingTicks += o.emissions.empty() ? 0 : 1;  // everything is in the water by the tick's end
        vented += o.lastVentedUnits;
      }
    }
    const evolab::PopulationEnergyAudit audit = cells.energyAudit();
    const auto& l = energon.valueLedger();
    std::cout << "[emission 4] ventIn=" << l.ventIn << " decayedOut=" << l.decayedOut
              << " (evicted " << l.evictedOut << ") injectedIn="
              << l.injectedIn << " bittenOut=" << l.bittenOut << " toFieldUnits=" << audit.toField
              << " entropyUnits=" << audit.entropy << " vented=" << vented << " peakBlobs="
              << energon.peakBlobCount() << '\n';
    CHECK(driftTicks == 0);
    CHECK(fieldTicks == 0);
    CHECK(pendingTicks == 0);
    CHECK(vented > 0u);
    CHECK(audit.entropy > 0u);
    // What bodies put in arrives at the exchange rate (every release by the one rule,
    // stem::unitsToFieldValue: exact in the mean).
    const double inRatio =
        static_cast<double>(l.injectedIn) / (static_cast<double>(audit.toField) * kU0);
    CHECK(inRatio == Catch::Approx(1.0).margin(0.01));
  }
}

TEST_CASE("emission 5: a flagellum spends its units as work; 2% is thrust away from its socket, "
          "only when wet; the wake parcel takes the equal and opposite impulse",
          "[emission][flagellum][part][gate1]") {
  evolab::SimConfig config;
  const evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  constexpr float kDrive = 0.5f;  // 32 units a tick
  const float r = evolab::cellColliderRadius(kCell);

  SECTION("wet") {
    const auto site = findSite(world, true, 6.0f);
    REQUIRE(site.has_value());
    evolab::Organism kite;
    const float yaw = 0.7f;
    const std::uint8_t flagellum =
        kiteDrivingOnlyItsFlagellum(kite, world, site->first, site->second, yaw, kDrive);
    evolab::SkeletonNode& a = actuatorOf(kite);
    const float sYaw = evolab::stem::socketWorldYaw(kite, a, flagellum);
    // The flagellum faces backward: the body's forward plus a half turn.
    CHECK(std::cos(sYaw - (yaw + 3.14159265f)) == Catch::Approx(1.0f).margin(1e-3));
    const float dx = std::sin(sYaw);
    const float dz = std::cos(sYaw);
    float sx = 0.0f;
    float sz = 0.0f;
    evolab::stem::socketPoint(a, sYaw, sx, sz);
    evolab::EnergonField field(3, noSupply());
    const auto put = [&](float along, float across) {
      evolab::EnergonBlob blob;
      const std::uint8_t b = 100;
      evolab::energonBlobAssignBytes(blob, &b, 1);
      blob.initialBytes = 1;
      blob.origin = evolab::EnergonOrigin::Vent;
      blob.x = sx + dx * along + dz * across;
      blob.z = sz + dz * along - dx * across;
      blob.grounded = true;
      blob.onWet = true;
      return field.injectBlobReturnId(blob);
    };
    const std::uint32_t behind = put(0.4f * r, 0.2f * r);  // within a radius, behind the socket
    const std::uint32_t far = put(1.5f * r, 0.0f);         // beyond a radius
    const std::uint32_t front = put(-0.3f * r, 0.0f);      // in front of the socket
    const auto at = [&](std::uint32_t id) {
      for (const evolab::EnergonBlob& b : field.blobs()) {
        if (b.id == id) {
          return std::make_pair(b.x, b.z);
        }
      }
      FAIL("string gone");
      return std::make_pair(0.0f, 0.0f);
    };
    const auto behind0 = at(behind);
    const auto far0 = at(far);
    const auto front0 = at(front);
    const std::size_t store = a.store.size();
    const std::uint64_t entropy = kite.ledgerEntropy;
    const std::uint64_t value0 = field.freeValue();
    evolab::Rng rng(4);
    evolab::stem::push(kite, 1, evolab::kEntropyRate, rng);
    const auto strokes = parcelsOf(kite, EmissionKind::Flagellum);
    REQUIRE(strokes.size() == 1);
    const std::uint64_t units = strokes.front()->work;
    CHECK(strokes.front()->units == 0u);  // it holds no energy: the work is already entropy
    CHECK(units == store - actuatorOf(kite).store.size());
    CHECK(kite.ledgerEntropy - entropy == units);
    CHECK(units >= 31u);
    CHECK(units <= 33u);
    const std::uint64_t toField = kite.ledgerReleasedToField;
    evolab::stem::releaseEmissions(kite, world, field, rng);
    // No energon wake (D107): nothing is released for the stroke.
    CHECK(kite.ledgerReleasedToField == toField);
    CHECK(field.freeValue() == value0);
    // The impulse: units x the stroke's conversion x 2%, away from the socket.
    REQUIRE(kite.queuedImpulses.size() == 1);
    const evolab::Organism::QueuedImpulse& j = kite.queuedImpulses.front();
    const float impulse = static_cast<float>(units) * evolab::kActuatorThrustPerStrokeByte *
                          evolab::kFlagellumThrustEfficiency;
    CHECK(j.nodeId == a.id);
    CHECK(j.x == Catch::Approx(-dx * impulse).margin(1e-6));
    CHECK(j.z == Catch::Approx(-dz * impulse).margin(1e-6));
    // Equal and opposite: the parcel (one cell of water) moves cells x the body's move along the
    // socket's direction; the free string behind the socket within a radius goes with it.
    // Overdamped (D159): the body of n wet cells moves impulse / (n x kCellWaterDrag), so the
    // parcel moves impulse / kCellWaterDrag.
    const float bodyMove =
        impulse / (static_cast<float>(kite.nodes.size()) * evolab::kCellWaterDrag);
    const float parcelMove = static_cast<float>(kite.nodes.size()) * bodyMove;
    CHECK(at(behind).first == Catch::Approx(behind0.first + dx * parcelMove).margin(1e-5));
    CHECK(at(behind).second == Catch::Approx(behind0.second + dz * parcelMove).margin(1e-5));
    CHECK(at(far) == far0);
    CHECK(at(front) == front0);
    CHECK(kite.lastWakeParcelStrings == 1);
    // The body step applies the thrust: the body moves forward, away from the socket.
    const float x0 = kite.findNode(kite.rootNodeId)->worldX;
    const float z0 = kite.findNode(kite.rootNodeId)->worldZ;
    evolab::capacity::runLocomotion(
        kite, world, kCell, kHeight,
        static_cast<float>(world.heightmap().resolution - 1) * kCell * 0.5f, rng);
    const float mx = kite.findNode(kite.rootNodeId)->worldX - x0;
    const float mz = kite.findNode(kite.rootNodeId)->worldZ - z0;
    const float forward = -(mx * dx + mz * dz);
    std::cout << "[emission 5] units=" << units << " impulse=" << impulse
              << " parcelMove=" << parcelMove << " bodyForward=" << forward << '\n';
    CHECK(forward == Catch::Approx(bodyMove).epsilon(0.25));
    CHECK(kite.queuedImpulses.empty());
    CHECK(evolab::stem::organismLedgerDrift(kite) == 0);
  }

  SECTION("dry: the units are still spent, no thrust, no parcel") {
    const auto site = findSite(world, false, 4.0f);
    REQUIRE(site.has_value());
    evolab::Organism kite;
    kiteDrivingOnlyItsFlagellum(kite, world, site->first, site->second, 0.0f, kDrive);
    evolab::EnergonField field(3, noSupply());
    evolab::Rng rng(4);
    evolab::stem::push(kite, 1, evolab::kEntropyRate, rng);
    REQUIRE(parcelsOf(kite, EmissionKind::Flagellum).size() == 1);
    const std::uint64_t units = parcelsOf(kite, EmissionKind::Flagellum).front()->work;
    evolab::stem::releaseEmissions(kite, world, field, rng);
    CHECK(kite.queuedImpulses.empty());
    CHECK(kite.lastThrustImpulse == 0.0f);
    CHECK(kite.lastFlagellumUnits == units);
    CHECK(kite.lastWakeParcelStrings == 0);
    CHECK(field.activeCount() == 0);
    CHECK(evolab::stem::organismLedgerDrift(kite) == 0);
  }
}

TEST_CASE("emission 6: an open axon bleeds at its tip: its length's hop loss and the dial are "
          "entropy, the rest leaves there as tape, no stroke",
          "[emission][axon][part][gate1]") {
  evolab::SimConfig config;
  const evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  evolab::Organism o = bodyOf({cellAt(1, 0.0f, 0.0f, 400000)});
  const float reach = 2.0f * evolab::nominalBoneLength(kCell);
  evolab::AxonGenes genes = evolab::axonGenesAtSeed();
  genes.boneRestLength = reach;
  genes.srcSocket = 2;
  evolab::NeuralAxon axon = evolab::buildAxon(genes, 1, 0);
  axon.boneAngle = 3.14159265f / 2.0f;  // east (its socket 2 of 8; D185: no angle gene)
  const evolab::AxonGrowthResult grown = evolab::growAxon(o, axon, kCell);
  REQUIRE(grown.outcome == evolab::AxonGrowthOutcome::Nothing);
  // Open at its far end, as the factory leaves a loose axon (assembleOrganismFromGenome).
  axon.dstNodeId = o.freshNodeId();
  axon.uncappedNodeId = axon.dstNodeId;
  axon.dstSocket = evolab::kNoSocket;
  axon.boneRestLength = grown.grownLength;
  // D220: only an end left open by its far cell's death bleeds; one never joined is sealed. This
  // stick stands for the end a dead receiver left (as disposeDeadCells leaves it: open at an id
  // no cell has, a free tip).
  axon.everJoined = true;
  axon.feedWeight = axon.feedWeightGene = 1.0f;  // 64 a tick at drive 1
  axon.feedLearnRate = 0.0f;                      // and kept there
  o.addNeuralAxon(axon);
  const evolab::NeuralAxon& loose = o.neuralAxons.front();
  REQUIRE(evolab::axonHasFreeTip(o, loose));
  const std::uint8_t socket = loose.srcSocket;
  o.nodes.front().energyRegister.templates = {venting({{socket, 0.5f}}, {30, 90, 150})};
  float tipX = 0.0f;
  float tipZ = 0.0f;
  REQUIRE(evolab::freeBoneTipPose(o, loose, tipX, tipZ));
  evolab::EnergonField field(3, noSupply());
  evolab::Rng rng(6);
  std::uint64_t carried = 0;
  std::uint64_t lost = 0;
  for (int t = 1; t <= 400; ++t) {
    const std::size_t store = o.nodes.front().store.size();
    const std::uint64_t entropy = o.ledgerEntropy;
    evolab::stem::push(o, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
    const std::uint64_t sent = store - o.nodes.front().store.size();
    CHECK(sent == o.neuralAxons.front().lastCarriedBytes);
    const auto tips = parcelsOf(o, EmissionKind::Bleed);
    REQUIRE(tips.size() == 1);
    CHECK(tips.front()->x == Catch::Approx(tipX).margin(1e-4));
    CHECK(tips.front()->z == Catch::Approx(tipZ).margin(1e-4));
    CHECK(tips.front()->units + (o.ledgerEntropy - entropy) == sent);
    const double value = static_cast<double>(tips.front()->units) * kU0;
    CHECK(static_cast<double>(sumOf(tips.front()->tape)) >= std::floor(value));
    CHECK(static_cast<double>(sumOf(tips.front()->tape)) <= std::ceil(value));
    carried += sent;
    lost += o.ledgerEntropy - entropy;
    const float bleedYaw = tips.front()->yaw;
    evolab::stem::releaseEmissions(o, world, field, rng);
    // As pellets (Paul 2026-11-29): one byte pitch each, the first at the tip, outward along the
    // axon, each further one a pitch further out.
    const float pitch = kCell * evolab::kEnergonSegmentUnitFactor;
    REQUIRE(!field.blobs().empty());
    CHECK(field.blobs().front().tailX == Catch::Approx(tipX).margin(1e-4));
    CHECK(field.blobs().front().tailZ == Catch::Approx(tipZ).margin(1e-4));
    for (std::size_t b = 0; b < field.blobs().size(); ++b) {
      const evolab::EnergonBlob& blob = field.blobs()[b];
      CHECK(std::hypot(blob.headX - blob.tailX, blob.headZ - blob.tailZ) ==
            Catch::Approx(pitch).margin(1e-4));
      CHECK((blob.headX - blob.tailX) * std::sin(bleedYaw) + (blob.headZ - blob.tailZ) * std::cos(bleedYaw) > 0.0f);
      if (b > 0) {
        CHECK(blob.tailX == Catch::Approx(field.blobs()[b - 1].headX).margin(1e-4));
      }
    }
    // No pump and no stroke; the pellets' recoil (D239, 2026-12-11) only while the tip is wet,
    // on the sender, away from the tip (emission 11 checks it by size).
    if (world.isWetWorld(tipX, tipZ, kCell)) {
      REQUIRE(o.queuedImpulses.size() == 1);
      CHECK(o.queuedImpulses.front().nodeId == o.nodes.front().id);
      CHECK(o.queuedImpulses.front().x * std::sin(bleedYaw) +
                o.queuedImpulses.front().z * std::cos(bleedYaw) <
            0.0f);
      CHECK(o.lastBleedRecoil > 0.0f);
    } else {
      CHECK(o.queuedImpulses.empty());
      CHECK(o.lastBleedRecoil == 0.0f);
    }
    o.queuedImpulses.clear();  // the body is not stepped here
    field.clear();
  }
  const double lossRate = static_cast<double>(lost) / static_cast<double>(carried);
  const double expected = 1.0 - (1.0 - evolab::stem::hopLossRate(reach, evolab::kEntropyRate)) *
                                    (1.0 - evolab::kEntropyRate);
  std::cout << "[emission 6] reach=" << reach << " carried=" << carried << " entropy=" << lossRate
            << " expected (hop then dial)=" << expected << '\n';
  CHECK(lossRate == Catch::Approx(expected).margin(0.01));
  CHECK(carried == Catch::Approx(400.0 * 32.0).epsilon(0.02));
  CHECK(evolab::stem::organismLedgerDrift(o) == 0);
  CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
}

TEST_CASE("emission 7: the emission pattern is a template gene: gen-0 (1, 1, 1), copied exactly "
          "with the entropy off, at the dial within U[-r, r] x 255 kept on 1..255",
          "[emission][genome][part][gate1]") {
  evolab::Organism spawned = evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 100000, 0,
                                                        evolab::nominalBoneLength(kCell), 0.0f);
  spawned.alive = true;
  evolab::Rng seedRng(11);
  spawned.finalizeSpawn(evolab::kEntropyRate, seedRng);
  const evolab::Genome gen0 = evolab::extractGenome(spawned);
  std::size_t templates = 0;
  for (const evolab::LocusGenes& l : gen0.loci) {
    for (const RegisterTemplate& t : l.energyRegister.templates) {
      CHECK(t.emission == std::array<float, 3>{1.0f, 1.0f, 1.0f});
      ++templates;
    }
  }
  REQUIRE(templates >= 5);
  evolab::Genome bright = gen0;
  for (evolab::LocusGenes& l : bright.loci) {
    for (RegisterTemplate& t : l.energyRegister.templates) {
      t.emission = {100.0f, 128.0f, 200.0f};
    }
  }
  const float r = evolab::chaosJitterRate(evolab::kEntropyRate);
  long moved = 0;
  long n = 0;
  long darkMoved = 0;
  long darkTotal = 0;
  double sum = 0.0;
  for (int seed = 1; seed <= 400; ++seed) {
    evolab::Rng off(static_cast<std::uint64_t>(seed));
    const evolab::Genome exact =
        evolab::copyGenomeWithEntropy(bright, off, evolab::GenomeCopyRates{0.0f, 0.0f});
    evolab::Rng on(static_cast<std::uint64_t>(seed));
    const evolab::Genome jittered =
        evolab::copyGenomeWithEntropy(bright, on, evolab::GenomeCopyRates{r, 0.0f});
    evolab::Rng onDark(static_cast<std::uint64_t>(seed));
    const evolab::Genome darkCopy =
        evolab::copyGenomeWithEntropy(gen0, onDark, evolab::GenomeCopyRates{r, 0.0f});
    for (std::size_t i = 0; i < bright.loci.size(); ++i) {
      const auto& src = bright.loci[i].energyRegister.templates;
      const auto& ex = exact.loci[i].energyRegister.templates;
      const auto& jt = jittered.loci[i].energyRegister.templates;
      REQUIRE(ex.size() == src.size());
      REQUIRE(jt.size() == src.size());
      for (std::size_t k = 0; k < src.size(); ++k) {
        CHECK(ex[k].emission == src[k].emission);
        for (std::size_t b = 0; b < 3; ++b) {
          const double d = (jt[k].emission[b] - src[k].emission[b]) / 255.0;
          CHECK(std::abs(d) <= r * (1.0 + 1e-4));
          moved += d != 0.0 ? 1 : 0;
          sum += d;
          ++n;
        }
      }
      for (const RegisterTemplate& t : darkCopy.loci[i].energyRegister.templates) {
        for (float e : t.emission) {
          CHECK(e >= 1.0f);  // a byte that exists
          CHECK(e <= 1.0f + r * 255.0f + 1e-3f);
          darkMoved += e > 1.0f ? 1 : 0;
          ++darkTotal;
        }
      }
    }
  }
  std::cout << "[emission 7] bytes=" << n << " moved=" << moved << " meanMove=" << sum / n
            << " gen-0 copies brightened=" << darkMoved << "/" << darkTotal << '\n';
  CHECK(moved >= 0.99 * static_cast<double>(n));
  CHECK(std::abs(sum / n) <= 5.0 * r / std::sqrt(3.0 * static_cast<double>(n)));
  // From (1, 1, 1) every copy moves: a step below 1 is reflected back above it (D64's rule for
  // valves; fx 2026-11-30, QA 2026-11-29 minor 6: was a clamp at 1, which kept about half the
  // copies at exactly 1).
  CHECK(static_cast<double>(darkMoved) / darkTotal >= 0.99);
}

TEST_CASE("emission 8: one rot for every free string (D108, D139): each byte loses max(1, "
          "kEntropyRate of its value) a tick, wet or dry, whatever made it; a byte rotted to 0 "
          "splits its string",
          "[emission][energon][decay][part][gate1]") {
  // Pinned to D139's floor rule (food-economy-v1 step 1, 2026-12-12, made first-order food rot
  // the default; this test checks the floor rule, still selectable).
  struct RuleGuard {
    evolab::EnergonRotRule old = evolab::energonRotRule();
    ~RuleGuard() { evolab::setEnergonRotRule(old); }
  } guard;
  evolab::setEnergonRotRule(evolab::EnergonRotRule::FloorOfOne);
  evolab::SimConfig config;
  const evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const auto site = findSite(world, true, 6.0f);
  REQUIRE(site.has_value());
  const auto string = [&](float x, float z, const std::vector<std::uint8_t>& bytes,
                          evolab::EnergonOrigin origin, bool wet) {
    evolab::EnergonBlob blob;
    evolab::energonBlobAssignBytes(blob, bytes.data(), static_cast<int>(bytes.size()));
    blob.initialBytes = static_cast<std::uint8_t>(bytes.size());
    blob.origin = origin;
    blob.x = x;
    blob.z = z;
    blob.grounded = true;
    blob.onWet = wet;
    evolab::energonBlobLayoutSegment(blob, kCell, 0.0f);
    return blob;
  };

  SECTION("origin and place do not enter: the same string rots byte for byte alike as a vent's or "
          "as a release, in water or on land; the mean loss is kEntropyRate a tick") {
    const auto dry = findSite(world, false, 4.0f);
    REQUIRE(dry.has_value());
    const std::vector<std::uint8_t> bytes(evolab::kEnergonMaxBytesPerBlob, 200);
    struct Run {
      float x, z;
      evolab::EnergonOrigin origin;
      bool wet;
    };
    const Run runs[] = {{site->first, site->second, evolab::EnergonOrigin::Vent, true},
                        {site->first, site->second, evolab::EnergonOrigin::Fragment, true},
                        {dry->first, dry->second, evolab::EnergonOrigin::Vent, false}};
    constexpr int kTicks = 10;
    std::vector<std::vector<std::uint8_t>> after;
    for (const Run& r : runs) {
      evolab::EnergonField field(3, noSupply());
      evolab::EnergonBlob blob = string(r.x, r.z, bytes, r.origin, r.wet);
      blob.id = 7;  // the same string: the field's rot stream is keyed by its id
      field.injectBlob(blob);
      const std::uint64_t value0 = field.freeValue();
      evolab::BarrenWorld clock(config.seed, config.resolution, evolab::Tide(stillWater()));
      for (int t = 0; t < kTicks; ++t) {
        clock.tick();
        field.tick(clock, kCell, kHeight);
      }
      REQUIRE(field.activeCount() == 1);
      const evolab::EnergonBlob& b = field.blobs().front();
      CHECK(b.onWet == r.wet);
      after.emplace_back(b.bytes, b.bytes + b.remaining);
      // Every unit lost is booked as decay.
      CHECK(field.freeValue() + field.valueLedger().decayedOut == value0);
      CHECK(field.valueLedger().evictedOut == 0u);
    }
    CHECK(after[0] == after[1]);  // origin does not enter
    CHECK(after[0] == after[2]);  // wet or dry does not enter
    // Stochastic rounding is unbiased: a byte's expected value falls by (1 - kEntropyRate) a
    // tick. 64 bytes, each rounded once a tick: the mean is within about 0.3 of it.
    double mean = 0.0;
    for (std::uint8_t v : after[0]) {
      mean += v;
    }
    mean /= static_cast<double>(after[0].size());
    const double expected = 200.0 * std::pow(1.0 - static_cast<double>(evolab::kEntropyRate), kTicks);
    std::cout << "[emission 8] mean byte after " << kTicks << " ticks " << mean << " (expected "
              << expected << ")\n";
    CHECK(mean == Catch::Approx(expected).margin(1.5));
  }

  SECTION("at or below 1 / kEntropyRate a byte loses exactly one unit a tick (no draw)") {
    const int floorValue = static_cast<int>(1.0f / evolab::kEntropyRate);  // 33 at 3%
    evolab::EnergonField field(3, noSupply());
    field.injectBlob(string(site->first, site->second,
                            {static_cast<std::uint8_t>(floorValue), 10, 5},
                            evolab::EnergonOrigin::Fragment, true));
    evolab::BarrenWorld clock(config.seed, config.resolution, evolab::Tide(stillWater()));
    for (int t = 0; t < 4; ++t) {
      clock.tick();
      field.tick(clock, kCell, kHeight);
    }
    REQUIRE(field.activeCount() == 1);
    const evolab::EnergonBlob& b = field.blobs().front();
    REQUIRE(b.remaining == 3);
    CHECK(b.bytes[0] == floorValue - 4);
    CHECK(b.bytes[1] == 6);
    CHECK(b.bytes[2] == 1);
    CHECK(field.valueLedger().decayedOut == 12u);
  }

  SECTION("a byte that rots to 0 stops existing and splits its string (no compaction)") {
    evolab::EnergonField field(3, noSupply());
    const evolab::EnergonBlob whole = string(site->first, site->second,
                                             {200, 200, 1, 200, 200, 200, 1, 200},
                                             evolab::EnergonOrigin::Fragment, true);
    field.injectBlob(whole);
    const std::uint64_t value0 = field.freeValue();
    evolab::BarrenWorld clock(config.seed, config.resolution, evolab::Tide(stillWater()));
    // Until both 1s have rotted away: one tick (a byte at or below 1 / kEntropyRate loses
    // exactly one unit); a 200 loses its share and lives on.
    int bytesLeft = 8;
    int ticks = 0;
    for (; ticks < 1000 && bytesLeft > 6; ++ticks) {
      clock.tick();
      field.tick(clock, kCell, kHeight);
      bytesLeft = 0;
      for (const evolab::EnergonBlob& b : field.blobs()) {
        bytesLeft += b.remaining;
      }
    }
    REQUIRE(bytesLeft == 6);
    CHECK(ticks == 1);
    // Three strings of what is left of the 200s remain where they lay, in order.
    std::vector<const evolab::EnergonBlob*> pieces;
    for (const evolab::EnergonBlob& b : field.blobs()) {
      pieces.push_back(&b);
    }
    std::sort(pieces.begin(), pieces.end(),
              [](const auto* a, const auto* b) { return a->tailX < b->tailX; });
    REQUIRE(pieces.size() == 3);
    CHECK(pieces[0]->remaining == 2);
    CHECK(pieces[1]->remaining == 3);
    CHECK(pieces[2]->remaining == 1);
    for (const auto* p : pieces) {
      CHECK(p->origin == evolab::EnergonOrigin::Fragment);
      for (int i = 0; i < p->remaining; ++i) {
        CHECK(p->bytes[i] > 0);
        CHECK(p->bytes[i] < 200);
      }
    }
    // The pieces keep their places along the old string (a gap where each dead byte was).
    CHECK(pieces[0]->tailX == Catch::Approx(whole.tailX).margin(1e-4));
    CHECK(pieces[2]->headX == Catch::Approx(whole.headX).margin(1e-4));
    CHECK(pieces[1]->tailX > pieces[0]->headX);
    CHECK(pieces[2]->tailX > pieces[1]->headX);
    CHECK(field.freeValue() + field.valueLedger().decayedOut == value0);
    std::cout << "[emission 8] both 1s gone after " << ticks << " ticks\n";
  }
}

TEST_CASE("emission 8b (review prototype, rot2): the per-unit-chance rot samples Binomial(v, "
          "rate) per byte, deterministically from the string's stream",
          "[emission][energon][decay][part][gate1]") {
  // Called directly, so the case holds whichever rule the switch selects.
  const float rate = evolab::kEntropyRate;
  const double p = static_cast<double>(rate);
  for (const int v : {1, 8, 33, 127, 255}) {
    constexpr int kStrings = 2000;
    double sum = 0.0;
    double sumSq = 0.0;
    int zeros = 0;
    int negative = 0;
    int ledgerMisses = 0;
    for (int s = 0; s < kStrings; ++s) {
      evolab::EnergonBlob blob;
      const std::vector<std::uint8_t> bytes(evolab::kEnergonMaxBytesPerBlob,
                                            static_cast<std::uint8_t>(v));
      evolab::energonBlobAssignBytes(blob, bytes.data(), static_cast<int>(bytes.size()));
      evolab::Rng rng(engine::core::random::derive(99, static_cast<std::uint64_t>(s)));
      const std::uint64_t lost = evolab::energonRotBlobPerUnit(blob, rate, rng);
      std::uint64_t check = 0;
      for (int i = 0; i < blob.remaining; ++i) {
        const int loss = v - blob.bytes[i];
        negative += loss < 0 ? 1 : 0;
        check += static_cast<std::uint64_t>(loss);
        sum += loss;
        sumSq += static_cast<double>(loss) * loss;
        zeros += loss == 0 ? 1 : 0;
      }
      ledgerMisses += lost == check ? 0 : 1;
    }
    CHECK(negative == 0);
    CHECK(ledgerMisses == 0);
    const double n = static_cast<double>(kStrings) * evolab::kEnergonMaxBytesPerBlob;
    const double mean = sum / n;
    const double var = sumSq / n - mean * mean;
    const double expMean = v * p;
    const double expVar = v * p * (1.0 - p);
    std::cout << "[emission 8b] v=" << v << " mean loss " << mean << " (" << expMean << "), var "
              << var << " (" << expVar << "), P(0) " << zeros / n << " ("
              << std::pow(1.0 - p, v) << ")\n";
    // 128,000 draws: the mean within 5 standard errors, the variance within 5%.
    CHECK(mean == Catch::Approx(expMean).margin(5.0 * std::sqrt(expVar / n)));
    CHECK(var == Catch::Approx(expVar).epsilon(0.05));
    CHECK(zeros / n == Catch::Approx(std::pow(1.0 - p, v)).margin(0.01));
  }
  // The same stream gives the same string.
  evolab::EnergonBlob a;
  std::vector<std::uint8_t> bytes(40);
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    bytes[i] = static_cast<std::uint8_t>(1 + (i * 37) % 255);
  }
  evolab::energonBlobAssignBytes(a, bytes.data(), static_cast<int>(bytes.size()));
  evolab::EnergonBlob b = a;
  evolab::Rng ra(7);
  evolab::Rng rb(7);
  evolab::energonRotBlobPerUnit(a, rate, ra);
  evolab::energonRotBlobPerUnit(b, rate, rb);
  CHECK(std::equal(a.bytes, a.bytes + a.remaining, b.bytes));
}

TEST_CASE("emission 8c (review prototype, rot3): the string rule breaks a string by losing one "
          "whole byte, values never cool; an interior loss leaves the removed byte's place empty",
          "[emission][energon][decay][part][gate1]") {
  const float rate = evolab::kEntropyRate;
  SECTION("the draw: a break with probability rate, the byte uniform over the string, "
          "deterministic from the string's stream") {
    constexpr int kDraws = 200000;
    constexpr int kBytes = 10;
    evolab::EnergonBlob blob;
    const std::vector<std::uint8_t> bytes(kBytes, 50);
    evolab::energonBlobAssignBytes(blob, bytes.data(), kBytes);
    std::array<int, kBytes> at{};
    int breaks = 0;
    for (int d = 0; d < kDraws; ++d) {
      evolab::Rng rng(engine::core::random::derive(5, static_cast<std::uint64_t>(d)));
      const int index = evolab::energonStringBreakDraw(blob, rate, rng);
      REQUIRE(index < kBytes);
      if (index >= 0) {
        ++breaks;
        ++at[static_cast<std::size_t>(index)];
      }
    }
    const double p = static_cast<double>(rate);
    const double share = static_cast<double>(breaks) / kDraws;
    std::cout << "[emission 8c] break share " << share << " (" << p << ")\n";
    CHECK(share == Catch::Approx(p).margin(5.0 * std::sqrt(p * (1.0 - p) / kDraws)));
    for (const int c : at) {
      // About 600 per index: within 5 standard errors of breaks / kBytes.
      const double e = static_cast<double>(breaks) / kBytes;
      CHECK(static_cast<double>(c) == Catch::Approx(e).margin(5.0 * std::sqrt(e)));
    }
    evolab::Rng ra(11);
    evolab::Rng rb(11);
    for (int d = 0; d < 1000; ++d) {
      CHECK(evolab::energonStringBreakDraw(blob, rate, ra) ==
            evolab::energonStringBreakDraw(blob, rate, rb));
    }
    evolab::EnergonBlob cornucopia = blob;
    cornucopia.cornucopia = true;
    evolab::Rng rc(3);
    CHECK(evolab::energonStringBreakDraw(cornucopia, 1.0f, rc) == -1);
  }

  SECTION("in the field: one byte leaves as decay, the rest keep their values; an end loss "
          "shortens the string, an interior loss splits it with the facing ends at least two "
          "pitches apart (not re-ligated); a one-byte string that breaks is gone") {
    struct RuleGuard {
      evolab::EnergonRotRule old = evolab::energonRotRule();
      ~RuleGuard() { evolab::setEnergonRotRule(old); }
    } guard;
    evolab::setEnergonRotRule(evolab::EnergonRotRule::StringBreak);
    evolab::SimConfig config;
    const evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
    const auto site = findSite(world, true, 6.0f);
    REQUIRE(site.has_value());
    const float pitch = kCell * evolab::kEnergonSegmentUnitFactor;
    int interior = 0;
    int ends = 0;
    int singlesGone = 0;
    for (std::uint32_t trial = 1; trial <= 40; ++trial) {
      // An 8-byte compact pellet (one pitch long, as a vent lays it): a split must open the gap.
      evolab::EnergonField field(trial, noSupply());
      evolab::EnergonBlob pellet;
      std::vector<std::uint8_t> bytes(8);
      for (int i = 0; i < 8; ++i) {
        bytes[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(10 + i);
      }
      evolab::energonBlobAssignBytes(pellet, bytes.data(), 8);
      pellet.initialBytes = 8;
      pellet.origin = evolab::EnergonOrigin::Fragment;
      pellet.grounded = true;
      pellet.onWet = true;
      pellet.tailX = site->first;
      pellet.tailZ = site->second;
      pellet.headX = site->first + pitch;
      pellet.headZ = site->second;
      evolab::energonBlobSyncCenter(pellet);
      field.injectBlob(pellet);
      const std::uint64_t value0 = field.freeValue();
      evolab::BarrenWorld clock(config.seed, config.resolution, evolab::Tide(stillWater()));
      int t = 0;
      for (; t < 2000 && field.valueLedger().decayedOut == 0; ++t) {
        clock.tick();
        field.tick(clock, kCell, kHeight);
      }
      REQUIRE(field.valueLedger().decayedOut > 0);
      CHECK(field.freeValue() + field.valueLedger().decayedOut == value0);
      // Which byte went: the one value missing from the survivors (all values distinct, none
      // cooled).
      std::vector<int> left;
      for (const evolab::EnergonBlob& b : field.blobs()) {
        for (int i = 0; i < b.remaining; ++i) {
          left.push_back(b.bytes[i]);
        }
      }
      REQUIRE(left.size() == 7u);
      int gone = -1;
      for (int i = 0; i < 8 && gone < 0; ++i) {
        if (std::find(left.begin(), left.end(), 10 + i) == left.end()) {
          gone = i;
        }
      }
      REQUIRE(gone >= 0);
      CHECK(field.valueLedger().decayedOut == static_cast<std::uint64_t>(10 + gone));
      if (gone == 0 || gone == 7) {
        ++ends;
        REQUIRE(field.activeCount() == 1);
        const evolab::EnergonBlob& b = field.blobs().front();
        CHECK(b.remaining == 7);
        for (int i = 0; i < 7; ++i) {
          CHECK(b.bytes[i] == 10 + i + (gone == 0 ? 1 : 0));
        }
      } else {
        ++interior;
        REQUIRE(field.activeCount() == 2);  // not re-ligated this tick
        const evolab::EnergonBlob* tail = &field.blobs()[0];
        const evolab::EnergonBlob* head = &field.blobs()[1];
        if (tail->bytes[0] != 10) {
          std::swap(tail, head);
        }
        CHECK(tail->remaining == gone);
        CHECK(head->remaining == 7 - gone);
        CHECK(head->bytes[0] == 11 + gone);
        const float gap = std::hypot(head->tailX - tail->headX, head->tailZ - tail->headZ);
        CHECK(gap == Catch::Approx(2.0f * pitch).margin(1e-4));
        CHECK(gap > pitch);  // ligation needs ends within one pitch
        CHECK(head->tailX > tail->headX);  // in order along the old string
        // One more tick: still two strings (the gap holds in still water).
        clock.tick();
        field.tick(clock, kCell, kHeight);
        int bytesNow = 0;
        for (const evolab::EnergonBlob& b : field.blobs()) {
          bytesNow += b.remaining;
        }
        if (bytesNow == 7) {
          CHECK(field.activeCount() == 2);
        }
      }

      // A lone byte: never cools, then is gone at once, its whole value booked as decay.
      evolab::EnergonField single(trial, noSupply());
      evolab::EnergonBlob one;
      const std::uint8_t v = 127;
      evolab::energonBlobAssignBytes(one, &v, 1);
      one.initialBytes = 1;
      one.origin = evolab::EnergonOrigin::Fragment;
      one.grounded = true;
      one.onWet = true;
      one.x = site->first;
      one.z = site->second;
      evolab::energonBlobInitPoint(one);
      single.injectBlob(one);
      evolab::BarrenWorld clock2(config.seed, config.resolution, evolab::Tide(stillWater()));
      for (int k = 0; k < 2000 && single.activeCount() > 0; ++k) {
        clock2.tick();
        single.tick(clock2, kCell, kHeight);
        if (single.activeCount() > 0) {
          CHECK(single.blobs().front().bytes[0] == 127);
          CHECK(single.valueLedger().decayedOut == 0u);
        }
      }
      CHECK(single.activeCount() == 0);
      CHECK(single.valueLedger().decayedOut == 127u);
      singlesGone += single.activeCount() == 0 ? 1 : 0;
    }
    std::cout << "[emission 8c] 40 pellets: " << interior << " interior breaks, " << ends
              << " end breaks; lone bytes gone " << singlesGone << "\n";
    CHECK(interior > 0);
    CHECK(ends > 0);
  }
}

TEST_CASE("emission 9: a pellet is a string like any other: bitten, split and ligated along its "
          "own compact length",
          "[emission][energon][pellet][part][gate1]") {
  evolab::SimConfig config;
  const evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const auto site = findSite(world, true, 6.0f);
  REQUIRE(site.has_value());
  const float pitch = kCell * evolab::kEnergonSegmentUnitFactor;
  // One tick of a vent at the site (one pellet): at drive 0.25, 16 units less the dial, about 220
  // of value (22 bytes of 10).
  const auto ventOnce = [&](evolab::EnergonField& water, std::array<float, 3> pattern,
                            float drive) {
    evolab::Organism o = bodyOf({cellAt(1, site->first, site->second, 200000)});
    o.nodes.front().energyRegister.templates = {venting({{2, drive}}, pattern)};
    evolab::Rng rng(9);
    evolab::stem::push(o, 1, evolab::kEntropyRate, rng);
    evolab::stem::releaseEmissions(o, world, water, rng);
    REQUIRE(water.blobs().size() == 1);
    return water.blobs().front();
  };
  const auto within = [&](const evolab::EnergonBlob& piece, const evolab::EnergonBlob& pellet) {
    // Both ends of the piece lie on the pellet's own length.
    for (const auto& [x, z] : {std::make_pair(piece.tailX, piece.tailZ),
                              std::make_pair(piece.headX, piece.headZ)}) {
      float t = 0.0f;
      evolab::EnergonBlob probe = pellet;
      CHECK(evolab::energonPointSegmentDistanceSq(x, z, probe, t) < 1.0e-8f);
    }
  };

  SECTION("a bite takes bytes around the mouth's projection and snips the pellet in place") {
    evolab::EnergonField water(3, noSupply());
    const evolab::EnergonBlob pellet = ventOnce(water, {10, 10, 10}, 0.25f);
    REQUIRE(pellet.remaining >= 20);
    const int n = pellet.remaining;
    const float mx = 0.5f * (pellet.tailX + pellet.headX);
    const float mz = 0.5f * (pellet.tailZ + pellet.headZ);
    const evolab::EnergonBiteResult bite = water.biteAt(pellet.id, mx, mz, 8);
    CHECK(bite.byteCount == 8);
    CHECK(bite.snipped);
    REQUIRE(water.blobs().size() == 2);
    int left = 0;
    for (const evolab::EnergonBlob& piece : water.blobs()) {
      left += piece.remaining;
      within(piece, pellet);
    }
    CHECK(left == n - 8);
  }

  SECTION("a byte that rots to 0 splits the pellet; the pieces' ends touch, so ligation rejoins "
          "them") {
    evolab::EnergonField water(3, noSupply());
    const evolab::EnergonBlob pellet = ventOnce(water, {2, 1, 2}, 0.1f);  // about 50 bytes
    const int n = pellet.remaining;
    int ones = 0;
    for (int i = 0; i < n; ++i) {
      ones += pellet.bytes[i] == 1 ? 1 : 0;
    }
    REQUIRE(ones >= 2);
    evolab::BarrenWorld clock(config.seed, config.resolution, evolab::Tide(stillWater()));
    std::uint64_t ligations = 0;
    // Until bytes have rotted away: one tick (D139 as amended: every byte loses at least
    // one unit, so the 1s are gone and the 2s are 1s).
    int bytes = n;
    int ticks = 0;
    for (; ticks < 1000 && bytes == n; ++ticks) {
      clock.tick();
      water.tick(clock, kCell, kHeight);
      ligations += static_cast<std::uint64_t>(water.lastLigationCount());
      bytes = 0;
      for (const evolab::EnergonBlob& piece : water.blobs()) {
        bytes += piece.remaining;
      }
    }
    const int dead = n - bytes;
    std::cout << "[emission 9] pellet of " << n << " bytes with " << ones << " 1s: " << dead
              << " bytes gone after " << ticks << " ticks, " << water.blobs().size()
              << " strings, " << ligations << " ligations\n";
    REQUIRE(dead >= 2);
    CHECK(ticks == 1);
    CHECK(dead == ones);  // the 1s, and only they
    for (const evolab::EnergonBlob& piece : water.blobs()) {
      for (int i = 0; i < piece.remaining; ++i) {
        CHECK(piece.bytes[i] == 1);  // the 2s lost one unit
      }
    }
    // The dead bytes' pieces lay a fraction of a pitch apart and knit again: fewer strings than
    // the pieces the splits made.
    CHECK(ligations > 0u);
    CHECK(water.blobs().size() < static_cast<std::size_t>(dead) + 1u);
    CHECK(water.freeValue() + water.valueLedger().decayedOut == [&] {
      std::uint64_t v = 0;
      for (int i = 0; i < n; ++i) {
        v += pellet.bytes[i];
      }
      return v;
    }());
  }

  SECTION("two pellets end to end, together within the cap, ligate into one string") {
    evolab::EnergonField water(3, noSupply());
    const evolab::EnergonBlob first = ventOnce(water, {10, 10, 10}, 0.25f);
    evolab::EnergonBlob second = first;
    second.id = 0;
    energonTranslateBlob(second, first.headX - first.tailX, first.headZ - first.tailZ);
    water.injectBlob(second);
    REQUIRE(first.remaining * 2 <= evolab::kEnergonMaxBytesPerBlob);
    CHECK(water.ligateTouchingStrings(kCell) == 1);
    REQUIRE(water.blobs().size() == 1);
    const evolab::EnergonBlob& joined = water.blobs().front();
    CHECK(joined.remaining == 2 * first.remaining);
    CHECK(std::hypot(joined.headX - joined.tailX, joined.headZ - joined.tailZ) ==
          Catch::Approx(2.0f * pitch).margin(1e-4));
  }
}

namespace {

// D239, derived in the test from the constants (not from ventTapeRecoil): a vent's tape of `bytes`
// bytes leaves as pellets of up to kEnergonMaxBytesPerBlob; each is extruded one byte pitch
// (kWorldCellSize x kEnergonSegmentUnitFactor) against its drag (kCellWaterDrag x
// kEnergonSegmentUnitFactor x its bytes / kEnergonMaxBytesPerBlob), overdamped: force = distance
// x drag.
double derivedRecoil(std::size_t bytes) {
  const double pitch = static_cast<double>(kCell) * evolab::kEnergonSegmentUnitFactor;
  const double fullDrag =
      static_cast<double>(evolab::kCellWaterDrag) * evolab::kEnergonSegmentUnitFactor;
  const auto cap = static_cast<std::size_t>(evolab::kEnergonMaxBytesPerBlob);
  double f = 0.0;
  for (std::size_t at = 0; at < bytes; at += cap) {
    const std::size_t chunk = std::min(cap, bytes - at);
    f += pitch * fullDrag * static_cast<double>(chunk) / static_cast<double>(cap);
  }
  return f;
}

// The gen-0 kite as kiteDrivingOnlyItsFlagellum leaves it (every drive zero; the actuator's
// flagellum at `flagellumDrive`), its actuator's vent sockets in its own count (read off its
// socket types), in order.
std::vector<std::uint8_t> actuatorVents(evolab::Organism& kite) {
  std::vector<std::uint8_t> vents;
  const evolab::SkeletonNode& a = actuatorOf(kite);
  for (std::size_t s = 0; s < a.socketTypes.size(); ++s) {
    if (a.socketTypes[s] == evolab::SocketType::Vent) {
      vents.push_back(static_cast<std::uint8_t>(s));
    }
  }
  return vents;
}

// A vent's tape of `bytes` bytes (each of value `value`) at the actuator's socket `socket`, as
// the push leaves it (EmissionKind::Tape at the socket point, along the socket). Built by hand
// so a test can set its exact byte count; `units` is what the bytes are worth.
EmissionParcel ventTape(evolab::Organism& kite, std::uint8_t socket, std::size_t bytes,
                        std::uint8_t value) {
  const evolab::SkeletonNode& a = actuatorOf(kite);
  EmissionParcel p;
  p.kind = EmissionKind::Tape;
  p.nodeId = a.id;
  p.socket = socket;
  p.y = a.worldY;
  p.yaw = evolab::stem::socketWorldYaw(kite, a, socket);
  evolab::stem::socketPoint(a, p.yaw, p.x, p.z);
  p.tape.assign(bytes, value);
  p.units = static_cast<std::uint64_t>(std::llround(static_cast<double>(bytes * value) / kU0));
  return p;
}

float rootYaw(const evolab::Organism& o) { return o.bodyDynamics.rootWorldYaw; }

std::pair<float, float> dragCentre(const evolab::Organism& o) {
  float x = 0.0f;
  float z = 0.0f;
  for (const evolab::SkeletonNode& n : o.nodes) {
    x += n.worldX;
    z += n.worldZ;
  }
  return {x / static_cast<float>(o.nodes.size()), z / static_cast<float>(o.nodes.size())};
}

}  // namespace

TEST_CASE("emission 10: a vent recoils (D239): each pellet pushes its cell away from the socket "
          "by its extrusion distance x its drag, only when wet; no cost, no wake",
          "[emission][vent][part][gate1]") {
  evolab::SimConfig config;
  const evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const float half = static_cast<float>(world.heightmap().resolution - 1) * kCell * 0.5f;
  const auto wetSite = findSite(world, true, 6.0f);
  const auto drySite = findSite(world, false, 4.0f);
  REQUIRE(wetSite.has_value());
  REQUIRE(drySite.has_value());
  const auto cap = static_cast<std::size_t>(evolab::kEnergonMaxBytesPerBlob);

  SECTION("the helper is the derivation: a full pellet ~0.00032, a 1-byte one 1/64 of it") {
    CHECK(evolab::stem::ventTapeRecoil(0) == 0.0f);
    CHECK(evolab::stem::ventTapeRecoil(cap) == Catch::Approx(derivedRecoil(cap)).epsilon(1e-5));
    CHECK(evolab::stem::ventTapeRecoil(cap) == Catch::Approx(0.00031944).epsilon(1e-3));
    CHECK(evolab::stem::ventTapeRecoil(1) * 64.0f ==
          Catch::Approx(evolab::stem::ventTapeRecoil(cap)).epsilon(1e-5));
    CHECK(evolab::stem::ventTapeRecoil(3 * cap + 17) ==
          Catch::Approx(derivedRecoil(3 * cap + 17)).epsilon(1e-5));
  }

  SECTION("one full pellet pushes the kite away from the socket by the derived amount") {
    evolab::Organism kite;
    kiteDrivingOnlyItsFlagellum(kite, world, wetSite->first, wetSite->second, 0.7f, 0.0f);
    const std::vector<std::uint8_t> vents = actuatorVents(kite);
    REQUIRE(!vents.empty());
    const EmissionParcel tape = ventTape(kite, vents.front(), cap, 200);
    kite.emissions.push_back(tape);
    evolab::EnergonField field(3, noSupply());
    evolab::Rng rng(4);
    evolab::stem::releaseEmissions(kite, world, field, rng);
    const float f = static_cast<float>(derivedRecoil(cap));
    const float dx = std::sin(tape.yaw);
    const float dz = std::cos(tape.yaw);
    REQUIRE(kite.queuedImpulses.size() == 1);
    const evolab::Organism::QueuedImpulse& j = kite.queuedImpulses.front();
    CHECK(j.nodeId == actuatorOf(kite).id);
    CHECK(j.x == Catch::Approx(-dx * f).margin(1e-8));
    CHECK(j.z == Catch::Approx(-dz * f).margin(1e-8));
    CHECK(kite.lastVentRecoil == Catch::Approx(f).epsilon(1e-5));
    CHECK(kite.lastThrustImpulse == 0.0f);  // a vent is not a stroke
    CHECK(kite.lastWakeParcelStrings == 0);  // no wake
    CHECK(field.blobs().size() == 1);       // the pellet, and nothing else
    // The body step: overdamped (D159), the kite of n wet cells moves f / (n x kCellWaterDrag)
    // away from the socket.
    const auto c0 = dragCentre(kite);
    evolab::capacity::runLocomotion(kite, world, kCell, kHeight, half, rng);
    const auto c1 = dragCentre(kite);
    const float away = -((c1.first - c0.first) * dx + (c1.second - c0.second) * dz);
    const float expected = f / (static_cast<float>(kite.nodes.size()) * evolab::kCellWaterDrag);
    std::cout << "[emission 10] full pellet: recoil=" << f << " kite (" << kite.nodes.size()
              << " cells) moved " << away << " away from the socket (expected " << expected
              << ")\n";
    CHECK(away == Catch::Approx(expected).epsilon(0.25));
  }

  SECTION("a half-full pellet pushes half; a 1-byte pellet 1/64") {
    float recoil[3] = {0.0f, 0.0f, 0.0f};
    const std::size_t sizes[3] = {cap, cap / 2, 1};
    for (int k = 0; k < 3; ++k) {
      evolab::Organism kite;
      kiteDrivingOnlyItsFlagellum(kite, world, wetSite->first, wetSite->second, 0.0f, 0.0f);
      kite.emissions.push_back(ventTape(kite, actuatorVents(kite).front(), sizes[k], 50));
      evolab::EnergonField field(3, noSupply());
      evolab::Rng rng(4);
      evolab::stem::releaseEmissions(kite, world, field, rng);
      REQUIRE(kite.queuedImpulses.size() == 1);
      recoil[k] = std::hypot(kite.queuedImpulses.front().x, kite.queuedImpulses.front().z);
      CHECK(recoil[k] == Catch::Approx(derivedRecoil(sizes[k])).epsilon(1e-4));
    }
    CHECK(recoil[1] == Catch::Approx(0.5f * recoil[0]).epsilon(1e-4));
    CHECK(recoil[2] == Catch::Approx(recoil[0] / 64.0f).epsilon(1e-4));
  }

  SECTION("a dry vent pushes nothing; nor does a wet one with the harness's locomotion off") {
    for (int k = 0; k < 2; ++k) {
      const auto& site = k == 0 ? drySite : wetSite;
      evolab::Organism kite;
      kiteDrivingOnlyItsFlagellum(kite, world, site->first, site->second, 0.0f, 0.0f);
      kite.disableNurseryLocomotion = k == 1;
      const EmissionParcel tape = ventTape(kite, actuatorVents(kite).front(), cap, 200);
      REQUIRE(world.isWetWorld(tape.x, tape.z, kCell) == (k == 1));
      kite.emissions.push_back(tape);
      evolab::EnergonField field(3, noSupply());
      evolab::Rng rng(4);
      evolab::stem::releaseEmissions(kite, world, field, rng);
      CHECK(kite.queuedImpulses.empty());
      CHECK(kite.lastVentRecoil == 0.0f);
      CHECK(kite.lastVentedUnits == tape.units);  // the tape still leaves
      CHECK(field.blobs().size() == 1);
    }
  }

  SECTION("a vent on one side only turns the body, the way its lever says") {
    evolab::Organism probe;
    kiteDrivingOnlyItsFlagellum(probe, world, wetSite->first, wetSite->second, 0.3f, 0.0f);
    const std::vector<std::uint8_t> vents = actuatorVents(probe);
    REQUIRE(vents.size() >= 2);
    float turns[2] = {0.0f, 0.0f};
    for (int k = 0; k < 2; ++k) {
      const std::uint8_t socket = k == 0 ? vents.front() : vents.back();
      evolab::Organism kite;
      kiteDrivingOnlyItsFlagellum(kite, world, wetSite->first, wetSite->second, 0.3f, 0.0f);
      evolab::Organism still = kite;  // the control: the same body, no recoil
      const EmissionParcel tape = ventTape(kite, socket, 8 * cap, 200);
      kite.emissions.push_back(tape);
      evolab::EnergonField field(3, noSupply());
      evolab::Rng rng(4);
      evolab::stem::releaseEmissions(kite, world, field, rng);
      REQUIRE(kite.queuedImpulses.size() == 1);
      // Its torque about the drag centre: r x F = rz Fx - rx Fz (yaw positive north -> east).
      const auto c = dragCentre(kite);
      const evolab::SkeletonNode& a = actuatorOf(kite);
      const float torque = (a.worldZ - c.second) * kite.queuedImpulses.front().x -
                           (a.worldX - c.first) * kite.queuedImpulses.front().z;
      const float y0 = rootYaw(kite);
      evolab::capacity::runLocomotion(kite, world, kCell, kHeight, half, rng);
      evolab::Rng rng2(4);
      const float s0 = rootYaw(still);
      evolab::capacity::runLocomotion(still, world, kCell, kHeight, half, rng2);
      turns[k] = (rootYaw(kite) - y0) - (rootYaw(still) - s0);
      std::cout << "[emission 10] vent " << int(socket) << ": torque=" << torque
                << " turn (less the control's)=" << turns[k] << '\n';
      REQUIRE(std::abs(torque) > 1e-6f);
      CHECK(turns[k] * torque > 0.0f);  // turns the way its torque says
    }
    CHECK(turns[0] * turns[1] < 0.0f);  // the two sides turn opposite ways
  }

  SECTION("through the push: the recoil is the tape's, the ledger does not drift, the flagellum's "
          "thrust is unchanged beside it") {
    evolab::Organism kite;
    kiteDrivingOnlyItsFlagellum(kite, world, wetSite->first, wetSite->second, 0.7f, 0.5f);
    const std::uint8_t vent = actuatorVents(kite).front();
    for (RegisterTemplate& t : actuatorOf(kite).energyRegister.templates) {
      t.drive[vent] = evolab::valveLevel(0.5f);
    }
    evolab::EnergonField field(3, noSupply());
    evolab::Rng rng(9);
    REQUIRE(evolab::stem::organismLedgerDrift(kite) == 0);
    // The kite swims about 1.6 a tick here; 15 ticks keep both sockets in the site's open water.
    for (int t = 1; t <= 15; ++t) {
      INFO("tick " << t);
      evolab::stem::push(kite, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
      const auto tapes = parcelsOf(kite, EmissionKind::Tape);
      const auto strokes = parcelsOf(kite, EmissionKind::Flagellum);
      REQUIRE(tapes.size() == 1);
      REQUIRE(strokes.size() == 1);
      const std::size_t bytes = tapes.front()->tape.size();
      const std::uint64_t work = strokes.front()->work;
      const float sYaw = tapes.front()->yaw;
      const float fYaw = strokes.front()->yaw;
      REQUIRE(world.isWetWorld(tapes.front()->x, tapes.front()->z, kCell));
      REQUIRE(world.isWetWorld(strokes.front()->x, strokes.front()->z, kCell));
      const std::uint64_t entropy = kite.ledgerEntropy;
      const std::uint64_t toField = kite.ledgerReleasedToField;
      const std::uint64_t units = tapes.front()->units;
      const std::uint64_t value0 = field.freeValue();
      const std::uint64_t tapeValue = sumOf(tapes.front()->tape);
      evolab::stem::releaseEmissions(kite, world, field, rng);
      // No extra cost: the release books nothing but the tape's units into the water.
      CHECK(kite.ledgerEntropy == entropy);
      CHECK(kite.ledgerReleasedToField - toField == units);
      CHECK(field.freeValue() - value0 == tapeValue);
      // The stroke's impulse exactly as D74 (emission 5), and the vent's recoil beside it.
      const float thrust = static_cast<float>(work) * evolab::kActuatorThrustPerStrokeByte *
                           evolab::kFlagellumThrustEfficiency;
      CHECK(kite.lastThrustImpulse == Catch::Approx(thrust).epsilon(1e-6));
      CHECK(kite.lastVentRecoil == Catch::Approx(derivedRecoil(bytes)).epsilon(1e-4));
      // Two impulses at the actuator, the stroke's and the recoil, told apart by size (the
      // stroke's is over ten times the recoil's here).
      REQUIRE(kite.queuedImpulses.size() == 2);
      const bool strokeFirst = std::hypot(kite.queuedImpulses[0].x, kite.queuedImpulses[0].z) >
                               std::hypot(kite.queuedImpulses[1].x, kite.queuedImpulses[1].z);
      const evolab::Organism::QueuedImpulse& stroke = kite.queuedImpulses[strokeFirst ? 0 : 1];
      const evolab::Organism::QueuedImpulse& recoil = kite.queuedImpulses[strokeFirst ? 1 : 0];
      CHECK(stroke.x == Catch::Approx(-std::sin(fYaw) * thrust).margin(1e-7));
      CHECK(stroke.z == Catch::Approx(-std::cos(fYaw) * thrust).margin(1e-7));
      CHECK(recoil.x == Catch::Approx(-std::sin(sYaw) * derivedRecoil(bytes)).margin(1e-7));
      CHECK(recoil.z == Catch::Approx(-std::cos(sYaw) * derivedRecoil(bytes)).margin(1e-7));
      evolab::capacity::runLocomotion(kite, world, kCell, kHeight, half, rng);
      CHECK(evolab::stem::organismLedgerDrift(kite) == 0);
      CHECK(evolab::stem::ledgerImbalancedNodes(kite) == 0);
      field.clear();
    }
    CHECK(evolab::stem::organismLedgerDrift(kite) == 0);
  }

  SECTION("each kind books its own recoil: a vent's, a bleed's and a sac leak's") {
    evolab::Organism kite;
    kiteDrivingOnlyItsFlagellum(kite, world, wetSite->first, wetSite->second, 0.0f, 0.0f);
    kite.emissions.push_back(ventTape(kite, actuatorVents(kite).front(), cap, 200));
    EmissionParcel bleed = ventTape(kite, actuatorVents(kite).front(), cap / 2, 200);
    bleed.kind = EmissionKind::Bleed;
    kite.emissions.push_back(bleed);
    evolab::EnergonField field(3, noSupply());
    evolab::Rng rng(4);
    evolab::stem::releaseEmissions(kite, world, field, rng);
    CHECK(kite.queuedImpulses.size() == 2);
    CHECK(kite.lastVentRecoil == Catch::Approx(derivedRecoil(cap)).epsilon(1e-5));
    CHECK(kite.lastBleedRecoil == Catch::Approx(derivedRecoil(cap / 2)).epsilon(1e-5));
    CHECK(kite.lastSacLeakRecoil == 0.0f);
    CHECK(kite.lastBledUnits == bleed.units);
  }
}

namespace {

// A lone cell at (x, z) with one open axon east of it (as emission 6: the end a dead receiver
// left, D220), its socket's drive 0.5 (32 units a tick into the axon); returns the cell.
evolab::Organism bleedingCell(float x, float z) {
  evolab::Organism o = bodyOf({cellAt(1, x, z, 400000)});
  evolab::AxonGenes genes = evolab::axonGenesAtSeed();
  genes.boneRestLength = 2.0f * evolab::nominalBoneLength(kCell);
  genes.srcSocket = 2;
  evolab::NeuralAxon axon = evolab::buildAxon(genes, 1, 0);
  axon.boneAngle = 3.14159265f / 2.0f;
  const evolab::AxonGrowthResult grown = evolab::growAxon(o, axon, kCell);
  REQUIRE(grown.outcome == evolab::AxonGrowthOutcome::Nothing);
  axon.dstNodeId = o.freshNodeId();
  axon.uncappedNodeId = axon.dstNodeId;
  axon.dstSocket = evolab::kNoSocket;
  axon.boneRestLength = grown.grownLength;
  axon.everJoined = true;
  axon.feedWeight = axon.feedWeightGene = 1.0f;
  axon.feedLearnRate = 0.0f;
  o.addNeuralAxon(axon);
  o.nodes.front().energyRegister.templates = {
      venting({{o.neuralAxons.front().srcSocket, 0.5f}}, {2, 4, 6})};
  return o;
}

}  // namespace

TEST_CASE("emission 11: a bleed and a sac's leak recoil as a vent does (D239): per pellet its "
          "extrusion distance x its drag, on the emitting cell, opposite the pellets' way out, "
          "only when wet; no cost",
          "[emission][axon][part][gate1]") {
  evolab::SimConfig config;
  const evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const float half = static_cast<float>(world.heightmap().resolution - 1) * kCell * 0.5f;
  const auto wetSite = findSite(world, true, 6.0f);
  const auto drySite = findSite(world, false, 6.0f);
  REQUIRE(wetSite.has_value());
  REQUIRE(drySite.has_value());
  const auto cap = static_cast<std::size_t>(evolab::kEnergonMaxBytesPerBlob);

  SECTION("a bleeding open axon pushes its sender away from the tip by the derived amount, every "
          "tick; the ledger does not drift") {
    evolab::Organism o = bleedingCell(wetSite->first, wetSite->second);
    evolab::EnergonField field(3, noSupply());
    evolab::Rng rng(6);
    REQUIRE(evolab::stem::organismLedgerDrift(o) == 0);
    for (int t = 1; t <= 20; ++t) {
      INFO("tick " << t);
      evolab::stem::push(o, static_cast<std::uint64_t>(t), evolab::kEntropyRate, rng);
      const auto tips = parcelsOf(o, EmissionKind::Bleed);
      REQUIRE(tips.size() == 1);
      const EmissionParcel tip = *tips.front();
      REQUIRE(world.isWetWorld(tip.x, tip.z, kCell));
      // The bleed leaves outward along the axon: its yaw points from the sender to the tip.
      const evolab::SkeletonNode& cell = o.nodes.front();
      CHECK(std::sin(tip.yaw) * (tip.x - cell.worldX) + std::cos(tip.yaw) * (tip.z - cell.worldZ) >
            0.0f);
      REQUIRE(tip.tape.size() > cap);  // a dim pattern: several pellets a tick
      const std::uint64_t entropy = o.ledgerEntropy;
      const std::uint64_t toField = o.ledgerReleasedToField;
      evolab::stem::releaseEmissions(o, world, field, rng);
      CHECK(o.ledgerEntropy == entropy);                     // no cost
      CHECK(o.ledgerReleasedToField - toField == tip.units);  // the tape, and nothing else
      const float f = static_cast<float>(derivedRecoil(tip.tape.size()));
      REQUIRE(o.queuedImpulses.size() == 1);
      const evolab::Organism::QueuedImpulse& j = o.queuedImpulses.front();
      CHECK(j.nodeId == cell.id);  // the axon's live end
      CHECK(j.x == Catch::Approx(-std::sin(tip.yaw) * f).margin(1e-7));
      CHECK(j.z == Catch::Approx(-std::cos(tip.yaw) * f).margin(1e-7));
      CHECK(o.lastBleedRecoil == Catch::Approx(f).epsilon(1e-5));
      CHECK(o.lastVentRecoil == 0.0f);
      // The body step: one wet cell moves f / kCellWaterDrag, away from the tip.
      const float x0 = cell.worldX;
      const float z0 = cell.worldZ;
      evolab::capacity::runLocomotion(o, world, kCell, kHeight, half, rng);
      const float away = -((o.nodes.front().worldX - x0) * std::sin(tip.yaw) +
                           (o.nodes.front().worldZ - z0) * std::cos(tip.yaw));
      if (t == 1) {
        std::cout << "[emission 11] bleed: " << tip.tape.size() << " bytes, recoil " << f
                  << ", the cell moved " << away << " away from the tip (expected "
                  << f / evolab::kCellWaterDrag << ")\n";
      }
      CHECK(away == Catch::Approx(f / evolab::kCellWaterDrag).epsilon(0.05));
      CHECK(evolab::stem::organismLedgerDrift(o) == 0);
      CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
      field.clear();
    }
  }

  SECTION("a dry bleed pushes nothing; nor a wet one with the harness's locomotion off") {
    for (int k = 0; k < 2; ++k) {
      const auto& site = k == 0 ? drySite : wetSite;
      evolab::Organism o = bleedingCell(site->first, site->second);
      o.disableNurseryLocomotion = k == 1;
      evolab::EnergonField field(3, noSupply());
      evolab::Rng rng(6);
      evolab::stem::push(o, 1, evolab::kEntropyRate, rng);
      const auto tips = parcelsOf(o, EmissionKind::Bleed);
      REQUIRE(tips.size() == 1);
      REQUIRE(world.isWetWorld(tips.front()->x, tips.front()->z, kCell) == (k == 1));
      const std::uint64_t units = tips.front()->units;
      evolab::stem::releaseEmissions(o, world, field, rng);
      CHECK(o.queuedImpulses.empty());
      CHECK(o.lastBleedRecoil == 0.0f);
      CHECK(o.lastBledUnits == units);  // the bleed still leaves
      CHECK(evolab::stem::organismLedgerDrift(o) == 0);
    }
  }

  SECTION("a sac's leak pushes the sac's cell away from its socket by its pellets' bytes; dry, "
          "nothing") {
    for (int k = 0; k < 2; ++k) {
      const auto& site = k == 0 ? wetSite : drySite;
      evolab::Organism kite;
      kiteDrivingOnlyItsFlagellum(kite, world, site->first, site->second, 0.4f, 0.0f);
      // A leak as the push leaves it (EmissionKind::SacLeak at a socket of the actuator, along
      // the socket), its units released as the hot bytes every release packs.
      EmissionParcel leak = ventTape(kite, actuatorVents(kite).front(), 0, 1);
      leak.kind = EmissionKind::SacLeak;
      leak.tape.clear();
      leak.units = 300;  // ~4,260 of value: 17 hot bytes, one pellet
      REQUIRE(world.isWetWorld(leak.x, leak.z, kCell) == (k == 0));
      kite.emissions.push_back(leak);
      evolab::EnergonField field(3, noSupply());
      evolab::Rng rng(4);
      const std::uint64_t entropy = kite.ledgerEntropy;
      const std::uint64_t toField = kite.ledgerReleasedToField;
      evolab::stem::releaseEmissions(kite, world, field, rng);
      CHECK(kite.ledgerEntropy == entropy);
      CHECK(kite.ledgerReleasedToField - toField == leak.units);
      std::size_t bytes = 0;
      for (const evolab::EnergonBlob& b : field.blobs()) {
        bytes += static_cast<std::size_t>(b.remaining);
      }
      REQUIRE(bytes > 0u);
      if (k == 1) {
        CHECK(kite.queuedImpulses.empty());
        CHECK(kite.lastSacLeakRecoil == 0.0f);
        continue;
      }
      const float f = static_cast<float>(derivedRecoil(bytes));
      REQUIRE(kite.queuedImpulses.size() == 1);
      const evolab::Organism::QueuedImpulse& j = kite.queuedImpulses.front();
      CHECK(j.nodeId == actuatorOf(kite).id);
      CHECK(j.x == Catch::Approx(-std::sin(leak.yaw) * f).margin(1e-8));
      CHECK(j.z == Catch::Approx(-std::cos(leak.yaw) * f).margin(1e-8));
      CHECK(kite.lastSacLeakRecoil == Catch::Approx(f).epsilon(1e-5));
      CHECK(kite.lastVentRecoil == 0.0f);
      CHECK(kite.lastBleedRecoil == 0.0f);
      std::cout << "[emission 11] sac leak: " << leak.units << " units as " << bytes
                << " bytes, recoil " << f << '\n';
    }
  }
}
