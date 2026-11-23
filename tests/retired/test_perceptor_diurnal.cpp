#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Energon.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronCoordinator.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismPerceptor.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("diurnal light confidence tracks sun intensity", "[perceptor][diurnal]") {
  REQUIRE(evolab::diurnalLightConfidence(0.0f) == 0);
  REQUIRE(evolab::diurnalLightConfidence(1.0f) == evolab::kNeuronConfidenceMax);
  REQUIRE(evolab::diurnalLightConfidence(0.5f) ==
          Catch::Approx(static_cast<int>(evolab::kNeuronConfidenceMax / 2)).margin(1));
}

TEST_CASE("paid P scan emits the same stem state byte on every P axon", "[perceptor][diurnal]") {
  evolab::BarrenWorld world(3, 32);
  evolab::EnergonField energon(1, {});
  evolab::Organism camper =
      evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 120, 0, evolab::kWorldCellSize);
  evolab::SkeletonNode* perceptor = camper.findNode(evolab::kCampPerceptorId);
  REQUIRE(perceptor != nullptr);
  perceptor->store.assign(8, evolab::kNeuronConfidenceNeutral);

  const float noon = 0.95f;
  camper.perceive(world, energon, evolab::kWorldCellSize,
                  static_cast<float>(world.heightmap().resolution) * evolab::kWorldCellSize * 0.5f,
                  {}, 10, noon);

  REQUIRE(camper.lastPerceptScanPaid);
  REQUIRE(camper.lastPerceptDiurnalConfidence ==
          evolab::diurnalLightConfidence(noon));
  REQUIRE(camper.lastPerceptSunIntensity == Catch::Approx(noon));

  const std::uint8_t stateByte = evolab::stemStateSignalByte(camper, *perceptor);
  REQUIRE(perceptor->lastEmittedByte == stateByte);
  for (std::uint32_t dstId :
       {evolab::kCampComputerId, evolab::kCampMouthId, evolab::kCampActuatorId}) {
    const evolab::NeuralAxon* axon = camper.findNeuralAxon(evolab::kCampPerceptorId, dstId);
    REQUIRE(axon != nullptr);
    REQUIRE(axon->lastReceived.valid);
    REQUIRE(static_cast<int>(axon->lastReceived.byte) == static_cast<int>(stateByte));
  }
}

TEST_CASE("deep torpor skips paid scan but keeps diurnal signal", "[perceptor][diurnal][torpor]") {
  evolab::BarrenWorld world(3, 32);
  evolab::EnergonField energon(1, {});
  evolab::Organism camper =
      evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 120, 0, evolab::kWorldCellSize);
  evolab::SkeletonNode* perceptor = camper.findNode(evolab::kCampPerceptorId);
  REQUIRE(perceptor != nullptr);
  camper.famineUnit = 1.0f;

  const float night = 0.0f;
  int diurnalOnlyTicks = 0;
  for (std::uint64_t tick = 0; tick < 64; ++tick) {
    const std::size_t walletAtTickStart = perceptor->store.size();
    camper.perceive(world, energon, evolab::kWorldCellSize,
                    static_cast<float>(world.heightmap().resolution) * evolab::kWorldCellSize * 0.5f,
                    {}, tick + 100, night);
    if (!camper.lastPerceptScanPaid && camper.lastPerceptBytesPaid == 0) {
      ++diurnalOnlyTicks;
      REQUIRE(perceptor->store.size() == walletAtTickStart);
      REQUIRE(camper.lastPerceptDiurnalConfidence == evolab::diurnalLightConfidence(night));
    }
  }
  REQUIRE(diurnalOnlyTicks > 20);
}
