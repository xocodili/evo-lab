#pragma once

// Generic stem-cell core (physics-first baseline, 2026-11-23).
//
// One rule set for every cell of a camper, whatever its type. A cell knows only its own store
// and the bytes delivered on its inbound axons. Energy crosses a cell boundary only along an
// axon, or between a cell and the field. Every cost and every conversion loss is entropy (D107), every tick is paid
// (unpaid cost becomes debt), and every change to a store is booked in the cell's ledger.
//
// Cell type appears in exactly two places, both outside the core rules:
//   - capacities: which receptor / effector a cell has (P scans, M bites; A reads its resistance) and its
//     store capacity (the hub capacity of C);
//   - the gen-0 seed: starting values of the per-cell activation bias gene.

#include "sim/Energon.hpp"
#include "sim/Chaos.hpp"
#include "sim/Organism.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

namespace evolab {
class BarrenWorld;
}

namespace evolab::stem {

// --- What wiring and membrane cost (D84, D86, D93, 2026-11-27) ------------------------------
// Length is priced against the nominal bone, nominalBoneLength(kWorldCellSize) (1.26): a bone or
// an axon of that length pays today's flat price, a longer one proportionally more, like a
// resistor. No new constants: every price is an existing constant times the length ratio.
// Fractions are paid in whole bytes by stochastic rounding (Rng::roundStochastic) on the
// caller's keyed stream, as the register's 0.03-per-slot upkeep is, so the mean is exact.
//
// An axon's (and so its bone's) length: its rest length gene (nominal if not seated yet).
float axonBoneLength(const NeuralAxon& axon);
// length / nominalBoneLength(kWorldCellSize).
float boneLengthRatio(float length);
// A flat price `base` for a thing of nominal length, scaled to `length`: base x length / 1.26.
float lengthPricedCost(float base, float length);
// D84: what a placed thing with a length costs to build (a bone, an axon, the cord):
// kParthenogenesisStepBasalCost x length / 1.26. A cell itself costs the flat step cost. (An HGT
// insertion: lengthPricedCost(kHgtInsertionCostBytes, length).)
float lengthBuildCost(float length);
// D86 (a): an axon's rent, kAxonTransitBasalCostPerTick x length / 1.26 per tick.
float axonRentPerTick(const NeuralAxon& axon);
// D95: the unpaid rent an axon tolerates before it is pruned: the old threshold
// (kNeuronBasalGraceTicks x kAxonTransitBasalCostPerTick) x length / 1.26 x its grace gene.
float axonGraceBytes(const NeuralAxon& axon);
// D86 (b): the fraction of the bytes lost as entropy on one hop along a wire of this length,
// kConversionLossRate x length / 1.26 (at most 1). 1 - this is the hop's efficiency.
float hopLossRate(float length);
// D93: a cell's membrane rent, kEntropyRate per socket per tick, wired or sealed (every socket
// the cell has; socket count will become heritable, D92).
float socketRentPerTick(const SkeletonNode& node);
// D96: a cell's basal metabolic cost per tick: kStemCellBasalCostPerTick plus its socket rent
// (structural, paid by the cell as basal). Everything that treats basal (the due and its debt,
// the death threshold of kNeuronBasalGraceTicks of basal, the push's one-tick reserve) uses this.
float cellBasalPerTick(const SkeletonNode& node);
// The mean upkeep payUpkeep charges a body per tick: every live cell's basal (with socket rent),
// register and sensing upkeep (taste, or the perceptor's cone: capacity::senseCostPerTick), and
// every axon's rent that a live cell pays. Activity costs (stroke, plasticity, bites) are not
// upkeep and are left out. For telemetry (the inspector).
float meanUpkeepPerTick(const Organism& organism);

// --- Genes ----------------------------------------------------------------------------------
// Gen-0 seed: write seed values (jittered) into every gene of a freshly built camper.
void seedGenes(Organism& organism, Rng& rng);
// Seed one axon's genes (jittered gen-0 seeds), learned state at the gene values.
void seedAxonGenes(NeuralAxon& axon, Rng& rng);

// --- Endowment ------------------------------------------------------------------------------
// Pour `units` into the organism's live cells, water-filling by capacity (every cell rises to
// the same fill fraction). Booked as ledgerBirthIn. Returns units placed (rest is entropy).
std::uint64_t endowOrganism(Organism& organism, std::uint64_t units);

// --- Booked store operations ----------------------------------------------------------------
std::size_t cellCapacity(const Organism& organism, const SkeletonNode& node);
// Spend from the cell's own store (entropy). Returns units actually spent.
std::uint32_t spendFromCell(Organism& organism, SkeletonNode& node, std::uint32_t units);
// Spend only if the whole amount is available (optional costs: scan, stroke, plasticity).
bool trySpendFromCell(Organism& organism, SkeletonNode& node, std::uint32_t units);
// Credit freshly ingested units carrying one field byte's value (bounded by capacity; overflow
// is entropy). Returns units stored.
std::uint32_t creditIngested(Organism& organism, SkeletonNode& node, std::uint8_t valueByte,
                             std::uint32_t units);
// Value is energy: storage units produced from field bytes of these values (stochastic rounding).
std::uint32_t unitsFromFieldBytes(const std::uint8_t* bytes, int count, Rng& rng);
// The most units one field byte of this value can yield (the upper end of the stochastic
// rounding in unitsFromFieldBytes). Used to size a bite so it never overflows the store.
std::uint32_t maxUnitsFromFieldByte(std::uint8_t value);

// --- Tick phases (called by CellPopulation for campers) -------------------------------------
void beginTick(Organism& organism);
// Activation = bias + sum(weight * deviation of the delivered byte from the axon's own recent
// mean); sets capacity drives (e.g. stroke bytes).
void computeActivations(Organism& organism, Rng& rng);
// The level a cell secretes (0..kSignalLevelMax, 64 levels, D60/D69): its own fill and receptor
// reading, mixed by a heritable weight.
std::uint8_t stemStateByte(const Organism& organism, const SkeletonNode& node);
// Every live cell emits its stem state on every outbound axon (same phase for all). Each
// transmission arrives with the 3% signal loss (jitterSignalLevel, NeuronSignal.hpp), drawn on a
// stream per axon keyed by its id. Records the bits the cell's level flipped (the price of change,
// paid in payUpkeep).
void emitSignals(Organism& organism, std::uint64_t simTick, Rng& rng);
// Bytes an axon can carry this tick: its learned feed weight times the channel capacity, never
// below one byte (an idle axon narrows but never closes).
int axonFeedBandwidth(const NeuralAxon& axon);
// Symmorphosis: what a cell can pass on in one tick, the summed feed bandwidth of its live
// (connected) outbound axons. Learned trust, not a neighbour count.
std::size_t outboundDrainCapacity(const Organism& organism, const SkeletonNode& node);
// The feed weight's use-it-or-lose-it update after an axon carried `carried` of `bandwidth`.
void updateFeedWeight(NeuralAxon& axon, std::uint32_t carried, int bandwidth, float forgetTicks);

// --- Signal register and push rule v2 (D57, 2026-11-26) -------------------------------------
// A cell's input pattern: slot kRegisterOwnSlot is its own state byte (what it emitted this tick),
// slot 1 + s the state byte last received on socket s (with several axons into the socket, the
// rounded mean of the latest deliveries); nullopt = nothing there (an empty socket, or one on
// which nothing has been received). Absent slots are left out of the match. One slot per socket
// of the cell, so its length is 1 + the cell's socket count (D92).
using RegisterInputs = std::vector<std::optional<std::uint8_t>>;
RegisterInputs registerInputs(const Organism& organism, const SkeletonNode& node);
// match = exp(-mean over present slots of ((S - T) / sigma)^2); 0 if no slot is present.
float templateMatch(const RegisterTemplate& t, const RegisterInputs& inputs);
// The best-matching template (ties: the earlier one), or -1 for an empty register.
int bestTemplate(const EnergyRegister& reg, const RegisterInputs& inputs, float* match = nullptr);
// The price of change (D62/D69/D116; strict CMOS, world physics): a cell pays kEntropyRate per
// bit its 6-bit signal level flips (popcount(old XOR new), emitSignals) and per bit its 6-bit
// valves flip when its winning template switches (valveBitsFlipped, push: the same rule, summed
// over the valves); a steady cell pays nothing. Paid by the changing cell in payUpkeep, by
// stochastic rounding, as entropy; unpaid, debt.
//
// Bits flipped across the valves between template `fromTemplate` and `toTemplate` over the first
// `sockets` sockets: the sum over sockets of popcount(old level XOR new level), plain binary
// (D116); with no template (-1) every valve is closed, level 0.
std::size_t valveBitsFlipped(const EnergyRegister& reg, int fromTemplate, int toTemplate,
                             std::size_t sockets);
// This tick's price of change for the cell: (level bits + valve bits flipped) x kEntropyRate.
float changeCostThisTick(const SkeletonNode& node);
// Power-up (D120, 2026-11-29, Paul): a cell built by a placenta switches on from dark (level 0)
// and closed (every valve 0, no winner yet), so its first level and first valves are a change it
// pays for once, per bit, from its own store (as built). A gen-0 body is spawned, not built: it
// starts as if born, already switched on. Called once at each gen-0 spawn site (finalizeSpawn,
// spawnOrganismFromGenome), it sets every live cell's last level to the level it secretes now
// (stemStateByte) and its last winner to the template that wins on what it would read with every
// cell lit so (each level delivered along its axons, exactly: bestTemplate on registerInputs), so
// its first tick pays only for what changes from there. No draws; the body's axons are untouched.
void switchOnAtSpawn(Organism& organism);
// Register upkeep slots: templates x wired sockets (sockets holding an outbound capped axon to a
// live cell); each pays kRegisterSlotUpkeepPerTick per tick.
std::size_t registerSlotCount(const Organism& organism, const SkeletonNode& node);
// Bytes a drive of 1 pushes into a bud sac per tick: the bandwidth of the cord the sac becomes
// (the organism's cord axon feed-weight gene, D33), max(1, floor(feedWeight x channel capacity)).
int sacFeedBandwidth(const Organism& organism);
// The push (replaces gradient conveyance). Every live cell's best template sets its routing
// vector (each valve's drive, level / 63, D116); every capped axon to a live cell (cords included) carries drive[its socket at the
// sender] x its own bandwidth (twins each their own bandwidth, from the socket's one drive), the
// fill gradient ignored, whatever the socket's type. A drive on a socket with no outbound axon
// does what the socket's type says (D71): on an empty bud site with room it pushes the same way
// (x sacFeedBandwidth) into that socket's bud sac; on a vent it moves drive x
// kAxonChannelCapacity units out of the cell (D71, D107): kEntropyRate of them is entropy (the
// emission's dial) and the rest leave at the socket as tape (layTape); on a flagellum it spends
// drive x kAxonChannelCapacity units as work (entropy, D74, D107), its thrust given by the
// emission phase; on a junction (a planned neighbour not built yet, a broken bond) it moves
// nothing and the energy stays with the sender. An open axon of a live cell (D101, D102) carries
// the drive on its socket x its bandwidth like a capped one, pays its length's hop loss and the
// dial as entropy, and the rest leaves at its tip as tape. All flows are computed from
// start-of-phase stores, then each sender's flows are scaled to its spendable store (held less
// its own one-tick upkeep) and each receiver's to its room (a sac's room: the placenta capacity
// gene less what it holds; the water has none); whole bytes by stochastic rounding, never past
// the sender's store or the receiver's capacity. Every hop pays the hop loss of its wire as
// entropy (hopLossRate of the axon's length; into a sac, of the cord length the sac becomes;
// D86), paid by the sender. What leaves into the water waits in Organism::emissions for
// releaseEmissions. Then every sac leaks kEntropyRate of its contents at its socket (D70; an
// empty sac is gone). Hebbian feed-weight learning updates every axon's bandwidth from what it
// carried.
void push(Organism& organism, std::uint64_t simTick, Rng& rng);
// Units held in the organism's bud sacs.
std::uint64_t organismSacStore(const Organism& organism);
// A sac is dissolved (its cell or socket gone; an unfed sac leaks away instead, D70): its
// contents go into the water at its cell less the world entropy rate (as a shell does). Removes
// the sac. Returns the units released (before entropy).
std::uint64_t releaseSac(Organism& organism, std::size_t sacIndex, EnergonField& field, Rng& rng);

// Basal + socket rent (D93) + register (per template per wired socket) + sensing + the price of
// change (D62/D69) + inbound-axon rent (length-scaled, D86), with debt. Kills cells / prunes axons past the grace amount.
void payUpkeep(Organism& organism, EnergonField& field, Rng& rng);
// Three-factor plasticity on every axon's believe weight; costs the receiving cell energy.
void learn(Organism& organism, Rng& rng);

// Kill one cell (every death path goes through here or killCells). Its last act (D35): pass its
// store to live neighbours over its connected axons (either direction; per axon at most the
// axon's bandwidth and the receiver's room; shared proportionally; hop loss is entropy; booked as
// axon out / axon in). Only what cannot be passed is released to the field at the exchange rate
// (value is energy). Then its axons are detached by the ordinary death rules.
void killCell(Organism& organism, SkeletonNode& node, EnergonField& field, Rng& rng);
// Kill several cells in one simultaneous death: each passes only to live cells outside the set.
void killCells(Organism& organism, const std::vector<std::uint32_t>& nodeIds, EnergonField& field,
               Rng& rng);

// The organism-death rule, shared by every path that removes a cell (killCells, a graft that
// moves a cell away): an organism left with no live functional cell is dead, and what its nodes
// still hold is released to the field. Returns true if the organism is dead by this rule.
bool settleOrganismDeath(Organism& organism, EnergonField& field, Rng& rng);

// Ledger check: store == ingested + axonIn + birthIn + graftIn - axonOut - spent - released
// - birthOut - graftOut - discarded - builtOut, and structuralMass == structureIn - structureOut,
// for every node. Returns the number of nodes that do not balance.
int ledgerImbalancedNodes(const Organism& organism);

// --- Structural mass (D55, 2026-11-26) ------------------------------------------------------
// What a cell, an axon or a bone cost to build is not lost: it is held as structural mass where
// it was placed (SkeletonNode::structuralMass, NeuralAxon::structuralMass) and goes into the
// water as raw energon, less the world entropy rate, when that tissue is deleted.
//
// Pay `units` from the builder's store into structure (all or nothing; booked ledgerBuiltOut, no
// entropy). The caller books the units where they were placed.
bool tryBuildFromCell(Organism& organism, SkeletonNode& builder, std::uint32_t units);
// Book structural mass into a cell (ledgerStructureIn).
void bookCellStructure(SkeletonNode& cell, std::uint32_t units);
// Release `units` of structural mass at a point: kEntropyRate of it (stochastic rounding) is
// entropy, the rest goes to the field as every release does. Returns units.
std::uint64_t releaseStructureAt(Organism& organism, float x, float y, float z,
                                 std::uint64_t units, EnergonField& field, Rng& rng);
// Release a cell's structural mass (plus `extraUnits` already taken off removed axons, released
// with it in one batch) at the cell; booked ledgerStructureOut. Returns units released.
std::uint64_t releaseNodeStructure(Organism& organism, SkeletonNode& node, EnergonField& field,
                                   Rng& rng, std::uint64_t extraUnits = 0);
// Release an axon's structural mass at its live end (or any end still in the body).
std::uint64_t releaseAxonStructure(Organism& organism, NeuralAxon& axon, EnergonField& field,
                                   Rng& rng);
// Every cell's and axon's structural mass.
std::uint64_t organismStructuralMass(const Organism& organism);
// Stores (bud sacs included) + structural mass + emissions on their way to the water + cumulative
// entropy + cumulative releases to the field.
std::int64_t organismEnergy(const Organism& organism);
// organismEnergy - endowment - taken from the field: zero for a body that has not traded energy
// with another body (a birth, a split, a graft move energy between bodies; summed over the
// population those cancel).
std::int64_t organismLedgerDrift(const Organism& organism);
// Prune every axon marked for pruning (unpaid upkeep), releasing its structural mass.
int pruneAxons(Organism& organism, EnergonField& field, Rng& rng);

// Dead-cell deletion (D55, 2026-11-26). Every dead cell is removed from the body: what its store
// still holds goes to the field (it holds none: it recycled at death, D35), its structural mass
// goes into the water less the world entropy rate, and the node is freed. Each of its axons
// with a live end left becomes dangling, open at the removed end, its bone a free stick on its
// live cell; one with no live end left is deleted and its structural mass released with the
// shell. The body is not split here (see disposeDeadTissuePass).
struct DisposalReport {
  int cellsRemoved = 0;
  int axonsFreed = 0;    // became (or stayed) dangling with a free stick
  int axonsRemoved = 0;  // no live end left
  std::uint64_t structureReleased = 0;  // units, before the entropy rate
};
DisposalReport disposeDeadCells(Organism& organism, EnergonField& field, Rng& rng);

// --- Shearing (D124, 2026-11-29, Paul) ------------------------------------------------------
// Bones under tension break. Every axon is a bone (D56); after the body's motion of the tick (its
// bone solve, the shore's re-solve and the cross-body shove, which is rigid and moves no bone's
// length), each axon whose bone is longer than its own rest length breaks with chance
// kEntropyRate x strain. A broken bone is a broken axon: nothing reconnects, it is detached from
// both cells and removed, and everything it holds goes into the water as energon (below). A body
// left in pieces is split at the end of the tick by the existing rule (disposeDeadTissuePass,
// D55's split). No new constant, threshold or special case: the cord, a twin, a graft's bond and
// a muscle are bones like any other.
//
// The bone's strain: max(0, length - rest) / rest, `length` the distance between its two cells in
// the body's plane (XZ, the solver's geometry; D47), `rest` the axon's own rest-length gene (not
// its bundle's mean, and not its contracted target: a contracting fibre shorter than its rest is
// under no tension). An axon with no cell at one end (a free stick, AxonBones.hpp: its tip is
// held rigid at one rest length from its live cell, so its length is its rest by construction) or
// not yet seated (no rest length) has strain 0.
float axonBoneStrain(const Organism& organism, const NeuralAxon& axon);
// Release a broken axon's holdings into the water, nothing to its cells: its content (an axon holds
// none between phases: the push moves bytes store to store within the phase, D11, and what an open
// axon bleeds waits in Organism::emissions, which is empty outside the push and emission phases;
// so 0 in this model) and its structure (its booked structural mass, D55), the structure less the
// world entropy rate as every release of structure (releaseStructureAt), the rest packed as every
// release packs (hot bytes, 255, and one partial byte; the rounding remainder is entropy) and laid
// as compact pellets (D110, D118) from its source cell's surface along the bone toward its
// destination cell (where the bone was). Draws only on `rng` (the stochastic rounding of the
// entropy). Its unpaid upkeep debt goes with it (as a pruned axon's). Returns the units released
// (before entropy). The axon is left in the body with nothing booked; the caller removes it.
std::uint64_t releaseBrokenAxon(Organism& organism, NeuralAxon& axon, EnergonField& field,
                                Rng& rng);
struct ShearReport {
  int bonesBroken = 0;
  std::uint64_t structureReleased = 0;  // units, before the entropy rate
};
// The shear pass for one body: every axon draws on its own stream, `base.fork(axon id)` (D11,
// D105: order-independent; no other draw moves): one chance draw if its strain is above 0, then
// its release's draws if it breaks. Every strain is read from the same pose before anything is
// removed. Broken axons are released (releaseBrokenAxon) and erased; the body's kinematic state is
// then taken from where its cells are at the next body step (its bone graph changed).
ShearReport shearBones(Organism& organism, EnergonField& field, const Rng& base);

// --- Emission (D70, D71, D73, D74, D101-D103, D107; 2026-11-29) ------------------------------
// The world direction out of a cell's socket: its turn in the cell's own count (socketLinkTurn,
// D98, D100) read at the cell (frameTurnToWorldDirection).
float socketWorldYaw(const Organism& organism, const SkeletonNode& node, std::uint8_t socket);
// Where a socket meets the water: the cell's surface (one collider radius out) along `yaw`.
void socketPoint(const SkeletonNode& node, float yaw, float& x, float& z);
// The template that won the cell's last push (nullptr: none).
const RegisterTemplate* winningTemplate(const SkeletonNode& node);
// Byte i of a template's emission pattern (cyclic), on 1..255 (1 for no template).
std::uint8_t emissionPatternByte(const RegisterTemplate* t, std::size_t i);
// D73, D107: `units` of energy as tape. Their value (units x kStorageUnitFieldValue, a whole
// number by stochastic rounding) laid as the pattern's bytes from the cell's emission phase,
// cyclically (advancing it); the last byte holds what is left of the value, so the bytes' sum is
// the value exactly. No floor per byte; gen-0's (1, 1, 1) lays about 14 bytes per unit.
std::vector<std::uint8_t> layTape(SkeletonNode& node, const RegisterTemplate* t,
                                  std::uint64_t units, Rng& rng);
// Units held in the body's emissions (left a store, not yet in the water).
std::uint64_t organismEmissionUnits(const Organism& organism);
// The emission phase, once per tick for every organism right after its push
// (CellPopulation::tick): the emissions go into the water. A vent's tape (D73) as compact pellets
// of up to kEnergonMaxBytesPerBlob bytes, each one byte pitch long whatever its byte count, the
// first at the socket point and each further one a pitch further out along the socket's
// direction; an open axon's the same at its tip, along the axon; a sac's leak as the bytes every
// release packs (hot 255s and one partial byte, the rounding remainder entropy), as pellets from
// its socket outward. A flagellum's stroke (D74, D103): while its cell is wet,
// an impulse of its units x kActuatorThrustPerStrokeByte x kFlagellumThrustEfficiency x the
// body's wet share, away from the socket, queued for the next body step
// (Organism::queuedImpulses); the water takes the equal and opposite impulse in a parcel of one
// cell: the free strings within one cell radius behind the socket move nodes x the body's move
// along the socket's direction. Its units were entropy at the push; nothing is released for it.
void releaseEmissions(Organism& organism, const BarrenWorld& world, EnergonField& field,
                      Rng& rng);

}  // namespace evolab::stem
