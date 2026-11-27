#include "sim/Organism.hpp"

#include "engine/core/kinematics/ArticulatedDynamics.hpp"
#include "engine/core/kinematics/ForwardKinematics.hpp"
#include "engine/core/kinematics/KinematicBone.hpp"
#include "engine/core/kinematics/KinematicLocalPose.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"
#include "engine/core/kinematics/Math.hpp"
#include "engine/core/kinematics/NodeMediumDrag.hpp"
#include "engine/core/kinematics/BodyCollision.hpp"
#include "engine/core/kinematics/WorldPoseSync.hpp"
#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampLocomotionBody.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/NeuronMusculature.hpp"
#include "sim/TideAdvection.hpp"
#include "sim/WaterColumn.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace evolab {

namespace {

bool skeletonHasMuscleBundles(const Organism& organism) {
  for (const SkeletonLink& link : organism.skeletonLinks()) {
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

// Every node, dead ones included: a dying cell is carried by the body until it is dispersed.
void refreshAllNodeSurfaceHeights(Organism& organism, const BarrenWorld& world, float cellSize,
                                  float heightScale) {
  for (SkeletonNode& node : organism.nodes) {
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

// The reference root for the rest pose: the first link parent that is no link's child. A dead
// cell qualifies (a dying cell keeps its bones until it is dispersed).
std::uint32_t findAuthoredSkeletonTailRoot(const Organism& organism) {
  const std::vector<SkeletonLink>& links = organism.skeletonLinks();
  std::vector<std::uint32_t> childIds;
  childIds.reserve(links.size());
  for (const SkeletonLink& link : links) {
    childIds.push_back(link.childNodeId);
  }
  for (const SkeletonLink& link : links) {
    if (std::find(childIds.begin(), childIds.end(), link.parentNodeId) != childIds.end()) {
      continue;
    }
    if (organism.findNode(link.parentNodeId) != nullptr) {
      return link.parentNodeId;
    }
  }
  return organism.rootNodeId;
}

// The authored links as directed bones in the order KinematicSkeleton::buildFromBones attaches
// them from fkRootId, every node present (alive or dead) included. Links are walked parent to
// child first, exactly as buildFromBones would; only when that walk is stuck is one link walked
// from its child end (the same bone pointing back: direction + pi), and the forward walk resumes.
// So a tree walked from its tail is unchanged, and a root inside the chain (a camper whose mouth
// died, rooted on a later cell) still reaches the cells upstream of it.
std::vector<engine::core::kinematics::KinematicBone> buildAuthoredBones(const Organism& organism,
                                                                        std::uint32_t fkRootId) {
  const std::vector<SkeletonLink>& links = organism.skeletonLinks();
  std::vector<engine::core::kinematics::KinematicBone> bones;
  bones.reserve(links.size());
  std::vector<std::uint32_t> placed{fkRootId};
  const auto isPlaced = [&](std::uint32_t id) {
    return std::find(placed.begin(), placed.end(), id) != placed.end();
  };
  const auto present = [&](std::uint32_t id) { return organism.findNode(id) != nullptr; };
  const auto push = [&](std::uint32_t parentId, std::uint32_t childId, const SkeletonLink& link,
                        float jointAngle) {
    engine::core::kinematics::KinematicBone bone;
    bone.parentNodeId = parentId;
    bone.childNodeId = childId;
    bone.restLength = link.restLength;
    bone.jointAngle = jointAngle;
    bones.push_back(bone);
    placed.push_back(childId);
  };
  bool progress = true;
  while (progress) {
    progress = false;
    for (const SkeletonLink& link : links) {
      if (isPlaced(link.parentNodeId) && !isPlaced(link.childNodeId) && present(link.childNodeId)) {
        push(link.parentNodeId, link.childNodeId, link, link.jointAngle);
        progress = true;
      }
    }
    if (progress) {
      continue;
    }
    for (const SkeletonLink& link : links) {
      if (isPlaced(link.childNodeId) && !isPlaced(link.parentNodeId) &&
          present(link.parentNodeId)) {
        push(link.childNodeId, link.parentNodeId, link,
             engine::core::kinematics::normalizeAngle(link.jointAngle +
                                                      engine::core::kinematics::kPi));
        progress = true;
        break;
      }
    }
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
  const std::vector<engine::core::kinematics::KinematicBone> authored =
      buildAuthoredBones(organism, fkRootId);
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
  // Every node, dead ones included: a dying cell keeps its bones until it is dispersed.
  std::vector<engine::core::kinematics::KinematicNodePose> poses;
  poses.reserve(organism.nodes.size());
  for (const SkeletonNode& node : organism.nodes) {
    poses.push_back({node.id, 0.0f, 0.0f, 0.0f});
  }
  if (organism.skeletonLinks().empty() || poses.empty()) {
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

    for (const SkeletonLink& link : organism.skeletonLinks()) {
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
      // A dead cell stays in the walk: it and its bones are part of the body until dispersed.
      const SkeletonNode* neighborNode = organism.findNode(neighbor);
      const engine::core::kinematics::KinematicNodePose* neighborPose = findRestPose(restPoses, neighbor);
      if (neighborNode == nullptr || neighborPose == nullptr) {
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

// What the joint state is indexed by: each joint's node, its parent's node and its rest length,
// in joint order. Bind directions are left out: the mouth-rooted skeleton derives them from the
// rest pose at the current root yaw, so their float bits move with the body's turn.
std::uint64_t kinematicSkeletonGraphKey(const engine::core::kinematics::KinematicSkeleton& skeleton) {
  std::uint64_t h = 1469598103934665603ull;
  const auto add = [&h](std::uint64_t v) {
    for (int i = 0; i < 8; ++i) {
      h ^= (v >> (i * 8)) & 0xFFu;
      h *= 1099511628211ull;
    }
  };
  add(skeleton.jointCount());
  add(skeleton.rootNodeId());
  for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
    const engine::core::kinematics::KinematicSkeleton::Joint& joint = skeleton.joint(j);
    const std::uint32_t parentId =
        joint.parentIndex < 0 ? 0u
                              : skeleton.joint(static_cast<std::size_t>(joint.parentIndex)).nodeId;
    std::uint32_t lengthBits = 0;
    std::memcpy(&lengthBits, &joint.restLength, sizeof(lengthBits));
    add((static_cast<std::uint64_t>(joint.nodeId) << 32) | parentId);
    add(lengthBits);
  }
  return h;
}

// Bones with a free tip (no cell at the open end) as sticks fixed at their live cell, at the
// tip's pose now (AxonBones.hpp). Rigid with the cell within the step.
std::vector<engine::core::kinematics::BodyStick> freeTipSticks(Organism& organism) {
  std::vector<engine::core::kinematics::BodyStick> sticks;
  for (const NeuralAxon& axon : organism.neuralAxons) {
    float x = 0.0f;
    float z = 0.0f;
    if (!freeBoneTipPose(organism, axon, x, z)) {
      continue;
    }
    const std::uint32_t liveId =
        axon.uncappedNodeId == axon.srcNodeId ? axon.dstNodeId : axon.srcNodeId;
    const SkeletonNode* live = organism.findNode(liveId);
    engine::core::kinematics::BodyStick stick;
    stick.nodeId = liveId;
    stick.offsetX = x - live->worldX;
    stick.offsetZ = z - live->worldZ;
    stick.keyA = liveId;
    stick.keyB = 0;  // no cell at the tip
    sticks.push_back(stick);
  }
  return sticks;
}

constexpr std::uint8_t kBoneLayer = static_cast<std::uint8_t>(ColliderClass::Bone);

// Every bone is held (D79, 2026-11-27): the pair edges that close a loop over the tree, each at
// its mean rest length, for the body's bone solve and its colliders (AxonBones.hpp).
std::vector<engine::core::kinematics::LoopBone> heldLoopBones(const Organism& organism) {
  std::vector<engine::core::kinematics::LoopBone> loops;
  for (const SkeletonLink& link : organism.bonePairs()) {
    if (link.inTree) {
      continue;
    }
    loops.push_back({link.parentNodeId, link.childNodeId, link.restLength});
  }
  return loops;
}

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
  // Excluded volume: every cell a circle of half the world cell size (one diameter apart),
  // continuous over the tick's motion, by the sim's response rules (sim/CollisionRules.hpp).
  params.cellColliderRadius = cellColliderRadius(cellSize);
  params.continuousCollision = true;
  params.collisionPairFilter = &organismCollisionFilter();
  // Every bone a capsule (AxonBones.hpp): the tree's edges, and the free-tipped bones as sticks.
  const std::vector<engine::core::kinematics::BodyStick> sticks = freeTipSticks(organism);
  params.boneColliderRadius = kBoneColliderRadius;
  params.boneColliderLayer = kBoneLayer;
  params.boneSticks = sticks;
  const std::vector<engine::core::kinematics::LoopBone> loops = heldLoopBones(organism);
  params.loopBones = loops;

  const auto heightAtXZ = makeHeightAtXZ(world, cellSize, heightScale);

  engine::core::kinematics::stepArticulatedBody(
      skeleton, organism.bodyDynamics, std::span(organism.nodes), muscles,
      std::span<const engine::core::kinematics::ExternalImpulse>{}, params, heightAtXZ);

  if (hasStroke) {
    engine::core::kinematics::translateNodesXZ(std::span(organism.nodes), strokeImpulseX * kBodyInvMass,
                                         strokeImpulseZ * kBodyInvMass);

    // The stroke's turn: the torque of the impulse about the root (lever x impulse). Until
    // 2026-11-27 only the impulse's part lateral to the effector's tree edge counted; on the
    // torpedo that edge lay along the lever, so the two are the same, but on the kite the
    // actuator's tree edge is a side, 45 degrees off the mouth-actuator line the stroke is aimed
    // along, and a straight stroke turned the body every tick.
    const SkeletonNode* root = organism.findNode(skeleton.rootNodeId());
    const SkeletonNode* effector = organism.findNode(strokeNodeId);
    if (root != nullptr && effector != nullptr) {
      const float leverX = effector->worldX - root->worldX;
      const float leverZ = effector->worldZ - root->worldZ;
      const float yawDelta = (leverX * strokeImpulseZ - leverZ * strokeImpulseX) * kBodyInvInertia;
      organism.bodyDynamics.rootWorldYaw =
          engine::core::kinematics::normalizeAngle(organism.bodyDynamics.rootWorldYaw + yawDelta);
    }

    syncCampKinematicsPose(organism, skeleton, world, cellSize, heightScale);
    // The stroke's re-pose is FK from the joint state, which can bring back an overlap the body
    // step had resolved: solve the body's bones and excluded volume again (same pin, same
    // continuous test from where the cells started the tick) and keep the result as joint state.
    {
      const engine::core::kinematics::NodeSpanIndex<SkeletonNode> nodeIndex(
          std::span(organism.nodes));
      engine::core::kinematics::BoneDistanceConstraintParams boneParams;
      boneParams.iterationCount = params.boneConstraintIterations;
      engine::core::kinematics::BodyCollisionParams collisionParams;
      collisionParams.cellRadius = params.cellColliderRadius;
      collisionParams.pairFilter = params.collisionPairFilter;
      collisionParams.boneRadius = params.boneColliderRadius;
      collisionParams.boneLayer = params.boneColliderLayer;
      collisionParams.sticks = params.boneSticks;
      collisionParams.loopBones = params.loopBones;
      boneParams.loops = params.loopBones;
      collisionParams.bodyFrame = true;  // the stroke's turn is rigid; sweep the shape only
      collisionParams.frameYaw = organism.bodyDynamics.rootWorldYaw;
      if (params.pinKinematicRootDuringBones) {
        boneParams.pinnedNodeId = skeleton.rootNodeId();
        boneParams.hasPinnedNode = true;
        collisionParams.pinnedNodeId = skeleton.rootNodeId();
        collisionParams.hasPinnedNode = true;
      }
      engine::core::kinematics::BodyCollisionScratch& collision =
          organism.bodyDynamics.collisionScratch;  // start pose from this tick's body step
      engine::core::kinematics::prepareBodyCollision(skeleton, std::span(organism.nodes),
                                                     nodeIndex, collisionParams, collision);
      if (engine::core::kinematics::projectPreparedBodyCollision(std::span(organism.nodes),
                                                                 collision) > 0) {
        engine::core::kinematics::solveBonesWithPreparedCollision(
            skeleton, std::span(organism.nodes), nodeIndex, boneParams, collision, true);
        engine::core::kinematics::syncJointYawDeltasFromWorld(skeleton, std::span(organism.nodes),
                                                              organism.bodyDynamics);
      }
    }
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
  // A body without dynamics still has excluded volume: its bind pose may put two cells on one
  // spot (a graft or a duplicated cell bound at its source's angle). Same solve as the dynamic
  // body step, root held.
  if (skeleton.jointCount() >= 2) {
    const engine::core::kinematics::NodeSpanIndex<SkeletonNode> nodeIndex(std::span(organism.nodes));
    engine::core::kinematics::BoneDistanceConstraintParams boneParams;
    boneParams.iterationCount = kBoneDistanceConstraintIterations;
    boneParams.pinnedNodeId = skeleton.rootNodeId();
    boneParams.hasPinnedNode = true;
    // Posed, not moved by dynamics: the pose alone is tested (no continuous sweep).
    engine::core::kinematics::BodyCollisionParams collisionParams;
    collisionParams.cellRadius = cellColliderRadius(cellSize);
    collisionParams.detection = engine::core::collision::Detection::Discrete;
    collisionParams.pairFilter = &organismCollisionFilter();
    const std::vector<engine::core::kinematics::BodyStick> sticks = freeTipSticks(organism);
    collisionParams.boneRadius = kBoneColliderRadius;
    collisionParams.boneLayer = kBoneLayer;
    collisionParams.sticks = sticks;
    const std::vector<engine::core::kinematics::LoopBone> loops = heldLoopBones(organism);
    collisionParams.loopBones = loops;
    boneParams.loops = loops;
    collisionParams.pinnedNodeId = skeleton.rootNodeId();
    collisionParams.hasPinnedNode = true;
    engine::core::kinematics::BodyCollisionScratch collision;
    engine::core::kinematics::solveBonesWithCollision(skeleton, std::span(organism.nodes),
                                                      nodeIndex, boneParams, collisionParams,
                                                      collision, true);
    engine::core::kinematics::refreshNodeWorldY(skeleton, std::span(organism.nodes), nodeIndex,
                                                heightAtXZ);
  }
}

void refreshNodeHeightsFromTerrain(Organism& organism,
                                   const engine::core::kinematics::KinematicSkeleton& skeleton,
                                   const BarrenWorld& world, float cellSize, float heightScale) {
  const auto heightAtXZ = makeHeightAtXZ(world, cellSize, heightScale);
  engine::core::kinematics::refreshNodeWorldY(skeleton, std::span(organism.nodes), heightAtXZ);
}

// Joint state that reproduces the body's current world pose on `skeleton`, moving no cell: the
// root yaw is the one that fits the root's own bones (circular mean of each one's measured
// direction less its bind turn; with one root bone, that bone's delta is 0), and every joint's
// delta is measured from the world as the body step does (syncJointYawDeltasFromWorld, within
// the joint limits). Joint velocities start at rest. Used where the skeleton's root changes under
// a living body (its root cell died) and where a released bud becomes a body of its own.
void adoptWorldPoseAsJointState(Organism& organism,
                                const engine::core::kinematics::KinematicSkeleton& skeleton) {
  namespace kin = engine::core::kinematics;
  if (!skeleton.valid()) {
    return;
  }
  const SkeletonNode* root = organism.findNode(skeleton.rootNodeId());
  if (root != nullptr) {
    float sumSin = 0.0f;
    float sumCos = 0.0f;
    for (std::size_t jointIndex = 0; jointIndex < skeleton.jointCount(); ++jointIndex) {
      const kin::KinematicSkeleton::Joint& joint = skeleton.joint(jointIndex);
      if (joint.parentIndex < 0 ||
          skeleton.joint(static_cast<std::size_t>(joint.parentIndex)).nodeId != root->id) {
        continue;
      }
      const SkeletonNode* child = organism.findNode(joint.nodeId);
      if (child == nullptr) {
        continue;
      }
      const float dx = child->worldX - root->worldX;
      const float dz = child->worldZ - root->worldZ;
      if (dx * dx + dz * dz <= 1.0e-10f) {
        continue;
      }
      const float yaw = std::atan2(dx, dz) - joint.bindLocalYaw;
      sumSin += std::sin(yaw);
      sumCos += std::cos(yaw);
    }
    if (sumSin * sumSin + sumCos * sumCos > 1.0e-12f) {
      organism.bodyDynamics.rootWorldYaw = kin::normalizeAngle(std::atan2(sumSin, sumCos));
    }
  }
  const std::size_t jointCount = skeleton.jointCount();
  organism.bodyDynamics.jointYawDelta.assign(jointCount, 0.0f);
  organism.bodyDynamics.jointYawVel.assign(jointCount, 0.0f);
  organism.bodyDynamics.fkScratch.ensureJointCount(jointCount);
  kin::syncJointYawDeltasFromWorld(skeleton, std::span(organism.nodes), organism.bodyDynamics);
  organism.heading = organism.bodyDynamics.rootWorldYaw;  // diagnostic mirror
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

  // Where the clamp would put the root; the whole body then moves by that once, the root with it
  // (before 2026-11-26 the root was clamped in place and then shifted again with every node).
  float clampedX = root->worldX;
  float clampedZ = root->worldZ;
  clampWorldPosition(clampedX, clampedZ, halfExtent, cellSize * 0.25f);
  const float deltaX = clampedX - root->worldX;
  const float deltaZ = clampedZ - root->worldZ;

  if (usesArticulatedLocomotion()) {
    if (deltaX != 0.0f || deltaZ != 0.0f) {
      for (SkeletonNode& node : nodes) {
        node.worldX += deltaX;
        node.worldZ += deltaZ;
      }
      updateFreeBoneTips(*this);
      engine::core::kinematics::KinematicSkeleton skeleton =
          takeKinematicsSkeleton(*this, world, cellSize, heightScale);
      if (skeleton.valid()) {
        refreshNodeHeightsFromTerrain(*this, skeleton, world, cellSize, heightScale);
      }
    }
    return;
  }

  root->worldX = clampedX;
  root->worldZ = clampedZ;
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
  } else {
    runStaticForwardKinematics(*this, skeleton, world, cellSize, heightScale);
  }
  updateFreeBoneTips(*this);
}

void Organism::updateKinematics(const BarrenWorld& world, float cellSize, float heightScale) {
  kinematicsSkeletonScratch_ = buildEngineSkeleton(*this, world, cellSize, heightScale);
  kinematicsSkeletonScratchValid_ = true;
  const engine::core::kinematics::KinematicSkeleton& skeleton = kinematicsSkeletonScratch_;
  if (!skeleton.valid()) {
    kinematicsSkeletonScratchValid_ = false;
    return;
  }

  // The joint state is written against one root. When the root moves to another cell (the old
  // root died; ensureKinematicRootNodeId picked the next by its rule), the old state would pose
  // the new tree wrongly and the body would jump: take the new state from where the cells are.
  // The same when the skeleton lost nodes (dead-cell deletion, D55): the joint state is indexed
  // by the old tree's joints.
  // And when the bone graph changed under it in any other way (node set, tree edges, edge rest
  // lengths): a same-size tree indexed by different joints would otherwise be posed with the old
  // joints' angles.
  const bool rootChanged =
      kinematicStateRootId_ != 0 && kinematicStateRootId_ != skeleton.rootNodeId();
  const std::uint64_t graphKey = kinematicSkeletonGraphKey(skeleton);
  const bool graphChanged =
      kinematicStateGraphKeyValid_ && kinematicStateGraphKey_ != graphKey;
  const bool stale = kinematicStateStale_ || graphChanged;
  kinematicStateRootId_ = skeleton.rootNodeId();
  kinematicStateStale_ = false;
  kinematicStateGraphKey_ = graphKey;
  kinematicStateGraphKeyValid_ = true;

  if (usesArticulatedLocomotion()) {
    if (rootChanged || stale) {
      adoptWorldPoseAsJointState(*this, skeleton);
    }
    stepCampBodyDynamics(*this, skeleton, world, cellSize, heightScale);
  } else {
    runStaticForwardKinematics(*this, skeleton, world, cellSize, heightScale);
  }
  updateFreeBoneTips(*this);
}

void Organism::adoptKinematicStateFromWorldPose(const BarrenWorld& world, float cellSize,
                                                float heightScale) {
  kinematicsSkeletonScratchValid_ = false;
  bodyDynamics.rootVelX = 0.0f;
  bodyDynamics.rootVelZ = 0.0f;
  bodyDynamics.rootYawRate = 0.0f;
  kinematicsBirthApplied_ = true;
  const engine::core::kinematics::KinematicSkeleton skeleton =
      buildEngineSkeleton(*this, world, cellSize, heightScale);
  kinematicStateRootId_ = skeleton.valid() ? skeleton.rootNodeId() : 0;
  kinematicStateStale_ = false;
  kinematicStateGraphKey_ = kinematicSkeletonGraphKey(skeleton);
  kinematicStateGraphKeyValid_ = skeleton.valid();
  adoptWorldPoseAsJointState(*this, skeleton);
  updateFreeBoneTips(*this);
}

void capturePopulationStartPose(const std::vector<Organism>& population,
                                PopulationStericScratch& scratch) {
  scratch.bodyStarts.clear();
  scratch.startNodeId.clear();
  scratch.startX.clear();
  scratch.startZ.clear();
  scratch.startTipAxonId.clear();
  scratch.startTipX.clear();
  scratch.startTipZ.clear();
  for (const Organism& organism : population) {
    PopulationStericScratch::BodyStart start;
    start.organismId = organism.id;
    start.offset = static_cast<std::uint32_t>(scratch.startNodeId.size());
    start.count = static_cast<std::uint32_t>(organism.nodes.size());
    for (const SkeletonNode& node : organism.nodes) {
      scratch.startNodeId.push_back(node.id);
      scratch.startX.push_back(node.worldX);
      scratch.startZ.push_back(node.worldZ);
    }
    start.tipOffset = static_cast<std::uint32_t>(scratch.startTipAxonId.size());
    for (const NeuralAxon& axon : organism.neuralAxons) {
      float x = 0.0f;
      float z = 0.0f;
      if (freeBoneTipPose(organism, axon, x, z)) {
        scratch.startTipAxonId.push_back(axon.id);
        scratch.startTipX.push_back(x);
        scratch.startTipZ.push_back(z);
      }
    }
    start.tipCount = static_cast<std::uint32_t>(scratch.startTipAxonId.size()) - start.tipOffset;
    scratch.bodyStarts.push_back(start);
  }
  scratch.hasStart = true;
}

namespace {

namespace col = engine::core::collision;

// The colliders of every live body: a circle per cell, a capsule per pair edge (the tree's and
// the loop-closing ones: every bone is held, D79) and per free tip (AxonBones.hpp), each from its
// points' start to their end.
void buildPopulationColliders(std::vector<Organism>& population, float cellSize,
                              PopulationStericScratch& scratch) {
  using Point = PopulationStericScratch::Point;
  scratch.points.clear();
  scratch.colliders.clear();
  scratch.colliderPointA.clear();
  scratch.colliderPointB.clear();
  scratch.bodyPointBegin.assign(population.size(), 0u);
  scratch.bodyPointEnd.assign(population.size(), 0u);
  scratch.bodyCells.assign(population.size(), 0.0f);
  const float radius = cellColliderRadius(cellSize);
  // The start pose is matched to the organism by index and id; a node (or tip) not found there
  // (built this tick) is taken as not having moved.
  const bool haveStart = scratch.hasStart && scratch.bodyStarts.size() == population.size();
  for (std::size_t bodyIndex = 0; bodyIndex < population.size(); ++bodyIndex) {
    Organism& organism = population[bodyIndex];
    if (!organism.alive) {
      continue;
    }
    const PopulationStericScratch::BodyStart* start =
        haveStart && scratch.bodyStarts[bodyIndex].organismId == organism.id
            ? &scratch.bodyStarts[bodyIndex]
            : nullptr;
    const auto body = static_cast<std::uint32_t>(bodyIndex);
    const auto begin = static_cast<std::uint32_t>(scratch.points.size());
    scratch.bodyPointBegin[bodyIndex] = begin;
    // Every node of the body, dead ones included: a dying cell keeps its volume and is shoved
    // with its body until it is dispersed.
    for (std::size_t n = 0; n < organism.nodes.size(); ++n) {
      SkeletonNode& node = organism.nodes[n];
      Point point;
      point.endX = node.worldX;
      point.endZ = node.worldZ;
      point.startX = point.endX;
      point.startZ = point.endZ;
      if (start != nullptr && n < start->count &&
          scratch.startNodeId[start->offset + n] == node.id) {
        point.startX = scratch.startX[start->offset + n];
        point.startZ = scratch.startZ[start->offset + n];
      }
      point.worldX = point.endX;
      point.worldZ = point.endZ;
      point.body = body;
      point.node = &node;
      const auto index = static_cast<std::uint32_t>(scratch.points.size());
      scratch.points.push_back(point);
      scratch.colliderPointA.push_back(index);
      scratch.colliderPointB.push_back(index);
      scratch.colliders.push_back(col::Collider::circle(
          {point.startX, point.startZ}, {point.endX, point.endZ}, radius, body, node.id,
          static_cast<std::uint8_t>(ColliderClass::Cell)));
    }
    scratch.bodyCells[bodyIndex] = static_cast<float>(organism.nodes.size());
    const auto pointOf = [&](std::uint32_t nodeId) -> std::uint32_t {
      for (std::uint32_t i = begin; i < begin + organism.nodes.size(); ++i) {
        if (scratch.points[i].node->id == nodeId) {
          return i;
        }
      }
      return static_cast<std::uint32_t>(-1);
    };
    const auto addCapsule = [&](std::uint32_t pa, std::uint32_t pb, std::uint32_t keyA,
                                std::uint32_t keyB) {
      const Point& a = scratch.points[pa];
      const Point& b = scratch.points[pb];
      scratch.colliderPointA.push_back(pa);
      scratch.colliderPointB.push_back(pb);
      scratch.colliders.push_back(col::Collider::capsule(
          {a.startX, a.startZ}, {b.startX, b.startZ}, {a.endX, a.endZ}, {b.endX, b.endZ},
          kBoneColliderRadius, body, keyA, keyB, static_cast<std::uint8_t>(ColliderClass::Bone)));
    };
    for (const SkeletonLink& link : organism.bonePairs()) {
      const std::uint32_t pa = pointOf(link.parentNodeId);
      const std::uint32_t pb = pointOf(link.childNodeId);
      if (pa != static_cast<std::uint32_t>(-1) && pb != static_cast<std::uint32_t>(-1)) {
        addCapsule(pa, pb, link.parentNodeId, link.childNodeId);
      }
    }
    for (NeuralAxon& axon : organism.neuralAxons) {
      float x = 0.0f;
      float z = 0.0f;
      if (!freeBoneTipPose(organism, axon, x, z)) {
        continue;
      }
      const std::uint32_t liveId =
          axon.uncappedNodeId == axon.srcNodeId ? axon.dstNodeId : axon.srcNodeId;
      const std::uint32_t pa = pointOf(liveId);
      if (pa == static_cast<std::uint32_t>(-1)) {
        continue;
      }
      Point tip;
      tip.endX = x;
      tip.endZ = z;
      tip.startX = x;
      tip.startZ = z;
      if (start != nullptr) {
        for (std::uint32_t k = 0; k < start->tipCount; ++k) {
          if (scratch.startTipAxonId[start->tipOffset + k] == axon.id) {
            tip.startX = scratch.startTipX[start->tipOffset + k];
            tip.startZ = scratch.startTipZ[start->tipOffset + k];
            break;
          }
        }
      }
      tip.worldX = x;
      tip.worldZ = z;
      tip.body = body;
      tip.tip = &axon;
      const auto index = static_cast<std::uint32_t>(scratch.points.size());
      scratch.points.push_back(tip);
      addCapsule(pa, index, liveId, 0u);
    }
    scratch.bodyPointEnd[bodyIndex] = static_cast<std::uint32_t>(scratch.points.size());
  }
}

// Collider i at the points' current positions.
col::Collider colliderAtPose(const PopulationStericScratch& scratch, std::size_t i) {
  const col::Collider& path = scratch.colliders[i];
  const auto& a = scratch.points[scratch.colliderPointA[i]];
  const col::Vec2 pa{a.worldX, a.worldZ};
  if (path.kind == col::ShapeKind::Circle) {
    return col::Collider::circle(pa, pa, path.radius, path.body, path.keyA, path.layer);
  }
  const auto& b = scratch.points[scratch.colliderPointB[i]];
  const col::Vec2 pb{b.worldX, b.worldZ};
  return col::Collider::capsule(pa, pb, pa, pb, path.radius, path.body, path.keyA, path.keyB,
                                path.layer);
}

// One Gauss-Seidel sweep of the rigid response over the contacts, along each pair's current
// separation: a contact moves the two bodies as wholes (every point of each body by the same
// translation), shared by inverse cell count. Two cells are solved exactly as before bones
// (coincident centres part along +X).
int projectPopulationContactsRigid(PopulationStericScratch& scratch) {
  int corrected = 0;
  for (const col::Contact& contact : scratch.contacts.contacts) {
    const col::Collider a = colliderAtPose(scratch, contact.a);
    const col::Collider b = colliderAtPose(scratch, contact.b);
    const float minDistance = a.radius + b.radius;
    col::Vec2 normal{1.0f, 0.0f};
    float correction = 0.0f;
    if (a.kind == col::ShapeKind::Circle && b.kind == col::ShapeKind::Circle) {
      const float dx = b.p0.x - a.p0.x;
      const float dz = b.p0.z - a.p0.z;
      const float distSq = dx * dx + dz * dz;
      if (distSq >= minDistance * minDistance) {
        continue;
      }
      const float dist = std::sqrt(distSq);
      normal = dist <= 1.0e-6f ? col::Vec2{1.0f, 0.0f} : col::Vec2{dx / dist, dz / dist};
      correction = minDistance - dist;
    } else {
      const col::CoreSeparation sep = col::coreSeparation(a.kind, a.p0, a.p1, b.kind, b.p0, b.p1);
      if (sep.distance >= minDistance) {
        continue;
      }
      normal = sep.normal;
      correction = minDistance - sep.distance;
    }
    const float invA = 1.0f / std::max(1.0f, scratch.bodyCells[a.body]);
    const float invB = 1.0f / std::max(1.0f, scratch.bodyCells[b.body]);
    const float shareA = correction * invA / (invA + invB);
    const float shareB = correction * invB / (invA + invB);
    for (std::uint32_t i = scratch.bodyPointBegin[a.body]; i < scratch.bodyPointEnd[a.body]; ++i) {
      scratch.points[i].worldX -= normal.x * shareA;
      scratch.points[i].worldZ -= normal.z * shareA;
    }
    for (std::uint32_t i = scratch.bodyPointBegin[b.body]; i < scratch.bodyPointEnd[b.body]; ++i) {
      scratch.points[i].worldX += normal.x * shareB;
      scratch.points[i].worldZ += normal.z * shareB;
    }
    ++corrected;
    scratch.touched[a.body] = true;
    scratch.touched[b.body] = true;
  }
  return corrected;
}

}  // namespace

PopulationStericReport resolvePopulationStericExclusion(std::vector<Organism>& population,
                                                        const BarrenWorld& world, float cellSize,
                                                        float heightScale,
                                                        PopulationStericScratch& scratch) {
  PopulationStericReport report;
  buildPopulationColliders(population, cellSize, scratch);
  // The start pose is this tick's only.
  scratch.hasStart = false;

  // 1. Continuous detection over the tick's motion: which shapes of different bodies meet.
  col::CollectParams swept;
  swept.detection = col::Detection::Continuous;
  swept.cellSize = cellSize;  // one diameter
  report.contactPairs =
      col::collectContacts(std::span<const col::Collider>(scratch.colliders),
                           CrossOrganismCollisionFilter{}, swept, scratch.contacts);
  if (report.contactPairs == 0) {
    return report;
  }

  // 2. Adaptive sub-steps. A pair that met during the tick (toi > 0) and ends more than half its
  // two radii deep along the normal it met on (its end pose is past halfway) would be excluded
  // from the wrong side, or not at all, by the end pose alone. The bodies of such pairs are
  // moved along their paths in sub-steps short enough that no shape can pass another within
  // one: each point moves at most kSubstepTravelRadii of the smallest mean radius
  // (rA + rB) / 2 of such a pair per sub-step, so two shapes close by at most that mean radius,
  // less than the sum (half a cell radius when only cells cross, as before bones). Otherwise there is one
  // sub-step, the end pose alone: the position-only exclusion as it was.
  scratch.meets.assign(population.size(), false);
  float thinnest = cellColliderRadius(cellSize);
  for (const col::Contact& contact : scratch.contacts.contacts) {
    if (contact.toi <= 0.0f) {
      continue;
    }
    ++report.sweptContacts;
    const col::Collider& a = scratch.colliders[contact.a];
    const col::Collider& b = scratch.colliders[contact.b];
    if (contact.depth > 0.5f * (a.radius + b.radius)) {
      ++report.crossings;
      scratch.meets[a.body] = true;
      scratch.meets[b.body] = true;
      thinnest = std::min(thinnest, 0.5f * (a.radius + b.radius));
    }
  }
  float longestMove = 0.0f;
  for (const PopulationStericScratch::Point& point : scratch.points) {
    if (scratch.meets[point.body]) {
      longestMove = std::max(
          longestMove, col::length(col::Vec2{point.endX - point.startX, point.endZ - point.startZ}));
    }
  }
  const int substeps = std::clamp(
      static_cast<int>(std::ceil(longestMove / (kSubstepTravelRadii * thinnest))), 1,
      kMaxCrossBodySubsteps);
  report.substeps = substeps;

  // 3. At each sub-step every point is put at that fraction of its path plus its body's shove so
  // far, and the contacts there (position only, along each pair's current separation) move the
  // two bodies as wholes, shared by cell count: a contact never compresses a bone or shoves a
  // cell into its own neighbour; the bodies bend through their own dynamics. Gauss-Seidel
  // sweeps in the body step's iteration budget; once the listed contacts are resolved the list
  // is collected again (a shove can make new ones). A body that would have passed through
  // another is stopped against it, on the side it came from. With one sub-step this is the
  // position-only pass.
  const std::size_t count = scratch.colliders.size();
  scratch.atPose.resize(count);
  scratch.touched.assign(population.size(), false);
  scratch.shoveX.assign(population.size(), 0.0f);
  scratch.shoveZ.assign(population.size(), 0.0f);
  col::CollectParams atPose;
  atPose.detection = col::Detection::Discrete;
  atPose.cellSize = cellSize;
  for (int step = 1; step <= substeps; ++step) {
    const float f = static_cast<float>(step) / static_cast<float>(substeps);
    for (PopulationStericScratch::Point& point : scratch.points) {
      const float alongX = step == substeps ? point.endX : point.startX + (point.endX - point.startX) * f;
      const float alongZ = step == substeps ? point.endZ : point.startZ + (point.endZ - point.startZ) * f;
      point.worldX = alongX + scratch.shoveX[point.body];
      point.worldZ = alongZ + scratch.shoveZ[point.body];
    }
    auto collectAtPose = [&]() {
      for (std::size_t i = 0; i < count; ++i) {
        scratch.atPose[i] = colliderAtPose(scratch, i);
      }
      return col::collectContacts(std::span<const col::Collider>(scratch.atPose),
                                  CrossOrganismCollisionFilter{}, atPose, scratch.contacts);
    };
    if (collectAtPose() > 0) {
      for (int iteration = 0; iteration < kBoneDistanceConstraintIterations; ++iteration) {
        if (projectPopulationContactsRigid(scratch) == 0 && collectAtPose() == 0) {
          break;
        }
      }
    }
    if (step < substeps) {
      // A shove is rigid: every point of the body has the same offset from its path.
      for (const PopulationStericScratch::Point& point : scratch.points) {
        const float alongX = point.startX + (point.endX - point.startX) * f;
        const float alongZ = point.startZ + (point.endZ - point.startZ) * f;
        scratch.shoveX[point.body] = point.worldX - alongX;
        scratch.shoveZ[point.body] = point.worldZ - alongZ;
      }
    }
  }

  // Write back.
  for (PopulationStericScratch::Point& point : scratch.points) {
    if (!scratch.touched[point.body]) {
      continue;
    }
    if (point.node != nullptr) {
      point.node->worldX = point.worldX;
      point.node->worldZ = point.worldZ;
    } else if (point.tip != nullptr) {
      point.tip->uncappedWorldX = point.worldX;
      point.tip->uncappedWorldZ = point.worldZ;
    }
  }
  for (std::size_t b = 0; b < population.size(); ++b) {
    if (!scratch.touched[b]) {
      continue;
    }
    // A rigid shove: the root's position is body state and the joint state is unchanged; only
    // the cells' surface heights follow the new place.
    refreshAllNodeSurfaceHeights(population[b], world, cellSize, heightScale);
    ++report.bodiesMoved;
  }
  return report;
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
