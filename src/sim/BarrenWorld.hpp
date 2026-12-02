#pragma once

#include "engine/core/random/Random.hpp"



#include "sim/Chaos.hpp"

#include "sim/Heightmap.hpp"

#include "sim/Hydrology.hpp"

#include "sim/Tide.hpp"



#include <cstdint>

#include <limits>
#include <vector>



namespace evolab {



struct WetnessStats {

  int wetCells = 0;

  int dryCells = 0;

};



class BarrenWorld {

public:

  // `entropyRate`: the world's entropy rate (D138), in (0, 1); throws std::invalid_argument
  // outside it.
  BarrenWorld(std::uint64_t seed, int resolution, Tide tide = {},
              float entropyRate = kEntropyRate);



  void regenerate(std::uint64_t seed);

  void tick();



  std::uint64_t tickCount() const { return tick_; }
  // The world's randomness: a fresh tick seed every tick; consumers derive keyed streams.
  const engine::core::random::WorldRandom& random() const { return random_; }
  // Reseed that randomness alone (the terrain and seed() stay): a test harness's room seed on a
  // fixed tank (harness/CleanRoom.hpp, D130).
  void reseedRandom(std::uint64_t seed) { random_.reseed(seed); }

  std::uint64_t seed() const { return seed_; }
  // The world's entropy rate (D138, 2026-11-30): one value for the whole world, read by every
  // conversion loss, every entropy-priced cost and the chaos of copying and placement. Fixed for
  // the world's life (regenerate keeps it); swept between worlds, never tuned, never a gene.
  float entropyRate() const { return entropyRate_; }

  const Heightmap& heightmap() const { return heightmap_; }

  const Tide& tide() const { return tide_; }



  float waterLevel() const;

  float waterLevelDelta() const;

  float effectiveWaterLevelAt(float worldX, float worldZ, float cellSize) const;

  float spillHeightAt(int x, int z) const;

  float spillHeightAtWorld(float worldX, float worldZ, float cellSize) const;

  bool isHydraulicallyConnected(int x, int z) const;

  bool isHydraulicallyConnectedAt(float worldX, float worldZ, float cellSize) const;

  bool isImpoundedAt(float worldX, float worldZ, float cellSize) const;
  // How many cells have latched as impounded basins so far (they stay latched for the world's life).
  int impoundedCellCount() const;

  FlowVector flowDirectionAt(int x, int z) const;

  FlowVector flowDirectionAtWorld(float worldX, float worldZ, float cellSize) const;

  float heightAt(int x, int z) const;

  float heightAtWorld(float worldX, float worldZ, float cellSize) const;

  float depthAtWorld(float worldX, float worldZ, float cellSize) const;

  bool isWetWorld(float worldX, float worldZ, float cellSize) const;

  float depthAt(int x, int z) const;

  bool isWet(int x, int z) const;



  WetnessStats wetnessStats() const;

  float heightChecksum() const;



private:

  void rebuildHydrology();

  int cellIndex(int x, int z) const;

  void worldToCell(float worldX, float worldZ, float cellSize, int& x, int& z) const;

  float waterSurfaceAt(int x, int z) const;



  std::uint64_t seed_ = 0;
  float entropyRate_ = kEntropyRate;
  engine::core::random::WorldRandom random_;

  int resolution_ = 0;

  std::uint64_t tick_ = 0;

  Heightmap heightmap_;

  Tide tide_;

  std::vector<float> spillHeights_;

  std::vector<FlowVector> flowDirections_;

  std::vector<uint8_t> impounded_;
  // The highest water level the impound latch has been applied at: a basin latches when the
  // level reaches its spill height and never unlatches, so a level at or below this adds nothing
  // and the per-cell pass is skipped (bit-identical; the clean room's level never changes).
  float impoundedUpToLevel_ = -std::numeric_limits<float>::infinity();

};



}  // namespace evolab

