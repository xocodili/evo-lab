#pragma once

#include "sim/Energon.hpp"
#include "sim/Chaos.hpp"
#include "sim/NonFiniteWatch.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/ShoreBoundary.hpp"

#include <cstdint>
#include <functional>
#include <random>
#include <vector>

namespace evolab {

class BarrenWorld;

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
// population has held (dead ones included): what bodies hold (stores + structural mass) plus
// everything they turned to heat or returned to the field equals what they were endowed with at
// gen-0 plus what they took from the field. Births, splits and grafts move energy between bodies
// and cancel in the sums. drift() must be zero.
struct PopulationEnergyAudit {
  std::int64_t held = 0;
  std::uint64_t endowment = 0;
  std::uint64_t fromField = 0;
  std::uint64_t heat = 0;
  std::uint64_t toField = 0;
  std::int64_t drift() const {
    return held + static_cast<std::int64_t>(heat) + static_cast<std::int64_t>(toField) -
           static_cast<std::int64_t>(endowment) - static_cast<std::int64_t>(fromField);
  }
  void add(const Organism& organism);
  void add(const PopulationEnergyAudit& other);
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
  void tick(const BarrenWorld& world, EnergonField& energon, float cellSize, float heightScale,
            float sunIntensity = 1.0f);

  const std::vector<Organism>& organisms() const { return organisms_; }
  int liveCamperCount() const;
  CellPopulationStats stats() const;

  const Organism* findById(std::uint32_t id) const;
  Organism* findById(std::uint32_t id);

  // Reproduction: what the last tick's pass did, and test-only pass options.
  const ReproductionPassReport& lastReproductionReport() const { return lastReproduction_; }
  // Dock pass (HGT): what the last tick's pass did (telemetry).
  const HgtDockPassReport& lastHgtReport() const { return lastHgt_; }
  // Cross-body steric exclusion: what the last tick's pass did (telemetry).
  const PopulationStericReport& lastStericReport() const { return lastSteric_; }
  // Dead-cell deletion (D55): what the last tick's pass did (telemetry).
  const TissueDisposalPassReport& lastDisposalReport() const { return lastDisposal_; }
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
  void seedOnWetTerrain(const BarrenWorld& world, float cellSize, float heightScale, int count,
                        std::uint64_t seedSalt, bool clearFirst, int maxAttemptsPerOrganism,
                        const std::function<Organism(float, float, float, Rng&)>& build,
                        const std::function<void(Organism&, Rng&)>& afterFinalize = {},
                        bool gen0Seeds = true);

  std::vector<Organism> organisms_;
  std::uint32_t nextId_ = 1;
  ReproductionPassReport lastReproduction_{};
  PopulationStericReport lastSteric_{};
  HgtDockPassReport lastHgt_{};
  TissueDisposalPassReport lastDisposal_{};
  PopulationEnergyAudit retired_{};
  PopulationStericScratch stericScratch_;
  ShoreBoundary shore_;
  NonFiniteWatch nonFinite_;
  // Every body's pose after its own move, before the cross-body pass shoves it (by index).
  std::vector<NodeStartPose> preShove_;
  ParthenogenesisPassOptions reproductionOptions_{};
};

int countOrganisms(const std::vector<Organism>& organisms);

// The genome of the gen-0 kite as seedCamperAt spawns it with this spawn seed (its seeds and
// spawn jitter drawn on that seed's stream; the site does not enter the genome). The source of
// data/genomes/gen0-kite.json (seed 42, the clean room's).
Genome gen0SpawnGenome(std::uint64_t seed, float cellSize);

}  // namespace evolab
