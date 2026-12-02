#pragma once

#include "engine/core/kinematics/BodyCollisionScratch.hpp"
#include "engine/core/kinematics/ForwardKinematicsScratch.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace engine::core::kinematics {

// Floating-base articulated body state (planar XZ + root yaw).
// Root translation lives on the root node in the caller's node buffer; rootWorldYaw and
// rootVel* / rootYawRate are integrated here by stepArticulatedBody.
struct ArticulatedBodyState {
  float rootWorldYaw = 0.0f;
  float rootVelX = 0.0f;
  float rootVelZ = 0.0f;
  float rootYawRate = 0.0f;

  std::vector<float> jointYawDelta;
  std::vector<float> jointYawVel;
  mutable ForwardKinematicsScratch fkScratch;
  // The step's own collision workspace; holds the node positions at the start of the last
  // stepArticulatedBody (continuous detection over that step's motion).
  mutable BodyCollisionScratch collisionScratch;
  // The last overdamped step's external motion (ArticulatedStepParams::cellDrag > 0), kept so a
  // caller's external contact (a static boundary) can stop the body as a whole: every node's
  // position before the rigid move (the shape the internal forces left; indexed like the step's
  // node span, with the node ids), each node's drag weight (0 = not moved by the rigid move), and
  // the turn about the weighted centre (the translation is the move of that centre, read off the
  // pose). `fresh` is set by the step and cleared by stepArticulatedBody's other modes; a caller
  // clears it once it has used it.
  struct ExternalMove {
    bool fresh = false;
    std::vector<std::uint32_t> ids;
    std::vector<float> shapeX;
    std::vector<float> shapeZ;
    std::vector<double> weight;
    double turn = 0.0;
  };
  ExternalMove lastExternalMove;

  static ArticulatedBodyState zeros(std::size_t jointCount, float rootWorldYaw = 0.0f) {
    ArticulatedBodyState state;
    state.rootWorldYaw = rootWorldYaw;
    state.ensureJointCount(jointCount);
    return state;
  }

  void ensureJointCount(std::size_t jointCount) {
    if (jointYawDelta.size() != jointCount) {
      jointYawDelta.assign(jointCount, 0.0f);
      jointYawVel.assign(jointCount, 0.0f);
    }
    fkScratch.ensureJointCount(jointCount);
  }
};

}  // namespace engine::core::kinematics
