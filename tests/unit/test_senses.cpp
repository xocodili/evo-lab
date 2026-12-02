// Senses v1 (D162, Paul 2026-12-01).
//   (1) touch in every cell: its collision circle's hard contacts (the shore, another body's cells
//       or bones, its own cells it is not bonded to), read n / (1 + n), priced as a cheap
//       specialty (Paul 2026-12-01: the entropy rate of a cell, SpecialtySize::touch);
//   (2) the state byte mixes fill, the receptor, touch, the cone's solid share and light, each by
//       its own per-cell heritable weight (superseded by D165: one bit per sense, each set at its
//       own heritable threshold; tests/unit/test_bitfield.cpp);
//   (3) the perceptor's cone reads three states: solid (land, another body), food by worth, clear;
//   (4) a light meter on the perceptor: the sun's strength, a cheap specialty.

#include "sim/BarrenWorld.hpp"
#include "sim/CampLocomotionBody.hpp"
#include "sim/CampTopology.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonString.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/ShoreBoundary.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"
#include "support/CleanTank.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace evolab;
constexpr float kCell = kWorldCellSize;
constexpr float kHeight = kTerrainHeightScale;
const float kR = cellColliderRadius(kCell);

void translate(Organism& o, float dx, float dz) {
  for (SkeletonNode& n : o.nodes) {
    n.worldX += dx;
    n.worldZ += dz;
  }
  for (NeuralAxon& a : o.neuralAxons) {
    a.uncappedWorldX += dx;
    a.uncappedWorldZ += dz;
  }
}

SkeletonNode& cell(Organism& o, NeuronType type) {
  for (SkeletonNode& n : o.nodes) {
    if (n.alive && n.neuron == type) {
      return n;
    }
  }
  FAIL("no such cell");
  return o.nodes.front();
}

struct Tank {
  testsupport::CleanTank tank;
  ShoreBoundary shore;
  Organism kite;
  Tank() {
    REQUIRE(tank.population.seedCamperAt(tank.world, kCell, kHeight, tank.siteX, tank.siteZ, 42));
    kite = tank.population.organisms().front();
    shore.update(tank.world, kCell);
    REQUIRE(shore.valid());
  }
};

int touching(const Organism& o) {
  int n = 0;
  for (const SkeletonNode& c : o.nodes) {
    n += c.touchReading > 0.0f ? 1 : 0;
  }
  return n;
}

}  // namespace

TEST_CASE("senses 1: touch reads a cell's hard contacts (the shore, another body, its own "
          "unbonded cells) as yes or no, and nothing otherwise",
          "[senses][touch][part][gate1]") {
  Tank t;
  SECTION("alone in clear water: no cell touches (a kite's cells are all bonded)") {
    std::vector<Organism> pop{t.kite};
    capacity::senseContacts(pop, &t.shore, kCell, 1.0f);
    CHECK(touching(pop[0]) == 0);
  }
  SECTION("another kite: touch at contact, none a hair beyond it") {
    // Kite B is kite A moved so that B's west-most cell sits just inside one diameter east of A's
    // east-most cell.
    const auto east = std::max_element(t.kite.nodes.begin(), t.kite.nodes.end(),
                                       [](auto& a, auto& b) { return a.worldX < b.worldX; });
    const auto west = std::min_element(t.kite.nodes.begin(), t.kite.nodes.end(),
                                       [](auto& a, auto& b) { return a.worldX < b.worldX; });
    const float dx = east->worldX + 2.0f * kR - 0.01f - west->worldX;
    const float dz = east->worldZ - west->worldZ;
    Organism b = t.kite;
    b.id = t.kite.id + 1;
    translate(b, dx, dz);
    std::vector<Organism> pop{t.kite, b};
    capacity::senseContacts(pop, &t.shore, kCell, 1.0f);
    const float eastTouch = pop[0].findNode(east->id)->touchReading;
    const float westTouch = pop[1].findNode(west->id)->touchReading;
    std::cout << "[senses 1] kite on kite: A's east cell " << eastTouch << ", B's west cell "
              << westTouch << ", cells touching " << touching(pop[0]) << " + "
              << touching(pop[1]) << '\n';
    CHECK(eastTouch == 1.0f);
    CHECK(westTouch == 1.0f);
    for (const Organism& o : pop) {
      for (const SkeletonNode& c : o.nodes) {
        CHECK((c.touchReading == 0.0f || c.touchReading == 1.0f));  // yes or no (2026-12-02)
      }
    }
    translate(pop[1], 0.1f, 0.0f);  // a gap of 0.09 (the tolerance is 0.001)
    capacity::senseContacts(pop, &t.shore, kCell, 1.0f);
    CHECK(touching(pop[0]) == 0);
    CHECK(touching(pop[1]) == 0);
  }
  SECTION("its own cells: an unbonded cell at contact is felt, a bonded one is not") {
    Organism o = t.kite;
    SkeletonNode& m = cell(o, NeuronType::Mouth);
    SkeletonNode& a = cell(o, NeuronType::Actuator);
    a.worldX = m.worldX + 2.0f * kR - 0.01f;
    a.worldZ = m.worldZ;
    {
      std::vector<Organism> pop{o};  // every pair wired: bonded
      capacity::senseContacts(pop, &t.shore, kCell, 1.0f);
      CHECK(pop[0].findNode(m.id)->touchReading == 0.0f);
      CHECK(pop[0].findNode(a.id)->touchReading == 0.0f);
    }
    o.neuralAxons.erase(std::remove_if(o.neuralAxons.begin(), o.neuralAxons.end(),
                                       [&](const NeuralAxon& x) {
                                         return (x.srcNodeId == m.id && x.dstNodeId == a.id) ||
                                                (x.srcNodeId == a.id && x.dstNodeId == m.id);
                                       }),
                        o.neuralAxons.end());
    std::vector<Organism> pop{o};
    capacity::senseContacts(pop, &t.shore, kCell, 1.0f);
    // One contact reads 1 (Paul 2026-12-02: touch is yes or no; it read n / (1 + n) = 0.5), and
    // sets the touch bit of the cell's signal.
    CHECK(pop[0].findNode(m.id)->touchReading == 1.0f);
    CHECK(pop[0].findNode(a.id)->touchReading == 1.0f);
    const auto touchBit = [&](const SkeletonNode& c) {
      return ((stem::stemStateByte(pop[0], c) >> static_cast<unsigned>(SenseBit::Touch)) & 1u) != 0;
    };
    CHECK(touchBit(*pop[0].findNode(m.id)));
    CHECK(touchBit(*pop[0].findNode(a.id)));
  }
  SECTION("three contacts read the same as one: touch is yes or no") {
    // The mouth unbonded from the other three, each set at contact round it 120 degrees apart
    // (they stay more than a diameter from each other): three contacts on the mouth.
    Organism o = t.kite;
    SkeletonNode& m = cell(o, NeuronType::Mouth);
    const std::uint32_t mid = m.id;
    o.neuralAxons.erase(std::remove_if(o.neuralAxons.begin(), o.neuralAxons.end(),
                                       [&](const NeuralAxon& x) {
                                         return x.srcNodeId == mid || x.dstNodeId == mid;
                                       }),
                        o.neuralAxons.end());
    int k = 0;
    for (SkeletonNode& c : o.nodes) {
      if (c.id == mid) {
        continue;
      }
      const float angle = 2.0943951f * static_cast<float>(k++);
      c.worldX = m.worldX + (2.0f * kR - 0.01f) * std::sin(angle);
      c.worldZ = m.worldZ + (2.0f * kR - 0.01f) * std::cos(angle);
    }
    REQUIRE(k == 3);
    std::vector<Organism> pop{o};
    capacity::senseContacts(pop, &t.shore, kCell, 1.0f);
    CHECK(pop[0].findNode(mid)->touchReading == 1.0f);  // three contacts: 1, as one contact
    for (const SkeletonNode& c : pop[0].nodes) {
      CHECK(c.touchReading == 1.0f);  // each of the three: one contact (the mouth), 1
    }
    CHECK(((stem::stemStateByte(pop[0], *pop[0].findNode(mid)) >>
            static_cast<unsigned>(SenseBit::Touch)) & 1u) != 0);
  }
  SECTION("the shore: a cell whose circle reaches land touches it") {
    // A wet point within a radius of land, from the shore's own field.
    const auto& field = t.shore.field();
    float px = 0.0f;
    float pz = 0.0f;
    bool found = false;
    for (float x = t.tank.siteX; x < t.tank.siteX + 60.0f && !found; x += 0.05f) {
      const float d = field.distance({x, t.tank.siteZ});
      if (d > 0.1f && d < kR - 0.1f) {
        px = x;
        pz = t.tank.siteZ;
        found = true;
      }
    }
    REQUIRE(found);
    Organism o = t.kite;
    SkeletonNode& m = cell(o, NeuronType::Mouth);
    translate(o, px - m.worldX, pz - m.worldZ);
    std::vector<Organism> pop{o};
    capacity::senseContacts(pop, &t.shore, kCell, 1.0f);
    std::cout << "[senses 1] at the shore (clearance " << field.distance({px, pz}) - kR
              << "): mouth touch " << pop[0].findNode(m.id)->touchReading << '\n';
    CHECK(pop[0].findNode(m.id)->touchReading == 1.0f);
    // No land: nothing.
    capacity::senseContacts(pop, nullptr, kCell, 1.0f);
    CHECK(pop[0].findNode(m.id)->touchReading == 0.0f);
  }
}

TEST_CASE("senses 2: the perceptor's cone reads three states: solid (land, another body), food "
          "by worth, clear water",
          "[senses][cone][part][gate1]") {
  Tank t;
  Organism& o = t.kite;
  SkeletonNode& p = cell(o, NeuronType::Perceptor);
  const float heading = campLocomotionBodyYaw(o) + senseConeLinkTurn(p);
  const float range = capacity::senseConeRange(p, kCell);
  const float half = static_cast<float>(t.tank.world.heightmap().resolution - 1) * kCell * 0.5f;
  const auto readCone = [&](std::vector<Organism>& pop, EnergonField& field) {
    field.prepareSpatialQueries(kCell, half, t.tank.world);
    capacity::senseContacts(pop, &t.shore, kCell, 1.0f);
    Rng rng(1);
    capacity::runReceptors(pop[0], field, kCell, 1.0f, rng);
    const SkeletonNode& q = *pop[0].findNode(p.id);
    return std::pair<float, float>{capacity::coneSolidReading(q), q.perceptIntensity};
  };
  EnergonConfig noSun;
  noSun.supply = 0.0f;
  SECTION("clear water: neither") {
    EnergonField field(42, noSun);
    std::vector<Organism> pop{o};
    const auto [solid, food] = readCone(pop, field);
    CHECK(solid == 0.0f);
    CHECK(food == 0.0f);
  }
  SECTION("food: food, not solid") {
    EnergonField field(42, noSun);
    field.injectBlob(makeWetSunfallBlob(p.worldX + std::sin(heading) * 0.6f * range,
                                        p.worldZ + std::cos(heading) * 0.6f * range,
                                        kChompFieldBytes, 128));
    std::vector<Organism> pop{o};
    const auto [solid, food] = readCone(pop, field);
    std::cout << "[senses 2] food in the cone: solid " << solid << ", food " << food << '\n';
    CHECK(solid == 0.0f);
    CHECK(food > 0.0f);
  }
  SECTION("another body: solid, its share of the cone") {
    EnergonField field(42, noSun);
    Organism b = o;
    b.id = o.id + 1;
    SkeletonNode& bm = cell(b, NeuronType::Mouth);
    // B's mouth on the cone's axis at 0.6 of its range, the rest of B behind it.
    translate(b, p.worldX + std::sin(heading) * 0.6f * range - bm.worldX,
              p.worldZ + std::cos(heading) * 0.6f * range - bm.worldZ);
    std::vector<Organism> pop{o, b};
    const auto [solid, food] = readCone(pop, field);
    std::cout << "[senses 2] a kite in the cone: solid " << solid << '\n';
    CHECK(solid > 0.05f);
    CHECK(solid < 1.0f);
    CHECK(food == 0.0f);
  }
  SECTION("land: solid, most of the cone when it looks onto the beach") {
    EnergonField field(42, noSun);
    // A wet point whose cone axis lies on land from 0.3 of the range on, searched over the
    // tank.
    const auto& f = t.shore.field();
    float bx = 0.0f;
    float bz = 0.0f;
    bool found = false;
    for (float x = -half; x <= half && !found; x += 0.1f) {
      for (float z = -half; z <= half && !found; z += 0.1f) {
        const auto ahead = [&](float k) {
          return f.distance({x + std::sin(heading) * k * range, z + std::cos(heading) * k * range});
        };
        if (f.distance({x, z}) > 0.0f && ahead(0.3f) < 0.0f && ahead(0.6f) < 0.0f &&
            ahead(1.0f) < 0.0f) {
          bx = x;
          bz = z;
          found = true;
        }
      }
    }
    if (!found) {
      SKIP("no straight beach along the cone's heading from the tank's site");
    }
    Organism moved = o;
    translate(moved, bx - p.worldX, bz - p.worldZ);
    std::vector<Organism> pop{moved};
    const auto [solid, food] = readCone(pop, field);
    std::cout << "[senses 2] the cone onto the beach: solid " << solid << '\n';
    CHECK(solid > 0.5f);
  }
}

TEST_CASE("senses 3: the light meter follows the day, and the new senses are priced (touch a "
          "sense of the cell's circle, light a cheap specialty)",
          "[senses][light][part][gate1]") {
  Tank t;
  Organism& o = t.kite;
  const DayCycle day(kTicksPerDay);
  EnergonConfig noSun;
  noSun.supply = 0.0f;
  EnergonField field(42, noSun);
  const float half = static_cast<float>(t.tank.world.heightmap().resolution - 1) * kCell * 0.5f;
  field.prepareSpatialQueries(kCell, half, t.tank.world);
  int night = 0;
  int day0 = 0;
  float peak = 0.0f;
  for (std::uint64_t tick = 0; tick < kTicksPerDay; tick += 30) {
    const float sun = day.sunIntensity(tick);
    Rng rng(1);
    capacity::runReceptors(o, field, kCell, sun, rng);
    const float light = capacity::lightReading(cell(o, NeuronType::Perceptor));
    CHECK(light == confidenceToUnit(diurnalLightConfidence(sun)));
    CHECK(capacity::lightReading(cell(o, NeuronType::Mouth)) == 0.0f);  // no meter
    night += sun <= 0.0f ? 1 : 0;
    day0 += light > 0.0f ? 1 : 0;
    peak = std::max(peak, light);
    if (sun <= 0.0f) {
      CHECK(light == 0.0f);
    }
  }
  std::cout << "[senses 3] light over a day (every 30 ticks): " << day0 << " samples lit, "
            << night << " dark, peak " << peak << '\n';
  CHECK(night > 0);
  CHECK(day0 > 0);
  CHECK(peak == 1.0f);

  // Prices (Paul 2026-12-01): touch and the light meter are cheap specialties, the entropy rate
  // of a cell each (build kEntropyRate x a cell's build, rent kEntropyRate x its basal, in the
  // basal); touch is charged nothing as a sense (senseCostPerTick is taste or the cone alone).
  for (const SkeletonNode& c : o.nodes) {
    float other = 0.0f;
    if (capacity::stemTastes(c)) {
      other = capacity::tasteCostPerTick(c.tasteRadiusFactor);
    } else if (c.neuron == NeuronType::Perceptor) {
      other = capacity::senseAreaCostPerTick(c.senseConeRangeFactor, c.senseConeHalfAngle);
    }
    CHECK(capacity::senseCostPerTick(c) == Catch::Approx(other));
    const capacity::SpecialtySize size = capacity::specialtySize(c, 0, kEntropyRate);
    CHECK(size.touch == kEntropyRate);
    CHECK(size.light == (c.neuron == NeuronType::Perceptor ? kEntropyRate : 0.0f));
    SkeletonNode without = c;
    without.alive = false;  // a dead cell senses nothing and pays nothing
    CHECK(capacity::specialtySize(without, 0, kEntropyRate).touch == 0.0f);
  }
  std::cout << "[senses 3] touch and light meter each "
            << kEntropyRate * static_cast<float>(kStemCellBasalCostPerTick) << " a tick (build "
            << kEntropyRate * static_cast<float>(kParthenogenesisStepBasalCost) << ")\n";
}

// senses 4 (the attention weights round-trip; a file without them loads the weights of its old
// byte) and senses 5 (bit-identity of the state byte with the byte before D162) were retired with
// the weighted state byte by D165 (2026-12-02): the signal is now one bit per sense, and the
// thresholds' round trip and the legacy load are tested in test_bitfield.cpp (bitfield 5).
