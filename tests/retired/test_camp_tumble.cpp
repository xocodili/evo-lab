#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismActuator.hpp"
#include "sim/NeuronSignal.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <random>

namespace {

void seedLocomotionFuel(evolab::ActuatorInteroception& interoception, std::uint32_t bytes = 8) {
  evolab::seedActuatorLocomotionFuelInteroception(interoception, bytes, bytes);
}

}  // namespace

TEST_CASE("M taste keeps tumble running", "[camp][tumble]") {
  evolab::ActuatorInteroception interoception;
  interoception.mouthTasteApproach = 0.4f;
  seedLocomotionFuel(interoception);
  const evolab::MotorIntent intent = evolab::computeCampMotorIntent(interoception);
  REQUIRE(intent.tumbleRateScale > 0.0f);
}

TEST_CASE("flat interoception allows tumble scaling", "[camp][tumble]") {
  evolab::ActuatorInteroception interoception;
  seedLocomotionFuel(interoception);
  const evolab::MotorIntent intent = evolab::computeCampMotorIntent(interoception);
  REQUIRE(intent.tumbleRateScale > 0.0f);
}

TEST_CASE("tumble phenotype jitters at spawn", "[camp][tumble]") {
  std::mt19937 rng(5150);
  evolab::Organism organism =
      evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 100, 0, 1.0f);
  organism.finalizeSpawn(rng);
  const bool rateMoved =
      organism.tumbleRateFactor != evolab::kDefaultTumbleRateFactor;
  const bool turnMoved =
      organism.tumbleTurnFactor != evolab::kDefaultTumbleTurnFactor;
  REQUIRE((rateMoved || turnMoved));
  REQUIRE(organism.tumbleChiralityBias >= -evolab::kTumbleChiralityBiasMax);
  REQUIRE(organism.tumbleChiralityBias <= evolab::kTumbleChiralityBiasMax);
}

TEST_CASE("positive chirality bias skews tumble direction", "[camp][tumble]") {
  std::mt19937 rng(9001);
  int rightTurns = 0;
  constexpr int kTrials = 400;
  constexpr float kBias = 0.75f;
  const float rightProb =
      0.5f + 0.5f * std::clamp(kBias, -evolab::kTumbleChiralityBiasMax,
                               evolab::kTumbleChiralityBiasMax);
  for (int i = 0; i < kTrials; ++i) {
    if (evolab::chaosBernoulli(rightProb, rng)) {
      ++rightTurns;
    }
  }
  REQUIRE(rightTurns > static_cast<int>(kTrials * rightProb * 0.75f));
  REQUIRE(rightTurns < static_cast<int>(kTrials * rightProb * 1.25f));
}

TEST_CASE("strong P approach lowers tumble without freezing it", "[camp][tumble]") {
  evolab::ActuatorInteroception flat;
  seedLocomotionFuel(flat);
  evolab::ActuatorInteroception approaching = flat;
  approaching.approach = 0.6f;
  const float flatScale = evolab::computeCampMotorIntent(flat).tumbleRateScale;
  const float approachScale = evolab::computeCampMotorIntent(approaching).tumbleRateScale;
  REQUIRE(approachScale < flatScale);
  REQUIRE(approachScale > 0.0f);
}
