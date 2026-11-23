#include "sim/NeuronMusculature.hpp"

#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronSignal.hpp"

#include <algorithm>
#include <cmath>

namespace evolab {

namespace {

// A cell's own secreted state (its last emitted byte), the same for every cell type.
float outboundNeuronDrive(const SkeletonNode& node) {
  if (!node.alive) {
    return 0.0f;
  }
  return confidenceToUnit(node.lastEmittedByte);
}

// Delivered byte scaled by the axon's learned believe weight (signed).
float inboundAxonDrive(const NeuralAxon& axon, std::uint32_t listenerId) {
  if (axon.dstNodeId != listenerId || !axon.lastReceived.valid ||
      !isNeuronConfidenceByte(axon.lastReceived.byte)) {
    return 0.0f;
  }
  return confidenceToUnit(axon.lastReceived.byte) * axon.believeWeight;
}

const SkeletonLink* findLinkToChild(const Organism& organism, std::uint32_t childId) {
  for (const SkeletonLink& link : organism.links) {
    if (link.childNodeId == childId) {
      return &link;
    }
  }
  return nullptr;
}

}  // namespace

float campAxonBundleTension(const Organism& organism, std::uint32_t parentId,
                            std::uint32_t childId) {
  const SkeletonNode* parent = organism.findNode(parentId);
  const SkeletonNode* child = organism.findNode(childId);
  if (parent == nullptr || child == nullptr || !parent->alive || !child->alive) {
    return 0.0f;
  }

  // Generic: the state difference across the bone plus the axon bundle's learned coupling.
  float tension = outboundNeuronDrive(*child) - outboundNeuronDrive(*parent);
  if (const NeuralAxon* parentToChild = organism.findNeuralAxon(parentId, childId)) {
    tension += inboundAxonDrive(*parentToChild, childId) * 0.35f;
  }
  if (const NeuralAxon* childToParent = organism.findNeuralAxon(childId, parentId)) {
    tension -= inboundAxonDrive(*childToParent, parentId) * 0.35f;
  }

  return std::clamp(tension, -1.0f, 1.0f);
}

namespace {

float muscleTargetYawDelta(const Organism& organism, std::uint32_t parentId,
                           std::uint32_t childId) {
  return campAxonBundleTension(organism, parentId, childId) * kAxonBundleFlexGain;
}

}  // namespace

void applyCampJointFlexLimits(engine::core::kinematics::KinematicSkeleton& skeleton) {
  for (std::size_t jointIndex = 0; jointIndex < skeleton.jointCount(); ++jointIndex) {
    engine::core::kinematics::KinematicSkeleton::Joint& joint = skeleton.joint(jointIndex);
    if (joint.parentIndex < 0) {
      continue;
    }
    joint.constraint.minLocalYaw = joint.bindLocalYaw - kAxonBundleMaxFlexRad;
    joint.constraint.maxLocalYaw = joint.bindLocalYaw + kAxonBundleMaxFlexRad;
    joint.constraint.stiffness = kAxonBundleFlexStiffness;
  }
}

std::vector<engine::core::kinematics::MuscleCommand> buildMuscleCommands(
    const Organism& organism, const engine::core::kinematics::KinematicSkeleton& skeleton) {
  std::vector<engine::core::kinematics::MuscleCommand> commands;
  if (!organism.usesArticulatedLocomotion()) {
    return commands;
  }

  commands.reserve(skeleton.jointCount());
  for (std::size_t jointIndex = 0; jointIndex < skeleton.jointCount(); ++jointIndex) {
    const engine::core::kinematics::KinematicSkeleton::Joint& joint = skeleton.joint(jointIndex);
    if (joint.parentIndex < 0) {
      continue;
    }

    const engine::core::kinematics::KinematicSkeleton::Joint& parentJoint =
        skeleton.joint(static_cast<std::size_t>(joint.parentIndex));
    const SkeletonLink* link = findLinkToChild(organism, joint.nodeId);
    if (link == nullptr || !link->muscleBundle) {
      continue;
    }

    engine::core::kinematics::MuscleCommand command;
    command.jointIndex = jointIndex;
    command.targetYawDelta = muscleTargetYawDelta(organism, parentJoint.nodeId, joint.nodeId);
    command.stiffness = kAxonBundleFlexStiffness;
    command.damping = kMusclePdDamping;
    commands.push_back(command);
  }

  return commands;
}

void queueCampStrokeImpulse(Organism& organism, std::uint32_t effectorNodeId, float mechanicalThrust,
                            float intentHeading, float carveScale) {
  const SkeletonNode* effector = organism.findNode(effectorNodeId);
  const SkeletonNode* mouth = findPrimaryMouthNode(organism);

  float spineX = std::sin(intentHeading);
  float spineZ = std::cos(intentHeading);
  if (mouth != nullptr && effector != nullptr && mouth->id != effector->id) {
    spineX = mouth->worldX - effector->worldX;
    spineZ = mouth->worldZ - effector->worldZ;
    const float spineLen = std::hypot(spineX, spineZ);
    if (spineLen > 1.0e-6f) {
      spineX /= spineLen;
      spineZ /= spineLen;
    } else {
      spineX = std::sin(intentHeading);
      spineZ = std::cos(intentHeading);
    }
  }

  const float intentX = std::sin(intentHeading);
  const float intentZ = std::cos(intentHeading);
  const float perpX = -spineZ;
  const float perpZ = spineX;
  const float lateral = intentX * perpX + intentZ * perpZ;
  const float carve = std::clamp(lateral * kCampThrustCarveGain * carveScale, -kCampThrustCarveMax,
                                 kCampThrustCarveMax);

  float dirX = spineX + perpX * carve;
  float dirZ = spineZ + perpZ * carve;
  const float dirLen = std::hypot(dirX, dirZ);
  if (dirLen > 1.0e-6f) {
    dirX /= dirLen;
    dirZ /= dirLen;
  }

  organism.pendingImpulseNodeId = effectorNodeId;
  organism.pendingImpulseX = dirX * mechanicalThrust;
  organism.pendingImpulseZ = dirZ * mechanicalThrust;
}

}  // namespace evolab
