#pragma once

// Capacities: the one place a cell's type matters (2026-11-23).
//
// A capacity is physics a cell has: a receptor (what it can read), an effector (what it can do)
// and a store size. Which capacities exist and what they cost is authored world physics; how an
// organism uses them is driven by the generic stem-cell core (StemPhysics). Nothing here routes
// energy or signals between cells, and nothing reads another cell's state.
//
//   Stem (all)     passive taste (2026-11-25): omnidirectional dissolved-energon intensity at
//                  the cell's own position, within its heritable taste radius, paid with its
//                  upkeep; the receptor of every cell without a specialised one (M, C,
//                  undifferentiated). Tasting never ingests.
//   Perceptor (P)  photoreceptor, a reshaped taste (2026-11-27, D94): light plus energon
//                  intensity in a cone fixed to the cell (body frame; no gaze, no activation
//                  gate), by its heritable cone genes (direction, half-angle, range; LocusGenes),
//                  paid with its upkeep at taste's price per area (supersedes passive taste)
//   Mouth (M)      ingestion (bite); store sized to its outbound drain (symmorphosis: what it
//                  can pass on is what it can take in). Tastes as a stem cell.
//   Actuator (A)   stroke along the body axis; proprioceptive resistance receptor (supersedes
//                  passive taste)
//   Computer (C)   large store (no effector); tastes as a stem cell

#include "sim/Chaos.hpp"

#include <cstddef>
#include <cstdint>

namespace evolab {

class BarrenWorld;
class EnergonField;
class Organism;
class ShoreBoundary;
class NonFiniteWatch;
struct SkeletonNode;

namespace capacity {

// --- Store ----------------------------------------------------------------------------------
std::size_t storeCapacity(const Organism& organism, const SkeletonNode& node);

// --- Receptors ------------------------------------------------------------------------------
// Whether a live cell stem-tastes: every live cell without a specialised receptor (P's sense and
// A's resistance supersede taste, D41). Only these cells taste and pay the taste cost.
bool stemTastes(const SkeletonNode& node);
// The cell's taste radius in world units (its heritable tasteRadiusFactor, in cell sizes).
float tasteRadius(const SkeletonNode& node, float cellSize);
// Taste cost in storage units per tick for a radius gene (in cell sizes): kTasteBaseCostPerTick
// at the seed radius, scaled by (radius / seed)^kTasteCostRadiusExponent. Fractional; the upkeep
// phase charges it by stochastic rounding (stem::payUpkeep).
float tasteCostPerTick(float tasteRadiusFactor);
// Every sense pays the same price per area (D94): a cone of `halfAngle` (radians, a full disc at
// pi) and range `radiusFactor` (cell sizes) costs kTasteBaseCostPerTick x (halfAngle / pi) x
// (radius / taste seed radius)^kTasteCostRadiusExponent, i.e. base x area / the taste seed disc's
// area. tasteCostPerTick(r) is the disc: senseAreaCostPerTick(r, pi).
float senseAreaCostPerTick(float radiusFactor, float halfAngle);

// The cell's sense-cone range in world units at full light (its heritable senseConeRangeFactor,
// in cell sizes; dim light shortens the reach it actually samples).
float senseConeRange(const SkeletonNode& node, float cellSize);
// A live cell's sensing upkeep in storage units per tick (fractional; stem::payUpkeep charges it
// by stochastic rounding): its taste disc for a tasting cell, its sense cone for the perceptor,
// nothing for the actuator.
float senseCostPerTick(const SkeletonNode& node);

// The cell's own receptor reading (0-1): P's sense, A's resistance, every other cell's taste.
float senseDrive(const Organism& organism, const SkeletonNode& node);

// Run every receptor of the organism once (P sense, stem taste). Every receptor reads every
// tick; none spends here (sensing is upkeep, senseCostPerTick). `rng` is the organism's stream
// for this tick (from the world's random source; no receptor draws from it).
void runReceptors(Organism& organism, const EnergonField& energon, float cellSize,
                  float sunIntensity, Rng& rng);

// --- Effectors ------------------------------------------------------------------------------
// Ingestion: every mouth in contact with food bites with probability equal to its activation,
// no more than its own store can hold. Value is energy; mastication is heat.
void runIngestion(Organism& organism, EnergonField& energon, float cellSize, Rng& rng);

// Locomotion for one tick: actuator stroke (size from activation, paid from its own store;
// only with the actuator's cell wet), heritable random tumble, the current on each wet cell,
// body kinematics, the shore (D97: every cell's move stopped at the waterline; none when shore is
// null), then the actuator's resistance reading.
void runLocomotion(Organism& organism, const BarrenWorld& world, float cellSize,
                   float heightScale, float halfExtent, Rng& rng,
                   const ShoreBoundary* shore = nullptr, NonFiniteWatch* watch = nullptr);

}  // namespace capacity
}  // namespace evolab
