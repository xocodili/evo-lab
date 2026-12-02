// D156 (Paul, 2026-11-30): every bone holds its rest angle by its fibres. A joint is passive
// tissue in water without momentum: each axon across the bone undoes the world's entropy rate of
// its bend each tick, so a bundle of n fibres keeps (1 - rate)^n of it.
#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr std::uint32_t P = evolab::kCampPerceptorId;
constexpr std::uint32_t M = evolab::kCampMouthId;
constexpr std::uint32_t C = evolab::kCampComputerId;
constexpr std::uint32_t A = evolab::kCampActuatorId;

// The legacy torpedo chain M-P-C-A with only the chain's axons (one each way per bone, no
// triangle): every joint is a hinge the length solve does not set.
evolab::Organism chainCamper(const evolab::BarrenWorld& world) {
  evolab::Organism organism = evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 100000, 0,
                                                         evolab::nominalBoneLength(kCell), 0.0f);
  organism.alive = true;
  evolab::Rng rng(5);
  organism.finalizeSpawn(evolab::kEntropyRate, rng);
  evolab::initializeArticulatedSpawnPose(organism, world, kCell, kHeight, 0.0f);
  const auto pos = [](std::uint32_t n) { return n == M ? 0 : n == P ? 1 : n == C ? 2 : 3; };
  organism.neuralAxons.erase(
      std::remove_if(organism.neuralAxons.begin(), organism.neuralAxons.end(),
                     [&](const evolab::NeuralAxon& axon) {
                       return std::abs(pos(axon.srcNodeId) - pos(axon.dstNodeId)) != 1;
                     }),
      organism.neuralAxons.end());
  organism.kinematicsSkeletonScratchValid_ = false;
  return organism;
}

}  // namespace

TEST_CASE("joint rest 1: a bundle of n fibres keeps (1 - rate)^n of a bend a tick (D156)",
          "[kinematics][bones][part][gate1]") {
  for (const float rate : {evolab::kEntropyRate, 2.0f * evolab::kEntropyRate}) {
    CHECK(evolab::jointBendKeptPerTick(0, rate) == 1.0f);  // no fibre holds nothing
    float expected = 1.0f;
    for (int n = 1; n <= 6; ++n) {
      expected *= 1.0f - rate;
      CHECK(std::abs(evolab::jointBendKeptPerTick(n, rate) - expected) < 1e-6f);
    }
    // More fibres hold harder; a faster world dial holds harder too.
    CHECK(evolab::jointBendKeptPerTick(2, rate) < evolab::jointBendKeptPerTick(1, rate));
  }
  CHECK(evolab::jointBendKeptPerTick(1, 2.0f * evolab::kEntropyRate) <
        evolab::jointBendKeptPerTick(1, evolab::kEntropyRate));
}

TEST_CASE("joint rest 2: a bent hinge chain creeps back to its rest angles at the fibre rate "
          "(D156)",
          "[kinematics][bones][part][gate1]") {
  // The same bent chain in a world at the dial's rate and in one with almost no entropy (a hold
  // of almost nothing: the free hinge every joint was before D156).
  for (const float rate : {evolab::kEntropyRate, 1.0e-6f}) {
    evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}), rate);
    evolab::Organism body = chainCamper(world);
    REQUIRE(body.neuralAxons.size() == 6);
    body.updateKinematics(world, kCell, kHeight);
    REQUIRE(body.usesArticulatedLocomotion());  // the body step, where the hold acts
    const std::size_t joints = body.bodyDynamics.jointYawDelta.size();
    REQUIRE(joints == 4);  // the root and three hinges
    // Each hinge's fibres: the axons across its bone (two, one each way).
    for (const evolab::SkeletonLink& link : body.skeletonLinks()) {
      REQUIRE(link.axonCount == 2);
    }
    const float keep = evolab::jointBendKeptPerTick(2, rate);
    for (std::size_t j = 1; j < joints; ++j) {
      body.bodyDynamics.jointYawDelta[j] = 0.2f;
    }
    // A bend written straight into the joint state is first re-measured by the step (its net
    // move and turn are taken out about the drag centre, D159; D113's hold about the root is
    // retired); after that the bend only creeps.
    constexpr int kSettle = 10;
    constexpr int kTicks = 10;
    for (int t = 0; t < kSettle; ++t) {
      body.updateKinematics(world, kCell, kHeight);
    }
    const std::vector<float> before = body.bodyDynamics.jointYawDelta;
    for (int t = 0; t < kTicks; ++t) {
      body.updateKinematics(world, kCell, kHeight);
    }
    const float expectedRatio = std::pow(keep, static_cast<float>(kTicks));
    for (std::size_t j = 1; j < joints; ++j) {
      const float d0 = before[j];
      const float d1 = body.bodyDynamics.jointYawDelta[j];
      std::cout << "[joint rest 2] rate " << rate << " joint " << j << " bend " << d0 << " -> " << d1
                << " (expected x" << expectedRatio << ")\n";
      REQUIRE(std::abs(d0) > 0.005f);
      CHECK(std::abs(d1 - d0 * expectedRatio) <= 0.01f * std::abs(d0));
    }
  }
}
