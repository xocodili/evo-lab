#include "sim/OrganismPerceptor.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CampLocomotionBody.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonReceptor.hpp"
#include "sim/NeuronCoordinator.hpp"
#include "sim/NeuronFuel.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/NeuronTrust.hpp"
#include "sim/Organism.hpp"
#include "sim/PerceptorFocus.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

// Perceptor (P): a single directional photoreceptor-like cell (Nilsson 2009, class 2).
// It reads one analog intensity of energon inside a shaded cone along its gaze, plus ambient
// light. It does not select targets or report bearings; direction has to come from how the
// reading changes as the body moves, which the outbound axons carry (short-term plasticity).

namespace evolab {

const char* perceptFocusKindLabel(PerceptFocusKind kind) {
  switch (kind) {
    case PerceptFocusKind::Food:
      return "food";
    case PerceptFocusKind::Mate:
      return "mate";
    case PerceptFocusKind::Threat:
      return "threat";
    default:
      return "none";
  }
}

namespace {

float clamp01(float value) {
  return std::clamp(value, 0.0f, 1.0f);
}

std::uint32_t perceptorScanPaymentBytes(const Organism& organism, const SkeletonNode& perceptor,
                                        bool transductionDue) {
  std::uint32_t bytesDue = kPerceptorScanCostPerTick;
  if (transductionDue) {
    bytesDue += kPerceptorTransductionCostPerTick;
  }
  if (organism.isCamper() && perceptor.coordinatorDutyScale < kCoordinatorMaxDutyScale - 1.0e-4f) {
    bytesDue = std::max<std::uint32_t>(
        1u, static_cast<std::uint32_t>(std::lround(static_cast<float>(bytesDue) *
                                                     perceptor.coordinatorDutyScale)));
  }
  return bytesDue;
}

// Dim light shortens the receptor's reach.
float diurnalRadiusScale(float sunIntensity) {
  const float sun = clamp01(sunIntensity);
  return kPerceptDiurnalRadiusFloor + (1.0f - kPerceptDiurnalRadiusFloor) * sun;
}

void syncOrganismPerceptMirror(Organism& organism, const SkeletonNode& perceptor) {
  organism.lastPerceptConfidence = perceptor.perceptConfidence;
  organism.lastPerceptDiurnalConfidence = perceptor.perceptDiurnalConfidence;
  organism.lastPerceptSunIntensity = perceptor.perceptSunIntensity;
  organism.lastPerceptIntensity = perceptor.perceptIntensity;
}

void emitPerceptorState(Organism& organism, SkeletonNode& perceptor, std::uint64_t simTick) {
  emitStemStateSignal(organism, perceptor, simTick);
  perceptor.perceptConfidence = perceptor.lastEmittedByte;
  syncOrganismPerceptMirror(organism, perceptor);
}

void sampleAmbientLight(SkeletonNode& perceptor, float sunIntensity) {
  perceptor.perceptDiurnalConfidence = diurnalLightConfidence(sunIntensity);
  perceptor.perceptSunIntensity = sunIntensity;
}

// Deep torpor: skip the paid scan, keep ambient light (no energon transduction).
bool skipScanInTorpor(Organism& organism, SkeletonNode& perceptor, float sunIntensity,
                      std::uint64_t simTick, std::mt19937& rng) {
  if (!organism.isCamper() || organism.famineUnit < kCoordinatorDeepTorporFamineThreshold) {
    return false;
  }
  const float depth = clamp01((organism.famineUnit - kCoordinatorDeepTorporFamineThreshold) /
                              (1.0f - kCoordinatorDeepTorporFamineThreshold));
  if (!chaosBernoulli(depth * kTorporScanSkipMaxProbability, rng)) {
    return false;
  }
  sampleAmbientLight(perceptor, sunIntensity);
  perceptor.perceptIntensity = 0.0f;
  organism.lastPerceptScanPaid = false;
  organism.lastPerceptBytesPaid = 0;
  emitPerceptorState(organism, perceptor, simTick);
  return true;
}

void runPerceptorForNode(Organism& organism, SkeletonNode& perceptor, const EnergonField& energon,
                         float cellSize, std::uint64_t simTick, float sunIntensity) {
  perceptor.perceptIntensity = 0.0f;
  // Gaze is coupled to body yaw; a decoupled gaze is reserved for duplicate perceptors.
  perceptor.gazeHeading = campLocomotionBodyYaw(organism);

  std::mt19937 rng =
      chaosSpawnRng(simTick, static_cast<std::uint64_t>(organism.id) ^
                                 (static_cast<std::uint64_t>(perceptor.id) << 16) ^
                                 kChaosSaltCamper);
  if (skipScanInTorpor(organism, perceptor, sunIntensity, simTick, rng)) {
    return;
  }

  const std::uint32_t walletBytes = static_cast<std::uint32_t>(perceptor.store.size());
  if (walletBytes < perceptorScanPaymentBytes(organism, perceptor, true)) {
    return;
  }

  sampleAmbientLight(perceptor, sunIntensity);
  const float radius = cellSize * organism.senseRadiusFactor * diurnalRadiusScale(sunIntensity);
  const float intensity =
      energonReceptorIntensity(energon, perceptor.worldX, perceptor.worldZ, radius,
                               perceptor.gazeHeading, kPerceptorFocusHalfAngle);

  const std::uint32_t bytesDue = perceptorScanPaymentBytes(organism, perceptor, intensity > 0.0f);
  if (walletBytes < bytesDue) {
    return;
  }
  neuronConsumeBack(perceptor, bytesDue);
  organism.lastPerceptScanPaid = true;
  organism.lastPerceptBytesPaid = bytesDue;

  perceptor.perceptIntensity = intensity;
  emitPerceptorState(organism, perceptor, simTick);

  PerceptorTrustEvent trustEvent;
  trustEvent.scanPaid = true;
  trustEvent.sensedEnergon = intensity > 0.0f;
  trustEvent.confidence = perceptor.perceptConfidence;
  applyCampPerceptorTrustLearning(organism, perceptor.id, trustEvent, simTick);
}

}  // namespace

void runPerceptorPhase(Organism& organism, const BarrenWorld& world, const EnergonField& energon,
                       float cellSize, float halfExtent, const std::vector<Organism>& population,
                       std::uint64_t simTick, float sunIntensity) {
  (void)world;
  (void)halfExtent;
  (void)population;
  if (!organism.alive || !organismUsesCampNeuronPhases(organism)) {
    return;
  }

  organism.lastPerceptConfidence = 0;
  organism.lastPerceptDiurnalConfidence = 0;
  organism.lastPerceptSunIntensity = 0.0f;
  organism.lastPerceptIntensity = 0.0f;
  organism.lastPerceptScanPaid = false;
  organism.lastPerceptBytesPaid = 0;

  for (SkeletonNode& node : organism.nodes) {
    if (!node.alive || node.neuron != NeuronType::Perceptor) {
      continue;
    }
    runPerceptorForNode(organism, node, energon, cellSize, simTick, sunIntensity);
  }
}

}  // namespace evolab
