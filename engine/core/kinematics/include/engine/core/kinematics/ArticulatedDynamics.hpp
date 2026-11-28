#pragma once

#include "engine/core/collision/Contacts.hpp"
#include "engine/core/kinematics/ArticulatedBodyState.hpp"
#include "engine/core/kinematics/BoneDistanceConstraint.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"

#include <cstdint>
#include <span>

namespace engine::core::kinematics {

struct MuscleCommand {
  std::size_t jointIndex = 0;
  float targetYawDelta = 0.0f;
  float stiffness = 1.0f;
  float damping = 0.25f;
};

struct ExternalImpulse {
  std::uint32_t nodeId = 0;
  float impulseX = 0.0f;
  float impulseZ = 0.0f;
};

struct ArticulatedStepParams {
  float mediumVelX = 0.0f;
  float mediumVelZ = 0.0f;
  float linearDrag = 0.12f;
  // Non-root nodes: ambient medium coupling. 0 = rigid FK followers only.
  float nodeLinearDrag = 0.0f;
  float nodeDragDepthGain = 0.35f;
  // Per-node medium velocity, indexed like the step's node span, for a medium that differs over
  // the body (a current that varies cell by cell, or is absent where a node is out of it). Empty
  // (or not one per node) = mediumVel at every node. Read by the non-root nodes' drag only; the
  // floating base takes mediumVel, which the caller sets to the body's resultant.
  std::span<const float> nodeMediumVelX;
  std::span<const float> nodeMediumVelZ;
  float yawDamping = 0.15f;
  float invMass = 1.0f;
  float invInertia = 0.35f;
  bool solveBoneConstraints = true;
  int boneConstraintIterations = 16;
  float boneConstraintStiffness = 1.0f;
  // When false, bone solve can translate the whole chain (tail stroke propulsion).
  bool pinKinematicRootDuringBones = true;
  // The bone and excluded-volume solve changes the body's shape, not its turn
  // (BoneDistanceConstraintParams::holdTurn).
  bool holdTurnInBoneSolve = false;
  // Excluded volume (engine::core::collision): every node is a circle of this radius (caller
  // geometry, e.g. half a node diameter), so no two responding nodes come closer than twice it,
  // centre to centre. Solved as hard projections interleaved with the bone constraint sweeps
  // (same iterations, same root pin); see BodyCollision.hpp. 0 = off.
  float cellColliderRadius = 0.0f;
  // Continuous detection over the step's motion (node positions at entry -> before the solve),
  // so a node cannot cross another within one step. False = the end pose only.
  bool continuousCollision = true;
  // Caller policy: which node pairs respond (null = every pair of the body's nodes).
  const engine::core::collision::PairFilter* collisionPairFilter = nullptr;
  // Bone colliders (see BodyCollision.hpp): every tree edge a capsule of this radius, plus the
  // loop bones' and the caller's sticks; 0 = none. Layers: nodes 0, bones boneColliderLayer.
  float boneColliderRadius = 0.0f;
  std::uint8_t boneColliderLayer = 1;
  std::span<const BodyStick> boneSticks;
  // Bones closing loops over the tree (BoneDistanceConstraint.hpp): held at their rest lengths
  // in the bone solve and, with bone colliders on, capsules. Empty = a tree only.
  std::span<const LoopBone> loopBones;
};

// FK from integrated body state (joint deltas + rootWorldYaw).
template <typename NodeLike, std::size_t Extent, typename HeightAtXZ>
bool solveForwardKinematicsFromBodyState(const KinematicSkeleton& skeleton,
                                         ArticulatedBodyState& state,
                                         std::span<NodeLike, Extent> nodes,
                                         HeightAtXZ&& heightAtXZ);

// Unit spine direction at a node (parent→child or child→parent edge). For local impulse axes.
template <typename NodeLike, std::size_t Extent>
bool resolveSpineAxisAtNode(const KinematicSkeleton& skeleton, std::span<NodeLike, Extent> nodes,
                            std::uint32_t nodeId, float& axisX, float& axisZ);

// One fixed-timestep articulated-body integration: muscle PD → FK → root advection →
// medium drag → external impulses → optional bone constraints + collision (excluded volume).
template <typename NodeLike, std::size_t Extent, typename HeightAtXZ>
bool stepArticulatedBody(const KinematicSkeleton& skeleton, ArticulatedBodyState& state,
                         std::span<NodeLike, Extent> nodes, std::span<const MuscleCommand> muscles,
                         std::span<const ExternalImpulse> impulses,
                         const ArticulatedStepParams& params, HeightAtXZ&& heightAtXZ);

}  // namespace engine::core::kinematics

#include "engine/core/kinematics/ArticulatedDynamics.inl"
