#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "sim/CampTopology.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonString.hpp"
#include "sim/OrganismMouth.hpp"
#include "sim/Organism.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/WorldConstants.hpp"

#include <cmath>

namespace {

bool pointInFocusCone(float originX, float originZ, float heading, float halfAngle, float range,
                      float px, float pz) {
  const float dx = px - originX;
  const float dz = pz - originZ;
  const float distSq = dx * dx + dz * dz;
  if (distSq < 1.0e-8f || distSq > range * range) {
    return false;
  }
  const float bearing = std::atan2(dx, dz);
  float rel = bearing - heading;
  constexpr float kTwoPi = 6.2831853f;
  while (rel > 3.14159265f) {
    rel -= kTwoPi;
  }
  while (rel < -3.14159265f) {
    rel += kTwoPi;
  }
  return std::abs(rel) <= halfAngle;
}

bool findWetSite(const evolab::BarrenWorld& world, float cellSize, float& wx, float& wz) {
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * cellSize * 0.5f;
  for (float x = -half; x <= half; x += cellSize * 0.5f) {
    for (float z = -half; z <= half; z += cellSize * 0.5f) {
      if (world.isWetWorld(x, z, cellSize)) {
        wx = x;
        wz = z;
        return true;
      }
    }
  }
  return false;
}

bool placeWetFoodAheadOfMouth(const evolab::BarrenWorld& world, float cellSize,
                              const evolab::SkeletonNode& mouth, float bearing, float distance,
                              float& foodX, float& foodZ) {
  foodX = mouth.worldX + std::sin(bearing) * distance;
  foodZ = mouth.worldZ + std::cos(bearing) * distance;
  return world.isWetWorld(foodX, foodZ, cellSize);
}

bool findWetFoodNearMouth(const evolab::BarrenWorld& world, float cellSize,
                          const evolab::SkeletonNode& mouth, float preferredBearing,
                          float distance, float& foodX, float& foodZ) {
  if (placeWetFoodAheadOfMouth(world, cellSize, mouth, preferredBearing, distance, foodX, foodZ)) {
    return true;
  }
  constexpr int kBearingSteps = 16;
  for (int step = 1; step < kBearingSteps; ++step) {
    const float delta = static_cast<float>(step) * 6.2831853f / static_cast<float>(kBearingSteps);
    if (placeWetFoodAheadOfMouth(world, cellSize, mouth, preferredBearing + delta, distance,
                                 foodX, foodZ)) {
      return true;
    }
    if (placeWetFoodAheadOfMouth(world, cellSize, mouth, preferredBearing - delta, distance,
                                 foodX, foodZ)) {
      return true;
    }
  }
  return false;
}

}  // namespace

TEST_CASE("mouth taste ignores dry land energon", "[camp][mouth][taste]") {
  evolab::BarrenWorld world(17, 17);
  evolab::EnergonField energon(9, {});
  evolab::Organism camper =
      evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, evolab::kStemCellReserveUnitBytes, 0,
                                  evolab::kWorldCellSize);

  float dryX = 0.0f;
  float dryZ = 0.0f;
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * evolab::kWorldCellSize * 0.5f;
  bool foundDry = false;
  for (float x = -half; x <= half && !foundDry; x += evolab::kWorldCellSize * 0.5f) {
    for (float z = -half; z <= half; ++z) {
      if (!world.isWetWorld(x, z, evolab::kWorldCellSize)) {
        dryX = x;
        dryZ = z;
        foundDry = true;
        break;
      }
    }
  }
  REQUIRE(foundDry);

  evolab::SkeletonNode* mouth = camper.findNode(evolab::kCampMouthId);
  REQUIRE(mouth != nullptr);
  mouth->worldX = dryX;
  mouth->worldZ = dryZ;
  camper.updateKinematics(world, evolab::kWorldCellSize, evolab::kTerrainHeightScale);
  mouth = camper.findNode(evolab::kCampMouthId);

  evolab::EnergonBlob dryBlob;
  dryBlob.remaining = 8;
  dryBlob.initialBytes = 8;
  dryBlob.origin = evolab::EnergonOrigin::Sunfall;
  dryBlob.x = dryX;
  dryBlob.z = dryZ;
  dryBlob.grounded = true;
  dryBlob.onWet = false;
  evolab::energonBlobInitPoint(dryBlob);
  energon.injectBlob(dryBlob);

  const float halfExtent = half;
  energon.prepareSpatialQueries(evolab::kWorldCellSize, halfExtent, world);
  evolab::runMouthTastePhase(camper, energon, evolab::kWorldCellSize, 1);

  REQUIRE(mouth->mouthTasteSalience <= 1.0e-4f);
}

TEST_CASE("mouth taste senses food outside perceptor gaze cone", "[camp][mouth][taste]") {
  evolab::BarrenWorld world(42, 64);
  evolab::EnergonField energon(9, {});
  float wx = 0.0f;
  float wz = 0.0f;
  REQUIRE(findWetSite(world, evolab::kWorldCellSize, wx, wz));
  evolab::Organism camper =
      evolab::makeCamperOrganism(1, wx, wz, 1.0f, evolab::kStemCellReserveUnitBytes, 0,
                                  evolab::kWorldCellSize);
  camper.heading = 0.0f;

  // Lateral food — outside P forward cone (±45°) but inside omnidirectional M taste.
  const float foodBearing = 1.15f;
  const float foodDistance = evolab::kWorldCellSize * 2.5f;

  camper.updateKinematics(world, evolab::kWorldCellSize, evolab::kTerrainHeightScale);
  evolab::SkeletonNode* mouth = camper.findNode(evolab::kCampMouthId);
  evolab::SkeletonNode* perceptor = camper.findNode(evolab::kCampPerceptorId);
  REQUIRE(mouth != nullptr);
  REQUIRE(perceptor != nullptr);

  float foodX = 0.0f;
  float foodZ = 0.0f;
  REQUIRE(findWetFoodNearMouth(world, evolab::kWorldCellSize, *mouth, foodBearing, foodDistance,
                               foodX, foodZ));
  energon.injectBlob(evolab::makeCornucopiaBlob(foodX, foodZ, 0x42));

  const float senseRadius = evolab::kWorldCellSize * evolab::kPerceptorSenseRadiusFactor;
  REQUIRE_FALSE(pointInFocusCone(perceptor->worldX, perceptor->worldZ, camper.heading,
                                 evolab::kPerceptorFocusHalfAngle, senseRadius, foodX, foodZ));

  const float halfExtent =
      static_cast<float>(world.heightmap().resolution - 1) * evolab::kWorldCellSize * 0.5f;
  energon.prepareSpatialQueries(evolab::kWorldCellSize, halfExtent, world);
  evolab::runMouthTastePhase(camper, energon, evolab::kWorldCellSize, 1);

  REQUIRE(mouth->mouthTasteSalience > evolab::kOrganismCampReflexMinValence);
}

evolab::EnergonBlob makeDistressCloacaBlob(float x, float z, std::uint16_t bytes = 1) {
  evolab::EnergonBlob blob;
  blob.origin = evolab::EnergonOrigin::Cloaca;
  blob.bytes[0] = evolab::kCloacaTagDistress;
  blob.remaining = bytes;
  blob.initialBytes = static_cast<std::uint8_t>(std::min<std::uint16_t>(bytes, 8));
  blob.x = x;
  blob.z = z;
  blob.grounded = true;
  blob.onWet = true;
  evolab::energonBlobInitPoint(blob);
  return blob;
}


TEST_CASE("mouth taste reads nothing without dissolved energon", "[camp][mouth][taste]") {
  evolab::BarrenWorld world(42, 64);
  evolab::EnergonField energon(9, {});
  float wx = 0.0f;
  float wz = 0.0f;
  REQUIRE(findWetSite(world, evolab::kWorldCellSize, wx, wz));
  evolab::Organism camper =
      evolab::makeCamperOrganism(1, wx, wz, 1.0f, evolab::kStemCellReserveUnitBytes, 0,
                                  evolab::kWorldCellSize);
  camper.updateKinematics(world, evolab::kWorldCellSize, evolab::kTerrainHeightScale);
  const float halfExtent =
      static_cast<float>(world.heightmap().resolution - 1) * evolab::kWorldCellSize * 0.5f;
  energon.prepareSpatialQueries(evolab::kWorldCellSize, halfExtent, world);
  evolab::runMouthTastePhase(camper, energon, evolab::kWorldCellSize, 1);
  REQUIRE(camper.findNode(evolab::kCampMouthId)->mouthTasteSalience == 0.0f);
}

TEST_CASE("mouth taste is stronger when the same food is closer", "[camp][mouth][taste]") {
  evolab::BarrenWorld world(42, 64);
  float wx = 0.0f;
  float wz = 0.0f;
  REQUIRE(findWetSite(world, evolab::kWorldCellSize, wx, wz));
  const float halfExtent =
      static_cast<float>(world.heightmap().resolution - 1) * evolab::kWorldCellSize * 0.5f;

  auto tasteAt = [&](float distance) {
    evolab::EnergonField energon(9, {});
    evolab::Organism camper =
        evolab::makeCamperOrganism(1, wx, wz, 1.0f, evolab::kStemCellReserveUnitBytes, 0,
                                    evolab::kWorldCellSize);
    camper.updateKinematics(world, evolab::kWorldCellSize, evolab::kTerrainHeightScale);
    evolab::SkeletonNode* mouth = camper.findNode(evolab::kCampMouthId);
    float foodX = 0.0f;
    float foodZ = 0.0f;
    REQUIRE(findWetFoodNearMouth(world, evolab::kWorldCellSize, *mouth, 0.0f, distance, foodX,
                                 foodZ));
    energon.injectBlob(evolab::makeWetSunfallBlob(foodX, foodZ));
    energon.prepareSpatialQueries(evolab::kWorldCellSize, halfExtent, world);
    evolab::runMouthTastePhase(camper, energon, evolab::kWorldCellSize, 1);
    return camper.findNode(evolab::kCampMouthId)->mouthTasteSalience;
  };

  const float near = tasteAt(evolab::kWorldCellSize * 0.5f);
  const float far = tasteAt(evolab::kWorldCellSize * 3.0f);
  REQUIRE(near > far);
  REQUIRE(far > 0.0f);
}
