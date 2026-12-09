#include "engine/core/random/Random.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>
#include <random>

namespace engine::core::random {

namespace {

std::uint64_t rotl(std::uint64_t x, int k) { return (x << k) | (x >> (64 - k)); }

}  // namespace

std::uint64_t mix(std::uint64_t value) {
  value += 0x9E3779B97F4A7C15ULL;
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
  return value ^ (value >> 31);
}

std::uint64_t derive(std::uint64_t parent, std::uint64_t key) {
  return mix(mix(parent) ^ (key * 0xD6E8FEB86659FD93ULL + 0x632BE59BD9B4E019ULL));
}

std::uint64_t freshSeed() {
  static std::atomic<std::uint64_t> calls{0};
  std::uint64_t entropy = 0;
  try {
    std::random_device device;  // reseeded on every call
    entropy = (static_cast<std::uint64_t>(device()) << 32) ^ static_cast<std::uint64_t>(device());
  } catch (const std::exception&) {
    entropy = 0;  // no entropy source: the clock and the call count still differ per call
  }
  const std::uint64_t clock = static_cast<std::uint64_t>(
      std::chrono::high_resolution_clock::now().time_since_epoch().count());
  return derive(derive(entropy, clock), calls.fetch_add(1));
}

Rng::Rng(std::uint64_t seed) {
  std::uint64_t s = seed;
  for (std::uint64_t& word : state_) {
    s = mix(s);
    word = s;
  }
  if ((state_[0] | state_[1] | state_[2] | state_[3]) == 0) {
    state_[0] = 1;  // xoshiro must not be all-zero
  }
}

Rng::result_type Rng::operator()() {
  const std::uint64_t result = rotl(state_[1] * 5, 7) * 9;
  const std::uint64_t t = state_[1] << 17;
  state_[2] ^= state_[0];
  state_[3] ^= state_[1];
  state_[1] ^= state_[2];
  state_[0] ^= state_[3];
  state_[2] ^= t;
  state_[3] = rotl(state_[3], 45);
  return result;
}

float Rng::unit() {
  // 24 high bits -> exact float in [0, 1).
  return static_cast<float>((*this)() >> 40) * (1.0f / 16777216.0f);
}

float Rng::signedUnit() { return unit() * 2.0f - 1.0f; }

float Rng::range(float lo, float hi) { return lo + (hi - lo) * unit(); }

int Rng::range(int lo, int hi) {
  if (hi <= lo) {
    return lo;
  }
  const std::uint64_t span = static_cast<std::uint64_t>(static_cast<std::int64_t>(hi) - lo) + 1;
  // Rejection sampling keeps the distribution exactly uniform.
  const std::uint64_t limit = max() - (max() % span);
  std::uint64_t draw = (*this)();
  while (draw >= limit) {
    draw = (*this)();
  }
  return static_cast<int>(static_cast<std::int64_t>(lo) + static_cast<std::int64_t>(draw % span));
}

bool Rng::chance(float p) {
  if (p <= 0.0f) {
    return false;
  }
  if (p >= 1.0f) {
    return true;
  }
  return unit() < p;
}

std::uint32_t Rng::roundStochastic(float value) {
  if (value <= 0.0f) {
    return 0;
  }
  const float whole = std::floor(value);
  return static_cast<std::uint32_t>(whole) + (chance(value - whole) ? 1u : 0u);
}

Rng Rng::fork(std::uint64_t key) const {
  return Rng(derive(state_[0] ^ rotl(state_[2], 23), key));
}

}  // namespace engine::core::random
