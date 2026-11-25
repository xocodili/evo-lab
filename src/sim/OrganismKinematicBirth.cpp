#include "sim/OrganismKinematicBirth.hpp"

#include "engine/core/kinematics/Math.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/StemBinding.hpp"
#include "sim/WaterColumn.hpp"
#include "sim/WorldBinding.hpp"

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

// Link angles are directions in the link frame (linkFrameYaw + body-frame offset). Birth moves
// the frame to the spawn yaw: record-backed bones are rebuilt from their record's offset; any
// other bone (factory test morphologies) keeps its offset from the frame it was written in.
void reconcileLinkJointAnglesFromSpawnYaw(Organism& organism, float spawnWorldYaw) {
  const float yaw = normalizeAngle(spawnWorldYaw);
  const float previousFrameYaw = organism.linkFrameYaw;
  for (SkeletonLink& link : organism.links) {
    bool matched = false;
    for (const StemChainRecord& record : organism.stemAssembly.chains) {
      if (record.parentNodeId != link.parentNodeId || record.childNodeId != link.childNodeId) {
        continue;
      }
      link.jointAngle = normalizeAngle(yaw + record.segmentAngleOffset);
      matched = true;
      break;
    }
    if (matched) {
      continue;
    }
    for (const StemBindRecord& record : organism.stemAssembly.binds) {
      if (record.hubNodeId != link.parentNodeId || record.peripheralNodeId != link.childNodeId) {
        continue;
      }
      link.jointAngle = hubSocketAngleRad(yaw, record.hubSlot);
      matched = true;
      break;
    }
    if (!matched) {
      link.jointAngle = normalizeAngle(yaw + (link.jointAngle - previousFrameYaw));
    }
  }
}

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
    for (const SkeletonLink& link : organism.links) {
      if (placeFromChildToParent(link) || placeFromParentToChild(link)) {
        progress = true;
      }
    }
  }
}

void initializeArticulatedSpawnPose(Organism& organism, const BarrenWorld& world, float cellSize,
                                    float heightScale, float spawnWorldYaw) {
  ensureKinematicRootNodeId(organism);
  resetArticulatedBodyStateAtSpawn(organism, spawnWorldYaw);
  reconcileLinkJointAnglesFromSpawnYaw(organism, spawnWorldYaw);
  organism.linkFrameYaw = normalizeAngle(spawnWorldYaw);
  layoutNodesFromSkeletonLinks(organism);
  refreshNodeHeightsFromTerrain(organism, world, cellSize, heightScale);

  organism.bodyDynamics.jointYawDelta.clear();
  organism.bodyDynamics.jointYawVel.clear();
  organism.kinematicsBirthApplied_ = true;

  organism.syncKinematicsPose(world, cellSize, heightScale);
}

}  // namespace evolab
