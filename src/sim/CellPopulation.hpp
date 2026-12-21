#pragma once

#include "sim/Energon.hpp"
#include "sim/Identity.hpp"
#include "sim/Chaos.hpp"
#include "sim/NonFiniteWatch.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/ShoreBoundary.hpp"

#include <cstdint>
#include <functional>
#include <random>
#include <unordered_map>
#include <vector>

namespace evolab {

class BarrenWorld;
struct CamperCheckpointAccess;
struct MemoryAuditAccess;

struct CellPopulationStats {
  int liveCells = 0;
  int organisms = 0;
  int stemCells = 0;
  int camperOrganisms = 0;
  int degradedCamperOrganisms = 0;
  int mouthOrganisms = 0;
  int mouthNeurons = 0;
  int actuatorOrganisms = 0;
  int skeletonLinks = 0;
  int neuralAxons = 0;
};

// The world ledger of the living (D55, 2026-11-26), in storage units, over every organism the
// population has held (dead ones included): what bodies hold (stores + structural mass + sacs +
// emissions on their way to the water) plus everything they turned to entropy (D107: every cost
// and every conversion's dial loss) or returned to the field equals what they were endowed with at
// gen-0 plus what they took from the field. Births, splits and fusions move energy between bodies
// and cancel in the sums. drift() must be zero.
struct PopulationEnergyAudit {
  std::int64_t held = 0;
  std::uint64_t endowment = 0;
  std::uint64_t fromField = 0;
  std::uint64_t entropy = 0;
  std::uint64_t toField = 0;
  std::int64_t drift() const {
    return held + static_cast<std::int64_t>(entropy) + static_cast<std::int64_t>(toField) -
           static_cast<std::int64_t>(endowment) - static_cast<std::int64_t>(fromField);
  }
  void add(const Organism& organism);
  void add(const EndedOrganismBooks& ended);  // a split's ended organism (D129)
  void add(const PopulationEnergyAudit& other);
};

// Shearing (D124): what the last tick's shear pass did (telemetry). Splits it causes are counted
// by the dead-tissue pass (lastDisposalReport().piecesSplit), where the body is split.
struct ShearPassReport {
  int bonesBroken = 0;
  int bodiesSheared = 0;                // bodies that lost at least one bone
  std::uint64_t structureReleased = 0;  // units, before the entropy rate
};

class CellPopulation {
public:
  void clear();
  void seedStemCells(const BarrenWorld& world, float cellSize, float heightScale, int count,
                     std::uint64_t seed);
  void seedMouthOrganisms(const BarrenWorld& world, float cellSize, float heightScale, int count,
                          std::uint64_t seed, int mouthsPerOrganism = 1);
  void seedActuatorOrganisms(const BarrenWorld& world, float cellSize, float heightScale, int count,
                             std::uint64_t seed);
  void seedCampers(const BarrenWorld& world, float cellSize, float heightScale, int count,
                std::uint64_t seed);
  // Add one baseline camper at an explicit wet site (same construction as seedCampers).
  // Returns false if the site is dry.
  bool seedCamperAt(const BarrenWorld& world, float cellSize, float heightScale, float wx,
                    float wz, std::uint64_t seed);
  // A body built from a loaded genome (D59) at an explicit wet site: seedCamperAt's spawn stream
  // and draws (height, heading, store), the body spawnOrganismFromGenome's (every gene the
  // genome's; nothing seeded or jittered). False if the site is dry.
  bool seedGenomeAt(const BarrenWorld& world, float cellSize, float heightScale, float wx,
                    float wz, const Genome& genome, std::uint64_t seed);
  // seedCampers with every body built from `genome` (clears the population first).
  void seedGenomes(const BarrenWorld& world, float cellSize, float heightScale, int count,
                   const Genome& genome);
  // seedGenomes from a pool (a founder set, 2026-12-11): seedCampers' sites and draws, each body built
  // from one member of `pool` drawn uniformly at random on a pick stream forked from the spawn
  // stream (keyed, so no existing stream is advanced: the sites, heights, headings and stores are
  // seedGenomes'). Clears the population first. When `memberOf` is given it is filled with each
  // seeded organism's pool index, in organisms() order. An empty pool seeds nothing.
  void seedGenomePool(const BarrenWorld& world, float cellSize, float heightScale, int count,
                      const std::vector<Genome>& pool, std::vector<std::size_t>* memberOf = nullptr);
  void tick(const BarrenWorld& world, EnergonField& energon, float cellSize, float heightScale,
            float sunIntensity = 1.0f);

  const std::vector<Organism>& organisms() const { return organisms_; }
  int liveCamperCount() const;
  CellPopulationStats stats() const;

  const Organism* findById(std::uint32_t id) const;
  Organism* findById(std::uint32_t id);
  // Following a body through splits (D129: a split gives every piece a new id): the organism with
  // `id`, else the organism now holding the root cell (by its world id) that `id` had when last
  // seen; nullptr if neither exists. For harnesses, fixtures and viewers that follow one body;
  // the simulation never uses it (no piece of a split is privileged).
  const Organism* findByLineage(std::uint32_t id) const;
  Organism* findByLineage(std::uint32_t id);

  // Reproduction: what the last tick's pass did, and test-only pass options.
  const ReproductionPassReport& lastReproductionReport() const { return lastReproduction_; }
  // Dock pass (HGT): what the last tick's pass did (telemetry).
  const HgtDockPassReport& lastHgtReport() const { return lastHgt_; }
  // Cross-body steric exclusion: what the last tick's pass did (telemetry).
  const PopulationStericReport& lastStericReport() const { return lastSteric_; }
  // Dead-cell deletion (D55): what the last tick's pass did (telemetry).
  const TissueDisposalPassReport& lastDisposalReport() const { return lastDisposal_; }
  // Shearing (D124): what the last tick's shear pass did (telemetry).
  const ShearPassReport& lastShearReport() const { return lastShear_; }
  // The shore as a collision boundary (D97): the field for the last tick's water.
  const ShoreBoundary& shore() const { return shore_; }
  // Bug detector (NonFiniteWatch.hpp): the first non-finite cell position any pass left, if any.
  const NonFiniteWatch& nonFiniteWatch() const { return nonFinite_; }
  NonFiniteWatch& nonFiniteWatch() { return nonFinite_; }
  // The world ledger of the living (see PopulationEnergyAudit).
  PopulationEnergyAudit energyAudit() const;
  void setReproductionOptions(const ParthenogenesisPassOptions& options) {
    reproductionOptions_ = options;
  }

private:
  // The camper checkpoint (CamperCheckpoint.hpp) saves and restores the state below.
  friend struct CamperCheckpointAccess;
  friend struct MemoryAuditAccess;  // MemoryAudit.cpp: measurement only
  void seedOnWetTerrain(const BarrenWorld& world, float cellSize, float heightScale, int count,
                        std::uint64_t seedSalt, bool clearFirst, int maxAttemptsPerOrganism,
                        const std::function<Organism(float, float, float, Rng&)>& build,
                        const std::function<void(Organism&, Rng&)>& afterFinalize = {},
                        bool gen0Seeds = true);

  std::vector<Organism> organisms_;
  std::uint32_t nextId_ = 1;
  IdentityCounters identity_{};  // the world's cell, axon and plan ids (D129, Identity.hpp)
  // Each organism id's root cell (its world id) when last seen (findByLineage).
  std::unordered_map<std::uint32_t, std::uint64_t> rootCellOf_;
  void stampAndRecord();
  ReproductionPassReport lastReproduction_{};
  PopulationStericReport lastSteric_{};
  HgtDockPassReport lastHgt_{};
  TissueDisposalPassReport lastDisposal_{};
  ShearPassReport lastShear_{};
  PopulationEnergyAudit retired_{};
  PopulationStericScratch stericScratch_;
  ShoreBoundary shore_;
  NonFiniteWatch nonFinite_;
  // Every body's pose after its own move, before the cross-body pass shoves it (by index).
  std::vector<NodeStartPose> preShove_;
  // The strand pass's attached poops by organism id (poop; rebuilt every tick).
  std::unordered_map<std::uint32_t, std::vector<std::size_t>> strandsScratch_;
  ParthenogenesisPassOptions reproductionOptions_{};
};

int countOrganisms(const std::vector<Organism>& organisms);

// The genome of the gen-0 kite as seedCamperAt spawns it with this spawn seed (its seeds and
// spawn jitter drawn on that seed's stream; the site does not enter the genome). The source of
// data/genomes/gen0-kite.json (seed 42, the clean room's, at the default entropy rate). The
// spawn jitter is the world's: `entropyRate` (D138).
Genome gen0SpawnGenome(std::uint64_t seed, float cellSize, float entropyRate);

}  // namespace evolab
