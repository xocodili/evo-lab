#pragma once

// Generic stem-cell core (physics-first baseline, 2026-11-23).
//
// One rule set for every cell of a camper, whatever its type. A cell knows only its own store
// and the bytes delivered on its inbound axons. Energy crosses a cell boundary only along an
// axon, or between a cell and the field. Every conversion dissipates heat, every tick is paid
// (unpaid cost becomes debt), and every change to a store is booked in the cell's ledger.
//
// Cell type appears in exactly two places, both outside the core rules:
//   - capacities: which receptor / effector a cell has (P scans, M bites, A strokes) and its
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

namespace evolab::stem {

// --- Genes ----------------------------------------------------------------------------------
// Gen-0 seed: write seed values (jittered) into every gene of a freshly built camper.
void seedGenes(Organism& organism, Rng& rng);
// Seed one axon's genes (jittered gen-0 seeds), learned state at the gene values.
void seedAxonGenes(NeuralAxon& axon, Rng& rng);

// --- Endowment ------------------------------------------------------------------------------
// Pour `units` into the organism's live cells, water-filling by capacity (every cell rises to
// the same fill fraction). Booked as ledgerBirthIn. Returns units placed (rest is heat).
std::uint64_t endowOrganism(Organism& organism, std::uint64_t units);

// --- Booked store operations ----------------------------------------------------------------
std::size_t cellCapacity(const Organism& organism, const SkeletonNode& node);
// Spend from the cell's own store (heat). Returns units actually spent.
std::uint32_t spendFromCell(Organism& organism, SkeletonNode& node, std::uint32_t units);
// Spend only if the whole amount is available (optional costs: scan, stroke, plasticity).
bool trySpendFromCell(Organism& organism, SkeletonNode& node, std::uint32_t units);
// Credit freshly ingested units carrying one field byte's value (bounded by capacity; overflow
// is heat). Returns units stored.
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
// The byte a cell secretes: its own fill and receptor reading, mixed by a heritable weight.
std::uint8_t stemStateByte(const Organism& organism, const SkeletonNode& node);
// Every live cell emits its stem state on every outbound axon (same phase for all).
void emitSignals(Organism& organism, std::uint64_t simTick);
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
// which nothing has been received). Absent slots are left out of the match.
using RegisterInputs = std::array<std::optional<std::uint8_t>, kRegisterInputSlots>;
RegisterInputs registerInputs(const Organism& organism, const SkeletonNode& node);
// match = exp(-mean over present slots of ((S - T) / sigma)^2); 0 if no slot is present.
float templateMatch(const RegisterTemplate& t, const RegisterInputs& inputs);
// The best-matching template (ties: the earlier one), or -1 for an empty register.
int bestTemplate(const EnergyRegister& reg, const RegisterInputs& inputs, float* match = nullptr);
// Register upkeep slots: templates x wired sockets (sockets holding an outbound capped axon to a
// live cell); each pays kRegisterSlotUpkeepPerTick per tick.
std::size_t registerSlotCount(const Organism& organism, const SkeletonNode& node);
// A cell may push into its empty sockets (fruit) unless it is a placenta (a cord's destination,
// in a bud or a colony) or a built cell of a bud in gestation. Before push v2 only a computer
// outside a bud could start one; in gestation a bud cell's sockets for loci not built yet are
// empty, and a placenta's seed drives every socket.
bool cellCanFruit(const Organism& organism, std::uint32_t id);
// Bytes a drive of 1 pushes into a bud sac per tick: the bandwidth of the cord the sac becomes
// (the organism's cord axon feed-weight gene, D33), max(1, floor(feedWeight x channel capacity)).
int sacFeedBandwidth(const Organism& organism);
// The push (replaces gradient conveyance). Every live cell's best template sets its routing
// vector; every capped axon to a live cell (cords included) carries drive[its socket at the
// sender] x its own bandwidth (twins each their own bandwidth, from the socket's one drive), the
// fill gradient ignored; a drive on an empty socket of a cell not in a bud pushes the same way
// (x sacFeedBandwidth) into that socket's bud sac. All flows are computed from start-of-phase
// stores, then each sender's flows are scaled to its spendable store (held less its own one-tick
// upkeep) and each receiver's to its room (a sac's room: the placenta capacity gene less what it
// holds); whole bytes by stochastic rounding, never past the sender's store or the receiver's
// capacity. Every hop pays the world entropy rate (kAxonHopEta) as heat, paid by the sender.
// Hebbian feed-weight learning updates every axon's bandwidth from what it carried.
void push(Organism& organism, std::uint64_t simTick, Rng& rng);
// Units held in the organism's bud sacs.
std::uint64_t organismSacStore(const Organism& organism);
// A sac decays (or is dissolved): its contents go into the water at its cell less the world
// entropy rate (as a shell does). Removes the sac. Returns the units released (before entropy).
std::uint64_t releaseSac(Organism& organism, std::size_t sacIndex, EnergonField& field, Rng& rng);

// Basal + register (per template per wired socket) + inbound-axon upkeep, with debt. Kills cells / prunes axons past the grace amount.
void payUpkeep(Organism& organism, EnergonField& field, Rng& rng);
// Three-factor plasticity on every axon's believe weight; costs the receiving cell energy.
void learn(Organism& organism, Rng& rng);

// Kill one cell (every death path goes through here or killCells). Its last act (D35): pass its
// store to live neighbours over its connected axons (either direction; per axon at most the
// axon's bandwidth and the receiver's room; shared proportionally; hop loss is heat; booked as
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
// heat). The caller books the units where they were placed.
bool tryBuildFromCell(Organism& organism, SkeletonNode& builder, std::uint32_t units);
// Book structural mass into a cell (ledgerStructureIn).
void bookCellStructure(SkeletonNode& cell, std::uint32_t units);
// Release `units` of structural mass at a point: kEntropyRate of it (stochastic rounding) is
// heat, the rest goes to the field as every release does. Returns units.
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
// Stores (bud sacs included) + structural mass + cumulative heat + cumulative releases to the field.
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

}  // namespace evolab::stem
