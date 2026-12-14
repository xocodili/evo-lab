// Axon short-term plasticity (Tsodyks-Markram): plumbing checks only. The axon, not the
// receiver, carries "what was": steady input settles lower, a change passes through strongly.

#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronSignal.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <random>

namespace {

std::uint8_t sendFor(evolab::NeuralAxon& axon, std::uint8_t byte, std::uint64_t& tick, int ticks) {
  std::uint8_t delivered = 0;
  for (int i = 0; i < ticks; ++i) {
    evolab::writeAxonConfidence(axon, byte, ++tick);
    delivered = axon.lastReceived.byte;
  }
  return delivered;
}

}  // namespace

TEST_CASE("axon at rest delivers the sent byte unchanged", "[axon][stp][part][gate1]") {
  evolab::NeuralAxon axon;
  evolab::writeAxonConfidence(axon, 5, 1);
  REQUIRE(axon.lastSentByte == 5);
  REQUIRE(axon.lastReceived.byte == 5);
}

TEST_CASE("steady input depresses but never silences the axon", "[axon][stp][part][gate1]") {
  evolab::NeuralAxon axon;
  std::uint64_t tick = 0;
  const std::uint8_t settled = sendFor(axon, evolab::kSignalLevelMax, tick, 400);
  REQUIRE(settled < evolab::kSignalLevelMax);
  REQUIRE(settled > 0);
}

TEST_CASE("a rise in the sender's state overshoots the settled level", "[axon][stp][part][gate1]") {
  evolab::NeuralAxon axon;
  std::uint64_t tick = 0;
  sendFor(axon, 2, tick, 400);
  evolab::writeAxonConfidence(axon, evolab::kSignalLevelMax, ++tick);
  const std::uint8_t onset = axon.lastReceived.byte;
  const std::uint8_t settled = sendFor(axon, evolab::kSignalLevelMax, tick, 400);
  REQUIRE(onset > settled);
}

TEST_CASE("silence lets the axon recover toward rest", "[axon][stp][part][gate1]") {
  evolab::NeuralAxon axon;
  std::uint64_t tick = 0;
  sendFor(axon, evolab::kSignalLevelMax, tick, 400);
  const float depleted = axon.stpResource;
  tick += static_cast<std::uint64_t>(axon.stpRecoveryTicks * 10.0f);
  evolab::writeAxonConfidence(axon, evolab::kSignalLevelMax, tick);
  REQUIRE(axon.stpLastEfficacy > depleted);
  REQUIRE(axon.lastReceived.byte == evolab::kSignalLevelMax);
}

TEST_CASE("seed facilitation is vestigial; a long facilitation gene facilitates", "[axon][stp][part][gate1]") {
  evolab::NeuralAxon seed;
  std::uint64_t tick = 0;
  sendFor(seed, 3, tick, 50);
  REQUIRE(seed.stpLastEfficacy <= 1.0f);

  evolab::NeuralAxon facilitating;
  facilitating.stpUse = 0.05f;
  facilitating.stpFacilitationTicks = 200.0f;
  facilitating.stpRecoveryTicks = 2.0f;
  evolab::resetAxonShortTermState(facilitating);
  tick = 0;
  sendFor(facilitating, 3, tick, 50);
  REQUIRE(facilitating.stpLastEfficacy > 1.0f);
}

TEST_CASE("short-term genes are jittered and state is reset", "[axon][stp][part][gate1]") {
  evolab::NeuralAxon axon;
  std::uint64_t tick = 0;
  sendFor(axon, evolab::kSignalLevelMax, tick, 100);
  evolab::Rng rng(7);
  evolab::jitterAxonShortTermGenes(axon, evolab::kEntropyRate, rng);
  REQUIRE(axon.stpResource == 1.0f);
  REQUIRE_FALSE(axon.stpPrimed);
  REQUIRE(axon.stpUse > 0.0f);
  REQUIRE(axon.stpUse != evolab::kAxonStpUseSeed);
  REQUIRE(axon.stpRecoveryTicks != evolab::kAxonStpRecoveryTicksSeed);
}
