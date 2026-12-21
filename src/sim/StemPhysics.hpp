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
class ShoreBoundary;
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
// D143 (2026-11-30; supersedes D84's 8 x length / 1.26): what a placed thing with a length costs
// to build (a bone, an axon, the cord, a fused or re-docked axon's bone), by its volume against
// a cell's (2D: area): kParthenogenesisStepBasalCost x capsule area (2 r L + pi r^2, r =
// kBoneColliderRadius) / cell disc area (pi R^2, R = cellColliderRadius(kWorldCellSize)); about
// 14% of a cell at the nominal 1.26, 20% on a 1.78 diagonal. A cell itself costs the flat step
// cost. The one bone price: every caller that builds a bone uses it.
float lengthBuildCost(float length);
// D202 (bore, Paul's ruling): an axon's build on `length`: lengthBuildCost(length) x its capacity
// / kSignalBits (axonBoreShare; exactly the length price at the seed layout). Where an axon is
// built (a GROW's joining axon, a WIRE, the cord, a spawned body's endowment); its bone is
// priced on its own (lengthBuildCost).
float axonBuildCost(const NeuralAxon& axon, float length);
// D206 (growth over ticks): the inverse of axonBuildCost, the length whose price is `units`
// (negative below the price of length 0, the capsule's end caps).
float axonLengthAtPrice(const NeuralAxon& axon, double units);
// D143, D147: a frame's volume against a cell's (2D: area): a capsule of radius
// kBoneColliderRadius around `length` over a cell's disc (radius cellColliderRadius(
// kWorldCellSize)); 0.144 at 1.26. The one share for a bone's, an axon's and the gape's build
// (x kParthenogenesisStepBasalCost) and rent (x the entropy rate x kStemCellBasalCostPerTick).
float frameVolumeShare(float length);
// D147 (2026-11-30; supersedes D132's formula): an axon's rent, the structure rule, the world's
// entropy rate (D138) x kStemCellBasalCostPerTick x frameVolumeShare(length) per tick (about
// 0.0043 at the nominal length and the default rate; was 0.03 x length / 1.26). Its use is paid
// as hop loss (D86 b, unchanged). D202 (bore): times its capacity / kSignalBits (axonBoreShare).
float axonRentPerTick(const NeuralAxon& axon, float entropyRate);
// (axonGraceBytes and cellUpkeepPerTick, D133, are declared with meanUpkeepPerTick below.)
//
// --- The tank (D157, Paul 2026-11-30): storage is structure ----------------------------------
// One cell of storage is kStemCellStorageMaxBytes: a tank of `bytes` is bytes /
// kStemCellStorageMaxBytes of a cell's volume (D143's volume for volume, as frameVolumeShare is
// for a frame). The one share for a tank's build and rent.
float tankVolumeShare(std::uint64_t bytes);
// Its build price (D143): kParthenogenesisStepBasalCost x tankVolumeShare (about 0.019 a byte).
float tankBuildCost(std::uint64_t bytes);
// That price held as structure, in whole units: tankBuildCost(bytes) rounded up to the next unit,
// computed in integers (no draw), so a tank's structure is always this function of its size and
// a tank grown or digested in any steps books exactly the difference.
std::uint32_t tankStructure(std::uint64_t bytes);
// Its rent a tick, by the structure rule (D147): the world's entropy rate (D138) x
// kStemCellBasalCostPerTick x tankVolumeShare(tankBytes). Not part of cellUpkeepPerTick (the
// tank pays for itself, as the placenta's tissue does, D146: its shortfall digests it, never
// debt, so it neither moves the cell's grace, D134, nor its push reserve, D150).
float tankRentPerTick(const SkeletonNode& node, float entropyRate);
// `arriving` bytes are about to land in the cell's store (a bite, a push, a death's recycling,
// a placenta's starting store: every path that grows a store by bytes from elsewhere). Those
// beyond its tank grow the tank to hold the store as it will stand (store + arriving, up to
// `capacity`; never shrinking it), and pay the growth's structure (tankStructure) from
// themselves: booked ledgerBuiltOut and as the cell's structure. Returns the bytes so taken; the
// caller lands `arriving` less that (which the grown tank holds whenever arriving fits the
// capacity). A store already above its tank (set by hand) pays what the arriving bytes cannot
// from itself, so the store never exceeds its tank after a landing.
std::uint32_t landInStore(SkeletonNode& node, std::size_t capacity, std::uint32_t arriving);
// Grow the tank to hold `bytes` (never shrinking it) with its structure paid by someone else
// (an endowment, D117; a placenta building a child's cell, D33): books the structure into the
// cell (ledgerStructureIn) and returns those units, for the caller to book where they came from.
std::uint32_t growTankTo(SkeletonNode& node, std::uint64_t bytes);
// D86 (b): the fraction of the bytes lost as entropy on one hop along a wire of this length,
// kConversionLossRate x length / 1.26 (at most 1). 1 - this is the hop's efficiency.
float hopLossRate(float length, float entropyRate);
// D93: a cell's membrane rent, kEntropyRate per socket per tick, wired or sealed (every socket
// the cell has; socket count will become heritable, D92).
float socketRentPerTick(const SkeletonNode& node, float entropyRate);
// D96: a cell's basal metabolic cost per tick: kStemCellBasalCostPerTick plus its socket rent
// (structural, paid by the cell as basal). Everything that treats basal (the due and its debt,
// the push's one-tick reserve) uses this. Death past the cell's grace (D134) uses the whole
// upkeep, cellUpkeepPerTick.
float cellBasalPerTick(const SkeletonNode& node, float entropyRate);
// The mean upkeep payUpkeep charges a body per tick: every live cell's basal (with socket rent),
// register and sensing upkeep (taste, or the perceptor's cone: capacity::senseCostPerTick), and
// every axon's rent that a live cell pays, and every live cell's tank rent (D157). Activity costs
// (stroke, plasticity, bites) are not upkeep and are left out. For telemetry (the inspector).
float meanUpkeepPerTick(const Organism& organism, float entropyRate);
// One live cell's share of that: what payUpkeep charges it every tick (its basal with its
// specialties and sockets, its register, its sensing, and the rent of every axon it pays: a
// capped axon's sender since D86's amendment of 2026-12-06 (its receiver before), an open one's
// live end). 0 for a dead cell. Activity costs are left out.
float cellUpkeepPerTick(const Organism& organism, const SkeletonNode& node, float entropyRate);
// D133 (Paul 2026-11-29; refines D95): the debt in whole bytes an axon may carry before it is
// pruned: its grace gene x its paying cell's whole upkeep a tick (cellUpkeepPerTick) x length /
// 1.26. At the gen-0 seed gene (3), three ticks of its cell's spending. 0 with no live
// payer.
float axonGraceBytes(const Organism& organism, const NeuralAxon& axon, float entropyRate);

// --- Genes ----------------------------------------------------------------------------------
// Gen-0 seed: write seed values (jittered) into every gene of a freshly built camper.
void seedGenes(Organism& organism, float entropyRate, Rng& rng);
// Seed one axon's genes (jittered gen-0 seeds), learned state at the gene values.
void seedAxonGenes(NeuralAxon& axon, float entropyRate, Rng& rng);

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
// Activation, per sense (D202; D165 at width 1) = bias + sum over inbound axons and senses of
// senseWeight[s] x (x - its recent mean) / 6, x the sense's field as a fraction of its width
// (level / (2^w - 1)), + selfWeight x sum over the senses of its own last signal of (x - its
// recent mean) / 6 (D148, the same reading), kept on [0, 1].
void computeActivations(Organism& organism, Rng& rng);
// The cell's six sense readings (SenseBit order: fill, taste, touch, acting, solid, light), 0..1.
using SenseReadings = std::array<float, kSignalBits>;
SenseReadings stemSenseReadings(const Organism& organism, const SkeletonNode& node);
// The 6-bit signal of D165: bit b set when sense b's reading, on the level scale, is above 0 and
// at least the cell's own threshold for it (touch: above 0). Every sense's on/off, whatever the
// widths; at width 1 per sense, the cell's own signal (D202).
std::uint8_t stemStateByte(const Organism& organism, const SkeletonNode& node);
// D202 (ruling 4): the cell's emission widths, per sense the finest width it has on any of the
// cell's outbound connected axons; 0 where none carries it (strict ruling 4: not heard, not
// emitted).
SignalLayout emissionWidths(const Organism& organism, const SkeletonNode& node);
// D202: the signal the cell secretes now at `widths`: each sense's level (senseLevel,
// NeuronSignal.hpp: level 0 below D165's rule, above it spread linearly or logarithmically by
// sense), Gray-coded.
OwnSignal stemStateSignal(const Organism& organism, const SkeletonNode& node,
                          const SignalLayout& widths);
// Every live cell emits its stem state (D202: its own signal at its emission widths) and every
// outbound connected axon carries it at the axon's layout (packForAxon). Each bit its signal
// flips faults at the entropy rate and keeps its old value (flipWithFaults, NeuronSignal.hpp; D165
// follow-up), drawn on a stream per cell keyed by its id; what it emits reaches its axons exactly. Records the bits the cell tried to flip (the price of change, paid in
// payUpkeep, faults included) and folds the signal into its recent means (D148, D165).
void emitSignals(Organism& organism, std::uint64_t simTick, float entropyRate, Rng& rng);
// Bytes an axon can carry this tick: its learned feed weight times the channel capacity, never
// below one byte (an idle axon narrows but never closes).
int axonFeedBandwidth(const NeuralAxon& axon);
// Symmorphosis: what a cell can pass on in one tick, the summed feed bandwidth of its live
// (connected) outbound axons. Learned trust, not a neighbour count.
std::size_t outboundDrainCapacity(const Organism& organism, const SkeletonNode& node);
// The feed weight's use-it-or-lose-it update after an axon carried `carried` of `bandwidth`.
void updateFeedWeight(NeuralAxon& axon, std::uint32_t carried, int bandwidth, float forgetTicks);

// --- Signal register and push rule v2 (D57, 2026-11-26) -------------------------------------
// A cell's input pattern: slot kRegisterOwnSlot is its own signal (what it emitted this tick,
// each sense at its emission width, D202), slot 1 + s the signal last received on socket s
// (D202: per sense the field's fraction level / (2^w - 1) of the axon's width; with several axons
// into the socket, the highest of their fractions, at width 1 D165's bitwise OR); nullopt =
// nothing there (an empty socket, one on which nothing has been received, or no sense carried).
// Absent slots, and senses not carried, are left out of the match. One slot per socket of the
// cell, so its length is 1 + the cell's socket count (D92).
struct SlotReading {
  std::array<float, kSignalBits> x{};  // per sense, its fraction 0..1
  std::uint8_t carried = 0;            // bit s: sense s is carried (width > 0)
  SlotReading() = default;
  // A width-1 reading of D165's 6-bit signal, every sense carried (tests, conversions).
  SlotReading(std::uint8_t bits);  // NOLINT(google-explicit-constructor): a 6-bit signal
};
using RegisterInputs = std::vector<std::optional<SlotReading>>;
// The own slot of a cell's input pattern from its own signal (nullopt: it hears nothing).
std::optional<SlotReading> ownSlotReading(const OwnSignal& own);
RegisterInputs registerInputs(const Organism& organism, const SkeletonNode& node);
// Matching by distance (D202 step 2; D165's bitwise match at width 1): over the present slots and
// their carried senses, the care sum (in care-level units, careWeight) and the disagreement, the
// care-weighted sum of |x - e| (x the field's fraction, e = expected / 63).
struct TemplateMatchCount {
  double cared = 0.0;        // C = sum c
  double disagreeing = 0.0;  // D = sum c |x - e|
  double agreeing() const { return cared - disagreeing; }
  // match = 1 - D / C, computed as (C - D) / C; 0 if no care is present.
  float match() const;
};
TemplateMatchCount templateMatchCount(const RegisterTemplate& t, const RegisterInputs& inputs);
// match = 1 - sum c |x - e| / sum c; 0 if no care is present. At width 1 with converted levels,
// agreeing cared bits / cared bits exactly (D165).
float templateMatch(const RegisterTemplate& t, const RegisterInputs& inputs);
// The best-matching template (highest share, compared exactly; ties: the earlier one), or -1 for
// an empty register.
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
float changeCostThisTick(const SkeletonNode& node, float entropyRate);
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
// The same for a sac on `cell`, by the cord axon feed-weight gene of the cell's own plan (D123;
// cellFruitingGenes): what the push uses.
int sacFeedBandwidth(const Organism& organism, const SkeletonNode& cell);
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
void push(Organism& organism, std::uint64_t simTick, float entropyRate, Rng& rng);
// Units held in the organism's bud sacs.
std::uint64_t organismSacStore(const Organism& organism);
// A sac is dissolved (its cell or socket gone; an unfed sac leaks away instead, D70): its
// contents go into the water at its cell less the world entropy rate (as a shell does). Removes
// the sac. Returns the units released (before entropy).
std::uint64_t releaseSac(Organism& organism, std::size_t sacIndex, EnergonField& field,
                         float entropyRate, Rng& rng);

// The tank's rent first (D157: unpaid, it digests the tank, never debt); then basal + socket rent
// (D93) + register (per template per wired socket) + sensing + the price of change (D62/D69) +
// outbound-axon rent (length-scaled, D86; the sender pays since 2026-12-06), with debt. Kills cells / prunes axons past the grace amount.
void payUpkeep(Organism& organism, EnergonField& field, float entropyRate, Rng& rng);
// Three-factor plasticity on every axon's believe weight; costs the receiving cell energy.
void learn(Organism& organism, float entropyRate, Rng& rng);

// Kill one cell (every death path goes through here or killCells). D236 (Paul 2026-12-11;
// supersedes D35's one-tick recycling): the cell begins dying (CellDeathStage::Dying). It is dead
// for every check from now (alive false: viability, camper and organism-alive counts; it stops
// eating, sensing, paying upkeep and learning) and its light goes out (D66). It keeps its store and
// its place in the body. Every capped axon into it opens at it (D220: it bleeds; it withers only if
// its maker stops paying, pruneAxons), except a gestating bud's cord (its placenta is withdrawn,
// releaseBud). From the next push it pushes its store along its own capped axons into live cells,
// its open axons and its sockets by the drives of the template that won its last push (frozen),
// with bandwidth, receiver room and hop loss as usual (stem::push); the first push that moves 0
// bytes makes it Dead, and the deletion pass sends the rest of its store and its structure into the
// water and removes it, its own axons with it (disposeDeadCells). Then the organism-death rule.
void killCell(Organism& organism, SkeletonNode& node, EnergonField& field, float entropyRate,
              Rng& rng);
// Kill several cells in one simultaneous death: each passes only to live cells outside the set.
void killCells(Organism& organism, const std::vector<std::uint32_t>& nodeIds, EnergonField& field,
               float entropyRate, Rng& rng);

// The organism-death rule, shared by every path that removes a cell (killCells and the
// other death paths): an organism left with no live functional cell is dead, and what its nodes
// still hold is released to the field. Returns true if the organism is dead by this rule.
bool settleOrganismDeath(Organism& organism, EnergonField& field, float entropyRate, Rng& rng);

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
                                 std::uint64_t units, EnergonField& field, float entropyRate,
                                 Rng& rng);
// Release what a cell's store holds into the field at the cell (value is energy, as every release:
// unitsToFieldValue), booked ledgerReleased. Returns the units released.
std::uint64_t releaseStoreToField(Organism& organism, SkeletonNode& node, EnergonField& field,
                                  Rng& rng);
// Release a cell's structural mass (plus `extraUnits` already taken off removed axons, released
// with it in one batch) at the cell; booked ledgerStructureOut. Returns units released.
std::uint64_t releaseNodeStructure(Organism& organism, SkeletonNode& node, EnergonField& field,
                                   float entropyRate, Rng& rng, std::uint64_t extraUnits = 0);
// Release an axon's structural mass at its live end (or any end still in the body).
std::uint64_t releaseAxonStructure(Organism& organism, NeuralAxon& axon, EnergonField& field,
                                   float entropyRate, Rng& rng);
// Every cell's and axon's structural mass.
std::uint64_t organismStructuralMass(const Organism& organism);
// Stores (bud sacs included) + structural mass + emissions on their way to the water + cumulative
// entropy + cumulative releases to the field.
std::int64_t organismEnergy(const Organism& organism);
// organismEnergy - endowment - taken from the field: zero for a body that has not traded energy
// with another body (a birth, a split, a fusion move energy between bodies; summed over the
// population those cancel).
std::int64_t organismLedgerDrift(const Organism& organism);
// D236 (Paul 2026-12-11; withering is driven by income and can be reversed): every axon marked
// this tick (its rent unpaid past grace, payUpkeep) withers for the tick: its far end detaches (a
// free stick on its source, open at an id no cell has; D220's everJoined set), it refunds to its
// maker (its source) up to kAxonRetractSpeedup x its bandwidth (axonFeedBandwidth) from its
// structural mass (it holds nothing in transit between phases), at most the maker's room, landing
// by the ordinary landing (hop loss of its length as entropy, landInStore; booked axon in on the
// maker), and shortens to what its remaining structure pays for (axonLengthAtPrice); at 0 it is
// deleted. It is then growing toward its reach (D206, D207: its reach kept as its gene), so it
// stops shrinking and may grow and re-dock (D205) once its maker pays again. A never-joined
// growing cone, and an axon whose maker is dead or dying, is pruned as before: its structure into
// the water, the axon deleted. A join being withdrawn is left to withdrawPlacentas. Draws on
// `rng.fork` keyed by the axon id. Returns the axons deleted.
int pruneAxons(Organism& organism, EnergonField& field, float entropyRate, Rng& rng);

// D236: the placentas being withdrawn (Organism::withdrawals), one tick each, through the
// placenta's join to the mother (Paul 2026-12-19; up the cord until then; the cord, folded into the
// placenta at release, goes back as its structure): up to kAxonRetractSpeedup x the join's
// bandwidth units (at most the hub's room) ride back through the join to the hub, by the ordinary
// landing (the join's hop loss is entropy; booked axon in on the hub and axon out or structure out
// on the placenta): the placenta's store first (its bytes), then its structure; when nothing is
// left of it the placenta is removed and the join, a free stick on the hub, refunds its own
// structure the same way, shortening with it, and is deleted at 0. With its
// hub dead or dying nothing is refunded: everything goes into the water. Returns the withdrawals
// finished.
int withdrawPlacentas(Organism& organism, EnergonField& field, float entropyRate, Rng& rng);

// Dead-cell deletion (D55, 2026-11-26). Every dead cell is removed from the body: what its store
// still holds goes to the field, its structural mass goes into the water less the world entropy
// rate, and the node is freed. D236: a dying cell (still pushing) and a withdrawn placenta are not
// dead cells here. A cell that died its staged death (CellDeathStage::Dead) takes every axon of
// its own (its source end) into the water with it. Each other axon on a removed cell with a live
// end left becomes dangling, open at the removed end, its bone a free stick on its live cell; one
// with no live end left is deleted and its structural mass released with the shell. The body is
// not split here (see disposeDeadTissuePass).
struct DisposalReport {
  int cellsRemoved = 0;
  int axonsFreed = 0;    // became (or stayed) dangling with a free stick
  int axonsRemoved = 0;  // no live end left
  std::uint64_t structureReleased = 0;  // units, all into the water
};
DisposalReport disposeDeadCells(Organism& organism, EnergonField& field, float entropyRate,
                                Rng& rng);

// --- Shearing (D124, 2026-11-29, Paul; on the bundle, D204, 2026-12-06; yield, D234, 2026-12-10)
// Bones stretched past their yield break. Every axon is a bone (D56), and the axons between one
// pair of cells are one bundle (D52: the fibre bundle is averaged; the body's bone graph holds the
// pair at its bundle's mean rest length, AxonBones.hpp). After the body's motion of the tick (its
// bone solve, the shore's re-solve and the cross-body shove, which is rigid and moves no bone's
// length), each bundle stretched past kBoneYieldStrain (0.09, CellConstants.hpp) draws once: it
// breaks with chance kEntropyRate x (strain - kBoneYieldStrain) / n, n its seated fibres (D234,
// Paul 2026-12-10: bones flex before they shear, and the fibres of a bundle share the load), and a
// break takes ONE fibre of the bundle, chosen uniformly (D204, Paul 2026-12-06: shear, as in
// shearing a sheep; one draw per bundle). A bundle at or under its yield never breaks. A broken
// fibre is a broken axon: nothing reconnects, it is detached from both cells and removed, and
// everything it holds goes into the water as energon (below). A bundle of several fibres loses one
// at a time; the rest still hold the pair. A body left in pieces is split at the end of the tick
// by the existing rule (disposeDeadTissuePass, D55's split). No special case: the cord, a twin, a
// fusion's bond and a muscle are bones like any other, and a lone axon is a bundle of one.
// (Until D234 the chance was kEntropyRate x strain for any stretch, whatever the fibre count.)
//
// The strain is the bundle's: max(0, length - rest) / rest, `length` the distance between its two
// cells in the body's plane (XZ, the solver's geometry; D47), `rest` the mean rest length of the
// pair's seated bones (SkeletonLink::restLength, the mean buildBoneGraph takes; not the fibre's own
// rest, and not the contracted target: a contracting bundle shorter than its rest is under no
// tension). Until D204 each fibre was judged against its own rest, so the shorter twin of a pair
// with unequal rests was under tension while the pair sat at its mean. axonBoneStrain(axon) is the
// strain of the axon's bundle. An axon with no cell at one end (a free stick, AxonBones.hpp: its
// tip is held rigid at one rest length from its live cell, so its length is its rest by
// construction) or not yet seated (no rest length) has strain 0.
float axonBoneStrain(const Organism& organism, const NeuralAxon& axon);
// Release a broken axon's holdings into the water, nothing to its cells: its content (an axon holds
// none between phases: the push moves bytes store to store within the phase, D11, and what an open
// axon bleeds waits in Organism::emissions, which is empty outside the push and emission phases;
// so 0 in this model) and its structure (its booked structural mass, D55), all of it (D124:
// everything it holds and its structure go into the water; no entropy-rate cut), packed as every
// hot release packs (hot bytes, 255, and one partial byte, carrying unitsToFieldValue), as one
// blob from its source cell's surface along the bone toward its destination cell (where the bone
// was). Draws only on `rng` (the value's stochastic rounding). Its unpaid upkeep debt goes with it (as a pruned axon's). Returns the units
// released. The axon is left in the body with nothing booked; the caller removes it.
std::uint64_t releaseBrokenAxon(Organism& organism, NeuralAxon& axon, EnergonField& field,
                                Rng& rng);
struct ShearReport {
  int bonesBroken = 0;
  std::uint64_t structureReleased = 0;  // units, all into the water
};
// The shear pass for one body: every bundle draws on its own stream, `base.fork(derive(lo, hi))`
// keyed by its pair of cell ids (lo < hi; D11, D105: order-independent; no other draw moves): one
// chance draw if its strain is above kBoneYieldStrain (D234); if it breaks, one draw choosing the fibre among its seated
// axons in id order (none for a bundle of one), then that fibre's release draws. Every strain is
// read from the same pose before anything is removed. Broken axons are released
// (releaseBrokenAxon, in axon-id order) and erased; the body's kinematic state is then taken from
// where its cells are at the next body step (its bone graph changed).
ShearReport shearBones(Organism& organism, EnergonField& field, float entropyRate,
                       const Rng& base);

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
// The one units-to-value rule of every release into the field (vent, bleed, leak, death, prune,
// shear): units x kStorageUnitFieldValue, a whole number of field value by stochastic rounding
// (one draw on `rng`; 0 units draw nothing). Every unit is booked released (no rounding entropy at
// the bridge); the value is exact in the mean.
std::uint64_t unitsToFieldValue(std::uint64_t units, Rng& rng);
// D73, D107: `units` of energy as tape. Their value (unitsToFieldValue) laid as the pattern's bytes from the cell's emission phase,
// cyclically (advancing it); the last byte holds what is left of the value, so the bytes' sum is
// the value exactly. No floor per byte; gen-0's (1, 1, 1) lays about 14 bytes per unit.
std::vector<std::uint8_t> layTape(SkeletonNode& node, const RegisterTemplate* t,
                                  std::uint64_t units, Rng& rng);
// An emission's recoil (D239, Paul 2026-12-11: vents, open axons' bleeds, sacs' leaks): the
// force, in the units of a stroke's impulse
// (Organism::queuedImpulses), that extrudes `tapeBytes` bytes into the water: per byte, its
// extrusion distance (one byte pitch, kWorldCellSize x kEnergonSegmentUnitFactor) x its drag
// (kCellWaterDrag x kEnergonSegmentUnitFactor / kEnergonMaxBytesPerBlob), overdamped (D159); 64
// bytes ~0.00032. Derived from existing constants only.
float ventTapeRecoil(std::size_t tapeBytes);
// Units held in the body's emissions (left a store, not yet in the water).
std::uint64_t organismEmissionUnits(const Organism& organism);
// The emission phase, once per tick for every organism right after its push
// (CellPopulation::tick): the emissions go into the water, one blob each (one energon model, Paul
// 2026-12-14). A vent's tape (D73) as one blob, its rim at the socket point and its centre one
// radius out along the socket's direction; an open axon's the same at its tip, along the axon; a
// sac's leak as the bytes every release packs (hot 255s and one partial byte, carrying
// unitsToFieldValue), as one blob from its socket outward. A flagellum's stroke (D74, D97 (3), D103): while its socket's own point
// is wet, an impulse of its units x kActuatorThrustPerStrokeByte x kFlagellumThrustEfficiency,
// away from the socket, queued for the next body step
// (Organism::queuedImpulses); the water takes the equal and opposite impulse in a parcel of one
// cell: the free blobs within one cell radius behind the socket move nodes x the body's move
// along the socket's direction. Its units were entropy at the push; nothing is released for it.
// Recoil (D239): while the point an emission's blob leaves from is wet (and the harness's
// locomotion is on), the emitting cell takes the force that extruded them, ventTapeRecoil of
// their bytes, opposite their outward direction, queued with the strokes: a vent's cell away
// from its socket, an open axon's sender away from its tip along the axon, a sac's cell away
// from its socket (Organism::lastVentRecoil, lastBleedRecoil, lastSacLeakRecoil). No cost, no
// wake.
//
// Poop (Paul 2026-12-14): a vent's tape, a bleed and a sac's leak do not make a new blob a tick:
// they go onto the one poop attached at their socket (appended at its end; the centre moves out
// so the rim keeps its offset from the socket point), or start one there (as above) attached by a
// strand (stem::tendStrands). `strands`: the indices in field.blobs() of the organism's attached
// poops (tendStrands' list; nullptr: found here); a new poop's index is added.
void releaseEmissions(Organism& organism, const BarrenWorld& world, EnergonField& field,
                      Rng& rng, std::vector<std::size_t>* strands = nullptr);

// The strand pass for one body (poop, Paul 2026-12-14), after its push and before its emission
// phase: for each of its attached poops (`strands`, indices in field.blobs()), its socket point
// now (gone: released); strain = the rim's distance beyond the socket point / the poop's radius;
// one draw on `base.fork(derive(kind, derive(node, socket)))`: it breaks with chance
// entropyRate x strain + entropyRate (released, a free blob). Then (QA9 B1, M2, Paul 2026-12-14)
// each kept strand's excess is closed in the same tick, split by drag as two overdamped bodies on
// a rope (D159): the body moves rigidly toward the poop by excess x Dp / (Dp + Db) (Dp the poop's
// drag, D239's per byte, x kCellLandDragFactor dry; Db the body's, kCellWaterDrag a cell,
// x kCellLandDragFactor a dry cell, D161), stopped at `shore` as a shove is; the poop then closes
// what is left (excess x Db / (Dp + Db), or more where the shore held the body). Wet or dry
// socket alike; with the harness's locomotion off, neither moves. `strands` keeps only the still
// attached.
void tendStrands(Organism& organism, const BarrenWorld& world, EnergonField& field,
                 std::vector<std::size_t>& strands, float entropyRate, const Rng& base,
                 const ShoreBoundary* shore, float cellSize, float heightScale);

}  // namespace evolab::stem
