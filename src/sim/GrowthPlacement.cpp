#include "sim/GrowthPlacement.hpp"

#include "sim/AxonBones.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/Genome.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Organism.hpp"
#include "sim/WorldBinding.hpp"

#include "engine/core/collision/NarrowPhase.hpp"
#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <vector>

namespace evolab {

namespace {

namespace col = engine::core::collision;

constexpr std::uint8_t kCellLayer = static_cast<std::uint8_t>(ColliderClass::Cell);
constexpr std::uint8_t kBoneLayer = static_cast<std::uint8_t>(ColliderClass::Bone);

// Overlap deeper than the touch tolerance, at the colliders' end poses.
bool overlaps(const col::Collider& a, const col::Collider& b) {
  const col::CoreSeparation sep = col::coreSeparation(a.kind, a.p0, a.p1, b.kind, b.p0, b.p1);
  return sep.distance < a.radius + b.radius - kContactTouchTolerance;
}

}  // namespace

float frameTurnToWorldDirection(const Organism& organism, std::uint32_t cellId, float turn) {
  return engine::core::kinematics::normalizeAngle(cellLinkToWorldYaw(organism, cellId) +
                                                  organism.linkFrameYaw + turn);
}

bool growthSpotClear(const Organism& organism, std::uint32_t attachId, float x, float z,
                     float cellSize) {
  const SkeletonNode* attach = organism.findNode(attachId);
  if (attach == nullptr) {
    return false;
  }
  const float cellRadius = cellColliderRadius(cellSize);
  // The new cell's key: an id nothing of the body holds, so the response rules treat it as a
  // cell of its own (its bone shares it and the attach cell, nothing else).
  const std::uint32_t newId = organism.freshNodeId();
  const col::Vec2 at{x, z};
  const col::Vec2 from{attach->worldX, attach->worldZ};
  const col::Collider newCell = col::Collider::circle(at, at, cellRadius, 0, newId, kCellLayer);
  const col::Collider newBone =
      col::Collider::capsule(from, at, from, at, kBoneColliderRadius, 0, attachId, newId,
                             kBoneLayer);

  const auto blocked = [&](const col::Collider& existing) {
    return (collidersRespond(newCell, existing) && overlaps(newCell, existing)) ||
           (collidersRespond(newBone, existing) && overlaps(newBone, existing));
  };
  for (const SkeletonNode& node : organism.nodes) {
    const col::Vec2 p{node.worldX, node.worldZ};
    if (blocked(col::Collider::circle(p, p, cellRadius, 0, node.id, kCellLayer))) {
      return false;
    }
  }
  std::vector<BoneSegment> bones;
  collectBoneSegments(organism, bones);
  for (const BoneSegment& bone : bones) {
    const col::Vec2 a{bone.ax, bone.az};
    const col::Vec2 b{bone.bx, bone.bz};
    if (blocked(col::Collider::capsule(a, b, a, b, kBoneColliderRadius, 0, bone.keyA, bone.keyB,
                                       kBoneLayer))) {
      return false;
    }
  }
  return true;
}

bool newCellClear(const Organism& withCell, std::uint32_t newId, float cellSize) {
  const SkeletonNode* cell = withCell.findNode(newId);
  if (cell == nullptr) {
    return false;
  }
  const float cellRadius = cellColliderRadius(cellSize);
  std::vector<col::Collider> mine;
  std::vector<col::Collider> others;
  const col::Vec2 at{cell->worldX, cell->worldZ};
  mine.push_back(col::Collider::circle(at, at, cellRadius, 0, newId, kCellLayer));
  for (const SkeletonNode& node : withCell.nodes) {
    if (node.id != newId) {
      const col::Vec2 p{node.worldX, node.worldZ};
      others.push_back(col::Collider::circle(p, p, cellRadius, 0, node.id, kCellLayer));
    }
  }
  std::vector<BoneSegment> bones;
  collectBoneSegments(withCell, bones);
  for (const BoneSegment& bone : bones) {
    const col::Vec2 a{bone.ax, bone.az};
    const col::Vec2 b{bone.bx, bone.bz};
    const col::Collider capsule = col::Collider::capsule(a, b, a, b, kBoneColliderRadius, 0,
                                                         bone.keyA, bone.keyB, kBoneLayer);
    (bone.keyA == newId || bone.keyB == newId ? mine : others).push_back(capsule);
  }
  for (const col::Collider& m : mine) {
    for (const col::Collider& o : others) {
      if (collidersRespond(m, o) && overlaps(m, o)) {
        return false;
      }
    }
  }
  return true;
}

void socketGrowthSpot(const Organism& organism, std::uint32_t cellId, std::uint8_t socket,
                      float restLength, float& x, float& z) {
  const SkeletonNode* cell = organism.findNode(cellId);
  if (cell == nullptr) {
    x = 0.0f;
    z = 0.0f;
    return;
  }
  // The socket's direction in the cell's own socket frame (D88: a child's cell in its parent's
  // body points its sockets in the child's frame).
  const float direction = frameTurnToWorldDirection(
      organism, cellId, hubSocketAngleRad(cell->socketFrameTurn, socket));
  x = cell->worldX + std::sin(direction) * restLength;
  z = cell->worldZ + std::cos(direction) * restLength;
}

bool socketAvailableForGrowth(const Organism& organism, std::uint32_t cellId, std::uint8_t socket,
                              float restLength, float cellSize) {
  if (socket >= kWorldHubSocketCount || !socketEmpty(organism, cellId, socket)) {
    return false;
  }
  float x = 0.0f;
  float z = 0.0f;
  socketGrowthSpot(organism, cellId, socket, restLength, x, z);
  return growthSpotClear(organism, cellId, x, z, cellSize);
}

float placentaBoneLength(const Organism& organism) {
  const float length = organism.fruiting.cord.restLength;
  return length > 0.0f ? length : nominalBoneLength(kWorldCellSize);
}

bool plannedLayout(const Genome& genome, std::uint32_t anchorId, Organism& out,
                   const PlacentaPlan& placenta) {
  if (genomeLocus(genome, anchorId) == nullptr) {
    return false;
  }
  out = buildBodyFromGenome(genome);
  out.linkFrameYaw = 0.0f;
  out.heading = 0.0f;
  for (SkeletonNode& node : out.nodes) {
    node.worldX = 0.0f;
    node.worldY = 0.0f;
    node.worldZ = 0.0f;
  }
  // Walk the tree from the anchor (the layout of layoutNodesFromSkeletonLinks, from this anchor).
  std::unordered_set<std::uint32_t> placed{anchorId};
  const std::vector<SkeletonLink> tree = out.skeletonLinks();
  for (bool progress = true; progress;) {
    progress = false;
    for (const SkeletonLink& link : tree) {
      const bool hasParent = placed.count(link.parentNodeId) != 0;
      const bool hasChild = placed.count(link.childNodeId) != 0;
      if (hasParent == hasChild) {
        continue;
      }
      SkeletonNode* parent = out.findNode(link.parentNodeId);
      SkeletonNode* child = out.findNode(link.childNodeId);
      if (parent == nullptr || child == nullptr) {
        continue;
      }
      const float dx = std::sin(link.jointAngle) * link.restLength;
      const float dz = std::cos(link.jointAngle) * link.restLength;
      if (hasParent) {
        child->worldX = parent->worldX + dx;
        child->worldZ = parent->worldZ + dz;
        placed.insert(child->id);
      } else {
        parent->worldX = child->worldX - dx;
        parent->worldZ = child->worldZ - dz;
        placed.insert(parent->id);
      }
      progress = true;
    }
  }
  // Keep the anchor's piece only.
  out.nodes.erase(std::remove_if(out.nodes.begin(), out.nodes.end(),
                                 [&](const SkeletonNode& n) { return placed.count(n.id) == 0; }),
                  out.nodes.end());
  out.neuralAxons.erase(std::remove_if(out.neuralAxons.begin(), out.neuralAxons.end(),
                                       [&](const NeuralAxon& a) {
                                         return placed.count(a.srcNodeId) == 0 ||
                                                placed.count(a.dstNodeId) == 0;
                                       }),
                        out.neuralAxons.end());
  out.rootNodeId = anchorId;
  out.kinematicsSkeletonScratchValid_ = false;
  // The factory's placenta, where it is known (natural births): the child grows back from its
  // mouth (D88): its frame follows the cord, its north toward the placenta. So in the genome's
  // frame the placenta is one nominal bone due north (turn 0) of the first-built cell, whatever
  // hub socket the cord leaves, joined to it by its feed axon (a build step places the first cell
  // one nominal bone out from the placenta along the cord, OrganismParthenogenesis.cpp).
  if (placenta.known) {
    std::uint32_t first = 0;
    for (std::uint32_t id : genome.fruiting.buildOrder) {
      if (genomeLocus(genome, id) != nullptr) {
        first = id;
        break;
      }
    }
    const SkeletonNode* firstCell = first != 0 && placed.count(first) != 0 ? out.findNode(first)
                                                                           : nullptr;
    if (firstCell != nullptr) {
      const float north = 0.0f;  // the child frame's turn from the first cell to the placenta
      const float bone = nominalBoneLength(kWorldCellSize);
      SkeletonNode cell;
      cell.id = kPlannedPlacentaId;
      cell.neuron = NeuronType::None;
      cell.alive = true;
      cell.worldX = firstCell->worldX + std::sin(north) * bone;
      cell.worldZ = firstCell->worldZ + std::cos(north) * bone;
      cell.socketTypes = genome.fruiting.placenta.cell.socketTypes;
      out.nodes.push_back(cell);
      NeuralAxon feed = buildAxon(genome.fruiting.placenta.feedAxon, kPlannedPlacentaId, first);
      feed.boneRestLength = bone;
      feed.boneAngle = engine::core::kinematics::normalizeAngle(north + 3.14159265358979323846f);
      feed.boneMuscle = false;
      feed.srcSocket = kNoSocket;
      feed.dstSocket = kNoSocket;
      out.addNeuralAxon(std::move(feed));  // seats its ends: at the first cell, the free socket
                                           // nearest the placenta (ties by the genome's hand)
      out.kinematicsSkeletonScratchValid_ = false;
    }
  }
  return true;
}

bool plannedPlacentaSockets(const Genome& genome, std::uint8_t hubSocket, PlacentaSockets& out) {
  using engine::core::kinematics::normalizeAngle;
  out.cord = kNoSocket;
  out.feed = kNoSocket;
  if (genome.morphology.loci.empty()) {
    return false;
  }
  const Handedness hand = genome.organism.handedness;
  const float cordTurn = hubSocketAngleRad(0.0f, hubSocket);
  bool taken[kWorldHubSocketCount] = {};
  // The cord runs hub -> placenta: at the placenta it leaves back toward the hub.
  out.cord = nearestFreeSocket(normalizeAngle(cordTurn + 3.14159265358979323846f), taken, hand);
  taken[out.cord] = true;
  // The first cell hangs off the placenta along the cord (D89: the only cell the placenta feeds).
  out.feed = nearestFreeSocket(normalizeAngle(cordTurn), taken, hand);
  return true;
}

}  // namespace evolab
