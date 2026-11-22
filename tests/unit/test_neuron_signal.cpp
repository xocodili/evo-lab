#include "sim/CellConstants.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/OrganismNeuron.hpp"
#include "sim/Organism.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>

TEST_CASE("neuron confidence byte range is shared by all neuron types", "[neuron_signal]") {
  REQUIRE(evolab::kNeuronConfidenceMax == 7u);
  REQUIRE(evolab::kPerceptorConfidenceMax == evolab::kNeuronConfidenceMax);
  REQUIRE(evolab::isNeuronConfidenceByte(0));
  REQUIRE(evolab::isNeuronConfidenceByte(7));
  REQUIRE(!evolab::isNeuronConfidenceByte(8));
  REQUIRE(!evolab::isNeuronConfidenceByte(0xA1u));
}

TEST_CASE("mouth chew satiation decays when not biting", "[neuron_signal]") {
  evolab::SkeletonNode mouth;
  mouth.neuron = evolab::NeuronType::Mouth;
  mouth.store.assign(evolab::kMouthLocalStoreMaxBytes, 1);
  mouth.mouthChewFill = evolab::kMouthLocalStoreMaxBytes;

  REQUIRE(evolab::mouthFuelConfidence(mouth) == evolab::kNeuronConfidenceMax);

  for (int i = 0; i < 20; ++i) {
    evolab::tickMouthChewMetabolism(mouth, false);
  }

  REQUIRE(mouth.mouthChewFill < evolab::kMouthLocalStoreMaxBytes);
  REQUIRE(evolab::mouthFuelConfidence(mouth) < evolab::kMouthInhibitActuatorConfidence);
}

TEST_CASE("mouth fuel confidence maps store fill to 0-7", "[neuron_signal]") {
  evolab::SkeletonNode mouth;
  mouth.neuron = evolab::NeuronType::Mouth;

  mouth.store.clear();
  REQUIRE(evolab::mouthFuelConfidence(mouth) == 0);

  mouth.store.resize(evolab::kMouthLocalStoreMaxBytes / 2);
  mouth.mouthChewFill = static_cast<std::uint32_t>(evolab::kMouthLocalStoreMaxBytes / 2);
  REQUIRE(evolab::mouthFuelConfidence(mouth) == 4);

  mouth.mouthChewFill = static_cast<std::uint32_t>(std::lround(
      static_cast<float>(evolab::kMouthLocalStoreMaxBytes) *
      static_cast<float>(evolab::kMouthInhibitActuatorConfidence) /
      static_cast<float>(evolab::kNeuronConfidenceMax)));
  REQUIRE(evolab::mouthFuelConfidence(mouth) >= evolab::kMouthInhibitActuatorConfidence);

  mouth.mouthChewFill = evolab::kMouthLocalStoreMaxBytes;
  REQUIRE(evolab::mouthFuelConfidence(mouth) == evolab::kNeuronConfidenceMax);
}

TEST_CASE("every neuron type carries the same stem state label", "[neuron_signal]") {
  for (evolab::NeuronType type : {evolab::NeuronType::Perceptor, evolab::NeuronType::Mouth,
                                  evolab::NeuronType::Computer, evolab::NeuronType::Actuator}) {
    REQUIRE(std::string(evolab::neuronConfidenceRoleLabel(type)) == "stem state");
  }
}

TEST_CASE("shared neuron interoception helpers decode P valence and gain", "[neuron_signal]") {
  REQUIRE(evolab::perceptorValenceFromConfidence(0) == Catch::Approx(-1.0f));
  REQUIRE(evolab::perceptorValenceFromConfidence(evolab::kNeuronConfidenceNeutral) ==
          Catch::Approx(0.142857f).margin(0.001f));
  REQUIRE(evolab::perceptorValenceFromConfidence(7) == Catch::Approx(1.0f));
  REQUIRE(evolab::perceptorGain(false, 0.0f) == Catch::Approx(0.35f));
  REQUIRE(evolab::perceptorGain(true, 1.0f) == Catch::Approx(1.0f));
}
