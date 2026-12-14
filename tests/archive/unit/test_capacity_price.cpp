// The price of a capacity (D125, D126, Paul 2026-11-29): every specialised capacity, and every
// socket, costs kParthenogenesisStepBasalCost x S to build and kStemCellBasalCostPerTick x S a
// tick (a cell's basal; D132 cut an axon's rent, not this unit), S its size in cell-equivalents (capacity::specialtySize, Capacities.hpp), on top of the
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
constexpr float kRent = static_cast<float>(evolab::kStemCellBasalCostPerTick);

evolab::Organism gen0Kite() {
  evolab::Rng rng = evolab::chaosSpawnRng(42, evolab::kChaosSaltCamper);
  evolab::Organism o = evolab::makeCamperOrganism(
      1, 0.0f, 0.0f, 0.0f, evolab::chaosInitialStorage(evolab::kEntropyRate, rng), 0,
      evolab::nominalBoneLength(evolab::kWorldCellSize), evolab::chaosSpawnHeading(rng));
  o.finalizeSpawn(evolab::kEntropyRate, rng);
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
    const evolab::capacity::SpecialtySize s =
        evolab::capacity::specialtySize(m, 0, evolab::kEntropyRate);
    CHECK(s.sockets == Catch::Approx(sockets(m)));
    // D147: a nominal bone's volume share x gape / 32.
    CHECK(s.gape == Catch::Approx(static_cast<float>(evolab::capacity::biteBytes(m)) /
                                  static_cast<float>(evolab::kChompFieldBytes) *
                                  evolab::stem::frameVolumeShare(
                                      evolab::nominalBoneLength(evolab::kWorldCellSize))));
    CHECK(s.sense == Catch::Approx(std::pow(m.tasteRadiusFactor / seed, 2.0f)));
    // D162 (Paul 2026-12-01): touch, a cheap specialty on every live cell (the entropy rate); no
    // light meter.
    CHECK(s.touch == Catch::Approx(evolab::kEntropyRate));
    CHECK(s.light == 0.0f);
    CHECK(s.resistance == 0.0f);
    CHECK(s.flagella == 0.0f);
  }
  SECTION("perceptor: its cone, the same price per area ((halfAngle / pi) (range / seed)^2)") {
    const evolab::SkeletonNode& p = cellOf(kite, NeuronType::Perceptor);
    const evolab::capacity::SpecialtySize s =
        evolab::capacity::specialtySize(p, 0, evolab::kEntropyRate);
    CHECK(s.sense == Catch::Approx((p.senseConeHalfAngle / kPi) *
                                   std::pow(p.senseConeRangeFactor / seed, 2.0f)));
    // D162: touch and its light meter, cheap specialties (the entropy rate each).
    CHECK(s.touch == Catch::Approx(evolab::kEntropyRate));
    CHECK(s.light == Catch::Approx(evolab::kEntropyRate));
    CHECK(s.gape == 0.0f);
    CHECK(s.resistance == 0.0f);
  }
  SECTION("actuator: a seed sense for its resistance receptor, kEntropyRate per flagellum (D136)") {
    const evolab::SkeletonNode& a = cellOf(kite, NeuronType::Actuator);
    const evolab::capacity::SpecialtySize s =
        evolab::capacity::specialtySize(a, 0, evolab::kEntropyRate);
    const auto flagella =
        std::count(a.socketTypes.begin(), a.socketTypes.end(), SocketType::Flagellum);
    REQUIRE(flagella >= 1);  // the kite's actuator swims by one (D74)
    CHECK(s.resistance == Catch::Approx(1.0f));
    CHECK(s.flagella == Catch::Approx(static_cast<float>(flagella) * evolab::kEntropyRate));
    CHECK(s.sense == 0.0f);  // its receptor supersedes taste (D41)
    CHECK(s.touch == Catch::Approx(evolab::kEntropyRate));  // D162: touch, a cheap specialty
  }
  SECTION("registers: 0.03 a slot (registerSlotUpkeepPerTick(kEntropyRate) / the rent unit)") {
    const evolab::SkeletonNode& c = cellOf(kite, NeuronType::Computer);
    const std::size_t slots = evolab::stem::registerSlotCount(kite, c);
    REQUIRE(slots > 0);
    CHECK(evolab::capacity::specialtySize(c, slots, evolab::kEntropyRate).registers ==
          Catch::Approx(static_cast<float>(slots) *
                        evolab::registerSlotUpkeepPerTick(evolab::kEntropyRate) / kRent));
  }
  SECTION("vents and junctions are pores: nothing beyond their socket; a flagellum is cheap to "
          "build and to keep (D136): kEntropyRate of a cell's build and 0.03 a tick") {
    evolab::SkeletonNode c = cellOf(kite, NeuronType::Computer);
    const auto vent = std::find(c.socketTypes.begin(), c.socketTypes.end(), SocketType::Vent);
    REQUIRE(vent != c.socketTypes.end());
    const float before = evolab::capacity::specialtyBuildCost(c, 0, evolab::kEntropyRate);
    *vent = SocketType::Junction;
    CHECK(evolab::capacity::specialtyBuildCost(c, 0, evolab::kEntropyRate) ==
          Catch::Approx(before));
    const float basal = evolab::stem::cellBasalPerTick(c, evolab::kEntropyRate);
    *vent = SocketType::Flagellum;
    CHECK(evolab::capacity::specialtyBuildCost(c, 0, evolab::kEntropyRate) ==
          Catch::Approx(before + kStep * evolab::kEntropyRate));
    CHECK(evolab::stem::cellBasalPerTick(c, evolab::kEntropyRate) - basal ==
          Catch::Approx(evolab::kEntropyRate * kRent));
  }
  SECTION("a socket more costs kEntropyRate of a cell's build (D126) and 0.03 a tick, as its "
          "D93 rent") {
    evolab::SkeletonNode c = cellOf(kite, NeuronType::Computer);
    const float build = evolab::capacity::specialtyBuildCost(c, 0, evolab::kEntropyRate);
    const float basal = evolab::stem::cellBasalPerTick(c, evolab::kEntropyRate);
    c.socketTypes.push_back(SocketType::Vent);
    CHECK(evolab::capacity::specialtyBuildCost(c, 0, evolab::kEntropyRate) - build ==
          Catch::Approx(kStep * evolab::kEntropyRate / kRent));
    CHECK(evolab::stem::cellBasalPerTick(c, evolab::kEntropyRate) - basal ==
          Catch::Approx(evolab::kEntropyRate));
  }
}

TEST_CASE("price 2: build is the step cost times the size; the basal rent carries the sockets, "
          "gape, resistance and flagella; the sense and register rents are unchanged",
          "[capacity][price][part][gate1]") {
  const evolab::Organism kite = gen0Kite();
  for (const evolab::SkeletonNode& n : kite.nodes) {
    INFO("cell " << n.id);
    const std::size_t slots = evolab::stem::registerSlotCount(kite, n);
    const evolab::capacity::SpecialtySize s =
        evolab::capacity::specialtySize(n, slots, evolab::kEntropyRate);
    CHECK(evolab::capacity::specialtyBuildCost(n, slots, evolab::kEntropyRate) ==
          Catch::Approx(kStep * s.total()));
    CHECK(evolab::stem::cellBasalPerTick(n, evolab::kEntropyRate) ==
          Catch::Approx(static_cast<float>(evolab::kStemCellBasalCostPerTick) +
                        kRent * (s.sockets + evolab::kEntropyRate * s.gape + s.resistance +
                                 s.flagella + s.light + s.touch)));  // D147: the gape rents as a
                                                                     // frame; D162: light, touch
    // The sensing upkeep is the sense's size at the rent unit (kTasteBaseCostPerTick = 1 unit).
    CHECK(evolab::capacity::senseCostPerTick(n) ==
          Catch::Approx(s.sense * evolab::kTasteBaseCostPerTick));
    // The register a gen-0 cell's plan wires is the register its body has wired.
    REQUIRE(n.plan != nullptr);
    CHECK(evolab::capacity::plannedRegisterSlots(*n.plan, n.id, n) == slots);
    // Gen-0 holds its build price (D117): the step cost and its capacities, within a unit, and
    // the tank that holds its store (D157, exact: stem::tankStructure).
    CHECK(std::fabs(static_cast<float>(n.structuralMass) -
                    static_cast<float>(evolab::stem::tankStructure(n.tankBytes)) -
                    (kStep + evolab::capacity::specialtyBuildCost(n, slots,
                                                                  evolab::kEntropyRate))) <= 1.0f);
  }
}

TEST_CASE("price 0: construction is priced by DEB (D143): a cell's build is kDebStructureBuildDays "
          "of its basal, the unit of every build price",
          "[capacity][price][part][gate1]") {
  // A cell: kDebStructureBuildDays days (D142: kTicksPerDay ticks each) of its basal, in whole
  // units.
  const double days = static_cast<double>(evolab::kDebStructureBuildDays);
  CHECK(static_cast<double>(evolab::kParthenogenesisStepBasalCost) ==
        Catch::Approx(days * evolab::kTicksPerDay * evolab::kStemCellBasalCostPerTick).margin(0.5));
  // A bone at any length is priced by the one helper, against that unit: less than a cell at the
  // kite's lengths, more for a longer bone.
  const float side = evolab::nominalBoneLength(evolab::kWorldCellSize);
  CHECK(evolab::stem::lengthBuildCost(side) > 0.0f);
  CHECK(evolab::stem::lengthBuildCost(side * std::sqrt(2.0f)) > evolab::stem::lengthBuildCost(side));
  CHECK(evolab::stem::lengthBuildCost(side * std::sqrt(2.0f)) < kStep);
  // A specialty of size S costs a cell's build x S (D125); the seed gape is one nominal bone
  // (D147), built and rented as one.
  const evolab::Organism kite = gen0Kite();
  const evolab::SkeletonNode& m = cellOf(kite, NeuronType::Mouth);
  CHECK(evolab::capacity::biteBuildCost(m) ==
        Catch::Approx(kStep * evolab::capacity::specialtySize(m, 0, evolab::kEntropyRate).gape));
  const float gape = static_cast<float>(evolab::capacity::biteBytes(m)) /
                     static_cast<float>(evolab::kChompFieldBytes);
  CHECK(evolab::capacity::biteBuildCost(m) ==
        Catch::Approx(evolab::stem::lengthBuildCost(side) * gape).epsilon(1e-5));
  evolab::NeuralAxon nominalAxon;
  nominalAxon.boneRestLength = side;
  CHECK(evolab::capacity::biteRentPerTick(m, evolab::kEntropyRate) ==
        Catch::Approx(evolab::stem::axonRentPerTick(nominalAxon, evolab::kEntropyRate) * gape)
            .epsilon(1e-5));
}
