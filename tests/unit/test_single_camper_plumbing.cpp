// Single-camper energon plumbing tests.
//
// One baseline camper runs the real population tick. The feedbag harness (src/harness) supplies
// food at its mouth on a schedule and does nothing else: it only touches the energon field (no
// organism stores, axons, gains or tick phases). Delete the harness and the camper is unchanged,
// minus the food.
//
// These tests check that the pipes run (mouth -> hub -> P/M/A, satiety signalling, venting),
// not how well. Survival time and efficiency are reported but not gated: tuning those is
// evolution's job.

#include "harness/FeedbagHarness.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/CloacaSignal.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/NeuronFuel.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/SimConfig.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>

namespace {

constexpr int kPlumbingTicks = 3 * 1800;  // three visual days

// Food schedules use the harness's FoodSchedule. The half-available period and offset are chosen
// so food on/off does not line up with the day/night cycle (light separately gates perception).
using evolab::harness::FoodSchedule;

struct PhaseStats {
  int ticks = 0;
  int chomps = 0;
  int scans = 0;
  int satietySignalTicks = 0;  // C->M byte delivered this tick
  int ticksMouthAndHubAlive = 0;
  int satietyBlockedBites = 0; // food in contact, hub replete, no bite taken
  std::uint64_t conveyInP = 0;
  std::uint64_t conveyInM = 0;
  std::uint64_t conveyInA = 0;
  int ticksPFunded = 0;        // P wallet > 0 at end of tick
  int ticksAFunded = 0;
  int perceptSensedTicks = 0;  // P receptor read energon in its cone
  int tasteTicks = 0;          // M receptor read dissolved energon
  float resistanceMin = 1.0f;  // A receptor (actual / intended displacement, r/(1+r))
  float resistanceMax = 0.0f;
};

struct PlumbingResult {
  bool camperFound = false;
  bool aliveAtEnd = false;
  bool intactAtEnd = false;
  int ticksRun = 0;
  int firstNeuronLossTick = -1;
  std::size_t hubStart = 0;
  std::size_t hubMin = 0;
  std::size_t hubMax = 0;
  std::size_t hubEnd = 0;
  std::uint64_t freshDiscarded = 0;
  std::uint64_t bytesIngested = 0;
  int distressVents = 0;
  int distressVentsWithoutDeficit = 0;
  int baselineVents = 0;
  int mateVents = 0;
  PhaseStats on;
  PhaseStats off;
};

const evolab::SkeletonNode* liveNode(const evolab::Organism& organism, evolab::NeuronType type) {
  return evolab::findNeuronNode(organism, type, true);
}

// By node id: the counter survives the neuron's death, so per-tick deltas never underflow.
std::uint64_t conveyIn(const evolab::Organism& organism, std::uint32_t nodeId) {
  const evolab::SkeletonNode* node = organism.findNode(nodeId);
  return node != nullptr ? node->conveyInBytesTotal : 0;
}

// Fixture: a spawn in open water, with no dry land or world edge within 1.5x perception range,
// so the perceptor's land-ahead threat reflex does not confound a plumbing test.
bool openWaterAround(const evolab::BarrenWorld& world, float x, float z) {
  const float radius =
      evolab::kPerceptorSenseRadiusFactor * evolab::kWorldCellSize * 1.5f;
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * evolab::kWorldCellSize * 0.5f;
  for (int i = 0; i < 16; ++i) {
    const float angle = static_cast<float>(i) * 6.2831853f / 16.0f;
    for (float f : {0.5f, 1.0f}) {
      const float px = x + std::sin(angle) * radius * f;
      const float pz = z + std::cos(angle) * radius * f;
      if (std::abs(px) > half || std::abs(pz) > half ||
          !world.isWetWorld(px, pz, evolab::kWorldCellSize)) {
        return false;
      }
    }
  }
  return true;
}

// Clearance from dry land / world edge around a point (world units), sampled on 32 rays.
float clearanceRadius(const evolab::BarrenWorld& world, float x, float z) {
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * evolab::kWorldCellSize * 0.5f;
  float minHit = 1.0e9f;
  for (int i = 0; i < 32; ++i) {
    const float angle = static_cast<float>(i) * 6.2831853f / 32.0f;
    for (float r = evolab::kWorldCellSize * 0.5f; r < 40.0f; r += evolab::kWorldCellSize * 0.5f) {
      const float px = x + std::sin(angle) * r;
      const float pz = z + std::cos(angle) * r;
      if (std::abs(px) > half || std::abs(pz) > half ||
          !world.isWetWorld(px, pz, evolab::kWorldCellSize)) {
        minHit = std::min(minHit, r);
        break;
      }
    }
  }
  return minHit;
}

// Seed the camper at the wet grid point with the most clearance from dry land: deepest open
// water, so tides do not strand it and the land-ahead threat reflex does not fire.
// Deterministic for a given world.
bool seedOpenWaterCamper(evolab::CellPopulation& population, const evolab::BarrenWorld& world) {
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * evolab::kWorldCellSize * 0.5f;
  float bestClear = 0.0f;
  float bestX = 0.0f;
  float bestZ = 0.0f;
  for (float x = -half; x <= half; x += evolab::kWorldCellSize) {
    for (float z = -half; z <= half; z += evolab::kWorldCellSize) {
      if (!world.isWetWorld(x, z, evolab::kWorldCellSize)) {
        continue;
      }
      const float clear = clearanceRadius(world, x, z);
      if (clear > bestClear) {
        bestClear = clear;
        bestX = x;
        bestZ = z;
      }
    }
  }
  if (!openWaterAround(world, bestX, bestZ)) {
    return false;
  }
  std::cout << "[plumbing] open-water site (" << bestX << ", " << bestZ << ") clearance="
            << bestClear << '\n';
  population.clear();
  return population.seedCamperAt(world, evolab::kWorldCellSize, evolab::kTerrainHeightScale,
                                 bestX, bestZ, 42);
}

bool hasDeficit(const evolab::Organism& organism) {
  if (organism.computerHubFuelBytes() < evolab::computerOwnSurvivalFloorBytes()) {
    return true;
  }
  for (const evolab::SkeletonNode& node : organism.nodes) {
    if (node.alive && node.basalArrearsTicks > 0) {
      return true;
    }
  }
  return false;
}

PlumbingResult runSingleCamper(const FoodSchedule& schedule, int ticks) {
  PlumbingResult result;
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::makeTideFromConfig(config));
  evolab::DayCycle dayCycle(evolab::kVisualDayCyclePeriodTicks);
  evolab::EnergonConfig energonConfig;
  energonConfig.spawnRateMax = 0.0f;  // no sunfall: the harness is the only food source
  evolab::EnergonField energon(42, energonConfig);
  evolab::CellPopulation population;
  if (!seedOpenWaterCamper(population, world)) {
    return result;
  }
  const std::uint32_t camperId = population.organisms().front().id;
  evolab::harness::FeedbagHarness feedbag(schedule);
  feedbag.attach(camperId);
  result.camperFound = true;
  {
    const evolab::Organism& camper = population.organisms().front();
    result.hubStart = camper.computerHubFuelBytes();
    result.hubMin = result.hubStart;
    result.hubMax = result.hubStart;
  }

  for (int tick = 0; tick < ticks; ++tick) {
    world.tick();
    const float sun = dayCycle.sunIntensity(world.tickCount());
    energon.tick(world, sun, evolab::kWorldCellSize, evolab::kTerrainHeightScale, 1);

    const bool foodOn = schedule.foodOn(static_cast<std::uint64_t>(tick));
    const evolab::Organism* before = population.findById(camperId);
    if (before == nullptr || !before->alive) {
      break;
    }
    feedbag.supply(population, energon, evolab::kWorldCellSize, static_cast<std::uint64_t>(tick));
    const std::uint64_t inP = conveyIn(*before, evolab::kCampPerceptorId);
    const std::uint64_t inM = conveyIn(*before, evolab::kCampMouthId);
    const std::uint64_t inA = conveyIn(*before, evolab::kCampActuatorId);
    const std::size_t totalBefore = before->totalFuelBytes();
    const bool deficitBefore = hasDeficit(*before);
    const bool intactBefore = before->isCamper();

    population.tick(world, energon, evolab::kWorldCellSize, evolab::kTerrainHeightScale, sun);

    const evolab::Organism* camper = population.findById(camperId);
    if (camper == nullptr || !camper->alive) {
      break;
    }
    ++result.ticksRun;
    PhaseStats& phase = foodOn ? result.on : result.off;
    ++phase.ticks;

    const evolab::SkeletonNode* mouth = liveNode(*camper, evolab::NeuronType::Mouth);
    const evolab::SkeletonNode* perceptor = liveNode(*camper, evolab::NeuronType::Perceptor);
    const evolab::SkeletonNode* actuator = liveNode(*camper, evolab::NeuronType::Actuator);
    if (mouth != nullptr && mouth->ateThisTick) {
      ++phase.chomps;
      const std::size_t totalAfter = camper->totalFuelBytes();
      if (totalAfter > totalBefore) {
        result.bytesIngested += totalAfter - totalBefore;
      }
    }
    if (camper->lastPerceptScanPaid) {
      ++phase.scans;
    }
    if (camper->lastPerceptIntensity > 0.0f) {
      ++phase.perceptSensedTicks;
    }
    if (mouth != nullptr && mouth->mouthTasteSalience > 0.0f) {
      ++phase.tasteTicks;
    }
    if (actuator != nullptr) {
      phase.resistanceMin = std::min(phase.resistanceMin, actuator->actuatorResistance);
      phase.resistanceMax = std::max(phase.resistanceMax, actuator->actuatorResistance);
    }
    if (mouth != nullptr && liveNode(*camper, evolab::NeuronType::Computer) != nullptr) {
      ++phase.ticksMouthAndHubAlive;
    }
    const evolab::NeuralAxon* cToM =
        camper->findNeuralAxon(evolab::kCampComputerId, evolab::kCampMouthId);
    if (cToM != nullptr && cToM->lastReceived.valid &&
        cToM->lastReceived.tick == world.tickCount()) {
      ++phase.satietySignalTicks;
    }
    const bool hubReplete = evolab::hubFuelConfidence(camper->computerHubFuelBytes()) >=
                            evolab::kComputerSatiationConfidence;
    const bool ate = mouth != nullptr && mouth->ateThisTick;
    if (camper->lastMouthHadFoodContact && hubReplete && !ate) {
      ++phase.satietyBlockedBites;
    }
    phase.conveyInP += conveyIn(*camper, evolab::kCampPerceptorId) - inP;
    phase.conveyInM += conveyIn(*camper, evolab::kCampMouthId) - inM;
    phase.conveyInA += conveyIn(*camper, evolab::kCampActuatorId) - inA;
    if (perceptor != nullptr && !perceptor->store.empty()) {
      ++phase.ticksPFunded;
    }
    if (actuator != nullptr && !actuator->store.empty()) {
      ++phase.ticksAFunded;
    }

    if (camper->lastHubSignalExpelledThisTick) {
      switch (camper->lastCloacaBandExpelled) {
        case evolab::CloacaBand::Distress:
          ++result.distressVents;
          // The vent is decided mid-tick: a deficit before or after the tick, or a neuron lost
          // this tick, counts as cause.
          if (!deficitBefore && !hasDeficit(*camper) && !(intactBefore && !camper->isCamper())) {
            ++result.distressVentsWithoutDeficit;
          }
          break;
        case evolab::CloacaBand::Baseline:
          ++result.baselineVents;
          break;
        case evolab::CloacaBand::Mate:
          ++result.mateVents;
          break;
        default:
          break;
      }
    }

    const std::size_t hub = camper->computerHubFuelBytes();
    result.hubMin = std::min(result.hubMin, hub);
    result.hubMax = std::max(result.hubMax, hub);
    if (result.firstNeuronLossTick < 0 && !camper->isCamper()) {
      result.firstNeuronLossTick = tick;
    }
  }

  const evolab::Organism* camper = population.findById(camperId);
  result.aliveAtEnd = camper != nullptr && camper->alive;
  result.intactAtEnd = result.aliveAtEnd && camper->isCamper();
  result.hubEnd = camper != nullptr ? camper->computerHubFuelBytes() : 0;
  result.freshDiscarded = camper != nullptr ? camper->freshBytesDiscardedTotal : 0;
  return result;
}

void printPhase(const char* name, const PhaseStats& p) {
  std::cout << "  " << name << ": ticks=" << p.ticks << " chomps=" << p.chomps
            << " scans=" << p.scans << " satietySignalTicks=" << p.satietySignalTicks
            << " satietyBlockedBites=" << p.satietyBlockedBites << " conveyIn P/M/A="
            << p.conveyInP << '/' << p.conveyInM << '/' << p.conveyInA
            << " ticksFunded P/A=" << p.ticksPFunded << '/' << p.ticksAFunded
            << " sensed P/M=" << p.perceptSensedTicks << '/' << p.tasteTicks
            << " resistance A=" << p.resistanceMin << ".." << p.resistanceMax << '\n';
}

void printResult(const char* label, const PlumbingResult& r) {
  std::cout << "[plumbing] " << label << " ticksRun=" << r.ticksRun
            << " alive=" << r.aliveAtEnd << " intact=" << r.intactAtEnd
            << " firstNeuronLossTick=" << r.firstNeuronLossTick << " hub start/min/max/end="
            << r.hubStart << '/' << r.hubMin << '/' << r.hubMax << '/' << r.hubEnd
            << " ingested=" << r.bytesIngested << " discarded=" << r.freshDiscarded
            << " vents distress/baseline/mate=" << r.distressVents << '/' << r.baselineVents
            << '/' << r.mateVents << " distressWithoutDeficit=" << r.distressVentsWithoutDeficit
            << '\n';
  printPhase("food on ", r.on);
  printPhase("food off", r.off);
}

void requireCommonPlumbing(const PlumbingResult& r) {
  REQUIRE(r.camperFound);
  REQUIRE(r.ticksRun > 0);
  // Mouth is the only ingress, and it works.
  REQUIRE(r.on.chomps > 0);
  REQUIRE(r.bytesIngested > 0);
  // Hub -> P/M/A conveyance runs while the camper is feeding.
  REQUIRE(r.on.conveyInP > 0);
  REQUIRE(r.on.conveyInM > 0);
  REQUIRE(r.on.conveyInA > 0);
  // The perceptor keeps working while the mouth eats.
  REQUIRE(r.on.scans > 0);
  // Receptors transduce: P and M read the food the harness supplies; A's resistance moves.
  REQUIRE(r.on.perceptSensedTicks > 0);
  REQUIRE(r.on.tasteTicks > 0);
  REQUIRE(r.on.resistanceMax > r.on.resistanceMin);
  // Satiety is a signal: the hub's C->M byte reaches the mouth on most ticks.
  REQUIRE(r.on.ticksMouthAndHubAlive > 0);
  REQUIRE(r.on.satietySignalTicks * 10 >= r.on.ticksMouthAndHubAlive * 9);
  // Distress vents only with a real deficit.
  REQUIRE(r.distressVentsWithoutDeficit == 0);
}

}  // namespace

TEST_CASE("single camper plumbing with food always available", "[plumbing][camper]") {
  const PlumbingResult r = runSingleCamper(FoodSchedule{}, kPlumbingTicks);
  printResult("always-on", r);
  requireCommonPlumbing(r);
  // Whether the satiety signal is strong enough to stop chewing depends on C->M believe-trust,
  // which is learned/evolved: reported (satietyBlockedBites, discarded), not gated.
}

TEST_CASE("single camper plumbing with food available half the time", "[plumbing][camper]") {
  FoodSchedule schedule;
  schedule.onTicks = 300;
  schedule.offTicks = 300;
  schedule.offset = 150;
  const PlumbingResult r = runSingleCamper(schedule, kPlumbingTicks);
  printResult("half-on", r);
  requireCommonPlumbing(r);
  // Metabolism does not wait for the mouth: the hub keeps supplying P, M and A while no food
  // is available, and the perceptor keeps scanning.
  REQUIRE(r.off.ticks > 0);
  REQUIRE(r.off.conveyInP > 0);
  REQUIRE(r.off.conveyInM > 0);
  REQUIRE(r.off.conveyInA > 0);
  REQUIRE(r.off.scans > 0);
}
