#include "sim/ShoreBoundary.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/Organism.hpp"

namespace evolab {

bool ShoreBoundary::update(const BarrenWorld& world, float cellSize) {
  const int resolution = world.heightmap().resolution;
  if (resolution <= 0 || cellSize <= 0.0f) {
    return false;
  }
  const std::uint64_t tick = world.tickCount();
  const float level = world.waterLevel();
  const bool unchanged = field_.valid() && lastWorld_ == &world && lastSeed_ == world.seed() &&
                         field_.width() == resolution && field_.cellSize() == cellSize &&
                         lastTick_ >= 1 && (tick == lastTick_ || tick == lastTick_ + 1) &&
                         level == lastLevel_;
  lastWorld_ = &world;
  lastSeed_ = world.seed();
  lastTick_ = tick;
  lastLevel_ = level;
  if (unchanged) {
    return false;
  }
  const std::size_t count =
      static_cast<std::size_t>(resolution) * static_cast<std::size_t>(resolution);
  dry_.resize(count);
  for (int z = 0; z < resolution; ++z) {
    for (int x = 0; x < resolution; ++x) {
      dry_[static_cast<std::size_t>(z) * static_cast<std::size_t>(resolution) +
           static_cast<std::size_t>(x)] = world.isWet(x, z) ? 0u : 1u;
    }
  }
  // BarrenWorld::worldToCell: grid cell (x, z) covers [x, x + 1) cells from -half.
  const float origin = -static_cast<float>(resolution - 1) * cellSize * 0.5f;
  const bool rebuilt = field_.update(resolution, resolution, origin, origin, cellSize, dry_);
  rebuilds_ += rebuilt ? 1u : 0u;
  return rebuilt;
}

engine::core::collision::FieldSweep ShoreBoundary::sweepCell(engine::core::collision::Vec2 start,
                                                             engine::core::collision::Vec2 end,
                                                             float cellSize) const {
  engine::core::collision::FieldSweepParams params;
  params.radius = cellColliderRadius(cellSize);
  const engine::core::collision::FieldSweep sweep =
      engine::core::collision::sweepCircle(field_, start, end, params);
  stops_ += sweep.blocked ? 1u : 0u;
  return sweep;
}

void NodeStartPose::capture(const Organism& organism) {
  x.resize(organism.nodes.size());
  z.resize(organism.nodes.size());
  for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
    x[i] = organism.nodes[i].worldX;
    z[i] = organism.nodes[i].worldZ;
  }
}

}  // namespace evolab
