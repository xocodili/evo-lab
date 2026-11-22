#include "sim/OrganismActuator.hpp"

#include "engine/kinematics/Math.hpp"

#include "sim/CampLocomotionBody.hpp"
#include "sim/CampNeuronGating.hpp"

#include "sim/CellConstants.hpp"

#include "sim/NeuralAxon.hpp"

#include "sim/NeuronSignal.hpp"

#include "sim/OrganismNeuron.hpp"

#include "sim/Organism.hpp"

#include "sim/NeuronFuel.hpp"
#include "sim/NeuronStem.hpp"

#include <algorithm>

#include <cmath>

namespace evolab {

namespace {

using evolab::engine::kinematics::normalizeAngle;

float campActuatorGo(const ActuatorInteroception& interoception, float hunger) {
  if (interoception.approach > kOrganismCampReflexMinValence) {
    return hunger * interoception.approach;
  }
  return hunger * kActuatorBaselineCrawlDrive;
}

float approachContribution(std::uint8_t confidenceByte, float weight, float gain) {
  const float valence = perceptorValenceFromConfidence(confidenceByte);
  if (valence <= 0.0f) {
    return 0.0f;
  }
  return valence * weight * gain;
}

}  // namespace

void seedActuatorLocomotionFuelInteroception(ActuatorInteroception& interoception,
                                            std::uint32_t locomotionFuelBytes,
                                            std::uint32_t actuatorWalletBytes) {
  interoception.locomotionFuelBytes = locomotionFuelBytes;
  const float strokeCost = static_cast<float>(kActuatorStrokeCostPerTick);
  interoception.actuatorFuelUnit =
      clamp01(static_cast<float>(actuatorWalletBytes) / std::max(strokeCost, 1.0f));
  interoception.locomotionFuelUnit =
      clamp01(static_cast<float>(locomotionFuelBytes) / std::max(strokeCost, 1.0f));
}

ActuatorInteroception gatherActuatorInteroception(const Organism& organism,
                                                  std::uint32_t actuatorId,
                                                  std::uint64_t simTick) {
  ActuatorInteroception prior;

  const AggregatedPerceptSignals percept =
      aggregatePerceptorInboundSignals(organism, actuatorId, simTick, true);
  prior.approach = percept.approach;
  prior.flee = percept.flee;
  prior.perceptorLocked = percept.perceptorLocked;
  prior.perceptorSalience = percept.perceptorSalience;
  prior.focusKind = percept.focusKind;
  const float mouthSignalGain =
      (prior.perceptorLocked && prior.perceptorSalience >= kOrganismCampReflexMinValence)
          ? kMouthTasteSignalGain * kMouthTasteVestigialGainWhenPerceptorLocked
          : kMouthTasteSignalGain;

  float bestMSteerScore = 0.0f;
  forEachInboundAxon(organism, actuatorId, simTick, true, [&](const InboundAxon& inbound) {
    if (!isNeuronConfidenceByte(inbound.axon.lastReceived.byte)) {
      return;
    }
    if (inbound.src.neuron == NeuronType::Mouth) {
      const float bite =
          approachContribution(inbound.axon.lastReceived.byte, inbound.weight, mouthSignalGain);
      accumulateApproachFlee(prior.approach, prior.flee, inbound.axon.lastReceived.byte,
                             inbound.weight, mouthSignalGain);
      if (bite > bestMSteerScore) {
        bestMSteerScore = bite;
        prior.mouthTasteApproach = bite;
      }
    } else if (inbound.src.neuron == NeuronType::Computer) {
      const float rawLevel = confidenceToUnit(inbound.axon.lastReceived.byte);
      const float level = rawLevel * inbound.weight;
      prior.hubSatiation = std::max(prior.hubSatiation, rawLevel);
      prior.satiation = std::max(prior.satiation, level);
    }
  });

  if (const SkeletonNode* mouth = findFirstNeuronNode(organism, NeuronType::Mouth, true)) {
    prior.mouthConfidence = confidenceToUnit(mouthFuelConfidence(*mouth));
  }

  if (const SkeletonNode* actuator = organism.findNode(actuatorId)) {
    seedActuatorLocomotionFuelInteroception(prior, campLocomotionFuelBytes(organism),
                                            static_cast<std::uint32_t>(actuator->store.size()));
  }

  prior.approach = clamp01(prior.approach);
  prior.flee = clamp01(prior.flee);
  prior.mouthConfidence = clamp01(prior.mouthConfidence);
  prior.hubSatiation = clamp01(prior.hubSatiation);
  prior.satiation = clamp01(prior.satiation);
  prior.mouthTasteApproach = clamp01(prior.mouthTasteApproach);
  return prior;
}

bool campLocomotionAnchored(const ActuatorInteroception& interoception) {
  const float minValence = kOrganismCampReflexMinValence;
  if (interoception.perceptorLocked && interoception.focusKind == PerceptFocusKind::Food &&
      interoception.approach > minValence) {
    return true;
  }
  if (interoception.perceptorLocked && interoception.focusKind == PerceptFocusKind::Threat &&
      interoception.flee > minValence) {
    return true;
  }
  return false;
}

float actuatorResistanceReading(float actualDisplacement, float intendedDisplacement) {
  if (intendedDisplacement <= 1.0e-6f) {
    return 0.5f;
  }
  const float ratio = std::max(actualDisplacement, 0.0f) / intendedDisplacement;
  return ratio / (1.0f + ratio);
}
MotorIntent computeCampMotorIntent(const ActuatorInteroception& interoception,
                                  float coordinatorDutyScale) {
  MotorIntent intent;

  const float duty = clamp01(coordinatorDutyScale);

  const float hubBrake = confidenceToUnit(kComputerSatiationConfidence);
  const float hubNoGo = campHubRepleteNoGo(interoception.hubSatiation);
  const float fleeNoGo = campLocomotionFleeNoGo(interoception.flee);
  const float hunger = campHungerFromMouthUnit(interoception.mouthConfidence);
  const float go = campActuatorGo(interoception, hunger);
  intent.netDrive = clamp01(go - hubNoGo - fleeNoGo);
  if (campLocomotionAnchored(interoception)) {
    intent.tumbleRateScale = 0.0f;
  } else {
    intent.tumbleRateScale =
        clamp01(1.0f - interoception.approach * 0.65f + interoception.flee * 0.45f);
    intent.tumbleRateScale = clamp01(intent.tumbleRateScale * duty);
  }

  const bool hubBrakeActive = interoception.hubSatiation >= hubBrake;

  const float maxBytes = static_cast<float>(kActuatorStrokeCostPerTick);
  const float energyFactor = clamp01(interoception.locomotionFuelUnit);
  float crawlDrive = clamp01(intent.netDrive * duty);
  if (interoception.mouthTasteApproach > kOrganismCampReflexMinValence) {
    crawlDrive = std::max(crawlDrive, hunger * std::max(interoception.mouthTasteApproach,
                                                        kActuatorBaselineCrawlDrive));
  }
  const float strokeFloat = crawlDrive * maxBytes * energyFactor;

  if (strokeFloat >= kActuatorMotorIntentMinStroke * maxBytes &&
      interoception.locomotionFuelBytes > 0) {
    intent.strokeBytes =
        static_cast<std::uint32_t>(std::lround(std::min(strokeFloat, maxBytes)));
    intent.strokeBytes = std::clamp(intent.strokeBytes, 1u, kActuatorStrokeCostPerTick);
    if (intent.strokeBytes > interoception.locomotionFuelBytes) {
      intent.strokeBytes = interoception.locomotionFuelBytes;
    }
  }

  intent.motorSuppressed =
      intent.strokeBytes == 0 && interoception.locomotionFuelBytes > 0 && hubBrakeActive;

  return intent;
}

}  // namespace evolab
