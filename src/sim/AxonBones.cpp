#include "sim/AxonBones.hpp"

#include "sim/Chaos.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Organism.hpp"
#include "sim/WorldBinding.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace evolab {

namespace {

using engine::core::kinematics::kPi;
using engine::core::kinematics::normalizeAngle;

std::uint32_t floatBits(float v) {
  std::uint32_t bits = 0;
  std::memcpy(&bits, &v, sizeof(bits));
  return bits;
}

struct Fnv {
  std::uint64_t h = 1469598103934665603ull;
  void add(std::uint64_t v) {
    for (int i = 0; i < 8; ++i) {
      h ^= (v >> (i * 8)) & 0xFFu;
      h *= 1099511628211ull;
    }
  }
};

bool present(const Organism& organism, std::uint32_t id) {
  return id != 0 && organism.findNode(id) != nullptr;
}

float bodyLinkToWorldYaw(const Organism& organism) {
  const float yaw =
      organism.kinematicsBirthApplied_ ? organism.bodyDynamics.rootWorldYaw : organism.heading;
  return normalizeAngle(yaw - organism.linkFrameYaw);
}

// Union-find over node ids (small bodies: linear id lookup).
struct Forest {
  std::vector<std::uint32_t> ids;
  std::vector<std::size_t> parent;
  std::size_t index(std::uint32_t id) {
    for (std::size_t i = 0; i < ids.size(); ++i) {
      if (ids[i] == id) {
        return i;
      }
    }
    ids.push_back(id);
    parent.push_back(parent.size());
    return ids.size() - 1;
  }
  std::size_t root(std::size_t i) {
    while (parent[i] != i) {
      parent[i] = parent[parent[i]];
      i = parent[i];
    }
    return i;
  }
  bool join(std::uint32_t a, std::uint32_t b) {
    const std::size_t ra = root(index(a));
    const std::size_t rb = root(index(b));
    if (ra == rb) {
      return false;
    }
    parent[rb] = ra;
    return true;
  }
};

}  // namespace

float axonBoneDirectionFrom(const NeuralAxon& axon, std::uint32_t fromNodeId) {
  return fromNodeId == axon.srcNodeId ? axon.boneAngle : normalizeAngle(axon.boneAngle + kPi);
}

std::uint8_t boneEndSocket(const NeuralAxon& axon, std::uint32_t nodeId) {
  const float direction = axonBoneDirectionFrom(axon, nodeId);
  float best = 1.0e9f;
  std::uint8_t socket = 0;
  for (std::uint8_t slot = 0; slot < kWorldHubSocketCount; ++slot) {
    const float delta = std::fabs(normalizeAngle(direction - hubSocketAngleRad(0.0f, slot)));
    if (delta < best) {
      best = delta;
      socket = slot;
    }
  }
  return socket;
}

std::uint8_t nearestFreeSocket(float direction, const bool* taken) {
  constexpr float kTieRad = 1.0e-4f;  // engineering tolerance for float round trips of angles
  int best = -1;
  float bestAbs = 0.0f;
  float bestSigned = 0.0f;
  bool anyFree = false;
  for (std::uint8_t slot = 0; slot < kWorldHubSocketCount; ++slot) {
    anyFree = anyFree || !taken[slot];
  }
  for (std::uint8_t slot = 0; slot < kWorldHubSocketCount; ++slot) {
    if (anyFree && taken[slot]) {
      continue;
    }
    const float delta = normalizeAngle(hubSocketAngleRad(0.0f, slot) - direction);
    const float a = std::fabs(delta);
    const bool nearer = best < 0 || a < bestAbs - kTieRad;
    // Equally near: the socket on the negative turn first.
    const bool tieNegative = best >= 0 && std::fabs(a - bestAbs) <= kTieRad && delta < bestSigned;
    if (nearer || tieNegative) {
      best = slot;
      bestAbs = a;
      bestSigned = delta;
    }
  }
  return static_cast<std::uint8_t>(best < 0 ? 0 : best);
}

std::uint8_t axonEndSocket(const NeuralAxon& axon, std::uint32_t nodeId) {
  if (nodeId == axon.srcNodeId) {
    return axon.srcSocket;
  }
  if (nodeId == axon.dstNodeId) {
    return axon.dstSocket;
  }
  return kNoSocket;
}

namespace {

std::uint8_t& endSocketRef(NeuralAxon& axon, bool src) {
  return src ? axon.srcSocket : axon.dstSocket;
}

// Seat the end of `axon` at `nodeId` against the body's other axons (the rule in AxonBones.hpp).
void seatEnd(const Organism& organism, NeuralAxon& axon, bool src) {
  const std::uint32_t nodeId = src ? axon.srcNodeId : axon.dstNodeId;
  const std::uint32_t other = src ? axon.dstNodeId : axon.srcNodeId;
  bool taken[kWorldHubSocketCount] = {};
  for (const NeuralAxon& a : organism.neuralAxons) {
    if (&a == &axon || (a.id != 0 && a.id == axon.id)) {
      continue;
    }
    for (const bool aSrc : {true, false}) {
      const std::uint32_t at = aSrc ? a.srcNodeId : a.dstNodeId;
      const std::uint32_t far = aSrc ? a.dstNodeId : a.srcNodeId;
      const std::uint8_t socket = aSrc ? a.srcSocket : a.dstSocket;
      if (at != nodeId || socket == kNoSocket || socket >= kWorldHubSocketCount) {
        continue;
      }
      if (far == other) {
        endSocketRef(axon, src) = socket;  // the neighbour's socket: twins and reverse axons
        return;
      }
      taken[socket] = true;
    }
  }
  endSocketRef(axon, src) = nearestFreeSocket(axonBoneDirectionFrom(axon, nodeId), taken);
}

}  // namespace

void seatAxonSockets(const Organism& organism, NeuralAxon& axon) {
  if (axon.srcSocket == kNoSocket || axon.srcSocket >= kWorldHubSocketCount) {
    seatEnd(organism, axon, true);
  }
  if (axon.dstSocket == kNoSocket || axon.dstSocket >= kWorldHubSocketCount) {
    seatEnd(organism, axon, false);
  }
}

void reseatAxonEndSocket(const Organism& organism, NeuralAxon& axon, std::uint32_t nodeId) {
  if (nodeId == axon.srcNodeId) {
    axon.srcSocket = kNoSocket;
    seatEnd(organism, axon, true);
  } else if (nodeId == axon.dstNodeId) {
    axon.dstSocket = kNoSocket;
    seatEnd(organism, axon, false);
  }
}

void seatAxonSocketsFromAssembly(Organism& organism) {
  for (NeuralAxon& axon : organism.neuralAxons) {
    axon.srcSocket = kNoSocket;
    axon.dstSocket = kNoSocket;
  }
  for (const SkeletonNode& node : organism.nodes) {
    // This cell's neighbours, each with the rest length and direction of its first axon here.
    struct Neighbour {
      std::uint32_t id = 0;
      float length = 0.0f;
      float direction = 0.0f;
    };
    std::vector<Neighbour> neighbours;
    for (const NeuralAxon& axon : organism.neuralAxons) {
      const bool src = axon.srcNodeId == node.id;
      if (!src && axon.dstNodeId != node.id) {
        continue;
      }
      const std::uint32_t other = src ? axon.dstNodeId : axon.srcNodeId;
      if (other == node.id) {
        continue;
      }
      const auto it = std::find_if(neighbours.begin(), neighbours.end(),
                                   [&](const Neighbour& n) { return n.id == other; });
      const float length = axon.boneRestLength >= 0.0f ? axon.boneRestLength : 0.0f;
      if (it == neighbours.end()) {
        neighbours.push_back({other, length, axonBoneDirectionFrom(axon, node.id)});
      } else {
        it->length = std::min(it->length, length);
      }
    }
    std::stable_sort(neighbours.begin(), neighbours.end(),
                     [](const Neighbour& a, const Neighbour& b) {
                       return a.length != b.length ? a.length < b.length : a.id < b.id;
                     });
    bool taken[kWorldHubSocketCount] = {};
    for (const Neighbour& n : neighbours) {
      const std::uint8_t socket = nearestFreeSocket(n.direction, taken);
      taken[socket] = true;
      for (NeuralAxon& axon : organism.neuralAxons) {
        if (axon.srcNodeId == node.id && axon.dstNodeId == n.id) {
          axon.srcSocket = socket;
        }
        if (axon.dstNodeId == node.id && axon.srcNodeId == n.id) {
          axon.dstSocket = socket;
        }
      }
    }
  }
}

bool socketEmpty(const Organism& organism, std::uint32_t nodeId, std::uint8_t socket) {
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if ((axon.srcNodeId == nodeId && axon.srcSocket == socket) ||
        (axon.dstNodeId == nodeId && axon.dstSocket == socket)) {
      return false;
    }
  }
  return true;
}

std::uint64_t boneGraphFingerprint(const Organism& organism) {
  Fnv f;
  f.add(organism.nodes.size());
  for (const SkeletonNode& node : organism.nodes) {
    f.add(node.id);
  }
  f.add(organism.neuralAxons.size());
  for (const NeuralAxon& axon : organism.neuralAxons) {
    f.add((static_cast<std::uint64_t>(axon.srcNodeId) << 32) | axon.dstNodeId);
    f.add((static_cast<std::uint64_t>(axon.uncappedNodeId) << 32) |
          (axon.cord ? 2u : 0u) | (axon.boneMuscle ? 1u : 0u));
    f.add((static_cast<std::uint64_t>(floatBits(axon.boneRestLength)) << 32) |
          floatBits(axon.boneAngle));
  }
  f.add(floatBits(organism.linkFrameYaw));
  return f.h;
}

void buildBoneGraph(const Organism& organism, std::vector<SkeletonLink>& pairs,
                    std::vector<SkeletonLink>& tree) {
  pairs.clear();
  tree.clear();
  // Pairs in the order of their first axon; each with the indices of its axons.
  struct Pair {
    std::uint32_t lo = 0;
    std::uint32_t hi = 0;
    std::vector<std::size_t> axons;
  };
  std::vector<Pair> found;
  for (std::size_t i = 0; i < organism.neuralAxons.size(); ++i) {
    const NeuralAxon& axon = organism.neuralAxons[i];
    if (axon.srcNodeId == axon.dstNodeId || !present(organism, axon.srcNodeId) ||
        !present(organism, axon.dstNodeId)) {
      continue;  // a free tip (no cell at the open end) is a stick, not an edge
    }
    const std::uint32_t lo = std::min(axon.srcNodeId, axon.dstNodeId);
    const std::uint32_t hi = std::max(axon.srcNodeId, axon.dstNodeId);
    auto it = std::find_if(found.begin(), found.end(),
                           [&](const Pair& p) { return p.lo == lo && p.hi == hi; });
    if (it == found.end()) {
      found.push_back({lo, hi, {}});
      it = found.end() - 1;
    }
    it->axons.push_back(i);
  }

  for (const Pair& pair : found) {
    // Seated bones only; a pair whose bones are all unseated takes the nominal bone.
    std::vector<const NeuralAxon*> bones;
    for (std::size_t i : pair.axons) {
      if (organism.neuralAxons[i].boneRestLength >= 0.0f) {
        bones.push_back(&organism.neuralAxons[i]);
      }
    }
    const NeuralAxon& first = organism.neuralAxons[pair.axons.front()];
    SkeletonLink link;
    link.axonCount = static_cast<int>(pair.axons.size());
    for (std::size_t i : pair.axons) {
      const NeuralAxon& axon = organism.neuralAxons[i];
      link.muscleBundle = link.muscleBundle || (axon.boneMuscle && !axon.cord);
    }
    if (bones.empty()) {
      link.parentNodeId = first.srcNodeId;
      link.childNodeId = first.dstNodeId;
      link.restLength = nominalBoneLength(kWorldCellSize);
      link.jointAngle = normalizeAngle(organism.linkFrameYaw + first.boneAngle);
      pairs.push_back(link);
      continue;
    }
    // Orientation: the first bone pointing within a quarter turn of forward, else the first.
    const NeuralAxon* ref = bones.front();
    for (const NeuralAxon* bone : bones) {
      if (std::fabs(normalizeAngle(bone->boneAngle)) <= 0.5f * kPi) {
        ref = bone;
        break;
      }
    }
    link.parentNodeId = ref->srcNodeId;
    link.childNodeId = ref->dstNodeId;
    const float refAngle = ref->boneAngle;
    const float refLength = ref->boneRestLength;
    float sumTurn = 0.0f;
    float sumLength = 0.0f;
    for (const NeuralAxon* bone : bones) {
      float turn = normalizeAngle(axonBoneDirectionFrom(*bone, link.parentNodeId) - refAngle);
      if (std::fabs(turn) < kBoneAngleSnapRad) {
        turn = 0.0f;
      }
      sumTurn += turn;
      sumLength += bone->boneRestLength - refLength;
    }
    const float n = static_cast<float>(bones.size());
    // Agreeing bones keep the exact value (no re-normalisation).
    const float offset = sumTurn == 0.0f ? refAngle : normalizeAngle(refAngle + sumTurn / n);
    link.restLength = sumLength == 0.0f ? refLength : refLength + sumLength / n;
    link.jointAngle = normalizeAngle(organism.linkFrameYaw + offset);
    pairs.push_back(link);
  }

  // Minimum spanning tree by mean rest length (Kruskal; ties keep first-axon order).
  std::vector<std::size_t> order(pairs.size());
  std::iota(order.begin(), order.end(), 0u);
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    return pairs[a].restLength < pairs[b].restLength;
  });
  Forest forest;
  for (std::size_t index : order) {
    pairs[index].inTree = forest.join(pairs[index].parentNodeId, pairs[index].childNodeId);
  }
  for (const SkeletonLink& link : pairs) {
    if (link.inTree) {
      tree.push_back(link);
    }
  }
}

float cellLinkToWorldYaw(const Organism& organism, std::uint32_t nodeId) {
  const SkeletonNode* cell = organism.findNode(nodeId);
  if (cell == nullptr) {
    return bodyLinkToWorldYaw(organism);
  }
  float sumSin = 0.0f;
  float sumCos = 0.0f;
  for (const SkeletonLink& link : organism.skeletonLinks()) {
    const bool asParent = link.parentNodeId == nodeId;
    if (!asParent && link.childNodeId != nodeId) {
      continue;
    }
    const SkeletonNode* other = organism.findNode(asParent ? link.childNodeId : link.parentNodeId);
    if (other == nullptr) {
      continue;
    }
    const float dx = other->worldX - cell->worldX;
    const float dz = other->worldZ - cell->worldZ;
    if (dx * dx + dz * dz <= 1.0e-10f) {
      continue;
    }
    const float authored = asParent ? link.jointAngle : link.jointAngle + kPi;
    const float turn = std::atan2(dx, dz) - authored;
    sumSin += std::sin(turn);
    sumCos += std::cos(turn);
  }
  if (sumSin * sumSin + sumCos * sumCos <= 1.0e-12f) {
    return bodyLinkToWorldYaw(organism);
  }
  return std::atan2(sumSin, sumCos);
}

bool axonHasFreeTip(const Organism& organism, const NeuralAxon& axon) {
  if (axon.uncappedNodeId == 0 || present(organism, axon.uncappedNodeId)) {
    return false;
  }
  const std::uint32_t live =
      axon.uncappedNodeId == axon.srcNodeId ? axon.dstNodeId : axon.srcNodeId;
  return present(organism, live);
}

bool freeBoneTipPose(const Organism& organism, const NeuralAxon& axon, float& x, float& z) {
  if (!axonHasFreeTip(organism, axon)) {
    return false;
  }
  const std::uint32_t liveId =
      axon.uncappedNodeId == axon.srcNodeId ? axon.dstNodeId : axon.srcNodeId;
  const SkeletonNode* live = organism.findNode(liveId);
  const float length =
      axon.boneRestLength >= 0.0f ? axon.boneRestLength : nominalBoneLength(kWorldCellSize);
  const float direction = organism.linkFrameYaw + axonBoneDirectionFrom(axon, liveId) +
                          cellLinkToWorldYaw(organism, liveId);
  x = live->worldX + std::sin(direction) * length;
  z = live->worldZ + std::cos(direction) * length;
  return true;
}

void updateFreeBoneTips(Organism& organism) {
  for (NeuralAxon& axon : organism.neuralAxons) {
    float x = 0.0f;
    float z = 0.0f;
    if (freeBoneTipPose(organism, axon, x, z)) {
      axon.uncappedWorldX = x;
      axon.uncappedWorldZ = z;
    }
  }
}

bool openBoneEndSegment(const Organism& organism, const NeuralAxon& axon, float& x0, float& z0,
                        float& x1, float& z1) {
  if (axon.uncappedNodeId == 0) {
    return false;
  }
  const std::uint32_t liveId =
      axon.uncappedNodeId == axon.srcNodeId ? axon.dstNodeId : axon.srcNodeId;
  const SkeletonNode* live = organism.findNode(liveId);
  if (live == nullptr) {
    return false;
  }
  if (freeBoneTipPose(organism, axon, x1, z1)) {
    x0 = live->worldX;
    z0 = live->worldZ;
    return true;
  }
  const SkeletonNode* end = organism.findNode(axon.uncappedNodeId);
  if (end == nullptr) {
    return false;
  }
  x1 = end->worldX;
  z1 = end->worldZ;
  // Breadth first over the tree from the open end to the live cell: the first step is the edge.
  const std::vector<SkeletonLink>& tree = organism.skeletonLinks();
  std::vector<std::uint32_t> ids{end->id};
  std::vector<std::uint32_t> firstStep{0u};
  std::uint32_t step = 0;
  for (std::size_t k = 0; k < ids.size() && step == 0; ++k) {
    for (const SkeletonLink& link : tree) {
      std::uint32_t next = 0;
      if (link.parentNodeId == ids[k]) {
        next = link.childNodeId;
      } else if (link.childNodeId == ids[k]) {
        next = link.parentNodeId;
      } else {
        continue;
      }
      if (std::find(ids.begin(), ids.end(), next) != ids.end()) {
        continue;
      }
      ids.push_back(next);
      firstStep.push_back(k == 0 ? next : firstStep[k]);
      if (next == liveId) {
        step = firstStep.back();
        break;
      }
    }
  }
  const SkeletonNode* from = step != 0 ? organism.findNode(step) : live;
  x0 = from->worldX;
  z0 = from->worldZ;
  return true;
}

void collectBoneSegments(const Organism& organism, std::vector<BoneSegment>& out) {
  out.clear();
  for (const SkeletonLink& link : organism.skeletonLinks()) {
    const SkeletonNode* a = organism.findNode(link.parentNodeId);
    const SkeletonNode* b = organism.findNode(link.childNodeId);
    if (a == nullptr || b == nullptr) {
      continue;
    }
    out.push_back({a->id, b->id, 0u, a->worldX, a->worldZ, b->worldX, b->worldZ});
  }
  for (const NeuralAxon& axon : organism.neuralAxons) {
    float x = 0.0f;
    float z = 0.0f;
    if (!freeBoneTipPose(organism, axon, x, z)) {
      continue;
    }
    const std::uint32_t liveId =
        axon.uncappedNodeId == axon.srcNodeId ? axon.dstNodeId : axon.srcNodeId;
    const SkeletonNode* live = organism.findNode(liveId);
    out.push_back({liveId, 0u, axon.id, live->worldX, live->worldZ, x, z});
  }
}

void seatAxonBone(const Organism& organism, NeuralAxon& axon) {
  if (axon.boneRestLength >= 0.0f) {
    return;
  }
  axon.boneMuscle = false;
  const std::uint32_t lo = std::min(axon.srcNodeId, axon.dstNodeId);
  const std::uint32_t hi = std::max(axon.srcNodeId, axon.dstNodeId);
  for (const SkeletonLink& link : organism.bonePairs()) {
    if (std::min(link.parentNodeId, link.childNodeId) != lo ||
        std::max(link.parentNodeId, link.childNodeId) != hi) {
      continue;
    }
    // A twin of the pair's bones: their mean.
    axon.boneRestLength = link.restLength;
    const float offset = normalizeAngle(link.jointAngle - organism.linkFrameYaw);
    axon.boneAngle = link.parentNodeId == axon.srcNodeId ? offset : normalizeAngle(offset + kPi);
    return;
  }
  const SkeletonNode* src = organism.findNode(axon.srcNodeId);
  const SkeletonNode* dst = organism.findNode(axon.dstNodeId);
  axon.boneRestLength = nominalBoneLength(kWorldCellSize);
  axon.boneAngle = 0.0f;
  if (src == nullptr || dst == nullptr) {
    return;
  }
  const float dx = dst->worldX - src->worldX;
  const float dz = dst->worldZ - src->worldZ;
  const float distance = std::hypot(dx, dz);
  if (distance <= 1.0e-5f) {
    return;
  }
  axon.boneRestLength = distance;
  axon.boneAngle = normalizeAngle(std::atan2(dx, dz) - organism.linkFrameYaw -
                                  cellLinkToWorldYaw(organism, axon.srcNodeId));
}

void seatAxonBonesFromAssembly(Organism& organism) {
  struct Authored {
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    float length = 0.0f;
    float offset = 0.0f;  // a -> b, a turn from the link frame
    bool muscle = false;
  };
  std::vector<Authored> bones;
  for (const StemChainRecord& r : organism.stemAssembly.chains) {
    bones.push_back({r.parentNodeId, r.childNodeId,
                     r.restLength > 0.0f ? r.restLength : nominalBoneLength(kWorldCellSize),
                     r.segmentAngleOffset, r.muscleBundle});
  }
  for (const StemBindRecord& r : organism.stemAssembly.binds) {
    bones.push_back({r.hubNodeId, r.peripheralNodeId,
                     r.restLength > 0.0f ? r.restLength : nominalBoneLength(kWorldCellSize),
                     hubSocketAngleRad(0.0f, r.hubSlot), r.muscleBundle});
  }
  for (NeuralAxon& axon : organism.neuralAxons) {
    bool seated = false;
    for (const Authored& bone : bones) {
      if (bone.a == axon.srcNodeId && bone.b == axon.dstNodeId) {
        axon.boneAngle = bone.offset;
      } else if (bone.b == axon.srcNodeId && bone.a == axon.dstNodeId) {
        axon.boneAngle = normalizeAngle(bone.offset + kPi);
      } else {
        continue;
      }
      axon.boneRestLength = bone.length;
      axon.boneMuscle = bone.muscle;
      seated = true;
      break;
    }
    if (seated) {
      continue;
    }
    // Not a recorded pair: the straight line between the cells at rest, composed along the
    // recorded bones (breadth first from the source).
    std::vector<std::uint32_t> ids{axon.srcNodeId};
    std::vector<float> vx{0.0f};
    std::vector<float> vz{0.0f};
    bool reached = false;
    float rx = 0.0f;
    float rz = 0.0f;
    for (std::size_t k = 0; k < ids.size() && !reached; ++k) {
      for (const Authored& bone : bones) {
        std::uint32_t next = 0;
        float direction = 0.0f;
        if (bone.a == ids[k]) {
          next = bone.b;
          direction = bone.offset;
        } else if (bone.b == ids[k]) {
          next = bone.a;
          direction = bone.offset + kPi;
        } else {
          continue;
        }
        if (std::find(ids.begin(), ids.end(), next) != ids.end()) {
          continue;
        }
        ids.push_back(next);
        vx.push_back(vx[k] + std::sin(direction) * bone.length);
        vz.push_back(vz[k] + std::cos(direction) * bone.length);
        if (next == axon.dstNodeId) {
          reached = true;
          rx = vx.back();
          rz = vz.back();
          break;
        }
      }
    }
    axon.boneMuscle = false;
    if (reached && rx * rx + rz * rz > 1.0e-10f) {
      axon.boneRestLength = std::hypot(rx, rz);
      axon.boneAngle = std::atan2(rx, rz);
    } else {
      axon.boneRestLength = nominalBoneLength(kWorldCellSize);
      axon.boneAngle = 0.0f;
    }
  }
  // Every end in its socket, by the gen-0 batch rule (push v2, D57).
  seatAxonSocketsFromAssembly(organism);
}

// --- Organism's cached view ---------------------------------------------------------------

namespace {

void refreshBoneGraph(const Organism& organism) {
  const std::uint64_t key = boneGraphFingerprint(organism);
  if (organism.boneGraphValid_ && organism.boneGraphKey_ == key) {
    return;
  }
  buildBoneGraph(organism, organism.boneGraphPairs_, organism.boneGraphTree_);
  organism.boneGraphKey_ = key;
  organism.boneGraphValid_ = true;
}

}  // namespace

const std::vector<SkeletonLink>& Organism::skeletonLinks() const {
  refreshBoneGraph(*this);
  return boneGraphTree_;
}

const std::vector<SkeletonLink>& Organism::bonePairs() const {
  refreshBoneGraph(*this);
  return boneGraphPairs_;
}

}  // namespace evolab
