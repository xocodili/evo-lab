#include "harness/FoodPatch.hpp"

#include "harness/FeedbagHarness.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonString.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"

#include <engine/core/random/Random.hpp>

#include <algorithm>
#include <cmath>

namespace evolab::harness {

namespace {

constexpr double kTwoPi = 6.283185307179586;
// The patch's own stream key under the room seed ("PATCH"): a key, not a tunable value.
constexpr std::uint64_t kPatchStreamKey = 0x5041544348ULL;

// splitmix64: a portable stream (no std:: distribution), as the search's own Rng.
std::uint64_t nextWord(std::uint64_t& state) {
  std::uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
  return z ^ (z >> 31);
}

double gapOf(const SkeletonNode& mouth, float cx, float cz, float radius) {
  const double d = std::hypot(static_cast<double>(mouth.worldX) - cx,
                              static_cast<double>(mouth.worldZ) - cz);
  return std::max(0.0, d - radius);
}

}  // namespace

double FoodPatch::uniform() {
  return static_cast<double>(nextWord(streamState_) >> 11) * (1.0 / 9007199254740992.0);
}

void FoodPatch::place(const Organism& body, std::uint64_t seed, const PatchParams& p) {
  params = p;
  roomSeed = seed;
  organismId = body.id;
  streamState_ = engine::core::random::derive(seed, kPatchStreamKey);
  const SkeletonNode* mouth = findNeuronNode(body, NeuronType::Mouth, true);
  const SkeletonNode* actuator = findNeuronNode(body, NeuronType::Actuator, true);
  if (mouth == nullptr) {
    placed_ = false;
    return;
  }
  // The forward axis: actuator -> mouth (the kite's long axis); the body's yaw without one.
  forward = actuator != nullptr ? std::atan2(mouth->worldX - actuator->worldX,
                                             mouth->worldZ - actuator->worldZ)
                                : body.bodyDynamics.rootWorldYaw;
  // The bearing is drawn in both tests (so the strings' stream is the same for A and B).
  const double drawn = uniform() * kTwoPi - kTwoPi * 0.5;
  bearing = params.test == BehaviourTest::FindBearing ? static_cast<float>(drawn) : 0.0f;
  const float yaw = forward + bearing;
  centreX = mouth->worldX + std::sin(yaw) * params.distance;
  centreZ = mouth->worldZ + std::cos(yaw) * params.distance;
  zoneRadius = params.radius + kWorldCellSize;
  gapStart = gapOf(*mouth, centreX, centreZ, params.radius);
  gapMin = gapStart;
  gapEnd = gapStart;
  laidValue = 0.0;
  stringsLaid = 0;
  intake = 0.0;
  zoneDrop = 0.0;
  eaten_ = 0.0;
  firstEatTick = -1;
  ticks = 0;
  bodyIdBefore_ = 0;
  placed_ = true;
}

void FoodPatch::supply(EnergonField& field) {
  if (!placed_) {
    return;
  }
  // Uniform in the disk: radius sqrt(u) x R, angle uniform.
  const double r = std::sqrt(uniform()) * params.radius;
  const double a = uniform() * kTwoPi;
  const float x = centreX + static_cast<float>(std::sin(a) * r);
  const float z = centreZ + static_cast<float>(std::cos(a) * r);
  const EnergonBlob blob =
      makeWetFeedBlob(x, z, static_cast<int>(kChompFieldBytes), kFeedbagFoodByte);
  for (int i = 0; i < static_cast<int>(blob.remaining); ++i) {
    laidValue += stem::maxUnitsFromFieldByte(blob.bytes[i]);
  }
  ++stringsLaid;
  field.injectBlob(blob);
}

double FoodPatch::zoneValue(const EnergonField& field) const {
  double v = 0.0;
  const double r2 = static_cast<double>(zoneRadius) * zoneRadius;
  for (const EnergonBlob& b : field.blobs()) {
    if (b.remaining == 0 || b.cornucopia) {
      continue;
    }
    const double dx = static_cast<double>(b.x) - centreX;
    const double dz = static_cast<double>(b.z) - centreZ;
    if (dx * dx + dz * dz > r2) {
      continue;
    }
    const std::uint8_t* bytes = field.bytesOf(b);  // (PROBE poem objects: a long object's store)
    for (int i = 0; i < static_cast<int>(b.remaining); ++i) {
      v += stem::maxUnitsFromFieldByte(bytes[i]);
    }
  }
  return v;
}

void FoodPatch::beforeBodies(const CellPopulation& population, const EnergonField& field) {
  if (!placed_) {
    return;
  }
  zoneBefore_ = zoneValue(field);
  const Organism* body = population.findByLineage(organismId);
  bodyIdBefore_ = body != nullptr ? body->id : 0;
  ledgerBefore_ = body != nullptr ? body->ledgerFromField : 0;
  if (secondLineage != 0) {
    const Organism* second = population.findByLineage(secondLineage);
    secondIdBefore_ = second != nullptr ? second->id : 0;
    secondLedgerBefore_ = second != nullptr ? second->ledgerFromField : 0;
  }
}

void FoodPatch::afterBodies(const CellPopulation& population, const EnergonField& field,
                            std::uint64_t tick) {
  if (!placed_) {
    return;
  }
  ++ticks;
  const double drop = zoneBefore_ - zoneValue(field);
  zoneDrop += drop;
  const Organism* body = population.findByLineage(organismId);
  double bit = 0.0;
  // A split renames the body (D129): its ledger is then another organism's; that tick's intake
  // is not counted.
  if (body != nullptr && body->id == bodyIdBefore_ && body->ledgerFromField >= ledgerBefore_) {
    bit = static_cast<double>(body->ledgerFromField - ledgerBefore_);
  }
  intake += bit;
  const double credit = std::min(bit, std::max(0.0, drop));
  eaten_ += credit;
  if (firstEatTick < 0 && credit > 0.0) {
    firstEatTick = static_cast<std::int64_t>(tick);
  }
  if (secondLineage != 0) {
    const Organism* second = population.findByLineage(secondLineage);
    double secondBit = 0.0;
    if (second != nullptr && second->id == secondIdBefore_ && secondIdBefore_ != 0 &&
        second->ledgerFromField >= secondLedgerBefore_) {
      secondBit = static_cast<double>(second->ledgerFromField - secondLedgerBefore_);
    }
    secondIntake += secondBit;
    const double secondCredit = std::min(secondBit, std::max(0.0, drop - credit));
    secondEaten += secondCredit;
    if (secondFirstEatTick < 0 && secondCredit > 0.0) {
      secondFirstEatTick = static_cast<std::int64_t>(tick);
    }
  }
  if (body != nullptr && body->alive) {
    if (const SkeletonNode* mouth = findNeuronNode(*body, NeuronType::Mouth, true)) {
      gapEnd = gapOf(*mouth, centreX, centreZ, params.radius);
      gapMin = std::min(gapMin, gapEnd);
    }
  }
}

bool FoodPatch::inZone(float x, float z) const {
  const double dx = static_cast<double>(x) - centreX;
  const double dz = static_cast<double>(z) - centreZ;
  return placed_ && dx * dx + dz * dz <= static_cast<double>(zoneRadius) * zoneRadius;
}

double FoodPatch::eaten() const {
  return std::clamp(eaten_, 0.0, laidValue);
}

}  // namespace evolab::harness

namespace evolab::harness {

BehaviourScore behaviourScore(const FoodPatch& patch, std::uint64_t spawnTick) {
  BehaviourScore s;
  s.gapStart = patch.gapStart;
  s.gapMin = patch.gapMin;
  s.gapEnd = patch.gapEnd;
  s.approach = patch.gapStart > 0.0
                   ? std::clamp((patch.gapStart - patch.gapMin) / patch.gapStart, 0.0, 1.0)
                   : 1.0;
  s.eaten = patch.eaten();
  s.laid = patch.laidValue;
  s.intake = patch.intake;
  s.zoneDrop = patch.zoneDrop;
  s.eatenShare = patch.laidValue > 0.0 ? std::clamp(s.eaten / patch.laidValue, 0.0, 1.0) : 0.0;
  s.firstEatTick = patch.firstEatTick < 0
                       ? -1
                       : patch.firstEatTick - static_cast<std::int64_t>(spawnTick);
  s.bearing = patch.bearing;
  s.centreX = patch.centreX;
  s.centreZ = patch.centreZ;
  return s;
}

}  // namespace evolab::harness
