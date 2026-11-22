#include "sim/BarrenWorld.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/SimConfig.hpp"
#include "sim/WorldConstants.hpp"
#include <chrono>
#include <iostream>
int main() {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::makeTideFromConfig(config));
  evolab::EnergonField energon(config.seed, {});
  evolab::CellPopulation cells;
  cells.seedCampers(world, evolab::kWorldCellSize, evolab::kTerrainHeightScale, 60, config.seed);
  auto t0 = std::chrono::steady_clock::now();
  cells.tick(world, energon, evolab::kWorldCellSize, evolab::kTerrainHeightScale);
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count();
  std.com << "cells.tick empty energon ms=" << ms << std::endl;
  return 0;
}
