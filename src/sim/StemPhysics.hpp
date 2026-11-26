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
// --- Energy gates (signal register v1, 2026-11-25) ------------------------------------------
// A received state byte (0..kNeuronConfidenceMax) read on the template scale (0..kGateByteScale).
float gateInputOnTemplateScale(std::uint8_t receivedByte);
// One slot: gate = sigmoid(sign * match + bias), match = exp(-((S - T) / width)^2); an absent
// input (nullopt) has match 0, so the gate sits at its bias-only value.
float gateSlotValue(const GateSlot& slot, std::optional<float> input);
// The register's gate towards one neighbour: the slot of the template that best matches the
// received byte (smallest |S - T| / width; ties to the earlier template; a template without a
// slot for the neighbour offers its defaults). No input: the first template, bias only. An
// empty register does not gate (1).
float registerGate(const EnergyRegister& reg, std::uint32_t neighbourId,
                   std::optional<std::uint8_t> receivedByte);
// The state byte `cellId` last received on its own axon from `neighbourId` (capped, not a cord;
// with duplicate axons, the rounded mean of the latest deliveries), or nullopt.
std::optional<std::uint8_t> receivedFrom(const Organism& organism, std::uint32_t cellId,
                                         std::uint32_t neighbourId);
// Slots in a register (all templates); each pays kGateSlotUpkeepPerTick per tick.
std::size_t registerSlotCount(const EnergyRegister& reg);
// Keep every live cell's slots in step with its body: one slot per live neighbour on a capped,
// non-cord axon in either direction (a new neighbour starts at the template's defaults); slots on
// a dead or missing cell, or on a live cell no longer joined by such an axon, are dropped. Slots
// are keyed by neighbour id, so they survive changes elsewhere in the body. Duplicate axons to one
// neighbour (twins) share that neighbour's one slot: every twin is gated by it.
void syncEnergyRegisters(Organism& organism);
// Gradient conveyance on every axon (except cords, which only their pump moves): bytes flow from fuller to emptier cells (fill fraction),
// limited by the axon's feed bandwidth times the sender's energy gate towards the receiver
// (a gate only narrows the passive flow); hop loss is heat.
void convey(Organism& organism, Rng& rng);
// Basal + register (per slot) + inbound-axon upkeep, with debt. Kills cells / prunes axons past the grace amount.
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
// - birthOut - graftOut - discarded, for every node. Returns the number of nodes that do not balance.
int ledgerImbalancedNodes(const Organism& organism);

}  // namespace evolab::stem
