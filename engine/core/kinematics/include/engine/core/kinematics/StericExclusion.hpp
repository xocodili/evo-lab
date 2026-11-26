#pragma once

#include "engine/core/kinematics/BoneDistanceConstraint.hpp"
#include "engine/core/kinematics/KinematicNodeLookup.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace engine::core::kinematics {

// Steric exclusion (excluded volume) for planar node bodies: two nodes may not sit closer than
// minDistance, centre to centre. Resolved like BoneDistanceConstraint: a hard position-based
// projection, no stiffness. minDistance is geometry the caller derives (e.g. one node diameter);
// 0 turns the constraint off.

namespace steric_detail {

// Push a and b apart along their separation to exactly minDistance. Weights are inverse-mass
// shares (0 = pinned). Coincident nodes separate along +X / -X (deterministic, by argument order).
template <typename NodeLike>
bool projectPair(NodeLike& a, NodeLike& b, float weightA, float weightB, float minDistance) {
  const float weightSum = weightA + weightB;
  if (weightSum <= 0.0f) {
    return false;
  }
  const float dx = b.worldX - a.worldX;
  const float dz = b.worldZ - a.worldZ;
  const float distSq = dx * dx + dz * dz;
  if (distSq >= minDistance * minDistance) {
    return false;
  }
  const float dist = std::sqrt(distSq);
  if (dist <= 1.0e-6f) {
    a.worldX -= minDistance * (weightA / weightSum);
    b.worldX += minDistance * (weightB / weightSum);
    return true;
  }
  const float overlap = minDistance - dist;
  const float nx = dx / dist;
  const float nz = dz / dist;
  const float shareA = weightA / weightSum;
  const float shareB = weightB / weightSum;
  a.worldX -= nx * overlap * shareA;
  a.worldZ -= nz * overlap * shareA;
  b.worldX += nx * overlap * shareB;
  b.worldZ += nz * overlap * shareB;
  return true;
}

}  // namespace steric_detail

struct StericExclusionParams {
  float minDistance = 0.0f;
  std::uint32_t pinnedNodeId = 0;
  bool hasPinnedNode = false;
};

// One projection sweep over every pair of nodes in one skeleton (adjacent and non-adjacent).
// O(n^2) in the body's joint count, which is small; meant to run inside the bone-constraint
// iterations so rest lengths and exclusion are solved together. Returns pairs corrected.
template <typename NodeLike, std::size_t Extent>
int projectBodyStericExclusion(const KinematicSkeleton& skeleton, std::span<NodeLike, Extent> nodes,
                               const NodeSpanIndex<NodeLike>& nodeIndex,
                               const StericExclusionParams& params) {
  if (!skeleton.valid() || params.minDistance <= 0.0f) {
    return 0;
  }
  int corrected = 0;
  const std::size_t jointCount = skeleton.jointCount();
  for (std::size_t i = 0; i < jointCount; ++i) {
    const std::uint32_t idA = skeleton.joint(i).nodeId;
    const std::size_t indexA = nodeIndex.indexOf(idA);
    if (indexA == kInvalidNodeSpanIndex) {
      continue;
    }
    const float weightA = params.hasPinnedNode && idA == params.pinnedNodeId ? 0.0f : 1.0f;
    for (std::size_t j = i + 1; j < jointCount; ++j) {
      const std::uint32_t idB = skeleton.joint(j).nodeId;
      const std::size_t indexB = nodeIndex.indexOf(idB);
      if (indexB == kInvalidNodeSpanIndex) {
        continue;
      }
      const float weightB = params.hasPinnedNode && idB == params.pinnedNodeId ? 0.0f : 1.0f;
      if (steric_detail::projectPair(nodes[indexA], nodes[indexB], weightA, weightB,
                                     params.minDistance)) {
        ++corrected;
      }
    }
  }
  return corrected;
}

template <typename NodeLike, std::size_t Extent>
int projectBodyStericExclusion(const KinematicSkeleton& skeleton, std::span<NodeLike, Extent> nodes,
                               const StericExclusionParams& params) {
  const NodeSpanIndex<NodeLike> nodeIndex(nodes);
  return projectBodyStericExclusion(skeleton, nodes, nodeIndex, params);
}

// Rest lengths and excluded volume as one position-level solve: each iteration sweeps the
// bones, then the node pairs, so neither undoes the other and exclusion has the last word.
// boneParams supplies the iteration count (and the pin, which stericParams should share).
template <typename NodeLike, std::size_t Extent>
bool solveBonesWithStericExclusion(const KinematicSkeleton& skeleton,
                                   std::span<NodeLike, Extent> nodes,
                                   const NodeSpanIndex<NodeLike>& nodeIndex,
                                   const BoneDistanceConstraintParams& boneParams,
                                   const StericExclusionParams& stericParams, bool solveBones) {
  if (!skeleton.valid()) {
    return false;
  }
  const bool solveSteric = stericParams.minDistance > 0.0f;
  const int iterations = std::max(1, boneParams.iterationCount);
  for (int iteration = 0; iteration < iterations; ++iteration) {
    if (solveBones &&
        !bone_distance_detail::projectBoneDistanceSweep(skeleton, nodes, nodeIndex, boneParams)) {
      return false;
    }
    const int corrected =
        solveSteric ? projectBodyStericExclusion(skeleton, nodes, nodeIndex, stericParams) : 0;
    if (!solveBones && corrected == 0) {
      break;
    }
  }
  // A jammed body (several cells bound to one spot) can leave the joint solve at a compromise
  // that violates both: the exclusion is hard, so finish with exclusion-only sweeps (a bone may
  // then end the step stretched; the next FK restores its length).
  if (solveSteric && solveBones) {
    for (int iteration = 0; iteration < iterations; ++iteration) {
      if (projectBodyStericExclusion(skeleton, nodes, nodeIndex, stericParams) == 0) {
        break;
      }
    }
  }
  return true;
}

// A node of some body, for the cross-body pass. Nodes of the same body never interact here
// (their exclusion is the body's own solve).
template <typename NodeLike>
struct StericParticle {
  NodeLike* node = nullptr;
  std::uint32_t body = 0;
};

// Reusable workspace for the cross-body broad phase (no per-tick heap churn once sized).
struct StericBroadPhaseScratch {
  std::vector<std::uint32_t> cellOfParticle;
  std::vector<std::uint32_t> bucketStart;
  std::vector<std::uint32_t> bucketEntries;
  std::vector<std::uint32_t> pairA;
  std::vector<std::uint32_t> pairB;
  std::vector<std::uint32_t> bodyBegin;  // rigid response: particle range per body
  std::vector<std::uint32_t> bodyEnd;
};

struct CrossBodyStericParams {
  float minDistance = 0.0f;
  int iterationCount = 1;
};

namespace steric_detail {

inline std::uint32_t hashCell(std::int32_t cx, std::int32_t cz, std::uint32_t mask) {
  const std::uint32_t h = static_cast<std::uint32_t>(cx) * 73856093u ^
                          static_cast<std::uint32_t>(cz) * 19349663u;
  return h & mask;
}

inline std::int32_t cellCoord(float v, float cellSize) {
  return static_cast<std::int32_t>(std::floor(v / cellSize));
}

}  // namespace steric_detail

// Cross-body broad phase: spatial hash (grid cell = minDistance, counting sort into a
// power-of-two bucket table, 3x3 neighbourhood). Writes every pair of nodes of different bodies
// closer than minDistance into scratch.pairA / pairB. O(n) average in the particle count.
template <typename NodeLike>
std::size_t collectCrossBodyStericContacts(std::span<StericParticle<NodeLike>> particles,
                                           float minDistance, StericBroadPhaseScratch& scratch) {
  scratch.pairA.clear();
  scratch.pairB.clear();
  const float d = minDistance;
  const std::size_t n = particles.size();
  if (d <= 0.0f || n < 2) {
    return 0;
  }

  std::uint32_t tableSize = 1;
  while (tableSize < 2 * n) {
    tableSize <<= 1;
  }
  const std::uint32_t mask = tableSize - 1;

  scratch.cellOfParticle.resize(n);
  scratch.bucketStart.assign(static_cast<std::size_t>(tableSize) + 1, 0u);
  scratch.bucketEntries.resize(n);
  for (std::size_t i = 0; i < n; ++i) {
    const NodeLike& node = *particles[i].node;
    const std::uint32_t bucket = steric_detail::hashCell(
        steric_detail::cellCoord(node.worldX, d), steric_detail::cellCoord(node.worldZ, d), mask);
    scratch.cellOfParticle[i] = bucket;
    ++scratch.bucketStart[bucket + 1];
  }
  for (std::uint32_t b = 0; b < tableSize; ++b) {
    scratch.bucketStart[b + 1] += scratch.bucketStart[b];
  }
  {
    std::vector<std::uint32_t>& cursor = scratch.pairA;  // borrowed; cleared again below
    cursor.assign(scratch.bucketStart.begin(), scratch.bucketStart.end() - 1);
    for (std::size_t i = 0; i < n; ++i) {
      scratch.bucketEntries[cursor[scratch.cellOfParticle[i]]++] = static_cast<std::uint32_t>(i);
    }
    cursor.clear();
  }

  const float dSq = d * d;
  for (std::size_t i = 0; i < n; ++i) {
    const NodeLike& a = *particles[i].node;
    const std::int32_t cx = steric_detail::cellCoord(a.worldX, d);
    const std::int32_t cz = steric_detail::cellCoord(a.worldZ, d);
    std::uint32_t seen[9];
    int seenCount = 0;
    for (std::int32_t ox = -1; ox <= 1; ++ox) {
      for (std::int32_t oz = -1; oz <= 1; ++oz) {
        const std::uint32_t bucket = steric_detail::hashCell(cx + ox, cz + oz, mask);
        if (std::find(seen, seen + seenCount, bucket) != seen + seenCount) {
          continue;  // two neighbour cells hashed to one bucket: visit it once
        }
        seen[seenCount++] = bucket;
        for (std::uint32_t e = scratch.bucketStart[bucket]; e < scratch.bucketStart[bucket + 1];
             ++e) {
          const std::uint32_t j = scratch.bucketEntries[e];
          if (j <= i || particles[j].body == particles[i].body) {
            continue;
          }
          const NodeLike& b = *particles[j].node;
          const float dx = b.worldX - a.worldX;
          const float dz = b.worldZ - a.worldZ;
          if (dx * dx + dz * dz < dSq) {
            scratch.pairA.push_back(static_cast<std::uint32_t>(i));
            scratch.pairB.push_back(j);
          }
        }
      }
    }
  }
  return scratch.pairA.size();
}

// One Gauss-Seidel sweep over the contacts collectCrossBodyStericContacts found. Both nodes of a
// pair move by half the overlap. Returns pairs corrected; bodies of moved nodes are flagged in
// bodyTouched when it is given (indexed by StericParticle::body).
template <typename NodeLike>
int projectCrossBodyStericContacts(std::span<StericParticle<NodeLike>> particles,
                                   float minDistance, const StericBroadPhaseScratch& scratch,
                                   std::vector<bool>* bodyTouched = nullptr) {
  int corrected = 0;
  for (std::size_t p = 0; p < scratch.pairA.size(); ++p) {
    StericParticle<NodeLike>& a = particles[scratch.pairA[p]];
    StericParticle<NodeLike>& b = particles[scratch.pairB[p]];
    if (!steric_detail::projectPair(*a.node, *b.node, 1.0f, 1.0f, minDistance)) {
      continue;
    }
    ++corrected;
    if (bodyTouched != nullptr) {
      if (a.body < bodyTouched->size()) {
        (*bodyTouched)[a.body] = true;
      }
      if (b.body < bodyTouched->size()) {
        (*bodyTouched)[b.body] = true;
      }
    }
  }
  return corrected;
}

// Rigid response: one Gauss-Seidel sweep over the contacts in which each contact moves the two
// bodies it joins as wholes (every node of each body by the same translation), so a contact never
// changes a body's own shape. The overlap is shared by inverse node count (a body's mass is its
// node count). Requires each body's particles to be contiguous in the span. Returns pairs corrected.
template <typename NodeLike>
int projectCrossBodyStericContactsRigid(std::span<StericParticle<NodeLike>> particles,
                                        float minDistance, StericBroadPhaseScratch& scratch,
                                        std::vector<bool>* bodyTouched = nullptr) {
  std::uint32_t bodyCount = 0;
  for (const StericParticle<NodeLike>& particle : particles) {
    bodyCount = std::max(bodyCount, particle.body + 1);
  }
  scratch.bodyBegin.assign(bodyCount, 0u);
  scratch.bodyEnd.assign(bodyCount, 0u);
  for (std::uint32_t i = static_cast<std::uint32_t>(particles.size()); i-- > 0;) {
    scratch.bodyBegin[particles[i].body] = i;
  }
  for (std::uint32_t i = 0; i < particles.size(); ++i) {
    scratch.bodyEnd[particles[i].body] = i + 1;
  }

  int corrected = 0;
  const float dSq = minDistance * minDistance;
  for (std::size_t p = 0; p < scratch.pairA.size(); ++p) {
    const StericParticle<NodeLike>& a = particles[scratch.pairA[p]];
    const StericParticle<NodeLike>& b = particles[scratch.pairB[p]];
    float dx = b.node->worldX - a.node->worldX;
    float dz = b.node->worldZ - a.node->worldZ;
    const float distSq = dx * dx + dz * dz;
    if (distSq >= dSq) {
      continue;
    }
    const float dist = std::sqrt(distSq);
    if (dist <= 1.0e-6f) {
      dx = 1.0f;  // coincident: separate along +X (deterministic)
      dz = 0.0f;
    } else {
      dx /= dist;
      dz /= dist;
    }
    const float overlap = minDistance - dist;
    const float countA = static_cast<float>(scratch.bodyEnd[a.body] - scratch.bodyBegin[a.body]);
    const float countB = static_cast<float>(scratch.bodyEnd[b.body] - scratch.bodyBegin[b.body]);
    const float invA = 1.0f / std::max(1.0f, countA);
    const float invB = 1.0f / std::max(1.0f, countB);
    const float shareA = overlap * invA / (invA + invB);
    const float shareB = overlap * invB / (invA + invB);
    for (std::uint32_t i = scratch.bodyBegin[a.body]; i < scratch.bodyEnd[a.body]; ++i) {
      particles[i].node->worldX -= dx * shareA;
      particles[i].node->worldZ -= dz * shareA;
    }
    for (std::uint32_t i = scratch.bodyBegin[b.body]; i < scratch.bodyEnd[b.body]; ++i) {
      particles[i].node->worldX += dx * shareB;
      particles[i].node->worldZ += dz * shareB;
    }
    ++corrected;
    if (bodyTouched != nullptr) {
      if (a.body < bodyTouched->size()) {
        (*bodyTouched)[a.body] = true;
      }
      if (b.body < bodyTouched->size()) {
        (*bodyTouched)[b.body] = true;
      }
    }
  }
  return corrected;
}

// Convenience: broad phase, then up to iterationCount projection sweeps. Returns contact pairs.
template <typename NodeLike>
std::size_t resolveCrossBodyStericExclusion(std::span<StericParticle<NodeLike>> particles,
                                            const CrossBodyStericParams& params,
                                            StericBroadPhaseScratch& scratch,
                                            std::vector<bool>* bodyTouched = nullptr) {
  const std::size_t pairCount =
      collectCrossBodyStericContacts(particles, params.minDistance, scratch);
  const int iterations = std::max(1, params.iterationCount);
  for (int iteration = 0; iteration < iterations && pairCount > 0; ++iteration) {
    if (projectCrossBodyStericContacts(particles, params.minDistance, scratch, bodyTouched) == 0) {
      break;
    }
  }
  return pairCount;
}

// Smallest centre distance between nodes of different bodies (diagnostics / tests). O(n^2).
template <typename NodeLike>
float minCrossBodyDistance(std::span<const StericParticle<NodeLike>> particles) {
  float best = 1.0e30f;
  for (std::size_t i = 0; i < particles.size(); ++i) {
    for (std::size_t j = i + 1; j < particles.size(); ++j) {
      if (particles[i].body == particles[j].body) {
        continue;
      }
      best = std::min(best, std::hypot(particles[j].node->worldX - particles[i].node->worldX,
                                       particles[j].node->worldZ - particles[i].node->worldZ));
    }
  }
  return best;
}

}  // namespace engine::core::kinematics
