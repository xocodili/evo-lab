#pragma once

// Identity and lineage (D129, Paul 2026-11-29).
//
// Every cell and every axon gets a world-unique id for its whole life (SkeletonNode::uid,
// NeuralAxon::uid): the id the CSVs and the viewer follow. It is kept when the cell or axon moves
// (a split piece, a graft, a born child's cells: the same cell). Every plan (Genome::lineage,
// D123) gets a world-unique plan id when it first enters a world. All three come from world
// counters (IdentityCounters, one per world, CellPopulation) in one deterministic pass at the end
// of a tick and after seeding (stampIdentities): the organisms in id order, a body's cells and
// axons in their body ids' order, so the ids do not depend on the population's list order or on
// any pass's order (the order-independence law). A cell or axon made during a tick has uid 0 until
// that pass; a plan made during a tick has plan id 0 until then (a bud started this tick records
// its parent plan's id already). A body spawned from a genome (a file) carries a new plan with no
// id, the genome's id as its parent (spawnOrganismFromGenome), so every body gets its own; a plan
// that already holds an id keeps it (the counter moves past it).
// Dead cells are not given an id (a graft's placeholder, a cell that died before the pass).

#include <cstdint>
#include <vector>

namespace evolab {

class Organism;

struct IdentityCounters {
  std::uint64_t nextCellUid = 1;
  std::uint64_t nextAxonUid = 1;
  std::uint64_t nextPlanId = 1;
};

// Give every live cell, every axon and every plan in `population` that has none its world id
// (rule above). No draws.
void stampIdentities(std::vector<Organism>& population, IdentityCounters& counters);

}  // namespace evolab
