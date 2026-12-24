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
//                  the placenta). Tasting never ingests. Touch (D162, every cell): its
//                  collision circle's hard contacts, a cheap specialty (senseContacts,
//                  SpecialtySize::touch).
//   Perceptor (P)  a reshaped taste (2026-11-27, D94): a cone fixed to the cell (body frame; no
//                  gaze, no activation gate), by its heritable cone genes (direction,
//                  half-angle, range; LocusGenes), paid with its upkeep at taste's price per area
//                  (supersedes passive taste); since D162 it reads three states, food by worth
//                  (D127), solid (land or another body, free within the cone) and clear water;
//                  and a light meter (the sun's strength; a cheap specialty, SpecialtySize::light)
//   Mouth (M)      ingestion (bite); store sized to its outbound drain (symmorphosis: what it
//                  can pass on is what it can take in). Tastes as a stem cell.
//   Actuator (A)   proprioceptive resistance receptor (supersedes passive taste). It swims by
//                  its flagellum socket (D74; physics in stem::push / releaseEmissions, not here)
//   Computer (C)   large store (no effector); tastes as a stem cell

#include "sim/Chaos.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace evolab {

class BarrenWorld;
struct Genome;
class EnergonField;
class Organism;
class ShoreBoundary;
class NonFiniteWatch;
struct SkeletonNode;
enum class NeuronType : std::uint8_t;

namespace capacity {

// --- Store ----------------------------------------------------------------------------------
// A cell's store capacity in bytes. The computer, actuator, perceptor and (D195) mouth: the cell's
// own store ceiling (SkeletonNode::storeCeiling, D194), or, with none, its legacy rule (the mouth
// legacyMouthCeiling, the others legacyStoreCeiling). The placenta: its
// placentaStoreCapacity.
std::size_t storeCapacity(const Organism& organism, const SkeletonNode& node);
// The capacity rule of the organism-level cap factors (the only rule until D194): the computer
// lround(kComputerHubStoreMaxBytes x hubStoreCapFactor), at least kStemCellBasalCostPerTick;
// any other cell lround(kNeuronStoreMaxBytes x peripheralStoreCapFactor), at least
// kMouthConveyReserveBytes. Since D194 it is read only (1) by a computer, actuator or perceptor
// with no ceiling of its own (a hand-built body), (2) as the floor of legacyMouthCeiling, (3) by
// the conversion (GenomeIO: the adult ceiling of a genome written before ceilings), and (4) by the
// gen-0 spawn (the adult ceilings seeded from its jittered cap factors, Organism::finalizeSpawn).
std::size_t legacyStoreCeiling(NeuronType kind, float peripheralStoreCapFactor,
                               float hubStoreCapFactor);
// The mouth's capacity rule before D195 (symmorphosis): what its live outbound axons drain in a
// tick (stem::outboundDrainCapacity, by their learned feed weights), at least the legacy
// peripheral rule. Since D195 read only (1) by a mouth with no ceiling of its own (a hand-built
// body) and (2) by the gen-0 spawn (its mouth's adult ceiling, seeded from the body as spawned,
// Organism::finalizeSpawn). The conversion reads the same rule off the genes
// (GenomeIO: adultStoreCeiling, at the axon genes' feed weights).
std::size_t legacyMouthCeiling(const Organism& organism, const SkeletonNode& mouth);
// D194, D195 (Paul 2026-12-05): the cells whose capacity is a store ceiling of their own (a recipe
// gene carried as cell state): the computer, the actuator, the perceptor and the mouth. A stem cell
// (the placenta) keeps its placentaStoreCapacity.
bool hasOwnStoreCeiling(NeuronType kind);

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
// by stochastic rounding): its taste disc for a tasting cell or its sense cone for the perceptor.
// The actuator's resistance receptor, touch and the light meter are charged in the basal
// (specialtyRentPerTick), not here.
float senseCostPerTick(const SkeletonNode& node);
// The mouth's largest bite in whole bytes (Paul 2026-11-29): its bite gene
// (SkeletonNode::biteBytesGene) rounded, kept on 1..kEnergonMaxBytesPerBlob.
int biteBytes(const SkeletonNode& node);
// The gape's price (D112, Paul 2026-11-29): priced like a bone was (D84 build, D86 rent), the seed
// kChompFieldBytes (32 bytes) its nominal as 1.26 is a bone's. Since D147 (2026-11-30) it is a
// bone of cartilage: the seed gape is one nominal bone, built and rented as one. Only a cell that
// bites pays it: the mouth (this capacity layer is where a cell type decides what a cell does; the
// stem core asks it, as it asks senseCostPerTick, and never names a type). Every other cell
// carries the gene inert, free.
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
  // D162 (4): the perceptor's light meter, a cheap specialty like a flagellum (D136): the entropy
  // rate (build kEntropyRate x a cell's build, upkeep kEntropyRate x basal a tick), in the basal.
  float light = 0.0f;
  // D162 (1), Paul 2026-12-01: touch, every live cell, a cheap specialty too (a membrane sense
  // with no reach: it reports what already presses on the cell), the entropy rate of a cell.
  float touch = 0.0f;
  // The read head (Paul 2026-12-24): a gestating placenta's organ, a seed sense in size, as the
  // actuator's resistance (SkeletonNode::readHead), in the basal.
  float readHead = 0.0f;
  float total() const {
    return sockets + gape + sense + resistance + flagella + registers + light + touch + readHead;
  }
  // The part charged in the cell's basal.
  // The gape is a frame and rents by the structure rule (D147): the entropy dial's share of a
  // cell's basal per cell's worth of volume, at the world's rate (D138).
  float basal(float entropyRate) const {
    return sockets + entropyRate * gape + resistance + flagella + light + touch + readHead;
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

// The cell's own receptor reading (0-1): P's cone (food by worth, D127), A's resistance, every
// other cell's taste. Weighted in the state byte by its taste weight (D162).
float senseDrive(const Organism& organism, const SkeletonNode& node);

// --- Senses v1 (D162, Paul 2026-12-01) ---------------------------------------------------------
// Whether a cell of this type has a light meter (the perceptor's; D162 (4)).
bool hasLightMeter(NeuronType type);
// The light meter's reading (0-1): the sun's strength at the tick (DayCycle::sunIntensity: a sine
// by day, 0 by night; 1 in the clean room), as a signal level (diurnalLightConfidence) read back
// as a unit; 0 on a cell without a light meter. No link to food.
float lightReading(const SkeletonNode& node);
// The cone's solid reading (0-1): the share of the perceptor's cone over solid it cannot swim
// through (land, another body; SkeletonNode::coneSolidShare); 0 on a cell without a cone.
float coneSolidReading(const SkeletonNode& node);
// The contact senses of every live body, once a tick before the receptors (CellPopulation::tick),
// from where the bodies are (the end of last tick's motion: the solve's result, read, not
// changed):
//   touch  every cell (dead cells in a body are colliders, not readers): yes or no (Paul
//          2026-12-02), 1 if its collision circle has any hard contact, else 0 (not how many;
//          until then n / (1 + n) for n contacts); a contact is the shore (the circle reaches dry land: the shore
//          field's distance within the radius), another body's cell or bone (any collider of
//          another body), or one of its own cells it is not bonded to (no bone joins them),
//          each within the two radii plus kContactTouchTolerance (the touch test made after the
//          exclusion, as the dock pass makes it);
//   solid  the perceptor's cone (its direction and the range it samples food over this tick):
//          the share of its area over dry land or inside another body's cell or bone collider,
//          sampled on a polar grid of spacing kSubstepTravelRadii x the cell radius (the
//          cross-body pass's step: nothing a cell wide hides between samples), each sample
//          weighted by its area. Free within the area the cone pays for (D162 (3)).
// `shore` may be null (no land).
void senseContacts(std::vector<Organism>& population, const ShoreBoundary* shore, float cellSize,
                   float sunIntensity);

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
