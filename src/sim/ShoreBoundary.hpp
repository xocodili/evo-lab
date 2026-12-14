#pragma once

// The shore as a collision boundary (D97, 2026-11-28; claude/design/shore-collider-v1.md).
//
// World physics, settled by Paul: the waterline is a wall that moves with the tide, and it only
// blocks. Each tick a body's own move is swept against the wall's shape now and stopped at the
// waterline, the rest of the move sliding along it (the rigid move as a whole, the change of
// shape cell by cell; resolveShoreContacts). The wall never displaces a cell: when the
// tide goes out over a cell, the cell is left where it is (stranded), free to move back toward
// the water but not deeper onto land. A wall only removes motion; it never creates any.
//
// The wall for the water now is a signed distance field on the world's height grid
// (engine::core::collision::GridDistanceField): solid = every grid cell the world calls dry, by
// the same test as BarrenWorld::isWetWorld (BarrenWorld::isWet: depth under the effective water
// level, impounded basins included). It is rebuilt only when that mask changed. A cell is the
// circle of cellColliderRadius (sim/CollisionRules.hpp) it is everywhere else.

#include "engine/core/collision/GridDistanceField.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace evolab {

class BarrenWorld;
class Organism;

class ShoreBoundary {
 public:
  // The field for the world's water now; true if the wet mask changed and the field was rebuilt.
  bool update(const BarrenWorld& world, float cellSize);

  const engine::core::collision::GridDistanceField& field() const { return field_; }
  bool valid() const { return field_.valid(); }
  std::uint64_t rebuildCount() const { return rebuilds_; }
  // Telemetry: how many cell moves the shore has stopped (since this boundary was made).
  std::uint64_t stopCount() const { return stops_; }
  // Telemetry: how many body moves the shore jammed (resolveShoreContacts could not stop the
  // body without pressing two of its cells together, so the body kept its start shape).
  std::uint64_t jamCount() const { return jams_; }
  void noteJam() const { ++jams_; }

  // One cell (a circle of cellColliderRadius) moved from start toward end, stopped at the shore.
  engine::core::collision::FieldSweep sweepCell(engine::core::collision::Vec2 start,
                                                engine::core::collision::Vec2 end,
                                                float cellSize) const;

 private:
  engine::core::collision::GridDistanceField field_;
  std::vector<std::uint8_t> dry_;
  std::uint64_t rebuilds_ = 0;
  // The mask scan is skipped when it cannot have changed: the same world, the next tick (or the
  // same one), the same water level (a basin's impoundment depends on the level alone and, once
  // set, stays set, so one tick at an unchanged level adds none).
  const BarrenWorld* lastWorld_ = nullptr;
  std::uint64_t lastSeed_ = 0;
  std::uint64_t lastTick_ = 0;
  float lastLevel_ = 0.0f;
  mutable std::uint64_t stops_ = 0;
  mutable std::uint64_t jams_ = 0;
};

// Every node's position at the start of a move, by index into Organism::nodes.
struct NodeStartPose {
  std::vector<float> x;
  std::vector<float> z;
  void capture(const Organism& organism);
};

// Stop a body's own move at the shore (OrganismKinematics.cpp). After an overdamped body step
// (D159) the move is in two parts and so is the stop (2026-12-01): (1) the change of shape (the
// body's own forces, no net move or turn) is stopped cell by cell: every node swept from `start`
// toward its shape and stopped at the waterline (sliding), the bones carrying the stop to its
// other cells and its own excluded volume holding against it (if that still presses two of its
// cells together, the body is jammed and keeps its start shape); (2) the body's rigid move (thrust,
// current, the map edge) is stopped as a whole: it runs until the first cell meets the waterline,
// and the rest loses what drives the touching cells into the wall (the translation's part along
// the normal, so the rest slides; if need be the turn); the wall never adds motion. A body stepped
// otherwise has its whole move stopped cell by cell as in (1). Then its root yaw and joint state
// are re-measured from the pose (no velocity carries over to be stopped: the overdamped step,
// D159, has none). A body without dynamics is stopped as a whole (its root's travel clipped
// rigidly). Returns how many stops the shore made (0: the move was clear, the pose untouched).
int resolveShoreContacts(Organism& organism, const ShoreBoundary& shore, const NodeStartPose& start,
                         const BarrenWorld& world, float cellSize, float heightScale);

// The same for a rigid move (a shove by another body): every node moved by `move` from `start`
// (the body's shove, as the cross-body pass reports it); the vector is clipped so that no node
// goes deeper onto land than it started (sliding allowed), every node judged against the same
// vector (the result does not depend on the order of the body's cells). True if it was clipped.
bool clipRigidMoveAtShore(Organism& organism, const ShoreBoundary& shore,
                          const NodeStartPose& start, engine::core::collision::Vec2 move,
                          const BarrenWorld& world, float cellSize, float heightScale);

// Move a body rigidly by `move` from where it is now (the strand's pull, stem::tendStrands),
// stopped at the shore as a shove is (clipRigidMoveAtShore's rule: no node deeper onto land than
// it started, sliding allowed; `shore` null or invalid: not stopped). Every cell and free bone tip
// moves by the allowed vector; root yaw and joint state are unchanged. Returns the allowed vector.
engine::core::collision::Vec2 moveRigidAtShore(Organism& organism, const ShoreBoundary* shore,
                                               engine::core::collision::Vec2 move,
                                               const BarrenWorld& world, float cellSize,
                                               float heightScale);

}  // namespace evolab
