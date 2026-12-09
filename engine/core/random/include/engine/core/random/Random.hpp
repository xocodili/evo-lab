#pragma once

// engine::core::random — deterministic, order-independent random streams.
//
// One world seed. Each tick derives a tick seed from it; each consumer (an organism, the field,
// a birth) derives its own stream from the tick seed and a key. A stream depends only on
// (world seed, tick, key), never on how many draws other consumers made, so results do not
// change with iteration order and a run is reproducible from its seed.

#include <cstdint>
#include <limits>

namespace engine::core::random {

// SplitMix64 finaliser: a strong 64-bit mix.
std::uint64_t mix(std::uint64_t value);
// Child seed from a parent seed and a key (order-sensitive: derive(a, b) != derive(b, a)).
std::uint64_t derive(std::uint64_t parent, std::uint64_t key);

// A new seed from outside the run (D226, 2026-12-09): operating-system entropy (a new
// std::random_device on every call) mixed through derive() with a clock reading and a count of the
// calls made, so two calls never return the same seed in practice, even where std::random_device
// is deterministic. Not deterministic by design: it is for the tools that choose a run's seeds
// (the search's fresh rooms, harness/SeedSearch). Nothing inside a run calls it: a simulation stays
// a pure function of its world seed (src/sim never calls it).
std::uint64_t freshSeed();

// xoshiro256** generator. Satisfies UniformRandomBitGenerator, so std distributions work too.
class Rng {
 public:
  using result_type = std::uint64_t;

  explicit Rng(std::uint64_t seed = 0);

  static constexpr result_type min() { return 0; }
  static constexpr result_type max() { return std::numeric_limits<result_type>::max(); }
  result_type operator()();

  // Uniform float in [0, 1).
  float unit();
  // Uniform float in [-1, 1).
  float signedUnit();
  // Uniform float in [lo, hi).
  float range(float lo, float hi);
  // Uniform integer in [lo, hi] (inclusive both ends).
  int range(int lo, int hi);
  // True with probability p (clamped to [0, 1]).
  bool chance(float p);
  // floor(value) plus one more with probability frac(value); 0 for value <= 0.
  std::uint32_t roundStochastic(float value);

  // An independent child stream keyed by `key` (does not advance this stream).
  Rng fork(std::uint64_t key) const;

 private:
  std::uint64_t state_[4]{};
};

// The world's source of randomness: one seed, a new tick seed every tick.
class WorldRandom {
 public:
  explicit WorldRandom(std::uint64_t worldSeed = 0) : worldSeed_(worldSeed) { beginTick(0); }

  void reseed(std::uint64_t worldSeed) {
    worldSeed_ = worldSeed;
    beginTick(tick_);
  }
  void beginTick(std::uint64_t tick) {
    tick_ = tick;
    tickSeed_ = derive(worldSeed_, tick);
  }

  std::uint64_t worldSeed() const { return worldSeed_; }
  std::uint64_t tick() const { return tick_; }
  std::uint64_t tickSeed() const { return tickSeed_; }

  // This tick's stream for `key` (e.g. an organism id, or a salted subsystem id).
  Rng stream(std::uint64_t key) const { return Rng(derive(tickSeed_, key)); }
  // A stream that does not change with the tick (e.g. world construction).
  Rng staticStream(std::uint64_t key) const { return Rng(derive(worldSeed_, key)); }

 private:
  std::uint64_t worldSeed_ = 0;
  std::uint64_t tick_ = 0;
  std::uint64_t tickSeed_ = 0;
};

}  // namespace engine::core::random
