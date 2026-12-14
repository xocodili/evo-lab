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
#include "sim/Contraction.hpp"
#include "sim/ShoreBoundary.hpp"
#include "sim/TideAdvection.hpp"
#include "sim/WaterColumn.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace evolab {

namespace {

// cellSize and heightScale by value: they are this function's own parameters, gone once it
// returns (captured by reference until 2026-11-28, the lambda read a dead stack slot, and a
// cell's height came out as garbage that differed from run to run: law 1).
auto makeHeightAtXZ(const BarrenWorld& world, float cellSize, float heightScale) {
  return [&world, cellSize, heightScale](float x, float z) {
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

// A tree edge's length in FK this tick (D216): its target (rest length less its bundle's
// contraction, D77), floored at its two cells' contact (twice the cell collider radius; within
// one body every cell pair responds, bonded neighbours included). Every bone sweep, the tree
// restore and the shore solve already hold the edge there (D109), so the pose FK builds is the
// pose the solve leaves. Without the floor FK built a contracted edge inside contact, the first
// sweep pushed it back out, and the in-tick stroke (carried by FK, towed by the sweep) turned
// whatever hung off the edge's far end one way every tick.
float fkBoneLength(const Organism& organism, std::uint32_t a, std::uint32_t b, float restLength,
                   float cellSize) {
  return std::max(bondTargetLength(organism, a, b, restLength), 2.0f * cellColliderRadius(cellSize));
}

// The authored links as directed bones in the order KinematicSkeleton::buildFromBones attaches
// them from fkRootId, every node present (alive or dead) included. Links are walked parent to
// child first, exactly as buildFromBones would; only when that walk is stuck is one link walked
// from its child end (the same bone pointing back: direction + pi), and the forward walk resumes.
// So a tree walked from its tail is unchanged, and a root inside the chain (a camper whose mouth
// died, rooted on a later cell) still reaches the cells upstream of it.
std::vector<engine::core::kinematics::KinematicBone> buildAuthoredBones(const Organism& organism,
                                                                        std::uint32_t fkRootId,
                                                                        float cellSize) {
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
    // The bone's length this tick: its rest length less its bundle's contraction (D77), never
    // shorter than its two cells touching (D109's floor in FK, D216): the length the solve holds
    // it to, so FK and the solve agree and no phantom stroke tows a part hanging off the body.
    bone.restLength = fkBoneLength(organism, parentId, childId, link.restLength, cellSize);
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
                                                                  std::uint32_t fkRootId,
                                                                  float cellSize) {
  const std::vector<engine::core::kinematics::KinematicBone> authored =
      buildAuthoredBones(organism, fkRootId, cellSize);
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
      buildAuthoredSkeleton(organism, tailRoot, cellSize);
  if (!refSkeleton.valid()) {
    return poses;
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
    const std::vector<engine::core::kinematics::KinematicNodePose>& restPoses, float cellSize) {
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
      // The bone's length this tick: its rest length less its bundle's contraction (D77), never
      // shorter than its two cells touching (D216, as buildAuthoredBones).
      bone.restLength = fkBoneLength(organism, current, neighbor, link.restLength, cellSize);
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
                                    restPoses, cellSize);
    // Joints are free (the default constraint): the joint-bending muscle and its flex limits
    // retired with D60/D77. The shape is held by the bones alone, every bone held (D79).
    return engine::core::kinematics::KinematicSkeleton::buildFromBones(bones, organism.rootNodeId);
  }

  return buildAuthoredSkeleton(organism, organism.rootNodeId, cellSize);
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

// The rest length of the tree edge joining two cells (either way round); 0 if none.
float treeEdgeRestLength(const Organism& organism, std::uint32_t a, std::uint32_t b) {
  for (const SkeletonLink& link : organism.skeletonLinks()) {
    if ((link.parentNodeId == a && link.childNodeId == b) ||
        (link.parentNodeId == b && link.childNodeId == a)) {
      return link.restLength;
    }
  }
  return 0.0f;
}

// What the joint state is indexed by: each joint's node, its parent's node and its edge's rest
// length, in joint order. Bind directions are left out: the mouth-rooted skeleton derives them
// from the rest pose at the current root yaw, so their float bits move with the body's turn. The
// joint's length this tick (rest less contraction, D77) is left out too: a contracting bone is
// the same graph, and its joint state stays valid.
std::uint64_t kinematicSkeletonGraphKey(const Organism& organism,
                                        const engine::core::kinematics::KinematicSkeleton& skeleton) {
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
    const float restLength =
        joint.parentIndex < 0 ? 0.0f : treeEdgeRestLength(organism, parentId, joint.nodeId);
    std::memcpy(&lengthBits, &restLength, sizeof(lengthBits));
    add((static_cast<std::uint64_t>(joint.nodeId) << 32) | parentId);
    add(lengthBits);
  }
  return h;
}

// Bones with a free tip (no cell at the open end) as sticks fixed at their live cell, at the
// tip's pose now (AxonBones.hpp). Rigid with the cell within the step.
std::vector<engine::core::kinematics::BodyStick> freeTipSticks(Organism& organism) {
  std::vector<engine::core::kinematics::BodyStick> sticks;
  // In axon-id order, not list order: the colliders' order is the solve's (D105).
  std::vector<const NeuralAxon*> byId;
  byId.reserve(organism.neuralAxons.size());
  for (const NeuralAxon& axon : organism.neuralAxons) {
    byId.push_back(&axon);
  }
  std::sort(byId.begin(), byId.end(),
            [](const NeuralAxon* a, const NeuralAxon* b) { return a->id < b->id; });
  for (const NeuralAxon* tipAxon : byId) {
    const NeuralAxon& axon = *tipAxon;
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
// its length this tick (its mean rest length less its bundle's contraction, D77), for the body's
// bone solve and its colliders (AxonBones.hpp).
std::vector<engine::core::kinematics::LoopBone> heldLoopBones(const Organism& organism) {
  std::vector<engine::core::kinematics::LoopBone> loops;
  for (const SkeletonLink& link : organism.bonePairs()) {
    if (link.inTree) {
      continue;
    }
    loops.push_back({link.parentNodeId, link.childNodeId,
                     bondTargetLength(organism, link.parentNodeId, link.childNodeId,
                                      link.restLength)});
  }
  return loops;
}

void stepCampBodyDynamics(Organism& organism, const engine::core::kinematics::KinematicSkeleton& skeleton,
                          const BarrenWorld& world, float cellSize, float heightScale) {
  organism.bodyDynamics.ensureJointCount(skeleton.jointCount());

  // No joint muscle (retired with D60/D77): bones contract instead, through their lengths.
  const std::vector<engine::core::kinematics::MuscleCommand> muscles;

  // Every bone holds its rest angle by its fibres (D156): before the step poses the body from its
  // joint state, each joint's bend from its rest (bind) angle creeps back by the world's entropy
  // rate per axon across that bone. The step's length solve and collision then act as before.
  {
    std::unordered_map<std::uint64_t, int> fibres;
    const auto key = [](std::uint32_t a, std::uint32_t b) {
      return (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
    };
    for (const SkeletonLink& link : organism.skeletonLinks()) {
      fibres[key(link.parentNodeId, link.childNodeId)] = link.axonCount;
    }
    const float rate = world.entropyRate();
    for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
      const engine::core::kinematics::KinematicSkeleton::Joint& joint = skeleton.joint(j);
      if (joint.parentIndex < 0 || j >= organism.bodyDynamics.jointYawDelta.size()) {
        continue;
      }
      const std::uint32_t parentId =
          skeleton.joint(static_cast<std::size_t>(joint.parentIndex)).nodeId;
      const auto it = fibres.find(key(parentId, joint.nodeId));
      const int n = it != fibres.end() ? it->second : 0;
      organism.bodyDynamics.jointYawDelta[j] *= jointBendKeptPerTick(n, rate);
    }
  }

  // The impulses of this step: every flagellum's thrust queued by the emission phase (D74), and
  // a single impulse a test may set directly (pendingImpulse*).
  std::vector<Organism::QueuedImpulse> impulses = organism.queuedImpulses;
  if (organism.pendingImpulseNodeId != 0 &&
      (organism.pendingImpulseX != 0.0f || organism.pendingImpulseZ != 0.0f)) {
    impulses.push_back(
        {organism.pendingImpulseNodeId, organism.pendingImpulseX, organism.pendingImpulseZ});
  }
  // Each impulse is a force over the tick at its cell (D159): the overdamped body step below
  // moves the body by net force / total drag and turns it by torque / rotational drag.
  std::vector<engine::core::kinematics::ExternalImpulse> forces;
  forces.reserve(impulses.size());
  for (const Organism::QueuedImpulse& impulse : impulses) {
    forces.push_back({impulse.nodeId, impulse.x, impulse.z});
  }

  engine::core::kinematics::ArticulatedStepParams params;
  // Body physics v1 (D159; X10): small swimmers, drag-dominated, no momentum. Every cell drags
  // against its motion relative to the water at kCellWaterDrag (the current, D97 (2), is the
  // water's motion: each wet cell's own flow from drift; a dry cell feels no current and drags
  // against still ground, kCellLandDragFactor times a wet cell (D161, revisiting D149), so
  // stranding gains no speed, D97 (4)). The step removes any net move or turn its own forces (re-pose from contraction and
  // rest angles, bones, excluded volume) give the body, then moves it rigidly by the overdamped
  // balance of the flagella's thrust and the current. Replaces D113's hold-turn about the mouth.
  params.mediumVelX = organism.lastTideVelX;
  params.mediumVelZ = organism.lastTideVelZ;
  params.nodeMediumVelX = organism.nodeTideVelX;
  params.nodeMediumVelZ = organism.nodeTideVelZ;
  params.cellDrag = kCellWaterDrag;
  // Ground friction (D161): a dry cell drags kCellLandDragFactor times a wet one (wet or dry where
  // it starts the tick, by the world's own test, as drift and the flagellum read it).
  std::vector<float> dragFactors(organism.nodes.size(), 1.0f);
  for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
    if (!world.isWetWorld(organism.nodes[i].worldX, organism.nodes[i].worldZ, cellSize)) {
      dragFactors[i] = kCellLandDragFactor;
    }
  }
  params.nodeDragFactors = dragFactors;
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
      std::span<const engine::core::kinematics::ExternalImpulse>(forces), params, heightAtXZ);

  refreshAllNodeSurfaceHeights(organism, world, cellSize, heightScale);

  // Diagnostic mirror only — locomotion reads bodyDynamics, not heading.
  organism.heading = organism.bodyDynamics.rootWorldYaw;

  organism.pendingImpulseNodeId = 0;
  organism.pendingImpulseX = 0.0f;
  organism.pendingImpulseZ = 0.0f;
  organism.queuedImpulses.clear();
  organism.lastTideVelX = 0.0f;
  organism.lastTideVelZ = 0.0f;
  organism.nodeTideVelX.clear();
  organism.nodeTideVelZ.clear();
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
// The root yaw that fits the root's own bones where the cells are (circular mean of each one's
// measured direction less its bind turn); unchanged when no root bone has a direction.
void fitRootYawToWorldPose(Organism& organism,
                           const engine::core::kinematics::KinematicSkeleton& skeleton) {
  namespace kin = engine::core::kinematics;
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
}

void adoptWorldPoseAsJointState(Organism& organism,
                                const engine::core::kinematics::KinematicSkeleton& skeleton) {
  namespace kin = engine::core::kinematics;
  if (!skeleton.valid()) {
    return;
  }
  fitRootYawToWorldPose(organism, skeleton);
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
  const std::uint64_t graphKey = kinematicSkeletonGraphKey(*this, skeleton);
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
  kinematicStateGraphKey_ = kinematicSkeletonGraphKey(*this, skeleton);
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
// points' start to their end. Built in an order derived from what the things are, never from
// where they sit in a list: bodies by organism id, a body's cells by node id, its bones by their
// end node ids, its free tips by axon id. The contacts (sorted by collider) and every sum over
// them are then the same whatever the order of the population or of a body's cells and axons.
void buildPopulationColliders(std::vector<Organism>& population, float cellSize,
                              PopulationStericScratch& scratch) {
  using Point = PopulationStericScratch::Point;
  scratch.points.clear();
  scratch.colliders.clear();
  scratch.colliderPointA.clear();
  scratch.colliderPointB.clear();
  scratch.bodyOrganism.clear();
  for (std::size_t i = 0; i < population.size(); ++i) {
    if (population[i].alive) {
      scratch.bodyOrganism.push_back(static_cast<std::uint32_t>(i));
    }
  }
  std::stable_sort(scratch.bodyOrganism.begin(), scratch.bodyOrganism.end(),
                   [&](std::uint32_t a, std::uint32_t b) {
                     return population[a].id < population[b].id;
                   });
  const std::size_t bodies = scratch.bodyOrganism.size();
  scratch.bodyPointBegin.assign(bodies, 0u);
  scratch.bodyPointEnd.assign(bodies, 0u);
  scratch.bodyCells.assign(bodies, 0.0f);
  const float radius = cellColliderRadius(cellSize);
  // The start pose is matched to the organism by id (and a node by its index and id, a tip by
  // its axon id); a node (or tip) not found there (built this tick) is taken as not having moved.
  const auto startOf = [&](std::size_t index,
                           std::uint32_t id) -> const PopulationStericScratch::BodyStart* {
    if (!scratch.hasStart) {
      return nullptr;
    }
    if (index < scratch.bodyStarts.size() && scratch.bodyStarts[index].organismId == id) {
      return &scratch.bodyStarts[index];
    }
    for (const PopulationStericScratch::BodyStart& start : scratch.bodyStarts) {
      if (start.organismId == id) {
        return &start;
      }
    }
    return nullptr;
  };
  std::vector<std::uint32_t> nodeOrder;
  std::vector<SkeletonLink> pairs;
  std::vector<std::uint32_t> tipOrder;
  for (std::size_t rank = 0; rank < bodies; ++rank) {
    const std::size_t bodyIndex = scratch.bodyOrganism[rank];
    Organism& organism = population[bodyIndex];
    const PopulationStericScratch::BodyStart* start = startOf(bodyIndex, organism.id);
    const auto body = static_cast<std::uint32_t>(rank);
    const auto begin = static_cast<std::uint32_t>(scratch.points.size());
    scratch.bodyPointBegin[rank] = begin;
    // Every node of the body, dead ones included: a dying cell keeps its volume and is shoved
    // with its body until it is dispersed.
    nodeOrder.resize(organism.nodes.size());
    for (std::size_t n = 0; n < organism.nodes.size(); ++n) {
      nodeOrder[n] = static_cast<std::uint32_t>(n);
    }
    std::stable_sort(nodeOrder.begin(), nodeOrder.end(), [&](std::uint32_t a, std::uint32_t b) {
      return organism.nodes[a].id < organism.nodes[b].id;
    });
    for (const std::uint32_t n : nodeOrder) {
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
    scratch.bodyCells[rank] = static_cast<float>(organism.nodes.size());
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
    pairs.assign(organism.bonePairs().begin(), organism.bonePairs().end());
    std::stable_sort(pairs.begin(), pairs.end(), [](const SkeletonLink& a, const SkeletonLink& b) {
      return a.parentNodeId != b.parentNodeId ? a.parentNodeId < b.parentNodeId
                                              : a.childNodeId < b.childNodeId;
    });
    for (const SkeletonLink& link : pairs) {
      const std::uint32_t pa = pointOf(link.parentNodeId);
      const std::uint32_t pb = pointOf(link.childNodeId);
      if (pa != static_cast<std::uint32_t>(-1) && pb != static_cast<std::uint32_t>(-1)) {
        addCapsule(pa, pb, link.parentNodeId, link.childNodeId);
      }
    }
    tipOrder.resize(organism.neuralAxons.size());
    for (std::size_t k = 0; k < organism.neuralAxons.size(); ++k) {
      tipOrder[k] = static_cast<std::uint32_t>(k);
    }
    std::stable_sort(tipOrder.begin(), tipOrder.end(), [&](std::uint32_t a, std::uint32_t b) {
      return organism.neuralAxons[a].id < organism.neuralAxons[b].id;
    });
    for (const std::uint32_t k : tipOrder) {
      NeuralAxon& axon = organism.neuralAxons[k];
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
        for (std::uint32_t t = 0; t < start->tipCount; ++t) {
          if (scratch.startTipAxonId[start->tipOffset + t] == axon.id) {
            tip.startX = scratch.startTipX[start->tipOffset + t];
            tip.startZ = scratch.startTipZ[start->tipOffset + t];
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
    scratch.bodyPointEnd[rank] = static_cast<std::uint32_t>(scratch.points.size());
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

// One simultaneous (Jacobi) sweep of the rigid response over the listed contacts. Every contact
// is measured at the same pose (no response of this sweep is applied before all are measured),
// along its current separation. A pair of rigid bodies is separated along its deepest contact
// (the other contacts between the same two bodies are the same overlap seen through other
// shapes; adding them would push the pair apart several times over), shared by inverse cell
// count, every point of each body moved by the same translation. A body in contact with several
// others takes the sum of its pairs' responses: each pair's is equal and opposite, so the
// cluster's mass centre stays where it was. Then every body moves at once. Two cells are solved
// exactly as before bones (coincident centres part along +X, the lower organism id to -X).
// Returns the number of body pairs that responded.
int projectPopulationContactsSimultaneous(PopulationStericScratch& scratch) {
  using Response = PopulationStericScratch::PairResponse;
  scratch.responses.clear();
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
    // Colliders are built body by body in rank order and a contact's a is the lower collider,
    // so a's body is the lower rank (cross-body contacts only).
    scratch.responses.push_back(Response{a.body, b.body, normal.x, normal.z, correction});
  }
  if (scratch.responses.empty()) {
    return 0;
  }
  std::stable_sort(scratch.responses.begin(), scratch.responses.end(),
                   [](const Response& x, const Response& y) {
                     return x.bodyA != y.bodyA ? x.bodyA < y.bodyA : x.bodyB < y.bodyB;
                   });
  const std::size_t bodies = scratch.bodyPointBegin.size();
  scratch.stepX.assign(bodies, 0.0f);
  scratch.stepZ.assign(bodies, 0.0f);
  int pairs = 0;
  for (std::size_t i = 0; i < scratch.responses.size();) {
    // The pair's deepest contact (the first of equals, in collider order).
    const Response* deepest = &scratch.responses[i];
    std::size_t j = i + 1;
    for (; j < scratch.responses.size() && scratch.responses[j].bodyA == deepest->bodyA &&
           scratch.responses[j].bodyB == deepest->bodyB;
         ++j) {
      if (scratch.responses[j].correction > deepest->correction) {
        deepest = &scratch.responses[j];
      }
    }
    i = j;
    const std::uint32_t a = deepest->bodyA;
    const std::uint32_t b = deepest->bodyB;
    const float invA = 1.0f / std::max(1.0f, scratch.bodyCells[a]);
    const float invB = 1.0f / std::max(1.0f, scratch.bodyCells[b]);
    const float shareA = deepest->correction * invA / (invA + invB);
    const float shareB = deepest->correction * invB / (invA + invB);
    scratch.stepX[a] -= deepest->normalX * shareA;
    scratch.stepZ[a] -= deepest->normalZ * shareA;
    scratch.stepX[b] += deepest->normalX * shareB;
    scratch.stepZ[b] += deepest->normalZ * shareB;
    scratch.touched[a] = true;
    scratch.touched[b] = true;
    ++pairs;
  }
  // Every body at once: a point is its path's place plus its body's shove (a rigid shove).
  for (std::size_t body = 0; body < bodies; ++body) {
    if (scratch.stepX[body] == 0.0f && scratch.stepZ[body] == 0.0f) {
      continue;
    }
    scratch.shoveX[body] += scratch.stepX[body];
    scratch.shoveZ[body] += scratch.stepZ[body];
    for (std::uint32_t p = scratch.bodyPointBegin[body]; p < scratch.bodyPointEnd[body]; ++p) {
      scratch.points[p].worldX = scratch.points[p].alongX + scratch.shoveX[body];
      scratch.points[p].worldZ = scratch.points[p].alongZ + scratch.shoveZ[body];
    }
  }
  return pairs;
}

}  // namespace

PopulationStericReport resolvePopulationStericExclusion(std::vector<Organism>& population,
                                                        const BarrenWorld& world, float cellSize,
                                                        float heightScale,
                                                        PopulationStericScratch& scratch) {
  PopulationStericReport report;
  scratch.organismShoveX.assign(population.size(), 0.0f);
  scratch.organismShoveZ.assign(population.size(), 0.0f);
  buildPopulationColliders(population, cellSize, scratch);
  // The start pose is this tick's only.
  scratch.hasStart = false;
  const std::size_t bodies = scratch.bodyOrganism.size();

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
  scratch.meets.assign(bodies, false);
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
  // cell into its own neighbour; the bodies bend through their own dynamics. Simultaneous
  // (Jacobi) sweeps in the body step's iteration budget; once the listed contacts are resolved
  // the list is collected again (a shove can make new ones). A body that would have passed
  // through another is stopped against it, on the side it came from. With one sub-step this is
  // the position-only pass.
  const std::size_t count = scratch.colliders.size();
  scratch.atPose.resize(count);
  scratch.touched.assign(bodies, false);
  scratch.shoveX.assign(bodies, 0.0f);
  scratch.shoveZ.assign(bodies, 0.0f);
  col::CollectParams atPose;
  atPose.detection = col::Detection::Discrete;
  atPose.cellSize = cellSize;
  for (int step = 1; step <= substeps; ++step) {
    const float f = static_cast<float>(step) / static_cast<float>(substeps);
    for (PopulationStericScratch::Point& point : scratch.points) {
      point.alongX = step == substeps ? point.endX : point.startX + (point.endX - point.startX) * f;
      point.alongZ = step == substeps ? point.endZ : point.startZ + (point.endZ - point.startZ) * f;
      point.worldX = point.alongX + scratch.shoveX[point.body];
      point.worldZ = point.alongZ + scratch.shoveZ[point.body];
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
        if (projectPopulationContactsSimultaneous(scratch) == 0 && collectAtPose() == 0) {
          break;
        }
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
  for (std::size_t b = 0; b < bodies; ++b) {
    if (!scratch.touched[b]) {
      continue;
    }
    const std::uint32_t index = scratch.bodyOrganism[b];
    scratch.organismShoveX[index] = scratch.shoveX[b];
    scratch.organismShoveZ[index] = scratch.shoveZ[b];
    // A rigid shove: the root's position is body state and the joint state is unchanged; only
    // the cells' surface heights follow the new place.
    refreshAllNodeSurfaceHeights(population[index], world, cellSize, heightScale);
    ++report.bodiesMoved;
  }
  return report;
}

namespace {

// One pass of the shore over a body's nodes: each swept from its start to where it is now and
// stopped at the waterline (sliding). Adds the stopped nodes' boundary normals. With `held`
// (indexed like the nodes): a node already held (weight 0) is not swept again, and each node the
// shore stops is set to 0 (held where it stopped).
int stopNodesAtShore(Organism& organism, const ShoreBoundary& shore, const NodeStartPose& start,
                     float cellSize, float& normalX, float& normalZ,
                     std::vector<float>* held = nullptr) {
  int stopped = 0;
  // Each cell's sweep is its own; the normals are summed in cell-id order, so the sum's float
  // bits do not depend on the order of the body's cell list (D105).
  std::vector<std::size_t> byId(organism.nodes.size());
  std::iota(byId.begin(), byId.end(), std::size_t{0});
  std::sort(byId.begin(), byId.end(), [&](std::size_t a, std::size_t b) {
    return organism.nodes[a].id < organism.nodes[b].id;
  });
  for (const std::size_t i : byId) {
    SkeletonNode& node = organism.nodes[i];
    if (held != nullptr && (*held)[i] <= 0.0f) {
      continue;
    }
    const col::Vec2 from{start.x[i], start.z[i]};
    const col::Vec2 to{node.worldX, node.worldZ};
    if (from.x == to.x && from.z == to.z) {
      continue;
    }
    const col::FieldSweep sweep = shore.sweepCell(from, to, cellSize);
    if (!sweep.blocked) {
      continue;
    }
    node.worldX = sweep.end.x;
    node.worldZ = sweep.end.z;
    normalX += sweep.normal.x;
    normalZ += sweep.normal.z;
    if (held != nullptr) {
      (*held)[i] = 0.0f;
    }
    ++stopped;
  }
  return stopped;
}

// One translation for every node from its start, clipped (with sliding) until every node allows
// it; no translation if none is found within the iteration budget. Simultaneous: each pass
// sweeps every node with the same move, and the move becomes the most restrictive node's
// allowance (the shortest; between equals, the lowest node id), so the result does not depend on
// the order of the body's cells.
col::Vec2 clipRigidTranslation(const Organism& organism, const ShoreBoundary& shore,
                               const NodeStartPose& start, col::Vec2 move, float cellSize,
                               bool& clipped) {
  clipped = false;
  for (int pass = 0; pass < kBoneDistanceConstraintIterations; ++pass) {
    bool any = false;
    col::Vec2 strictest = move;
    float strictestLengthSq = 0.0f;
    std::uint32_t strictestId = 0;
    for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
      const col::Vec2 from{start.x[i], start.z[i]};
      const col::FieldSweep sweep = shore.sweepCell(from, from + move, cellSize);
      if (!sweep.blocked) {
        continue;
      }
      const col::Vec2 allowed = sweep.end - from;
      const float lengthSq = allowed.x * allowed.x + allowed.z * allowed.z;
      const std::uint32_t id = organism.nodes[i].id;
      if (!any || lengthSq < strictestLengthSq ||
          (lengthSq == strictestLengthSq && id < strictestId)) {
        strictest = allowed;
        strictestLengthSq = lengthSq;
        strictestId = id;
      }
      any = true;
    }
    if (!any) {
      return move;
    }
    move = strictest;
    clipped = true;
  }
  return {0.0f, 0.0f};
}

void finishShoreMove(Organism& organism, const BarrenWorld& world, float cellSize,
                     float heightScale) {
  refreshAllNodeSurfaceHeights(organism, world, cellSize, heightScale);
  updateFreeBoneTips(organism);
}

// Whether the pose now has two cells of the body overlapping and closer than they were in
// `before`: the shore's stops made the body's own excluded volume worse. Overlap is the codebase's
// one definition (GrowthPlacement): closer than one diameter (D47) by more than
// kContactTouchTolerance. Until 2026-12-07 (D209) the test was exact, so a pair the step held at
// contact and the shore's re-solve left at contact give or take float rounding (1.19993 against
// 1.20005) counted as deepened.
bool shoreDeepenedOwnOverlap(const Organism& organism, const NodeStartPose& before,
                             float cellSize) {
  const float minDistance = 2.0f * cellColliderRadius(cellSize) - kContactTouchTolerance;
  const float minSq = minDistance * minDistance;
  const std::size_t n = organism.nodes.size();
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 1; j < n; ++j) {
      const float dx = organism.nodes[j].worldX - organism.nodes[i].worldX;
      const float dz = organism.nodes[j].worldZ - organism.nodes[i].worldZ;
      const float nowSq = dx * dx + dz * dz;
      if (!(nowSq < minSq)) {
        continue;
      }
      const float bx = before.x[j] - before.x[i];
      const float bz = before.z[j] - before.z[i];
      if (nowSq < bx * bx + bz * bz) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace

namespace {

// The shore's stop of a body's change of shape, cell by cell (D97 (4)): every node swept from
// `start` to where it is now and stopped at the waterline (sliding). Every cell the shore stops
// is then held where it stopped (weight 0), and the body step's own solve
// (solveBonesWithPreparedCollision: its bones with D109's own-pair contact bound and its own
// excluded volume, iterated until the exclusion rests, then the tree restore) carries the stops
// to its free cells; the shore then stops the free cells again, and any cell it stops is held
// too, until it stops none (D210, 2026-12-07; at most one round per cell, within the step's own
// iteration bound). If the stops still press two of its cells closer than the step left them and
// into overlap (closer than a diameter by more than kContactTouchTolerance, D209), the body is
// jammed: it keeps its start shape. `shapeOnly`: the move being stopped is the change of shape
// alone (the overdamped step's internal part, D159; its rigid move is stopped after), so a jammed
// body keeps its start pose: its own forces never move it. Otherwise (a whole move, cell by cell)
// it moves by its root's travel clipped rigidly. Returns how many nodes the shore stopped; adds
// their normals.
int stopShapeAtShore(Organism& organism, const ShoreBoundary& shore, const NodeStartPose& start,
                     const engine::core::kinematics::KinematicSkeleton* skeleton, float cellSize,
                     bool shapeOnly, float& normalX, float& normalZ,
                     const std::vector<double>* drag = nullptr) {
  namespace kin = engine::core::kinematics;
  // The pose the body's own step left (its excluded volume solved): the shore may not make it
  // worse.
  NodeStartPose moved;
  moved.capture(organism);
  // Each cell's weight in the solve, indexed like the nodes: 0 once the shore has stopped it.
  std::vector<float> held(organism.nodes.size(), 1.0f);
  const int stopped = stopNodesAtShore(organism, shore, start, cellSize, normalX, normalZ, &held);
  if (stopped == 0 || skeleton == nullptr || !skeleton->valid() || skeleton->jointCount() < 2) {
    return stopped;
  }
  // Until 2026-11-28 the exclusion was not in this solve: each cell was stopped on its own, so a
  // stopped cell and one that went on (a body turning into the waterline, a cell folding past its
  // stopped neighbour) could end on one spot, and a concave shore corner put two cells of one body
  // exactly on each other (seed 42). Until 2026-12-07 (D210) the solve here was one plain bone
  // sweep and one exclusion pass per round, with no D109 bound and every cell free: from the
  // step's compromise pose (an over-held frame) that alone pressed the body's contracted pairs
  // 1-3% into overlap, so a body touching the shore jammed on nearly every tick (its shape frozen).
  const std::vector<kin::LoopBone> loops = heldLoopBones(organism);
  kin::BoneDistanceConstraintParams boneParams;
  boneParams.iterationCount = kBoneDistanceConstraintIterations;  // the body step's own
  boneParams.loops = loops;
  boneParams.nodeWeights = held;
  // A bridge's correction splits by each side's drag (D215 amended): the body step's own weights
  // (D160, D161) when this stops an overdamped step's shape; else 1 a cell.
  std::vector<float> resistance;
  if (drag != nullptr && drag->size() == organism.nodes.size()) {
    resistance.assign(drag->begin(), drag->end());
    boneParams.nodeResistance = resistance;
  }
  const std::vector<kin::BodyStick> sticks = freeTipSticks(organism);
  kin::BodyCollisionParams collisionParams;
  collisionParams.cellRadius = cellColliderRadius(cellSize);
  collisionParams.detection = col::Detection::Discrete;  // the pose: the start is the shore's
  collisionParams.pairFilter = &organismCollisionFilter();
  collisionParams.boneRadius = kBoneColliderRadius;
  collisionParams.boneLayer = kBoneLayer;
  collisionParams.sticks = sticks;
  collisionParams.loopBones = loops;
  collisionParams.nodeWeights = held;
  const kin::NodeSpanIndex<SkeletonNode> nodeIndex(std::span(organism.nodes));
  kin::BodyCollisionScratch collision;
  // Each round holds one more cell at least (or ends), so it ends within the body's cell count;
  // the step's own iteration bound caps it as before.
  for (int round = 0; round < kBoneDistanceConstraintIterations; ++round) {
    // Prepared each round: the colliders take the held cells' weights.
    kin::prepareBodyCollision(*skeleton, std::span(organism.nodes), nodeIndex, collisionParams,
                              collision);
    kin::solveBonesWithPreparedCollision(*skeleton, std::span(organism.nodes), nodeIndex,
                                         boneParams, collision, true);
    if (stopNodesAtShore(organism, shore, start, cellSize, normalX, normalZ, &held) == 0) {
      break;
    }
  }
  // When the solve cannot both stop the body at the shore and keep its cells apart, the wall has
  // jammed the body's change of shape: the body keeps the shape it started the tick with. That
  // pose meets the shore and is no worse than the start for every pair of cells.
  if (shoreDeepenedOwnOverlap(organism, moved, cellSize) && shapeOnly) {
    // The change of shape is internal (D159): it never moves the body, so the jammed body stays
    // where it started; the external move follows (stopRigidMoveAtShore). Until 2026-12-02 it
    // moved by its root's travel through the internal solve, so a jammed body's own forces crept
    // it along (QA 2026-12-02: 0.77 units over 300 ticks in a concave corner).
    for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
      organism.nodes[i].worldX = start.x[i];
      organism.nodes[i].worldZ = start.z[i];
    }
    shore.noteJam();
  } else if (shoreDeepenedOwnOverlap(organism, moved, cellSize)) {
    // A whole move stopped cell by cell (no overdamped step to split): its root's travel alone,
    // clipped rigidly at the shore.
    std::size_t rootIndex = 0;
    for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
      if (organism.nodes[i].id == skeleton->rootNodeId()) {
        rootIndex = i;
        break;
      }
    }
    const col::Vec2 travel{moved.x[rootIndex] - start.x[rootIndex],
                           moved.z[rootIndex] - start.z[rootIndex]};
    bool clipped = false;
    const col::Vec2 allowed =
        clipRigidTranslation(organism, shore, start, travel, cellSize, clipped);
    for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
      organism.nodes[i].worldX = start.x[i] + allowed.x;
      organism.nodes[i].worldZ = start.z[i] + allowed.z;
    }
    shore.noteJam();
  }
  return stopped;
}

// The rigid move of an overdamped body (D159): every member node (weight > 0) turned by `turn`
// about (cx, cz) and translated by (vx, vz), from `from` into the nodes (the yaw convention of
// the body step: a positive turn runs north -> east).
void placeRigid(Organism& organism, const NodeStartPose& from, const std::vector<double>& weight,
                double cx, double cz, double turn, double vx, double vz) {
  const double c = std::cos(turn);
  const double s = std::sin(turn);
  for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
    if (weight[i] <= 0.0) {
      continue;
    }
    const double rx = from.x[i] - cx;
    const double rz = from.z[i] - cz;
    organism.nodes[i].worldX = static_cast<float>(cx + rx * c + rz * s + vx);
    organism.nodes[i].worldZ = static_cast<float>(cz - rx * s + rz * c + vz);
  }
}

// The shore stops the body's rigid move as a whole (D159: the shore is an external contact;
// D97 (4): it only blocks). From the pose in the nodes, the move (turn about the drag-weighted
// centre, translation) runs until the first member cell meets the waterline (the earliest along
// the move; between equals, the lowest cell id). The rest of the move then loses what drives
// that cell into the wall: the translation's part along the wall's normal (so the rest slides
// along the shore) and, if that is not enough, the rest of the turn. Cells already on the
// waterline are contacts from the start, and contacts met this tick keep taking motion away as
// the rest is swept again. The wall never adds motion. Returns how many times the shore took
// motion away (0: the move was clear).
int stopRigidMoveAtShore(Organism& organism, const ShoreBoundary& shore,
                         const std::vector<double>& weight, double turn, double vx, double vz,
                         float cellSize, float& normalX, float& normalZ) {
  const std::size_t n = organism.nodes.size();
  const float radius = cellColliderRadius(cellSize);
  const float tolerance = col::FieldSweepParams{}.tolerance;  // the sweep's own numerical slack
  struct Contact {
    std::size_t index;
    col::Vec2 normal;
  };
  std::vector<Contact> contacts;
  NodeStartPose from;
  std::vector<float> floor(n, 0.0f);
  // Sums in cell-id order, so the result does not depend on the order of the body's cell list
  // (D105).
  std::vector<std::size_t> byId(n);
  std::iota(byId.begin(), byId.end(), std::size_t{0});
  std::sort(byId.begin(), byId.end(), [&](std::size_t a, std::size_t b) {
    return organism.nodes[a].id < organism.nodes[b].id;
  });
  const auto centre = [&](double& cx, double& cz, double& sum) {
    cx = 0.0;
    cz = 0.0;
    sum = 0.0;
    for (const std::size_t i : byId) {
      sum += weight[i];
      cx += weight[i] * organism.nodes[i].worldX;
      cz += weight[i] * organism.nodes[i].worldZ;
    }
    if (sum > 0.0) {
      cx /= sum;
      cz /= sum;
    }
  };
  // Whether every member node of the placed pose is no deeper than its floor (its clearance at
  // the pass's start, or 0); the deepest offender otherwise.
  // Each cell's floor, from where it enters the move and fixed for the tick: the waterline, or
  // where it is if it is already below it (stranded). A pass may leave a cell below its floor by
  // the sweep's numerical slack; what is left below at the end is taken back (as the sweep takes
  // back a single circle), so contacts never creep deeper tick by tick.
  for (std::size_t i = 0; i < n; ++i) {
    floor[i] = std::min(
        0.0f, shore.field().distance({organism.nodes[i].worldX, organism.nodes[i].worldZ}) - radius);
  }
  const auto offender = [&]() -> std::ptrdiff_t {
    std::ptrdiff_t worst = -1;
    float worstDepth = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
      if (weight[i] <= 0.0) {
        continue;
      }
      const float depth =
          floor[i] - tolerance -
          (shore.field().distance({organism.nodes[i].worldX, organism.nodes[i].worldZ}) - radius);
      if (depth > worstDepth ||
          (worst >= 0 && depth == worstDepth &&
           organism.nodes[i].id < organism.nodes[static_cast<std::size_t>(worst)].id)) {
        worstDepth = depth;
        worst = static_cast<std::ptrdiff_t>(i);
      }
    }
    return worst;
  };
  // The wall only takes motion away (D97 (4)), over this tick's contacts in turn: a contact
  // cell still driven into the wall loses the rest of the translation's part along its normal
  // (the rest slides along the shore), and if the rest of the turn still drives it in, the rest
  // of the turn. The wall pushes nothing and turns nothing.
  const auto takeIntoWall = [&](double cx, double cz) {
    bool removed = false;
    for (int sweepIndex = 0; sweepIndex < kBoneDistanceConstraintIterations; ++sweepIndex) {
      bool stoppedAny = false;
      for (const Contact& contact : contacts) {
        const double rx = organism.nodes[contact.index].worldX - cx;
        const double rz = organism.nodes[contact.index].worldZ - cz;
        // A turn t moves the cell by t (rz, -rx).
        const auto into = [&]() {
          return (vx + turn * rz) * contact.normal.x + (vz - turn * rx) * contact.normal.z;
        };
        if (!(into() < 0.0)) {
          continue;
        }
        const double along = vx * contact.normal.x + vz * contact.normal.z;
        if (along < 0.0) {
          vx -= along * contact.normal.x;
          vz -= along * contact.normal.z;
          stoppedAny = true;
        }
        if (into() < 0.0 && turn != 0.0) {
          turn = 0.0;
          stoppedAny = true;
        }
      }
      removed = removed || stoppedAny;
      if (!stoppedAny) {
        break;
      }
    }
    return removed;
  };
  // Cells already on the waterline are contacts from the start: the move loses what drives
  // them into the wall before it is swept.
  for (const std::size_t i : byId) {
    if (weight[i] > 0.0 &&
        shore.field().distance({organism.nodes[i].worldX, organism.nodes[i].worldZ}) - radius <=
            tolerance) {
      contacts.push_back(
          {i, shore.field().sample({organism.nodes[i].worldX, organism.nodes[i].worldZ}).normal});
    }
  }
  int stops = 0;
  if (!contacts.empty()) {
    double cx = 0.0;
    double cz = 0.0;
    double sum = 0.0;
    centre(cx, cz, sum);
    if (takeIntoWall(cx, cz)) {
      ++stops;
      for (const Contact& contact : contacts) {
        normalX += contact.normal.x;
        normalZ += contact.normal.z;
      }
    }
  }
  for (int pass = 0; pass < kBoneDistanceConstraintIterations; ++pass) {
    if (turn == 0.0 && vx == 0.0 && vz == 0.0) {
      break;
    }
    double cx = 0.0;
    double cz = 0.0;
    double sum = 0.0;
    centre(cx, cz, sum);
    if (sum <= 0.0) {
      break;
    }
    from.capture(organism);
    // The first contact along the move: every member cell's chord swept.
    placeRigid(organism, from, weight, cx, cz, turn, vx, vz);
    double share = 1.0;
    std::ptrdiff_t hit = -1;
    col::Vec2 hitNormal{0.0f, 0.0f};
    for (std::size_t i = 0; i < n; ++i) {
      if (weight[i] <= 0.0) {
        continue;
      }
      const col::FieldSweep sweep =
          shore.sweepCell({from.x[i], from.z[i]},
                          {organism.nodes[i].worldX, organism.nodes[i].worldZ}, cellSize);
      if (!sweep.blocked) {
        continue;
      }
      const double f = sweep.fraction;
      if (hit < 0 || f < share ||
          (f == share && organism.nodes[i].id < organism.nodes[static_cast<std::size_t>(hit)].id)) {
        share = f;
        hit = static_cast<std::ptrdiff_t>(i);
        hitNormal = sweep.normal;
      }
    }
    // The cells move on arcs, not chords: the share is cut back (bisection) until no cell of the
    // placed pose is deeper than its floor; the deepest offender is then the contact.
    placeRigid(organism, from, weight, cx, cz, turn * share, vx * share, vz * share);
    std::ptrdiff_t worst = offender();
    if (worst >= 0) {
      double lo = 0.0;
      double hi = share;
      for (int i = 0; i < kBoneDistanceConstraintIterations; ++i) {
        const double mid = 0.5 * (lo + hi);
        placeRigid(organism, from, weight, cx, cz, turn * mid, vx * mid, vz * mid);
        const std::ptrdiff_t at = offender();
        if (at >= 0) {
          hi = mid;
          worst = at;
        } else {
          lo = mid;
        }
      }
      share = lo;
      hit = worst;
      placeRigid(organism, from, weight, cx, cz, turn * share, vx * share, vz * share);
      const std::size_t h = static_cast<std::size_t>(hit);
      hitNormal = shore.field().sample({organism.nodes[h].worldX, organism.nodes[h].worldZ}).normal;
    }
    if (hit < 0) {
      break;  // the whole rest of the move is clear
    }
    turn *= 1.0 - share;
    vx *= 1.0 - share;
    vz *= 1.0 - share;
    contacts.push_back({static_cast<std::size_t>(hit), hitNormal});
    ++stops;
    normalX += hitNormal.x;
    normalZ += hitNormal.z;
    centre(cx, cz, sum);
    takeIntoWall(cx, cz);
  }
  // The take-back: a cell left below its floor (by the slack) brings the body back along its
  // normal by what it is below, the deepest first.
  for (int pass = 0; pass < kBoneDistanceConstraintIterations && stops > 0; ++pass) {
    std::ptrdiff_t deepest = -1;
    float deepestBelow = 0.0f;
    for (const std::size_t i : byId) {
      const float below =
          floor[i] -
          (shore.field().distance({organism.nodes[i].worldX, organism.nodes[i].worldZ}) - radius);
      if (weight[i] > 0.0 && below > deepestBelow) {
        deepestBelow = below;
        deepest = static_cast<std::ptrdiff_t>(i);
      }
    }
    if (deepest < 0) {
      break;
    }
    const SkeletonNode& d = organism.nodes[static_cast<std::size_t>(deepest)];
    const col::Vec2 normal = shore.field().sample({d.worldX, d.worldZ}).normal;
    for (std::size_t i = 0; i < n; ++i) {
      if (weight[i] > 0.0) {
        organism.nodes[i].worldX += normal.x * deepestBelow;
        organism.nodes[i].worldZ += normal.z * deepestBelow;
      }
    }
  }
  return stops;
}

}  // namespace

int resolveShoreContacts(Organism& organism, const ShoreBoundary& shore, const NodeStartPose& start,
                         const BarrenWorld& world, float cellSize, float heightScale) {
  namespace kin = engine::core::kinematics;
  kin::ArticulatedBodyState::ExternalMove& external = organism.bodyDynamics.lastExternalMove;
  bool fresh = external.fresh && external.ids.size() == organism.nodes.size() &&
               external.weight.size() == organism.nodes.size();
  external.fresh = false;
  if (!shore.valid() || organism.nodes.empty() || start.x.size() != organism.nodes.size() ||
      start.z.size() != organism.nodes.size()) {
    return 0;
  }
  if (!organism.usesArticulatedLocomotion()) {
    // No dynamics: the body is posed from its root, so it is stopped as a whole. Its root's
    // travel is the move; the pose about the root is left as it is.
    std::size_t rootIndex = 0;
    for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
      if (organism.nodes[i].id == organism.rootNodeId) {
        rootIndex = i;
        break;
      }
    }
    const col::Vec2 travel{organism.nodes[rootIndex].worldX - start.x[rootIndex],
                           organism.nodes[rootIndex].worldZ - start.z[rootIndex]};
    NodeStartPose from;
    from.x.resize(organism.nodes.size());
    from.z.resize(organism.nodes.size());
    for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
      from.x[i] = organism.nodes[i].worldX - travel.x;
      from.z[i] = organism.nodes[i].worldZ - travel.z;
    }
    bool clipped = false;
    const col::Vec2 allowed = clipRigidTranslation(organism, shore, from, travel, cellSize, clipped);
    if (!clipped) {
      return 0;
    }
    for (SkeletonNode& node : organism.nodes) {
      node.worldX += allowed.x - travel.x;
      node.worldZ += allowed.z - travel.z;
    }
    finishShoreMove(organism, world, cellSize, heightScale);
    return 1;
  }
  for (std::size_t i = 0; i < organism.nodes.size() && fresh; ++i) {
    fresh = external.ids[i] == organism.nodes[i].id;
  }

  kin::KinematicSkeleton built;
  const kin::KinematicSkeleton* skeleton = nullptr;
  const auto skeletonOf = [&]() {
    if (skeleton == nullptr) {
      skeleton = &organism.kinematicsSkeletonScratch_;
      if (!organism.kinematicsSkeletonScratchValid_) {
        built = buildEngineSkeleton(organism, world, cellSize, heightScale);
        skeleton = &built;
      }
    }
    return skeleton;
  };

  float normalX = 0.0f;
  float normalZ = 0.0f;
  int stopped = 0;
  if (fresh) {
    // The overdamped body step (D159) is in two parts, and so is the shore's stop. (1) The change
    // of shape (internal forces; no net move or turn) is stopped cell by cell, as D97 (4) has it.
    // (2) The body's rigid move (flagella, current, an imposed motion; the map edge's shift) is an
    // external motion and the shore an external contact: the move is stopped as a whole at the
    // first cell's contact, and the rest slides along the shore (stopRigidMoveAtShore). Until
    // 2026-12-01 the whole tick's move was stopped cell by cell, so a fast body folded through
    // itself at the waterline and a body pressed on the shore was bent off its rest every tick.
    NodeStartPose end;
    end.capture(organism);
    NodeStartPose shape;
    shape.x = external.shapeX;
    shape.z = external.shapeZ;
    // The rigid move's translation: the drag-weighted centre's travel from the shape to the end
    // (the step's own translation, with any shift of the map edge's).
    double sum = 0.0;
    double vx = 0.0;
    double vz = 0.0;
    std::vector<std::size_t> byId(organism.nodes.size());
    std::iota(byId.begin(), byId.end(), std::size_t{0});
    std::sort(byId.begin(), byId.end(), [&](std::size_t a, std::size_t b) {
      return organism.nodes[a].id < organism.nodes[b].id;
    });
    for (const std::size_t i : byId) {  // cell-id order (D105)
      sum += external.weight[i];
      vx += external.weight[i] * (static_cast<double>(end.x[i]) - shape.x[i]);
      vz += external.weight[i] * (static_cast<double>(end.z[i]) - shape.z[i]);
    }
    if (sum > 0.0) {
      vx /= sum;
      vz /= sum;
    }
    for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
      organism.nodes[i].worldX = shape.x[i];
      organism.nodes[i].worldZ = shape.z[i];
    }
    stopped += stopShapeAtShore(organism, shore, start, skeletonOf(), cellSize, true, normalX,
                                normalZ, &external.weight);
    const std::vector<double> weight = external.weight;
    stopped += stopRigidMoveAtShore(organism, shore, weight, external.turn, vx, vz, cellSize,
                                    normalX, normalZ);
    if (stopped == 0) {
      // Unobstructed: the step's own end pose, bit for bit.
      for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
        organism.nodes[i].worldX = end.x[i];
        organism.nodes[i].worldZ = end.z[i];
      }
      return 0;
    }
  } else {
    // No overdamped step this tick to split (a body stepped otherwise): the whole move cell by
    // cell.
    stopped = stopShapeAtShore(organism, shore, start, skeletonOf(), cellSize, false, normalX,
                               normalZ);
    if (stopped == 0) {
      return 0;
    }
  }
  if (skeletonOf()->valid() && skeletonOf()->jointCount() >= 2) {
    organism.bodyDynamics.ensureJointCount(skeletonOf()->jointCount());
    fitRootYawToWorldPose(organism, *skeletonOf());
    kin::syncJointYawDeltasFromWorld(*skeletonOf(), std::span(organism.nodes),
                                     organism.bodyDynamics);
    organism.heading = organism.bodyDynamics.rootWorldYaw;  // diagnostic mirror
  }
  // (No velocity to take into the wall: the overdamped step carries none, D159; its imposed
  // root velocity is spent and zeroed in the step. The "inelastic wall" here was dead since.)
  finishShoreMove(organism, world, cellSize, heightScale);
  return stopped;
}

bool clipRigidMoveAtShore(Organism& organism, const ShoreBoundary& shore,
                          const NodeStartPose& start, engine::core::collision::Vec2 move,
                          const BarrenWorld& world, float cellSize, float heightScale) {
  if (!shore.valid() || organism.nodes.empty() || start.x.size() != organism.nodes.size() ||
      start.z.size() != organism.nodes.size()) {
    return false;
  }
  if (move.x == 0.0f && move.z == 0.0f) {
    return false;
  }
  bool clipped = false;
  const col::Vec2 allowed = clipRigidTranslation(organism, shore, start, move, cellSize, clipped);
  if (!clipped) {
    return false;
  }
  for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
    organism.nodes[i].worldX = start.x[i] + allowed.x;
    organism.nodes[i].worldZ = start.z[i] + allowed.z;
  }
  finishShoreMove(organism, world, cellSize, heightScale);
  return true;
}

engine::core::collision::Vec2 moveRigidAtShore(Organism& organism, const ShoreBoundary* shore,
                                               engine::core::collision::Vec2 move,
                                               const BarrenWorld& world, float cellSize,
                                               float heightScale) {
  if (organism.nodes.empty() || (move.x == 0.0f && move.z == 0.0f)) {
    return {0.0f, 0.0f};
  }
  col::Vec2 allowed = move;
  if (shore != nullptr && shore->valid()) {
    NodeStartPose start;
    start.capture(organism);
    bool clipped = false;
    allowed = clipRigidTranslation(organism, *shore, start, move, cellSize, clipped);
  }
  if (allowed.x == 0.0f && allowed.z == 0.0f) {
    return allowed;
  }
  // A rigid translation: every cell and every free bone tip by the same vector; the root yaw and
  // the joint state are unchanged; the cells' surface heights follow the new place.
  for (SkeletonNode& node : organism.nodes) {
    node.worldX += allowed.x;
    node.worldZ += allowed.z;
  }
  for (NeuralAxon& axon : organism.neuralAxons) {
    if (axonHasFreeTip(organism, axon)) {
      axon.uncappedWorldX += allowed.x;
      axon.uncappedWorldZ += allowed.z;
    }
  }
  refreshAllNodeSurfaceHeights(organism, world, cellSize, heightScale);
  return allowed;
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
