#pragma once

// Capacities: the one place a cell's type matters (2026-11-23).
//
// A capacity is physics a cell has: a receptor (what it can read), an effector (what it can do)
// and a store size. Which capacities exist and what they cost is authored world physics; how an
// organism uses them is driven by the generic stem-cell core (StemPhysics). Nothing here routes
// energy or signals between cells, and nothing reads another cell's state.
//
//   Perceptor (P)  photoreceptor: light plus energon intensity in a cone along the body axis
//   Mouth (M)      taste receptor (omnidirectional) and ingestion (bite)
//   Actuator (A)   stroke along the body axis; proprioceptive resistance receptor
//   Computer (C)   large store (no receptor, no effector)

#include "sim/Chaos.hpp"

#include <cstddef>
#include <cstdint>

namespace evolab {

class BarrenWorld;
class EnergonField;
class Organism;
struct SkeletonNode;

namespace capacity {

// --- Store ----------------------------------------------------------------------------------
std::size_t storeCapacity(const Organism& organism, const SkeletonNode& node);

// --- Receptors ------------------------------------------------------------------------------
// The cell's own receptor reading (0-1). A cell without a receptor reads its own fill.
float senseDrive(const Organism& organism, const SkeletonNode& node);

// Run every receptor of the organism once (P scan, M taste). Scans cost the perceptor's own
// store and happen with probability equal to its activation. `rng` is the organism's stream
// for this tick (from the world's random source).
void runReceptors(Organism& organism, const EnergonField& energon, float cellSize,
                  float sunIntensity, Rng& rng);

// --- Effectors ------------------------------------------------------------------------------
// Ingestion: every mouth in contact with food bites with probability equal to its activation,
// no more than its own store can hold. Value is energy; mastication is heat.
void runIngestion(Organism& organism, EnergonField& energon, float cellSize, Rng& rng);

// Locomotion for one tick: actuator stroke (size from activation, paid from its own store),
// heritable random tumble, tide drift, body kinematics, then the actuator's resistance reading.
void runLocomotion(Organism& organism, const BarrenWorld& world, float cellSize,
                   float heightScale, float halfExtent, Rng& rng);

}  // namespace capacity
}  // namespace evolab
