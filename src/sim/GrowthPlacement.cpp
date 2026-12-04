#include "sim/GrowthPlacement.hpp"

#include "sim/AxonBones.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/Genome.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Organism.hpp"
#include "sim/WorldBinding.hpp"

#include "engine/core/collision/NarrowPhase.hpp"
#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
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

// A world direction (atan2(dx, dz)) as a turn in `cellId`'s link frame (the inverse of
// frameTurnToWorldDirection).
float worldDirectionToFrameTurn(const Organism& organism, std::uint32_t cellId,
                                float worldDirection) {
  return engine::core::kinematics::normalizeAngle(
      worldDirection - frameTurnToWorldDirection(organism, cellId, 0.0f));
}

// Room for a new bone between two cells already in the body (the bone half of the growth-room
// rule, GrowthPlacement.hpp: no cell is placed): its capsule overlaps, deeper than the touch
// tolerance, no collider of the body the response rules make solid against it (every other
// cell, dead ones still in the body included; bones of one body never respond to each other,
// D80, and a free-tipped stick touches nothing of its own body, D55).
bool newBoneClear(const Organism& organism, const SkeletonNode& a, const SkeletonNode& b,
                  float cellSize) {
  const col::Vec2 pa{a.worldX, a.worldZ};
  const col::Vec2 pb{b.worldX, b.worldZ};
  const col::Collider bone =
      col::Collider::capsule(pa, pb, pa, pb, kBoneColliderRadius, 0, a.id, b.id,
                             static_cast<std::uint8_t>(ColliderClass::Bone));
  const auto blocks = [&](const col::Collider& other) {
    if (!collidersRespond(bone, other)) {
      return false;
    }
    const col::CoreSeparation sep =
        col::coreSeparation(bone.kind, bone.p0, bone.p1, other.kind, other.p0, other.p1);
    return sep.distance < bone.radius + other.radius - kContactTouchTolerance;
  };
  const float cellRadius = cellColliderRadius(cellSize);
  for (const SkeletonNode& node : organism.nodes) {
    const col::Vec2 p{node.worldX, node.worldZ};
    if (blocks(col::Collider::circle(p, p, cellRadius, 0, node.id,
                                     static_cast<std::uint8_t>(ColliderClass::Cell)))) {
      return false;
    }
  }
  std::vector<BoneSegment> segments;
  collectBoneSegments(organism, segments);
  for (const BoneSegment& s : segments) {
    const col::Vec2 p0{s.ax, s.az};
    const col::Vec2 p1{s.bx, s.bz};
    if (blocks(col::Collider::capsule(p0, p1, p0, p1, kBoneColliderRadius, 0, s.keyA, s.keyB,
                                      static_cast<std::uint8_t>(ColliderClass::Bone)))) {
      return false;
    }
  }
  return true;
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
  // The socket's direction through the cell's own frame (D98).
  const float direction = frameTurnToWorldDirection(
      organism, cellId, socketLinkTurn(cellSocketFrame(*cell), socket));
  x = cell->worldX + std::sin(direction) * restLength;
  z = cell->worldZ + std::cos(direction) * restLength;
}

bool socketAvailableForGrowth(const Organism& organism, std::uint32_t cellId, std::uint8_t socket,
                              float restLength, float cellSize) {
  const SkeletonNode* cell = organism.findNode(cellId);
  if (cell == nullptr || socket >= socketCount(*cell) || !socketEmpty(organism, cellId, socket)) {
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

const FruitingGenes& cellFruitingGenes(const Organism& organism, const SkeletonNode& cell) {
  return cell.plan != nullptr ? cell.plan->fruiting : organism.fruiting;
}

float placentaBoneLength(const Organism& organism, const SkeletonNode& cell) {
  const float length = cellFruitingGenes(organism, cell).cord.restLength;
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
  // Walk the build tree (D177: the program's, else the guess), each cell one planned length out
  // from the cell it grows from, radially along that cell's socket (planBuildAttach; D185, Paul
  // 2026-12-04: a bone grows radially out of its socket, so the geometry the genome describes is
  // where its GROWs place its cells, not where the bones' mean directions would lay a spanning tree;
  // until D185 the layout walked the bone graph's spanning tree, layoutNodesFromSkeletonLinks, as
  // the bones then agreed with the build). Each piece of the tree starts at the origin; the
  // anchor's piece is kept, the anchor at the origin.
  std::unordered_map<std::uint32_t, std::uint32_t> pieceOf;  // locus -> its piece's root
  std::unordered_set<std::uint32_t> placed;
  for (const BuildTreeEdge& edge : genomeBuildTree(genome)) {
    SkeletonNode* cell = out.findNode(edge.locusId);
    if (cell == nullptr) {
      continue;
    }
    const BuildAttach attach =
        edge.parentId == 0
            ? BuildAttach{}
            : planBuildAttach(genome, edge.locusId, [&](std::uint32_t id) -> std::uint32_t {
                return placed.count(id) != 0 ? id : 0u;
              });
    const SkeletonNode* parent = attach.found ? out.findNode(attach.attachNodeId) : nullptr;
    if (parent == nullptr) {
      pieceOf[cell->id] = cell->id;  // a root: at the origin
    } else {
      cell->worldX = parent->worldX + std::sin(attach.turn) * attach.restLength;
      cell->worldZ = parent->worldZ + std::cos(attach.turn) * attach.restLength;
      pieceOf[cell->id] = pieceOf[parent->id];
    }
    placed.insert(cell->id);
  }
  if (placed.count(anchorId) == 0) {
    return false;
  }
  {
    const std::uint32_t piece = pieceOf[anchorId];
    const SkeletonNode* anchor = out.findNode(anchorId);
    const float ax = anchor->worldX;
    const float az = anchor->worldZ;
    for (SkeletonNode& node : out.nodes) {
      if (placed.count(node.id) != 0 && pieceOf[node.id] != piece) {
        placed.erase(node.id);
      }
    }
    for (SkeletonNode& node : out.nodes) {
      node.worldX -= ax;
      node.worldZ -= az;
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
  // mouth (D88): its north points to the placenta. So in the genome's frame the placenta is one
  // feed bone due north (turn 0) of the first-built cell, whatever hub socket the cord leaves,
  // joined to it by its feed axon out of its planned feed socket (a build step places the first
  // cell one feed bone out from the placenta along that socket, OrganismParthenogenesis.cpp).
  PlacentaSockets sockets;
  if (placenta.known && plannedPlacentaSockets(genome, sockets) && sockets.feed != kNoSocket) {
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
      const float bone = placentaFeedLength(genome);
      SkeletonNode cell;
      cell.id = kPlannedPlacentaId;
      cell.neuron = NeuronType::None;
      cell.alive = true;
      cell.worldX = firstCell->worldX + std::sin(north) * bone;
      cell.worldZ = firstCell->worldZ + std::cos(north) * bone;
      cell.socketTypes = genome.fruiting.placenta.cell.socketTypes;
      // The placenta counts from its cord (D98) and the first cell hangs off its feed socket:
      // its frame is turned so that socket points south, from the placenta to the first cell.
      const std::size_t count = socketCount(cell);
      const float feedTurn = socketLocalTurn(sockets.feed, count);
      const SocketFrame unturned{0.0f, genome.organism.handedness, count};
      setCellSocketFrame(cell, SocketFrame{engine::core::kinematics::normalizeAngle(3.14159265358979323846f -
                                                          localToLinkTurn(unturned, feedTurn)),
                                           genome.organism.handedness, count});
      out.nodes.push_back(cell);
      NeuralAxon feed = buildAxon(genome.fruiting.placenta.feedAxon, kPlannedPlacentaId, first);
      feed.boneRestLength = bone;
      feed.boneAngle = feedTurn;  // along its feed socket, in its own frame
      feed.boneMuscle = false;
      feed.srcSocket = sockets.feed;
      feed.dstSocket = kNoSocket;
      out.addNeuralAxon(std::move(feed));  // seats its ends: at the first cell, the free socket
                                           // nearest the placenta (ties by the genome's hand)
      out.kinematicsSkeletonScratchValid_ = false;
    }
  }
  return true;
}

bool plannedPlacentaSockets(const Genome& genome, PlacentaSockets& out) {
  out.cord = kNoSocket;
  out.feed = kNoSocket;
  if (genome.morphology.loci.empty()) {
    return false;
  }
  out = placentaSocketsOf(genome.fruiting);
  return true;
}

PlacentaSockets placentaSocketsOf(const FruitingGenes& factory) {
  // The placenta counts from its cord (D98): the cord ends in its socket 0, its attachment. The
  // feed leaves the socket its plan gives (D122): its feed-axon gene's srcSocket.
  PlacentaSockets out;
  const std::size_t count = socketCount(factory.placenta.cell);
  out.cord = 0;
  const std::uint8_t feed = factory.placenta.feedAxon.srcSocket;
  out.feed = feed < count && feed != out.cord ? feed : kNoSocket;
  return out;
}

std::uint8_t placentaFeedSeedSocket(std::size_t count) {
  // Today's geometry as the seed (D122): the first cell straight along the cord, the free socket
  // nearest the half-turn (socket 4 of 8; an odd count has none exactly opposite: the tie goes
  // along the count).
  SocketMask taken(std::max<std::size_t>(1, count), false);
  taken[0] = true;  // the cord's
  return nearestFreeSocket(3.14159265358979323846f, count, &taken);
}

void seatPlacentaFeed(Genome& genome) {
  const std::size_t count = socketCount(genome.fruiting.placenta.cell);
  std::uint8_t& feed = genome.fruiting.placenta.feedAxon.srcSocket;
  if (feed >= count || feed == 0) {
    feed = placentaFeedSeedSocket(count);
  }
}

float placentaFeedLength(const Genome& genome) {
  const float length = genome.fruiting.placenta.feedAxon.boneRestLength;
  return length > 0.0f ? length : nominalBoneLength(kWorldCellSize);
}

}  // namespace evolab
