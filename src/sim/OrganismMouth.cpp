#include "sim/OrganismMouth.hpp"


#include "sim/CampLocomotionBody.hpp"
#include "sim/CampNeuronGating.hpp"

#include "sim/CellConstants.hpp"

#include "sim/Energon.hpp"

#include "sim/EnergonString.hpp"

#include "sim/EnergonReceptor.hpp"

#include "sim/NeuralAxon.hpp"

#include "sim/NeuronFuel.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/OrganismNeuron.hpp"
#include "sim/Organism.hpp"
#include "sim/PerceptorFocus.hpp"



#include <algorithm>

#include <cmath>



namespace evolab {



namespace {



// Taste receptor: total energon intensity around the mouth (omnidirectional, no peak/bearing).
void sampleMouthTaste(SkeletonNode& mouth, const EnergonField& energon, float tasteRadius) {
  mouth.mouthTasteSalience =
      energonReceptorIntensity(energon, mouth.worldX, mouth.worldZ, tasteRadius, 0.0f, 3.14159265f,
                               true);
}

}  // namespace



MouthInteroception gatherMouthInteroception(const Organism& organism, std::uint32_t mouthId,

                                            const SkeletonNode& mouth, std::uint64_t simTick) {

  MouthInteroception prior;

  prior.localSatiation = confidenceToUnit(mouthFuelConfidence(mouth));

  prior.tasteSalience = mouth.mouthTasteSalience;

  prior.mouthChewPaused = mouth.mouthChewPaused;



  const AggregatedPerceptSignals percept =

      aggregatePerceptorInboundSignals(organism, mouthId, simTick, true);

  prior.approach = percept.approach;

  prior.flee = percept.flee;

  prior.perceptorLocked = percept.perceptorLocked;

  prior.perceptorSalience = percept.perceptorSalience;

  prior.focusKind = percept.focusKind;



  forEachInboundAxon(organism, mouthId, simTick, true, [&](const InboundAxon& inbound) {

    if (!isNeuronConfidenceByte(inbound.axon.lastReceived.byte)) {

      return;

    }

    const float rawLevel = confidenceToUnit(inbound.axon.lastReceived.byte);

    if (inbound.src.neuron == NeuronType::Actuator) {

      prior.actuatorActivity = std::max(prior.actuatorActivity, rawLevel * inbound.weight);

    } else if (inbound.src.neuron == NeuronType::Computer) {

      prior.hubSatiation = std::max(prior.hubSatiation, rawLevel * inbound.weight);

    }

  });



  prior.actuatorActivity = clamp01(prior.actuatorActivity);

  prior.hubSatiation = clamp01(prior.hubSatiation);

  return prior;

}



FeedIntent computeCampFeedIntent(const MouthInteroception& interoception) {

  FeedIntent intent;

  bool mouthChewPaused = interoception.mouthChewPaused;



  const bool threatFocus =

      interoception.perceptorLocked && interoception.focusKind == PerceptFocusKind::Threat;

  const bool fleeDominant =

      interoception.flee > kOrganismCampReflexMinValence &&

      interoception.flee >= interoception.approach;



  if (threatFocus || fleeDominant) {

    intent.biteDrive = 0.0f;

    intent.allowFoodBite = false;

    intent.feedSuppressed = true;

    return intent;

  }



  updateMouthChewPause(mouthChewPaused, interoception.localSatiation);



  const float hunger = campHungerFromMouthUnit(interoception.localSatiation);

  float go = 0.0f;

  if (interoception.perceptorLocked && interoception.focusKind == PerceptFocusKind::Food &&

      interoception.approach > kOrganismCampReflexMinValence) {

    go = hunger * interoception.approach;

  } else if (interoception.tasteSalience > kOrganismCampReflexMinValence) {
    go = hunger * std::max(kMouthBaselineFeedDrive, interoception.tasteSalience);

  } else if (!interoception.perceptorLocked ||

             interoception.focusKind != PerceptFocusKind::Food) {

    go = hunger * kMouthBaselineFeedDrive;

  }



  const float chewNoGo =

      mouthChewPaused ? interoception.localSatiation : campMouthChewNoGo(interoception.localSatiation);

  const float fleeNoGo = campFeedFleeNoGo(interoception.flee);

  const float activityNoGo = campActuatorActivityNoGo(interoception.actuatorActivity);



  // Same replete gate the actuator applies to C→A: satiety arrives as a signal from the hub.

  const float hubNoGo = campHubRepleteNoGo(interoception.hubSatiation);

  intent.biteDrive = clamp01(go - chewNoGo - fleeNoGo - activityNoGo - hubNoGo);



  const bool foodGuided =

      interoception.perceptorLocked && interoception.focusKind == PerceptFocusKind::Food;

  const bool tasteGuided =

      !foodGuided && interoception.tasteSalience > kOrganismCampReflexMinValence;

  const float foodApproach = foodGuided ? interoception.approach : 0.0f;

  if (campMouthChewRefuseActive(mouthChewPaused, foodGuided || tasteGuided,

                                foodGuided ? foodApproach : interoception.tasteSalience)) {

    intent.allowFoodBite = false;

    intent.feedSuppressed = true;

  } else {

    // Satiety is a signal: when the hub reports replete on C→M (believe-trust weighted), the

    // mouth stops biting. Other drive terms stay advisory until evolution tunes them.

    intent.allowFoodBite = hubNoGo <= 0.0f;

    intent.feedSuppressed = !intent.allowFoodBite || intent.biteDrive < kMouthFeedIntentMinBite;

  }

  intent.mouthChewPaused = mouthChewPaused;

  return intent;

}



void runMouthTastePhase(Organism& organism, const EnergonField& energon, float cellSize,
                        std::uint64_t simTick) {
  (void)simTick;
  if (!organism.alive || !organism.isCamper()) {
    return;
  }

  const float tasteRadius = cellSize * kMouthTasteRadiusFactor;
  organism.lastMouthTasteSalience = 0.0f;

  for (SkeletonNode& node : organism.nodes) {

    if (!node.alive || node.neuron != NeuronType::Mouth) {

      continue;

    }

    sampleMouthTaste(node, energon, tasteRadius);
    organism.lastMouthTasteSalience =
        std::max(organism.lastMouthTasteSalience, node.mouthTasteSalience);
  }

}



}  // namespace evolab

