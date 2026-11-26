#pragma once

#include "engine/core/kinematics/Math.hpp"

#include <algorithm>

namespace engine::core::kinematics {

// Per-joint local yaw limits (radians, relative to parent bone direction).
struct JointConstraint {
  float minLocalYaw = -kPi;
  float maxLocalYaw = kPi;
  // 1 = hard clamp to [min, max]; lower values pull toward bind pose (reserved for soft IK).
  float stiffness = 1.0f;

  float clampLocalYaw(float localYaw) const {
    return std::clamp(localYaw, minLocalYaw, maxLocalYaw);
  }

  // For a measured (wrapped) angle: take the turn equivalent to localYaw (mod 2 pi) nearest the
  // middle of [min, max], then clamp. A limit arc may straddle +/-pi (a bone bound to point back
  // along its parent, bind ~ pi), which a plain clamp of a normalised angle gets wrong.
  float clampMeasuredLocalYaw(float localYaw) const {
    const float mid = 0.5f * (minLocalYaw + maxLocalYaw);
    return std::clamp(mid + normalizeAngle(localYaw - mid), minLocalYaw, maxLocalYaw);
  }

  float resolve(float bindLocalYaw, float yawDelta) const {
    const float target = bindLocalYaw + yawDelta;
    const float clamped = clampLocalYaw(target);
    if (stiffness >= 1.0f) {
      return clamped;
    }
    if (stiffness <= 0.0f) {
      return bindLocalYaw;
    }
    return bindLocalYaw + (clamped - bindLocalYaw) * stiffness;
  }
};

}  // namespace engine::core::kinematics
