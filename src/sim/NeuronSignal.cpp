#include "sim/NeuronSignal.hpp"

#include "sim/CampNeuronGating.hpp"
#include "sim/CloacaSignal.hpp"
#include "sim/NeuronFuel.hpp"
#include "sim/Organism.hpp"

#include <algorithm>
#include <cmath>

namespace evolab {

std::uint8_t fuelStoreToConfidence(std::size_t storeBytes, std::uint32_t fullBytes) {
  if (fullBytes == 0) {
    return 0;
  }
  const float fill =
      std::clamp(static_cast<float>(storeBytes) / static_cast<float>(fullBytes), 0.0f, 1.0f);
  return static_cast<std::uint8_t>(
      std::lround(fill * static_cast<float>(kNeuronConfidenceMax)));
}

std::uint8_t mouthFuelConfidence(const SkeletonNode& mouth) {
  const float fill = std::clamp(
      static_cast<float>(std::min(mouth.mouthChewFill, kMouthLocalStoreMaxBytes)) /
          static_cast<float>(kMouthLocalStoreMaxBytes),
      0.0f, 1.0f);
  return static_cast<std::uint8_t>(std::lround(fill * static_cast<float>(kNeuronConfidenceMax)));
}

void reconcileMouthChewFill(SkeletonNode& mouth) {
  const std::uint32_t cap = static_cast<std::uint32_t>(std::min(
      mouth.store.size(), static_cast<std::size_t>(kMouthLocalStoreMaxBytes)));
  if (mouth.mouthChewFill > cap) {
    mouth.mouthChewFill = cap;
  }
}

void tickMouthChewMetabolism(SkeletonNode& mouth, bool ateThisTick) {
  if (!ateThisTick && mouth.mouthChewFill > 0) {
    const std::uint32_t decay =
        std::min(kMouthChewDecayPerTick, mouth.mouthChewFill);
    mouth.mouthChewFill -= decay;
  }
  reconcileMouthChewFill(mouth);
}

void creditMouthChew(SkeletonNode& mouth, std::uint32_t netBytes) {
  if (netBytes == 0) {
    return;
  }
  reconcileMouthChewFill(mouth);
  const std::uint32_t cap = kMouthLocalStoreMaxBytes;
  const std::uint32_t room = cap > mouth.mouthChewFill ? cap - mouth.mouthChewFill : 0;
  mouth.mouthChewFill += std::min(netBytes, room);
}

namespace {

enum class MouthDietCategory : std::uint8_t {
  Sunfall = 0,
  Fragment,
  CloacaDistress,
  CloacaBaseline,
  CloacaMate,
  Other
};

MouthDietCategory mouthDietCategoryForBite(EnergonOrigin origin, CloacaBand cloacaBand) {
  if (origin == EnergonOrigin::Cloaca) {
    switch (cloacaBand) {
      case CloacaBand::Distress:
        return MouthDietCategory::CloacaDistress;
      case CloacaBand::Baseline:
        return MouthDietCategory::CloacaBaseline;
      case CloacaBand::Mate:
        return MouthDietCategory::CloacaMate;
      default:
        return MouthDietCategory::Other;
    }
  }
  if (origin == EnergonOrigin::Sunfall) {
    return MouthDietCategory::Sunfall;
  }
  if (origin == EnergonOrigin::Fragment) {
    return MouthDietCategory::Fragment;
  }
  return MouthDietCategory::Other;
}

float& mouthDietEmaForCategory(SkeletonNode& mouth, MouthDietCategory category) {
  switch (category) {
    case MouthDietCategory::Sunfall:
      return mouth.mouthDietSunfallEma;
    case MouthDietCategory::Fragment:
      return mouth.mouthDietFragmentEma;
    case MouthDietCategory::CloacaDistress:
      return mouth.mouthDietCloacaDistressEma;
    case MouthDietCategory::CloacaBaseline:
      return mouth.mouthDietCloacaBaselineEma;
    case MouthDietCategory::CloacaMate:
      return mouth.mouthDietCloacaMateEma;
    default:
      return mouth.mouthDietFragmentEma;
  }
}

}  // namespace

void recordMouthDietBite(SkeletonNode& mouth, EnergonOrigin origin, CloacaBand cloacaBand) {
  const MouthDietCategory category = mouthDietCategoryForBite(origin, cloacaBand);
  float& ema = mouthDietEmaForCategory(mouth, category);
  ema = (1.0f - kMouthDietEmaAlpha) * ema + kMouthDietEmaAlpha;
}

std::uint8_t diurnalLightConfidence(float sunIntensity) {
  const float sun = std::clamp(sunIntensity, 0.0f, 1.0f);
  return static_cast<std::uint8_t>(
      std::lround(sun * static_cast<float>(kNeuronConfidenceMax)));
}

std::uint8_t hubFuelConfidence(std::size_t hubBytes, std::uint32_t fullBytes) {
  return fuelStoreToConfidence(hubBytes, fullBytes);
}

std::uint8_t famineAbundanceConfidence(float famineUnit) {
  return static_cast<std::uint8_t>(std::lround(
      std::clamp(1.0f - famineUnit, 0.0f, 1.0f) * static_cast<float>(kNeuronConfidenceMax)));
}

std::uint8_t predictionErrorByte(float outcome, float expected) {
  const float pe = std::clamp(outcome - expected, -1.0f, 1.0f);
  const int rpe = static_cast<int>(std::lround(
      static_cast<float>(kNeuronConfidenceNeutral) +
      static_cast<float>(kNeuronConfidenceNeutral) * pe));
  return static_cast<std::uint8_t>(
      std::clamp(rpe, 0, static_cast<int>(kNeuronConfidenceMax)));
}

int trustDeltaFromPredictionError(std::uint8_t rpeByte) {
  const int centered =
      static_cast<int>(rpeByte) - static_cast<int>(kNeuronConfidenceNeutral);
  if (centered == 0) {
    return 0;
  }
  const int rawMagnitude =
      std::max(1, (std::abs(centered) * static_cast<int>(kTrustLearnStep)) / 3);
  const int magnitude = std::min(static_cast<int>(kTrustLearnStep), rawMagnitude);
  return (centered > 0 ? 1 : -1) * magnitude;
}

void writeAxonConfidence(NeuralAxon& axon, std::uint8_t confidence, std::uint64_t simTick) {
  if (!isNeuronConfidenceByte(confidence)) {
    return;
  }
  axon.lastSentByte = confidence;
  axon.lastReceived.valid = true;
  axon.lastReceived.byte = transmitThroughShortTermPlasticity(axon, confidence, simTick);
  axon.lastReceived.tick = simTick;
}

const char* neuronConfidenceRoleLabel(NeuronType source) {
  (void)source;
  return "stem state";
}

}  // namespace evolab
