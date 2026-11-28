#include "sim/Contraction.hpp"

#include "sim/CellConstants.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Organism.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace evolab {

namespace {

float logistic(float drive) {
  return 1.0f / (1.0f + std::exp(-kContractionSigmoidSteepness *
                                 (drive - kContractionSigmoidCentre)));
}

}  // namespace

float contractionOfDrive(float drive) {
  const float d = std::clamp(drive, 0.0f, 1.0f);
  if (d <= 0.0f) {
    return 0.0f;  // exactly zero, not a float residue of the normalisation
  }
  const float low = logistic(0.0f);
  const float high = logistic(1.0f);
  const float s = std::clamp((logistic(d) - low) / (high - low), 0.0f, 1.0f);
  return kContractionMax * s;
}

float fibreDrive(const NeuralAxon& axon) {
  if (axon.lastCarriedBytes == 0 || axon.lastBandwidthBytes == 0) {
    return 0.0f;
  }
  return std::min(1.0f, static_cast<float>(axon.lastCarriedBytes) /
                            static_cast<float>(axon.lastBandwidthBytes));
}

float fibreContraction(const NeuralAxon& axon) {
  if (!axon.boneMuscle) {
    return 0.0f;
  }
  return contractionOfDrive(fibreDrive(axon));
}

float bondTargetLength(const Organism& organism, std::uint32_t a, std::uint32_t b,
                       float restLength) {
  // The pair's seated fibres (as buildBoneGraph averages them), summed in axon-id order so the
  // float sum does not depend on the order of the body's axon list (D105).
  std::vector<std::pair<std::uint32_t, float>> shortening;
  std::size_t fibres = 0;
  for (const NeuralAxon& axon : organism.neuralAxons) {
    const bool onPair = (axon.srcNodeId == a && axon.dstNodeId == b) ||
                        (axon.srcNodeId == b && axon.dstNodeId == a);
    if (!onPair || a == b || axon.boneRestLength < 0.0f || organism.findNode(a) == nullptr ||
        organism.findNode(b) == nullptr) {
      continue;
    }
    ++fibres;
    const float c = fibreContraction(axon);
    if (c > 0.0f) {
      shortening.push_back({axon.id, axon.boneRestLength * c});
    }
  }
  if (shortening.empty() || fibres == 0) {
    return restLength;
  }
  std::sort(shortening.begin(), shortening.end());
  float sum = 0.0f;
  for (const auto& [id, s] : shortening) {
    sum += s;
  }
  // Two cells joined by a bone are solid (D47): a fibre shortens its bone at most until its two
  // cells touch (one cell diameter, the collision geometry), never into each other. A bone
  // already shorter than that at rest is not lengthened.
  const float contact = std::min(restLength, 2.0f * cellColliderRadius(kWorldCellSize));
  return std::max(restLength - sum / static_cast<float>(fibres), contact);
}

}  // namespace evolab
