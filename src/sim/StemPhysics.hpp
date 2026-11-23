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

#include <cstdint>
#include <random>

namespace evolab::stem {

// --- Genes ----------------------------------------------------------------------------------
// Gen-0 seed: write seed values (jittered) into every gene of a freshly built camper.
void seedGenes(Organism& organism, Rng& rng);
// Birth: keep the copied genes, jitter them, and reset all learned and runtime state.
void inheritGenes(Organism& child, Rng& rng);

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
// Gradient conveyance on every axon: bytes flow from fuller to emptier cells (fill fraction),
// limited by the axon's feed bandwidth; hop loss is heat.
void convey(Organism& organism, Rng& rng);
// Basal + inbound-axon upkeep, with debt. Kills cells / prunes axons past the grace amount.
void payUpkeep(Organism& organism, EnergonField& field, Rng& rng);
// Three-factor plasticity on every axon's believe weight; costs the receiving cell energy.
void learn(Organism& organism, Rng& rng);

// Kill one cell: release its store to the field at the exchange rate (value is energy).
void killCell(Organism& organism, SkeletonNode& node, EnergonField& field, Rng& rng);

// Ledger check: store == ingested + axonIn + birthIn - axonOut - spent - released - birthOut
// - discarded, for every node. Returns the number of nodes that do not balance.
int ledgerImbalancedNodes(const Organism& organism);

}  // namespace evolab::stem
