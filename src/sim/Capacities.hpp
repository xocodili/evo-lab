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
//   Actuator (A)   proprioceptive resistance receptor (supersedes passive taste). It swims by
//                  its flagellum socket (D74; physics in stem::push / releaseEmissions, not here)
//   Computer (C)   large store (no effector); tastes as a stem cell

#include "sim/Chaos.hpp"

#include <cstddef>
#include <cstdint>

namespace evolab {

class BarrenWorld;
struct Genome;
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
// nothing for the actuator (its resistance receptor is charged in its basal, specialtyRentPerTick).
float senseCostPerTick(const SkeletonNode& node);
// The mouth's largest bite in whole bytes (Paul 2026-11-29): its bite gene
// (SkeletonNode::biteBytesGene) rounded, kept on 1..kEnergonMaxBytesPerBlob.
int biteBytes(const SkeletonNode& node);
// The gape's price (D112, Paul 2026-11-29): priced like a bone was (D84 build, D86 rent), the seed
// kChompFieldBytes (32 bytes) its nominal as 1.26 is a bone's. Since D147 (2026-11-30) it is a
// bone of cartilage: the seed gape is one nominal bone, built and rented as one. Only a cell that bites pays it: the
// mouth (this capacity layer is where a cell type decides what a cell does; the stem core asks it,
// as it asks senseCostPerTick, and never names a type). Every other cell carries the gene inert,
// free.
//   rent:  (D147) a frame's, the entropy rate x kStemCellBasalCostPerTick x a nominal bone's volume
//          share x gape / kChompFieldBytes a tick, part of the cell's basal (stem::cellBasalPerTick,
//          D96: debt, death and the one-tick reserve treat it as basal);
//   build: (D147) a nominal bone's build (stem::lengthBuildCost(1.26)) x gape / kChompFieldBytes
//          on top of the cell's own step cost, held as the cell's structural mass (D55), paid by
//          the placenta that builds it.
// gape = biteBytes(node), the whole bytes the bite takes.
float biteRentPerTick(const SkeletonNode& node, float entropyRate);
float biteBuildCost(const SkeletonNode& node);

// --- The price of a capacity (D125, D126, Paul 2026-11-29) -------------------------------------
// Every specialised capacity, and every socket, pays in proportion to its size, the unit being the
// cell itself: a capacity of size S cell-equivalents costs kParthenogenesisStepBasalCost x S to
// build (held as the cell's structural mass, D55: paid by the placenta that builds the cell,
// endowed for gen-0, D117, released at death) and kStemCellBasalCostPerTick x S a tick, on top
// of the cell's own step cost and basal. This layer alone decides which capacities a cell has.
// Sizes, every one through existing constants:
//   sockets      each socket: its D93 rent, the entropy rate / kStemCellBasalCostPerTick (D126);
//   gape         a cell that bites (the mouth): a frame (D147), one nominal bone's volume
//                (stem::frameVolumeShare(1.26)) x gape / kChompFieldBytes; it rents by the
//                structure rule, the entropy rate of that (SpecialtySize::basal);
//   sense        every sense the same per area (D94): the taste disc of a tasting cell, the
//                perceptor's cone: senseCostPerTick / kTasteBaseCostPerTick
//                ((radius / seed)^2, times halfAngle / pi for the cone);
//   resistance   the actuator's resistance receptor: the price of a seed sense (a seed taste disc,
//                1); it reads one scalar of its own body (displacement against thrust);
//   flagella     each flagellum socket: the entropy rate (D136: cheap to build, 198 (D143), and to
//                keep, 0.03, like an axon; its cost is the thrust it burns; was a nominal bone, 1);
//   registers    each register slot (template x wired socket):
//                registerSlotUpkeepPerTick / kStemCellBasalCostPerTick;
//   vents        a pore: nothing beyond its socket.
// Where each rent is charged (unchanged lines of stem::payUpkeep): sockets, gape, resistance and
// flagella in the cell's basal (stem::cellBasalPerTick, D96: specialtyRentPerTick); the sense as
// the sensing upkeep (senseCostPerTick); the registers as the register upkeep.
struct SpecialtySize {
  float sockets = 0.0f;
  float gape = 0.0f;
  float sense = 0.0f;
  float resistance = 0.0f;
  float flagella = 0.0f;
  float registers = 0.0f;
  float total() const { return sockets + gape + sense + resistance + flagella + registers; }
  // The part charged in the cell's basal.
  // The gape is a frame and rents by the structure rule (D147): the entropy dial's share of a
  // cell's basal per cell's worth of volume, at the world's rate (D138).
  float basal(float entropyRate) const {
    return sockets + entropyRate * gape + resistance + flagella;
  }
};
// The sizes of a cell's capacities with `registerSlots` register slots (a dead cell senses nothing;
// it pays nothing either way: upkeep is charged to live cells). The entropy-priced sizes (sockets,
// flagella, registers) are at the world's entropy rate (D138).
SpecialtySize specialtySize(const SkeletonNode& node, std::size_t registerSlots, float entropyRate);
// Its build price: kParthenogenesisStepBasalCost x total size (on top of the cell's own step cost).
float specialtyBuildCost(const SkeletonNode& node, std::size_t registerSlots, float entropyRate);
// Its basal rent a tick: kStemCellBasalCostPerTick x basal size (sockets, gape, resistance,
// flagella; part of stem::cellBasalPerTick).
float specialtyRentPerTick(const SkeletonNode& node, float entropyRate);
// The register slots a cell's plan wires (build price): its templates x the sockets its plan's
// bonds leave (outbound plan axons to another locus of `plan`), as stem::registerSlotCount counts
// them on a built body. A cell is priced for the register its plan builds, when it is built.
std::size_t plannedRegisterSlots(const Genome& plan, std::uint32_t locusId,
                                 const SkeletonNode& node);

// The cell's own receptor reading (0-1): P's sense, A's resistance, every other cell's taste.
float senseDrive(const Organism& organism, const SkeletonNode& node);

// Run every receptor of the organism once (P sense, stem taste). Every receptor reads every
// tick; none spends here (sensing is upkeep, senseCostPerTick). `rng` is the organism's stream
// for this tick (from the world's random source; no receptor draws from it).
void runReceptors(Organism& organism, const EnergonField& energon, float cellSize,
                  float sunIntensity, Rng& rng);

// --- Effectors ------------------------------------------------------------------------------
// Ingestion: every mouth in contact with food bites with probability equal to its activation,
// no more than its own store can hold. Value is energy; mastication is entropy.
void runIngestion(Organism& organism, EnergonField& energon, float cellSize, Rng& rng);

// Locomotion for one tick: the flagella's thrust queued by last tick's emission phase (D74), the
// current on each wet cell, body kinematics, the shore (D97: every cell's move stopped at the waterline; none when shore is
// null), then the actuator's resistance reading.
void runLocomotion(Organism& organism, const BarrenWorld& world, float cellSize,
                   float heightScale, float halfExtent, Rng& rng,
                   const ShoreBoundary* shore = nullptr, NonFiniteWatch* watch = nullptr);

}  // namespace capacity
}  // namespace evolab
