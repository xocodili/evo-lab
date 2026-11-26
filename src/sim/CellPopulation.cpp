#include "sim/CellPopulation.hpp"

#include "sim/OrganismKinematicBirth.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/CampTopology.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Capacities.hpp"
#include "sim/TideAdvection.hpp"
#include "sim/WaterColumn.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <unordered_map>
#include <vector>

namespace evolab {

namespace {

class DisjointSet {
public:
  explicit DisjointSet(int n) : parent_(static_cast<std::size_t>(n)), rank_(static_cast<std::size_t>(n), 0) {
    for (int i = 0; i < n; ++i) {
      parent_[static_cast<std::size_t>(i)] = i;
    }
  }

  int find(int x) {
    if (parent_[static_cast<std::size_t>(x)] != x) {
      parent_[static_cast<std::size_t>(x)] = find(parent_[static_cast<std::size_t>(x)]);
    }
    return parent_[static_cast<std::size_t>(x)];
  }

  void unite(int a, int b) {
    a = find(a);
    b = find(b);
    if (a == b) {
      return;
    }
    if (rank_[static_cast<std::size_t>(a)] < rank_[static_cast<std::size_t>(b)]) {
      std::swap(a, b);
    }
    parent_[static_cast<std::size_t>(b)] = a;
    if (rank_[static_cast<std::size_t>(a)] == rank_[static_cast<std::size_t>(b)]) {
      ++rank_[static_cast<std::size_t>(a)];
    }
  }

private:
  std::vector<int> parent_;
  std::vector<int> rank_;
};

float worldHalfExtent(const BarrenWorld& world, float cellSize) {
  const int res = world.heightmap().resolution;
  if (res <= 1 || cellSize <= 0.0f) {
    return 0.0f;
  }
  return static_cast<float>(res - 1) * cellSize * 0.5f;
}

bool trySampleWetSpawnSite(const BarrenWorld& world, float cellSize, float heightScale, float half,
                           Rng& rng, float& wx, float& wz, float& wy) {
  std::uniform_real_distribution<float> posDist(-half, half);
  wx = posDist(rng);
  wz = posDist(rng);
  if (!world.isWetWorld(wx, wz, cellSize)) {
    return false;
  }

  const WaterColumn column = sampleWaterColumn(world, wx, wz, cellSize, heightScale);
  wy = column.surfaceY + chaosJitterFloat(kSpawnSurfaceYOffset, rng);
  return true;
}

}  // namespace

int countOrganisms(const std::vector<Organism>& organisms) {
  std::vector<int> liveIndices;
  liveIndices.reserve(organisms.size());
  std::unordered_map<std::uint32_t, int> idToIndex;
  idToIndex.reserve(organisms.size());

  for (int i = 0; i < static_cast<int>(organisms.size()); ++i) {
    if (!organisms[static_cast<std::size_t>(i)].alive) {
      continue;
    }
    idToIndex[organisms[static_cast<std::size_t>(i)].id] = static_cast<int>(liveIndices.size());
    liveIndices.push_back(i);
  }

  if (liveIndices.empty()) {
    return 0;
  }

  DisjointSet dsu(static_cast<int>(liveIndices.size()));
  for (int liveIdx = 0; liveIdx < static_cast<int>(liveIndices.size()); ++liveIdx) {
    const Organism& organism =
        organisms[static_cast<std::size_t>(liveIndices[static_cast<std::size_t>(liveIdx)])];
    for (const ColonyAxon& axon : organism.colonyAxons) {
      const auto it = idToIndex.find(axon.targetOrganismId);
      if (it == idToIndex.end()) {
        continue;
      }
      dsu.unite(liveIdx, it->second);
    }
  }

  int components = 0;
  for (int i = 0; i < static_cast<int>(liveIndices.size()); ++i) {
    if (dsu.find(i) == i) {
      ++components;
    }
  }
  return components;
}

void CellPopulation::seedOnWetTerrain(
    const BarrenWorld& world, float cellSize, float heightScale, int count,
    std::uint64_t seedSalt, bool clearFirst, int maxAttemptsPerOrganism,
    const std::function<Organism(float, float, float, Rng&)>& build,
    const std::function<void(Organism&, Rng&)>& afterFinalize) {
  if (clearFirst) {
    clear();
  }
  if (count <= 0) {
    return;
  }

  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * cellSize * 0.5f;
  if (half <= 0.0f) {
    return;
  }

  Rng rng = chaosSpawnRng(world.seed(), seedSalt);
  const int targetCount = clearFirst ? count : static_cast<int>(organisms_.size()) + count;
  int attempts = 0;
  const int maxAttempts = count * maxAttemptsPerOrganism;

  while (static_cast<int>(organisms_.size()) < targetCount && attempts < maxAttempts) {
    ++attempts;
    float wx = 0.0f;
    float wz = 0.0f;
    float wy = 0.0f;
    if (!trySampleWetSpawnSite(world, cellSize, heightScale, half, rng, wx, wz, wy)) {
      continue;
    }

    Organism organism = build(wx, wz, wy, rng);
    organism.finalizeSpawn(rng);
    if (afterFinalize) {
      afterFinalize(organism, rng);
    }
    organisms_.push_back(std::move(organism));
  }
}

void CellPopulation::clear() {
  organisms_.clear();
  nextId_ = 1;
  retired_ = {};
}

void CellPopulation::seedStemCells(const BarrenWorld& world, float cellSize, float heightScale,
                                   int count, std::uint64_t seed) {
  (void)seed;
  seedOnWetTerrain(
      world, cellSize, heightScale, count, kChaosSaltStemCell, true, 40,
      [this, &world](float wx, float wz, float wy, Rng& rng) {
        return makeUndifferentiatedOrganism(nextId_++, wx, wz, wy, chaosInitialStorage(rng),
                                            world.tickCount());
      });
}

void CellPopulation::seedMouthOrganisms(const BarrenWorld& world, float cellSize, float heightScale,
                                        int count, std::uint64_t seed, int mouthsPerOrganism) {
  (void)seed;
  if (mouthsPerOrganism <= 0) {
    return;
  }

  seedOnWetTerrain(
      world, cellSize, heightScale, count, kChaosSaltStarMouth, false, 100,
      [this, &world, cellSize, mouthsPerOrganism](float wx, float wz, float wy,
                                                  Rng& rng) {
        const float spawnYaw = chaosSpawnHeading(rng);
        Organism organism = makeStarMouthOrganism(
            nextId_++, wx, wz, wy, chaosInitialStorage(rng), world.tickCount(), mouthsPerOrganism,
            nominalBoneLength(cellSize));
        organism.heading = spawnYaw;
        return organism;
      },
      [&world, cellSize, heightScale](Organism& organism, Rng& rng) {
        (void)rng;
        initializeArticulatedSpawnPose(organism, world, cellSize, heightScale, organism.heading);
        organism.landAdjacent =
            organismLandAdjacent(world, organism.rootWorldX(), organism.rootWorldZ(), cellSize);
      });
}

void CellPopulation::seedActuatorOrganisms(const BarrenWorld& world, float cellSize,
                                           float heightScale, int count, std::uint64_t seed) {
  (void)seed;
  seedOnWetTerrain(
      world, cellSize, heightScale, count, kChaosSaltActuator, true, 100,
      [this, &world, cellSize](float wx, float wz, float wy, Rng& rng) {
        const float spawnYaw = chaosSpawnHeading(rng);
        Organism organism =
            makeActuatorOrganism(nextId_++, wx, wz, wy, chaosInitialStorage(rng), world.tickCount());
        organism.heading = spawnYaw;
        return organism;
      },
      [&world, cellSize, heightScale](Organism& organism, Rng& rng) {
        (void)rng;
        initializeArticulatedSpawnPose(organism, world, cellSize, heightScale, organism.heading);
        organism.landAdjacent =
            organismLandAdjacent(world, organism.rootWorldX(), organism.rootWorldZ(), cellSize);
      });
}

void CellPopulation::seedCampers(const BarrenWorld& world, float cellSize, float heightScale, int count,
                              std::uint64_t seed) {
  (void)seed;
  seedOnWetTerrain(
      world, cellSize, heightScale, count, kChaosSaltCamper, true, 100,
      [this, &world, cellSize](float wx, float wz, float wy, Rng& rng) {
        const float spawnYaw = chaosSpawnHeading(rng);
        return makeCamperOrganism(nextId_++, wx, wz, wy, chaosInitialStorage(rng),
                                   world.tickCount(), nominalBoneLength(cellSize), spawnYaw);
      },
      [&world, cellSize, heightScale](Organism& organism, Rng& rng) {
        (void)rng;
        initializeArticulatedSpawnPose(organism, world, cellSize, heightScale, organism.heading);
        organism.landAdjacent =
            organismLandAdjacent(world, organism.rootWorldX(), organism.rootWorldZ(), cellSize);
      });
}

bool CellPopulation::seedCamperAt(const BarrenWorld& world, float cellSize, float heightScale,
                                  float wx, float wz, std::uint64_t seed) {
  if (!world.isWetWorld(wx, wz, cellSize)) {
    return false;
  }
  Rng rng = chaosSpawnRng(seed, kChaosSaltCamper);
  const WaterColumn column = sampleWaterColumn(world, wx, wz, cellSize, heightScale);
  const float wy = column.surfaceY + chaosJitterFloat(kSpawnSurfaceYOffset, rng);
  const float spawnYaw = chaosSpawnHeading(rng);
  Organism organism = makeCamperOrganism(nextId_++, wx, wz, wy, chaosInitialStorage(rng),
                                         world.tickCount(), nominalBoneLength(cellSize), spawnYaw);
  organism.finalizeSpawn(rng);
  initializeArticulatedSpawnPose(organism, world, cellSize, heightScale, organism.heading);
  organism.landAdjacent =
      organismLandAdjacent(world, organism.rootWorldX(), organism.rootWorldZ(), cellSize);
  organisms_.push_back(std::move(organism));
  return true;
}

void CellPopulation::tick(const BarrenWorld& world, EnergonField& energon, float cellSize,
                          float heightScale, float sunIntensity) {
  const float halfExtent = worldHalfExtent(world, cellSize);
  const std::uint64_t simTick = world.tickCount();
  energon.prepareSpatialQueries(cellSize, halfExtent, world);

  // One random stream per organism per tick, derived from the world's tick seed and the
  // organism's id: independent of iteration order and of every other organism's draws.
  std::vector<Rng> streams;
  streams.reserve(organisms_.size());
  for (const Organism& organism : organisms_) {
    streams.push_back(world.random().stream(organism.id));
  }

  // One pipeline for every organism: the generic stem-cell core plus each cell's capacities.
  for (std::size_t i = 0; i < organisms_.size(); ++i) {
    Organism& organism = organisms_[i];
    if (organism.alive) {
      stem::beginTick(organism);
      stem::computeActivations(organism, streams[i]);  // drives from last tick's delivered bytes
      capacity::runReceptors(organism, energon, cellSize, sunIntensity, streams[i]);
    }
  }
  for (Organism& organism : organisms_) {
    energon.applyMouthStickiness({organism}, cellSize);
  }
  energon.syncMouthAttachments(organisms_, world, cellSize, heightScale);
  // Where every cell starts the tick's motion: the cross-body pass sweeps from here.
  capturePopulationStartPose(organisms_, stericScratch_);
  for (std::size_t i = 0; i < organisms_.size(); ++i) {
    Organism& organism = organisms_[i];
    if (organism.alive) {
      capacity::runIngestion(organism, energon, cellSize, streams[i]);
      stem::emitSignals(organism, simTick);
      capacity::runLocomotion(organism, world, cellSize, heightScale, halfExtent, streams[i]);
    }
  }
  // Excluded volume between bodies, once every body has moved (before anchored food follows
  // its mouth, so the food follows the corrected mouth).
  lastSteric_ =
      resolvePopulationStericExclusion(organisms_, world, cellSize, heightScale, stericScratch_);
  energon.syncMouthAttachments(organisms_, world, cellSize, heightScale);
  energon.pruneMouthAnchors(organisms_, cellSize);

  for (std::size_t i = 0; i < organisms_.size(); ++i) {
    Organism& organism = organisms_[i];
    if (organism.alive) {
      stem::push(organism, simTick, streams[i]);  // register push v2 (D57)
      stem::payUpkeep(organism, energon, streams[i]);
    }
    if (organism.alive) {
      stem::learn(organism, streams[i]);
    }
  }
  // Reproduction runs before the dock pass, so a placenta that died this tick is released (or
  // left attached by a failed cut) before any open end it leaves can dock.
  lastReproduction_ = tickParthenogenesisPass(organisms_, energon, world, cellSize, heightScale,
                                              simTick, nextId_, reproductionOptions_);
  energon.purgeDepletedBlobs();
  lastHgt_ = tickHgtDockPass(organisms_, energon, cellSize, world.random());
  // Dead cells are deleted on the tick they die (D55, 2026-11-26), after every pass that can
  // kill a cell this tick (upkeep, bud release, a graft's placeholder): each recycled its store
  // when it died (D35), so the deletion moves no store, only structural mass to the water. Then
  // pruned axons go, and a body left without a bone between two of its parts (a deletion, a
  // graft, a dock or a pruned axon: every axon is a bone) is split by its bones.
  lastDisposal_ = disposeDeadTissuePass(organisms_, energon, world, cellSize, heightScale, simTick,
                                        nextId_);

  for (Organism& organism : organisms_) {
    for (SkeletonNode& node : organism.nodes) {
      node.storeBytesPriorTick = node.store.size();
    }
  }

  // The world ledger keeps what a dead organism booked (it holds nothing any more: its stores
  // and structure went to the field when it died).
  for (const Organism& organism : organisms_) {
    if (!organism.alive) {
      retired_.add(organism);
    }
  }
  organisms_.erase(std::remove_if(organisms_.begin(), organisms_.end(),
                                  [](const Organism& organism) { return !organism.alive; }),
                   organisms_.end());
}

void PopulationEnergyAudit::add(const Organism& organism) {
  for (const SkeletonNode& node : organism.nodes) {
    held += static_cast<std::int64_t>(node.store.size());
  }
  held += static_cast<std::int64_t>(stem::organismStructuralMass(organism));
  held += static_cast<std::int64_t>(stem::organismSacStore(organism));  // bud sacs (push v2)
  endowment += organism.ledgerEndowment;
  fromField += organism.ledgerFromField;
  heat += organism.ledgerHeat;
  toField += organism.ledgerReleasedToField;
}

void PopulationEnergyAudit::add(const PopulationEnergyAudit& other) {
  held += other.held;
  endowment += other.endowment;
  fromField += other.fromField;
  heat += other.heat;
  toField += other.toField;
}

PopulationEnergyAudit CellPopulation::energyAudit() const {
  PopulationEnergyAudit audit = retired_;
  for (const Organism& organism : organisms_) {
    audit.add(organism);
  }
  return audit;
}

int CellPopulation::liveCamperCount() const {
  int count = 0;
  for (const Organism& organism : organisms_) {
    if (organism.alive && organism.isCamper()) {
      ++count;
    }
  }
  return count;
}

CellPopulationStats CellPopulation::stats() const {
  CellPopulationStats out;
  out.liveCells = static_cast<int>(organisms_.size());
  out.organisms = countOrganisms(organisms_);
  for (const Organism& organism : organisms_) {
    if (organism.isCamper()) {
      ++out.camperOrganisms;
      out.mouthNeurons += organism.mouthCount();
      out.skeletonLinks += static_cast<int>(organism.skeletonLinks().size());
      out.neuralAxons += static_cast<int>(organism.neuralAxons.size());
    } else if (organism.hasPerceptorNeurons()) {
      ++out.degradedCamperOrganisms;
      out.skeletonLinks += static_cast<int>(organism.skeletonLinks().size());
      out.neuralAxons += static_cast<int>(organism.neuralAxons.size());
    } else if (organism.hasActuatorNeurons()) {
      ++out.actuatorOrganisms;
    } else if (!organism.hasMouthNeurons() && !organism.hasActuatorNeurons() &&
               !organism.hasPerceptorNeurons()) {
      ++out.stemCells;
    } else {
      ++out.mouthOrganisms;
      out.mouthNeurons += organism.mouthCount();
      out.skeletonLinks += static_cast<int>(organism.skeletonLinks().size());
      out.neuralAxons += static_cast<int>(organism.neuralAxons.size());
    }
  }
  return out;
}

const Organism* CellPopulation::findById(std::uint32_t id) const {
  for (const Organism& organism : organisms_) {
    if (organism.id == id) {
      return &organism;
    }
  }
  return nullptr;
}

Organism* CellPopulation::findById(std::uint32_t id) {
  for (Organism& organism : organisms_) {
    if (organism.id == id) {
      return &organism;
    }
  }
  return nullptr;
}

}  // namespace evolab
