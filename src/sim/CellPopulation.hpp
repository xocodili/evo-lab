#pragma once

#include "sim/Energon.hpp"
#include "sim/Chaos.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismParthenogenesis.hpp"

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
  void tick(const BarrenWorld& world, EnergonField& energon, float cellSize, float heightScale,
            float sunIntensity = 1.0f);

  const std::vector<Organism>& organisms() const { return organisms_; }
  int liveCamperCount() const;
  CellPopulationStats stats() const;

  const Organism* findById(std::uint32_t id) const;
  Organism* findById(std::uint32_t id);

  // Reproduction: what the last tick's pass did, and test-only pass options.
  const ReproductionPassReport& lastReproductionReport() const { return lastReproduction_; }
  void setReproductionOptions(const ParthenogenesisPassOptions& options) {
    reproductionOptions_ = options;
  }

private:
  void seedOnWetTerrain(const BarrenWorld& world, float cellSize, float heightScale, int count,
                        std::uint64_t seedSalt, bool clearFirst, int maxAttemptsPerOrganism,
                        const std::function<Organism(float, float, float, Rng&)>& build,
                        const std::function<void(Organism&, Rng&)>& afterFinalize = {});

  std::vector<Organism> organisms_;
  std::uint32_t nextId_ = 1;
  ReproductionPassReport lastReproduction_{};
  ParthenogenesisPassOptions reproductionOptions_{};
};

int countOrganisms(const std::vector<Organism>& organisms);

}  // namespace evolab
