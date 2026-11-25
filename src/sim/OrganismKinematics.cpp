#include "sim/Organism.hpp"

#include "engine/core/kinematics/ArticulatedDynamics.hpp"
#include "engine/core/kinematics/ForwardKinematics.hpp"
#include "engine/core/kinematics/KinematicBone.hpp"
#include "engine/core/kinematics/KinematicLocalPose.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"
#include "engine/core/kinematics/Math.hpp"
#include "engine/core/kinematics/NodeMediumDrag.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampLocomotionBody.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/NeuronMusculature.hpp"
#include "sim/TideAdvection.hpp"
#include "sim/WaterColumn.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace evolab {

namespace {

bool skeletonHasMuscleBundles(const Organism& organism) {
  for (const SkeletonLink& link : organism.links) {
    if (link.muscleBundle) {
      return true;
    }
  }
  return false;
}

auto makeHeightAtXZ(const BarrenWorld& world, float cellSize, float heightScale) {
  return [&](float x, float z) {
    const WaterColumn column = sampleWaterColumn(world, x, z, cellSize, heightScale);
    return placementY(column, CamperHabitat::Surface);
  };
}

void refreshAllNodeSurfaceHeights(Organism& organism, const BarrenWorld& world, float cellSize,
                                  float heightScale) {
  for (SkeletonNode& node : organism.nodes) {
    if (!node.alive) {
      continue;
    }
    const WaterColumn column =
        sampleWaterColumn(world, node.worldX, node.worldZ, cellSize, heightScale);
    node.worldY = placementY(column, CamperHabitat::Surface);
  }
}

float kinematicRootWorldYaw(const Organism& organism) {
  if (organism.kinematicsBirthApplied_) {
    return organism.bodyDynamics.rootWorldYaw;
  }
  return organism.heading;
}

std::uint32_t findAuthoredSkeletonTailRoot(const Organism& organism) {
  std::vector<std::uint32_t> childIds;
  childIds.reserve(organism.links.size());
  for (const SkeletonLink& link : organism.links) {
    childIds.push_back(link.childNodeId);
  }
  for (const SkeletonLink& link : organism.links) {
    if (std::find(childIds.begin(), childIds.end(), link.parentNodeId) != childIds.end()) {
      continue;
    }
    const SkeletonNode* parent = organism.findNode(link.parentNodeId);
    if (parent != nullptr && parent->alive) {
      return link.parentNodeId;
    }
  }
  return organism.rootNodeId;
}

std::vector<engine::core::kinematics::KinematicBone> buildAuthoredBones(const Organism& organism) {
  std::vector<engine::core::kinematics::KinematicBone> bones;
  bones.reserve(organism.links.size());
  for (const SkeletonLink& link : organism.links) {
    engine::core::kinematics::KinematicBone bone;
    bone.parentNodeId = link.parentNodeId;
    bone.childNodeId = link.childNodeId;
    bone.restLength = link.restLength;
    bone.jointAngle = link.jointAngle;
    bones.push_back(bone);
  }
  return bones;
}

// SkeletonLink::jointAngle is the bone's direction in the body's link frame (linkFrameYaw +
// the genome's segment offset, as assembly, birth layout and budding write it). FK reads
// bindLocalYaw as a turn from the parent bone, with rootWorldYaw carried by the root joint only.
// Turn the authored directions into those turns: a bone off the FK root turns from the frame,
// every other bone from its parent's bone. Without this every joint bent by the spawn heading.
engine::core::kinematics::KinematicSkeleton buildAuthoredSkeleton(const Organism& organism,
                                                                  std::uint32_t fkRootId) {
  const std::vector<engine::core::kinematics::KinematicBone> authored = buildAuthoredBones(organism);
  engine::core::kinematics::KinematicSkeleton skeleton =
      engine::core::kinematics::KinematicSkeleton::buildFromBones(authored, fkRootId);
  const std::size_t jointCount = skeleton.jointCount();
  std::vector<float> frameDirection(jointCount, organism.linkFrameYaw);
  for (std::size_t jointIndex = 0; jointIndex < jointCount; ++jointIndex) {
    frameDirection[jointIndex] = skeleton.joint(jointIndex).parentIndex < 0
                                     ? organism.linkFrameYaw
                                     : skeleton.joint(jointIndex).bindLocalYaw;
  }
  for (std::size_t jointIndex = 0; jointIndex < jointCount; ++jointIndex) {
    engine::core::kinematics::KinematicSkeleton::Joint& joint = skeleton.joint(jointIndex);
    if (joint.parentIndex < 0) {
      continue;
    }
    joint.bindLocalYaw = engine::core::kinematics::normalizeAngle(
        frameDirection[jointIndex] - frameDirection[static_cast<std::size_t>(joint.parentIndex)]);
  }
  return skeleton;
}

std::vector<engine::core::kinematics::KinematicNodePose> computeRestNodePosesAnchoredAtRoot(
    const Organism& organism, float cellSize, float heightScale, const BarrenWorld& world) {
  std::vector<engine::core::kinematics::KinematicNodePose> poses;
  poses.reserve(organism.nodes.size());
  for (const SkeletonNode& node : organism.nodes) {
    if (!node.alive) {
      continue;
    }
    poses.push_back({node.id, 0.0f, 0.0f, 0.0f});
  }
  if (organism.links.empty() || poses.empty()) {
    return poses;
  }

  const std::uint32_t tailRoot = findAuthoredSkeletonTailRoot(organism);
  engine::core::kinematics::KinematicSkeleton refSkeleton =
      buildAuthoredSkeleton(organism, tailRoot);
  if (!refSkeleton.valid()) {
    return poses;
  }
  if (skeletonHasMuscleBundles(organism)) {
    applyCampJointFlexLimits(refSkeleton);
  }

  const auto heightAtXZ = makeHeightAtXZ(world, cellSize, heightScale);
  const engine::core::kinematics::KinematicLocalPose zeroPose =
      engine::core::kinematics::KinematicLocalPose::zeros(refSkeleton.jointCount());
  engine::core::kinematics::solveForwardKinematics(refSkeleton, zeroPose, kinematicRootWorldYaw(organism),
                                             std::span(poses), heightAtXZ);

  const SkeletonNode* rootNode = organism.findNode(organism.rootNodeId);
  if (rootNode == nullptr) {
    return poses;
  }

  std::size_t rootPoseIndex = poses.size();
  for (std::size_t i = 0; i < poses.size(); ++i) {
    if (poses[i].id == organism.rootNodeId) {
      rootPoseIndex = i;
      break;
    }
  }
  if (rootPoseIndex >= poses.size()) {
    return poses;
  }

  const float dx = rootNode->worldX - poses[rootPoseIndex].worldX;
  const float dz = rootNode->worldZ - poses[rootPoseIndex].worldZ;
  for (engine::core::kinematics::KinematicNodePose& pose : poses) {
    pose.worldX += dx;
    pose.worldZ += dz;
  }
  return poses;
}

const engine::core::kinematics::KinematicNodePose* findRestPose(
    const std::vector<engine::core::kinematics::KinematicNodePose>& poses, std::uint32_t nodeId) {
  for (const engine::core::kinematics::KinematicNodePose& pose : poses) {
    if (pose.id == nodeId) {
      return &pose;
    }
  }
  return nullptr;
}

std::vector<engine::core::kinematics::KinematicBone> buildKinematicBonesFromRoot(
    const Organism& organism, std::uint32_t rootId, float rootWorldYaw,
    const std::vector<engine::core::kinematics::KinematicNodePose>& restPoses) {
  std::vector<engine::core::kinematics::KinematicBone> bones;
  if (organism.findNode(rootId) == nullptr) {
    return bones;
  }

  std::unordered_map<std::uint32_t, float> worldYawById;
  worldYawById[rootId] = rootWorldYaw;

  std::vector<std::uint32_t> visited;
  visited.push_back(rootId);
  std::vector<std::uint32_t> queue;
  queue.push_back(rootId);

  while (!queue.empty()) {
    const std::uint32_t current = queue.front();
    queue.erase(queue.begin());

    const float parentWorldYaw = worldYawById[current];
    const engine::core::kinematics::KinematicNodePose* parentPose = findRestPose(restPoses, current);
    if (parentPose == nullptr) {
      continue;
    }

    for (const SkeletonLink& link : organism.links) {
      std::uint32_t neighbor = 0;
      if (link.parentNodeId == current) {
        neighbor = link.childNodeId;
      } else if (link.childNodeId == current) {
        neighbor = link.parentNodeId;
      } else {
        continue;
      }

      if (std::find(visited.begin(), visited.end(), neighbor) != visited.end()) {
        continue;
      }
      const SkeletonNode* neighborNode = organism.findNode(neighbor);
      const engine::core::kinematics::KinematicNodePose* neighborPose = findRestPose(restPoses, neighbor);
      if (neighborNode == nullptr || !neighborNode->alive || neighborPose == nullptr) {
        continue;
      }

      const float dx = neighborPose->worldX - parentPose->worldX;
      const float dz = neighborPose->worldZ - parentPose->worldZ;
      const float edgeYaw = std::atan2(dx, dz);
      const float bindLocalYaw =
          engine::core::kinematics::normalizeAngle(edgeYaw - parentWorldYaw);

      engine::core::kinematics::KinematicBone bone;
      bone.parentNodeId = current;
      bone.childNodeId = neighbor;
      bone.restLength = link.restLength;
      bone.jointAngle = bindLocalYaw;
      bones.push_back(bone);

      worldYawById[neighbor] =
          engine::core::kinematics::normalizeAngle(parentWorldYaw + bindLocalYaw);
      visited.push_back(neighbor);
      queue.push_back(neighbor);
    }
  }

  return bones;
}

engine::core::kinematics::KinematicSkeleton buildEngineSkeleton(Organism& organism,
                                                          const BarrenWorld& world,
                                                          float cellSize, float heightScale) {
  ensureKinematicRootNodeId(organism);

  if (organismUsesMouthKinematicRoot(organism)) {
    const std::vector<engine::core::kinematics::KinematicNodePose> restPoses =
        computeRestNodePosesAnchoredAtRoot(organism, cellSize, heightScale, world);

    const std::vector<engine::core::kinematics::KinematicBone> bones =
        buildKinematicBonesFromRoot(organism, organism.rootNodeId, kinematicRootWorldYaw(organism),
                                    restPoses);
    engine::core::kinematics::KinematicSkeleton skeleton =
        engine::core::kinematics::KinematicSkeleton::buildFromBones(bones, organism.rootNodeId);
    if (skeletonHasMuscleBundles(organism)) {
      applyCampJointFlexLimits(skeleton);
    }
    return skeleton;
  }

  engine::core::kinematics::KinematicSkeleton skeleton =
      buildAuthoredSkeleton(organism, organism.rootNodeId);
  if (skeletonHasMuscleBundles(organism)) {
    applyCampJointFlexLimits(skeleton);
  }
  return skeleton;
}

engine::core::kinematics::KinematicSkeleton takeKinematicsSkeleton(Organism& organism,
                                                             const BarrenWorld& world,
                                                             float cellSize, float heightScale) {
  if (organism.kinematicsSkeletonScratchValid_) {
    organism.kinematicsSkeletonScratchValid_ = false;
    return std::move(organism.kinematicsSkeletonScratch_);
  }
  return buildEngineSkeleton(organism, world, cellSize, heightScale);
}

void syncCampKinematicsPose(Organism& organism, const engine::core::kinematics::KinematicSkeleton& skeleton,
                            const BarrenWorld& world, float cellSize, float heightScale);

void stepCampBodyDynamics(Organism& organism, const engine::core::kinematics::KinematicSkeleton& skeleton,
                          const BarrenWorld& world, float cellSize, float heightScale) {
  organism.bodyDynamics.ensureJointCount(skeleton.jointCount());

  std::vector<engine::core::kinematics::MuscleCommand> muscles =
      buildMuscleCommands(organism, skeleton);

  const bool hasStroke =
      organism.pendingImpulseNodeId != 0 &&
      (organism.pendingImpulseX != 0.0f || organism.pendingImpulseZ != 0.0f);
  const float strokeImpulseX = organism.pendingImpulseX;
  const float strokeImpulseZ = organism.pendingImpulseZ;
  const std::uint32_t strokeNodeId = organism.pendingImpulseNodeId;

  engine::core::kinematics::ArticulatedStepParams params;
  params.mediumVelX = organism.lastTideVelX;
  params.mediumVelZ = organism.lastTideVelZ;
  params.linearDrag = kBodyLinearDrag;
  params.nodeLinearDrag = kBodyNodeLinearDrag;
  params.nodeDragDepthGain = kBodyNodeDragDepthGain;
  params.yawDamping = kBodyYawDamping;
  params.invMass = kBodyInvMass;
  params.invInertia = kBodyInvInertia;
  params.solveBoneConstraints = true;
  params.boneConstraintIterations = kBoneDistanceConstraintIterations;
  params.boneConstraintStiffness = 1.0f;

  const auto heightAtXZ = makeHeightAtXZ(world, cellSize, heightScale);

  engine::core::kinematics::stepArticulatedBody(
      skeleton, organism.bodyDynamics, std::span(organism.nodes), muscles,
      std::span<const engine::core::kinematics::ExternalImpulse>{}, params, heightAtXZ);

  if (hasStroke) {
    engine::core::kinematics::translateNodesXZ(std::span(organism.nodes), strokeImpulseX * kBodyInvMass,
                                         strokeImpulseZ * kBodyInvMass);

    float axisX = 0.0f;
    float axisZ = 0.0f;
    if (engine::core::kinematics::resolveSpineAxisAtNode(skeleton, std::span(organism.nodes),
                                                    strokeNodeId, axisX, axisZ)) {
      const float axial = strokeImpulseX * axisX + strokeImpulseZ * axisZ;
      const float lateralX = strokeImpulseX - axisX * axial;
      const float lateralZ = strokeImpulseZ - axisZ * axial;
      const SkeletonNode* root = organism.findNode(skeleton.rootNodeId());
      const SkeletonNode* effector = organism.findNode(strokeNodeId);
      if (root != nullptr && effector != nullptr) {
        const float leverX = effector->worldX - root->worldX;
        const float leverZ = effector->worldZ - root->worldZ;
        const float yawDelta = (leverX * lateralZ - leverZ * lateralX) * kBodyInvInertia;
        organism.bodyDynamics.rootWorldYaw =
            engine::core::kinematics::normalizeAngle(organism.bodyDynamics.rootWorldYaw + yawDelta);
      }
    }

    syncCampKinematicsPose(organism, skeleton, world, cellSize, heightScale);
  }

  // Stroke lateral torque is same-tick only; steering sets rootYawRate fresh each neural tick.
  organism.bodyDynamics.rootYawRate = 0.0f;
  refreshAllNodeSurfaceHeights(organism, world, cellSize, heightScale);

  // Diagnostic mirror only — locomotion reads bodyDynamics, not heading.
  organism.heading = organism.bodyDynamics.rootWorldYaw;

  organism.pendingImpulseNodeId = 0;
  organism.pendingImpulseX = 0.0f;
  organism.pendingImpulseZ = 0.0f;
  organism.lastTideVelX = 0.0f;
  organism.lastTideVelZ = 0.0f;
}

void syncCampKinematicsPose(Organism& organism, const engine::core::kinematics::KinematicSkeleton& skeleton,
                            const BarrenWorld& world, float cellSize, float heightScale) {
  engine::core::kinematics::KinematicLocalPose pose =
      engine::core::kinematics::KinematicLocalPose::zeros(skeleton.jointCount());
  organism.bodyDynamics.ensureJointCount(skeleton.jointCount());
  for (std::size_t jointIndex = 0; jointIndex < skeleton.jointCount(); ++jointIndex) {
    pose.yawDelta(jointIndex) = organism.bodyDynamics.jointYawDelta[jointIndex];
  }

  const auto heightAtXZ = makeHeightAtXZ(world, cellSize, heightScale);

  engine::core::kinematics::solveForwardKinematics(skeleton, pose, organism.bodyDynamics.rootWorldYaw,
                                             std::span(organism.nodes), heightAtXZ,
                                             organism.bodyDynamics.fkScratch);
}

void runStaticForwardKinematics(Organism& organism,
                                const engine::core::kinematics::KinematicSkeleton& skeleton,
                                const BarrenWorld& world, float cellSize, float heightScale) {
  engine::core::kinematics::KinematicLocalPose localPose =
      engine::core::kinematics::KinematicLocalPose::zeros(skeleton.jointCount());
  const auto heightAtXZ = makeHeightAtXZ(world, cellSize, heightScale);
  engine::core::kinematics::solveForwardKinematics(skeleton, localPose, kinematicRootWorldYaw(organism),
                                             std::span(organism.nodes), heightAtXZ);
}

void refreshNodeHeightsFromTerrain(Organism& organism,
                                   const engine::core::kinematics::KinematicSkeleton& skeleton,
                                   const BarrenWorld& world, float cellSize, float heightScale) {
  const auto heightAtXZ = makeHeightAtXZ(world, cellSize, heightScale);
  engine::core::kinematics::refreshNodeWorldY(skeleton, std::span(organism.nodes), heightAtXZ);
}

}  // namespace

bool Organism::usesArticulatedLocomotion() const {
  return organismUsesArticulatedLocomotion(*this);
}

void Organism::finalizeKinematicsBoundary(const BarrenWorld& world, float cellSize,
                                          float heightScale, float halfExtent) {
  SkeletonNode* root = findNode(rootNodeId);
  if (root == nullptr) {
    return;
  }

  const float beforeX = root->worldX;
  const float beforeZ = root->worldZ;
  clampWorldPosition(root->worldX, root->worldZ, halfExtent, cellSize * 0.25f);
  const float deltaX = root->worldX - beforeX;
  const float deltaZ = root->worldZ - beforeZ;

  if (usesArticulatedLocomotion()) {
    if (deltaX != 0.0f || deltaZ != 0.0f) {
      for (SkeletonNode& node : nodes) {
        node.worldX += deltaX;
        node.worldZ += deltaZ;
      }
      engine::core::kinematics::KinematicSkeleton skeleton =
          takeKinematicsSkeleton(*this, world, cellSize, heightScale);
      if (skeleton.valid()) {
        refreshNodeHeightsFromTerrain(*this, skeleton, world, cellSize, heightScale);
      }
    }
    return;
  }

  syncKinematicsPose(world, cellSize, heightScale);
}

void Organism::syncKinematicsPose(const BarrenWorld& world, float cellSize, float heightScale) {
  engine::core::kinematics::KinematicSkeleton skeleton =
      takeKinematicsSkeleton(*this, world, cellSize, heightScale);
  if (!skeleton.valid()) {
    return;
  }
  if (usesArticulatedLocomotion()) {
    syncCampKinematicsPose(*this, skeleton, world, cellSize, heightScale);
    return;
  }
  runStaticForwardKinematics(*this, skeleton, world, cellSize, heightScale);
}

void Organism::updateKinematics(const BarrenWorld& world, float cellSize, float heightScale) {
  kinematicsSkeletonScratch_ = buildEngineSkeleton(*this, world, cellSize, heightScale);
  kinematicsSkeletonScratchValid_ = true;
  const engine::core::kinematics::KinematicSkeleton& skeleton = kinematicsSkeletonScratch_;
  if (!skeleton.valid()) {
    kinematicsSkeletonScratchValid_ = false;
    return;
  }

  if (usesArticulatedLocomotion()) {
    stepCampBodyDynamics(*this, skeleton, world, cellSize, heightScale);
    return;
  }

  runStaticForwardKinematics(*this, skeleton, world, cellSize, heightScale);
}

bool Organism::sampleArticulatedRenderPoses(const BarrenWorld& /*world*/, float /*cellSize*/,
                                            float /*heightScale*/,
                                            RenderNodePoseMap& outPoses) const {
  outPoses.clear();
  if (!alive) {
    return false;
  }

  outPoses.reserve(nodes.size());
  for (const SkeletonNode& node : nodes) {
    if (!node.alive) {
      continue;
    }
    if (!std::isfinite(node.worldX) || !std::isfinite(node.worldY) ||
        !std::isfinite(node.worldZ)) {
      continue;
    }
    if (node.worldY < -100.0f || node.worldY > 500.0f) {
      continue;
    }
    outPoses[node.id] = {node.worldX, node.worldY, node.worldZ};
  }
  return !outPoses.empty();
}

}  // namespace evolab
