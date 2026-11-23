#include "engine/core/time/FixedTimestepClock.hpp"

#include <algorithm>
#include <cmath>

namespace engine::core::time {

FixedTimestepClock::FixedTimestepClock(float fixedHz) {
  setFixedHz(fixedHz);
}

void FixedTimestepClock::setFixedHz(float fixedHz) {
  fixedHz_ = std::max(1.0f, fixedHz);
  fixedDt_ = 1.0f / fixedHz_;
}

int FixedTimestepClock::advance(float realDeltaSeconds) {
  if (realDeltaSeconds <= 0.0f) {
    return 0;
  }

  accumulator_ += std::min(realDeltaSeconds, fixedDt_ * 5.0f);
  int steps = 0;
  constexpr int kMaxStepsPerAdvance = 10;
  while (accumulator_ >= fixedDt_ && steps < kMaxStepsPerAdvance) {
    accumulator_ -= fixedDt_;
    ++steps;
  }
  return steps;
}

}  // namespace engine::core::time
