#include "sim/OrganismKinematicBirth.hpp"

#include "sim/AxonBones.hpp"

#include "engine/core/kinematics/Math.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/Genome.hpp"
#include "sim/StemBinding.hpp"
#include "sim/WaterColumn.hpp"
#include "sim/WorldBinding.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace evolab {

namespace {

using engine::core::kinematics::normalizeAngle;

void refreshNodeHeightsFromTerrain(Organism& organism, const BarrenWorld& world, float cellSize,
                                   float heightScale) {
  for (SkeletonNode& node : organism.nodes) {
    if (!node.alive) {
      continue;
    }
    const WaterColumn column = sampleWaterColumn(world, node.worldX, node.worldZ, cellSize, heightScale);
    node.worldY = placementY(column, CamperHabitat::Surface);
  }
}

void resetArticulatedBodyStateAtSpawn(Organism& organism, float spawnWorldYaw) {
  const float yaw = normalizeAngle(spawnWorldYaw);
  organism.bodyDynamics.rootWorldYaw = yaw;
  organism.bodyDynamics.rootVelX = 0.0f;
  organism.bodyDynamics.rootVelZ = 0.0f;
  organism.bodyDynamics.rootYawRate = 0.0f;
  organism.heading = yaw;
}

}  // namespace

// Bone directions are turns in their source cells' frames, which are turns from the link frame
// (NeuralAxon::boneAngle, SkeletonNode::socketFrameTurn; D98), so moving the frame to the spawn
// yaw turns every bone with it: nothing to rewrite since 2026-11-26 (axon bones). Kept
// for callers; the frame itself is set by initializeArticulatedSpawnPose.
void reconcileLinkJointAnglesFromSpawnYaw(Organism& /*organism*/, float /*spawnWorldYaw*/) {}

void layoutNodesFromSkeletonLinks(Organism& organism) {
  SkeletonNode* anchor = organism.findNode(organism.rootNodeId);
  if (anchor == nullptr) {
    return;
  }

  std::unordered_set<std::uint32_t> placed;
  placed.insert(anchor->id);

  auto placeFromChildToParent = [&](const SkeletonLink& link) {
    if (!placed.count(link.childNodeId) || placed.count(link.parentNodeId)) {
      return false;
    }
    const SkeletonNode* child = organism.findNode(link.childNodeId);
    SkeletonNode* parent = organism.findNode(link.parentNodeId);
    if (child == nullptr || parent == nullptr || !child->alive || !parent->alive) {
      return false;
    }
    parent->worldX = child->worldX - std::sin(link.jointAngle) * link.restLength;
    parent->worldZ = child->worldZ - std::cos(link.jointAngle) * link.restLength;
    parent->worldY = child->worldY;
    placed.insert(link.parentNodeId);
    return true;
  };

  auto placeFromParentToChild = [&](const SkeletonLink& link) {
    if (!placed.count(link.parentNodeId) || placed.count(link.childNodeId)) {
      return false;
    }
    const SkeletonNode* parent = organism.findNode(link.parentNodeId);
    SkeletonNode* child = organism.findNode(link.childNodeId);
    if (parent == nullptr || child == nullptr || !parent->alive || !child->alive) {
      return false;
    }
    child->worldX = parent->worldX + std::sin(link.jointAngle) * link.restLength;
    child->worldZ = parent->worldZ + std::cos(link.jointAngle) * link.restLength;
    child->worldY = parent->worldY;
    placed.insert(link.childNodeId);
    return true;
  };

  bool progress = true;
  while (progress) {
    progress = false;
    for (const SkeletonLink& link : organism.skeletonLinks()) {
      if (placeFromChildToParent(link) || placeFromParentToChild(link)) {
        progress = true;
      }
    }
  }
}

void initializeArticulatedSpawnPose(Organism& organism, const BarrenWorld& world, float cellSize,
                                    float heightScale, float spawnWorldYaw) {
  ensureKinematicRootNodeId(organism);
  // Built from a genome where its genome places its cells: carries a plan, and its cells are not
  // all on one spot (a factory that leaves them there needs the layout below).
  const bool carriesPlan =
      std::any_of(organism.nodes.begin(), organism.nodes.end(),
                  [](const SkeletonNode& node) { return node.plan != nullptr; });
  bool spread = false;
  for (const SkeletonNode& node : organism.nodes) {
    spread = spread || node.worldX != organism.nodes.front().worldX ||
             node.worldZ != organism.nodes.front().worldZ;
  }
  if (carriesPlan && spread) {
    // As a born child (D187): the built pose, turned rigidly to the spawn yaw about the root.
    const SkeletonNode* root = organism.findNode(organism.rootNodeId);
    const float turn = normalizeAngle(normalizeAngle(spawnWorldYaw) - organism.linkFrameYaw);
    if (root != nullptr && turn != 0.0f) {
      const float rx = root->worldX;
      const float rz = root->worldZ;
      const float c = std::cos(turn);
      const float s = std::sin(turn);
      for (SkeletonNode& node : organism.nodes) {
        const float vx = node.worldX - rx;
        const float vz = node.worldZ - rz;
        node.worldX = rx + vx * c + vz * s;
        node.worldZ = rz + vz * c - vx * s;
      }
    }
    resetArticulatedBodyStateAtSpawn(organism, spawnWorldYaw);
    organism.linkFrameYaw = normalizeAngle(spawnWorldYaw);
    refreshNodeHeightsFromTerrain(organism, world, cellSize, heightScale);
    organism.bodyDynamics.jointYawDelta.clear();
    organism.bodyDynamics.jointYawVel.clear();
    organism.adoptKinematicStateFromWorldPose(world, cellSize, heightScale);
    return;
  }
  resetArticulatedBodyStateAtSpawn(organism, spawnWorldYaw);
  reconcileLinkJointAnglesFromSpawnYaw(organism, spawnWorldYaw);
  organism.linkFrameYaw = normalizeAngle(spawnWorldYaw);
  layoutNodesFromSkeletonLinks(organism);
  refreshNodeHeightsFromTerrain(organism, world, cellSize, heightScale);
  updateFreeBoneTips(organism);

  organism.bodyDynamics.jointYawDelta.clear();
  organism.bodyDynamics.jointYawVel.clear();
  organism.kinematicsBirthApplied_ = true;
  organism.kinematicStateRootId_ = organism.rootNodeId;
  organism.kinematicStateGraphKeyValid_ = false;  // recorded by the first body step

  organism.syncKinematicsPose(world, cellSize, heightScale);
}

}  // namespace evolab
