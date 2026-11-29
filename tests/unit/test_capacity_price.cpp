// The price of a capacity (D125, D126, Paul 2026-11-29): every specialised capacity, and every
// socket, costs kParthenogenesisStepBasalCost x S to build and kAxonTransitBasalCostPerTick x S a
// tick, S its size in cell-equivalents (capacity::specialtySize, Capacities.hpp), on top of the
// cell's own step cost and basal.

#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/Genome.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

using evolab::NeuronType;
using evolab::SocketType;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kStep = static_cast<float>(evolab::kParthenogenesisStepBasalCost);
constexpr float kRent = static_cast<float>(evolab::kAxonTransitBasalCostPerTick);

evolab::Organism gen0Kite() {
  evolab::Rng rng = evolab::chaosSpawnRng(42, evolab::kChaosSaltCamper);
  evolab::Organism o = evolab::makeCamperOrganism(
      1, 0.0f, 0.0f, 0.0f, evolab::chaosInitialStorage(rng), 0,
      evolab::nominalBoneLength(evolab::kWorldCellSize), evolab::chaosSpawnHeading(rng));
  o.finalizeSpawn(rng);
  return o;
}

const evolab::SkeletonNode& cellOf(const evolab::Organism& o, NeuronType type) {
  const auto it = std::find_if(o.nodes.begin(), o.nodes.end(),
                               [&](const evolab::SkeletonNode& n) { return n.neuron == type; });
  REQUIRE(it != o.nodes.end());
  return *it;
}

float sockets(const evolab::SkeletonNode& n) {
  return static_cast<float>(n.socketTypes.size()) * evolab::kEntropyRate / kRent;
}

}  // namespace

TEST_CASE("price 1: each capacity's size, through existing constants (D125, D126)",
          "[capacity][price][part][gate1]") {
  const evolab::Organism kite = gen0Kite();
  const float seed = evolab::kStemTasteRadiusSeedFactor;

  SECTION("mouth: its sockets, its gape (gape / 32, D112) and its taste disc ((r / seed)^2)") {
    const evolab::SkeletonNode& m = cellOf(kite, NeuronType::Mouth);
    const evolab::capacity::SpecialtySize s = evolab::capacity::specialtySize(m, 0);
    CHECK(s.sockets == Catch::Approx(sockets(m)));
    CHECK(s.gape == Catch::Approx(static_cast<float>(evolab::capacity::biteBytes(m)) /
                                  static_cast<float>(evolab::kChompFieldBytes)));
    CHECK(s.sense == Catch::Approx(std::pow(m.tasteRadiusFactor / seed, 2.0f)));
    CHECK(s.resistance == 0.0f);
    CHECK(s.flagella == 0.0f);
  }
  SECTION("perceptor: its cone, the same price per area ((halfAngle / pi) (range / seed)^2)") {
    const evolab::SkeletonNode& p = cellOf(kite, NeuronType::Perceptor);
    const evolab::capacity::SpecialtySize s = evolab::capacity::specialtySize(p, 0);
    CHECK(s.sense == Catch::Approx((p.senseConeHalfAngle / kPi) *
                                   std::pow(p.senseConeRangeFactor / seed, 2.0f)));
    CHECK(s.gape == 0.0f);
    CHECK(s.resistance == 0.0f);
  }
  SECTION("actuator: a seed sense for its resistance receptor, a nominal bone per flagellum") {
    const evolab::SkeletonNode& a = cellOf(kite, NeuronType::Actuator);
    const evolab::capacity::SpecialtySize s = evolab::capacity::specialtySize(a, 0);
    const auto flagella =
        std::count(a.socketTypes.begin(), a.socketTypes.end(), SocketType::Flagellum);
    REQUIRE(flagella >= 1);  // the kite's actuator swims by one (D74)
    CHECK(s.resistance == Catch::Approx(1.0f));
    CHECK(s.flagella == Catch::Approx(static_cast<float>(flagella)));
    CHECK(s.sense == 0.0f);  // its receptor supersedes taste (D41)
  }
  SECTION("registers: 0.03 a slot (kRegisterSlotUpkeepPerTick / the rent unit)") {
    const evolab::SkeletonNode& c = cellOf(kite, NeuronType::Computer);
    const std::size_t slots = evolab::stem::registerSlotCount(kite, c);
    REQUIRE(slots > 0);
    CHECK(evolab::capacity::specialtySize(c, slots).registers ==
          Catch::Approx(static_cast<float>(slots) * evolab::kRegisterSlotUpkeepPerTick / kRent));
  }
  SECTION("vents and junctions are pores: nothing beyond their socket; a flagellum is a bone") {
    evolab::SkeletonNode c = cellOf(kite, NeuronType::Computer);
    const auto vent = std::find(c.socketTypes.begin(), c.socketTypes.end(), SocketType::Vent);
    REQUIRE(vent != c.socketTypes.end());
    const float before = evolab::capacity::specialtyBuildCost(c, 0);
    *vent = SocketType::Junction;
    CHECK(evolab::capacity::specialtyBuildCost(c, 0) == Catch::Approx(before));
    *vent = SocketType::Flagellum;
    CHECK(evolab::capacity::specialtyBuildCost(c, 0) == Catch::Approx(before + kStep));
  }
  SECTION("a socket more costs 0.24 to build (D126) and 0.03 a tick, as its D93 rent") {
    evolab::SkeletonNode c = cellOf(kite, NeuronType::Computer);
    const float build = evolab::capacity::specialtyBuildCost(c, 0);
    const float basal = evolab::stem::cellBasalPerTick(c);
    c.socketTypes.push_back(SocketType::Vent);
    CHECK(evolab::capacity::specialtyBuildCost(c, 0) - build ==
          Catch::Approx(kStep * evolab::kEntropyRate / kRent));
    CHECK(evolab::stem::cellBasalPerTick(c) - basal == Catch::Approx(evolab::kEntropyRate));
  }
}

TEST_CASE("price 2: build is the step cost times the size; the basal rent carries the sockets, "
          "gape, resistance and flagella; the sense and register rents are unchanged",
          "[capacity][price][part][gate1]") {
  const evolab::Organism kite = gen0Kite();
  for (const evolab::SkeletonNode& n : kite.nodes) {
    INFO("cell " << n.id);
    const std::size_t slots = evolab::stem::registerSlotCount(kite, n);
    const evolab::capacity::SpecialtySize s = evolab::capacity::specialtySize(n, slots);
    CHECK(evolab::capacity::specialtyBuildCost(n, slots) == Catch::Approx(kStep * s.total()));
    CHECK(evolab::stem::cellBasalPerTick(n) ==
          Catch::Approx(static_cast<float>(evolab::kStemCellBasalCostPerTick) +
                        kRent * (s.sockets + s.gape + s.resistance + s.flagella)));
    // The sensing upkeep is the sense's size at the rent unit (kTasteBaseCostPerTick = 1 unit).
    CHECK(evolab::capacity::senseCostPerTick(n) ==
          Catch::Approx(s.sense * evolab::kTasteBaseCostPerTick));
    // The register a gen-0 cell's plan wires is the register its body has wired.
    REQUIRE(n.plan != nullptr);
    CHECK(evolab::capacity::plannedRegisterSlots(*n.plan, n.id, n) == slots);
    // Gen-0 holds its build price (D117): the step cost and its capacities, within a unit.
    CHECK(std::fabs(static_cast<float>(n.structuralMass) -
                    (kStep + evolab::capacity::specialtyBuildCost(n, slots))) <= 1.0f);
  }
}
