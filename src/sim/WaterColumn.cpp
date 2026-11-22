#include "sim/WaterColumn.hpp"

#include "sim/BarrenWorld.hpp"

namespace evolab {

WaterBand classifyWaterBand(float depth) {
  if (depth <= 0.0f) {
    return WaterBand::Dry;
  }
  if (depth <= kWaterBandBenthicMaxDepth) {
    return WaterBand::Benthic;
  }
  if (depth <= kWaterBandShallowMaxDepth) {
    return WaterBand::Shallow;
  }
  if (depth <= kWaterBandPelagicMaxDepth) {
    return WaterBand::Pelagic;
  }
  return WaterBand::OpenDeep;
}

WaterColumn sampleWaterColumn(const BarrenWorld& world, float wx, float wz, float cellSize,
                              float heightScale) {
  WaterColumn column;
  const float terrainHeight = world.heightAtWorld(wx, wz, cellSize);
  column.terrainY = terrainHeight * heightScale;
  const float waterLevel = world.effectiveWaterLevelAt(wx, wz, cellSize);
  column.surfaceY = waterLevel * heightScale;
  column.depth = world.depthAtWorld(wx, wz, cellSize);
  column.wet = column.depth > 0.0f;
  column.band = classifyWaterBand(column.depth);
  return column;
}

float placementY(const WaterColumn& column, CamperHabitat habitat) {
  if (!column.wet) {
    return column.terrainY + kCamperDryClearance;
  }

  switch (habitat) {
    case CamperHabitat::Benthic:
      return column.terrainY + kCamperBenthicClearance;
    case CamperHabitat::Shallow:
      return column.terrainY +
             (column.surfaceY - column.terrainY) * kShallowPlacementBlend + kCamperBenthicClearance;
    case CamperHabitat::Pelagic:
      return column.terrainY + (column.surfaceY - column.terrainY) * kPelagicPlacementBlend;
    case CamperHabitat::Surface:
    default:
      return column.surfaceY + kCamperSurfaceClearance;
  }
}

}  // namespace evolab
