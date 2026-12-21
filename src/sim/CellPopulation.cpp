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
#include "sim/StemBinding.hpp"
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
  wy = column.surfaceY + chaosJitterFloat(kSpawnSurfaceYOffset, world.entropyRate(), rng);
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
    const std::function<void(Organism&, Rng&)>& afterFinalize, bool gen0Seeds) {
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
    if (organism.nodes.empty()) {
      continue;  // a genome whose program gives no birth gives no body (D187)
    }
    if (gen0Seeds) {
      organism.finalizeSpawn(world.entropyRate(), rng);
    }
    if (afterFinalize) {
      afterFinalize(organism, rng);
    }
    organisms_.push_back(std::move(organism));
  }
  stampAndRecord();  // D129
}

void CellPopulation::stampAndRecord() {
  stampIdentities(organisms_, identity_);
  for (const Organism& organism : organisms_) {
    const SkeletonNode* root = organism.findNode(organism.rootNodeId);
    if (root != nullptr && root->uid != 0) {
      rootCellOf_[organism.id] = root->uid;
    }
  }
}

void CellPopulation::clear() {
  organisms_.clear();
  nextId_ = 1;
  identity_ = {};
  rootCellOf_.clear();
  retired_ = {};
}

void CellPopulation::seedStemCells(const BarrenWorld& world, float cellSize, float heightScale,
                                   int count, std::uint64_t seed) {
  (void)seed;
  seedOnWetTerrain(
      world, cellSize, heightScale, count, kChaosSaltStemCell, true, 40,
      [this, &world](float wx, float wz, float wy, Rng& rng) {
        return makeUndifferentiatedOrganism(nextId_++, wx, wz, wy,
                                            chaosInitialStorage(world.entropyRate(), rng),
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
            nextId_++, wx, wz, wy, chaosInitialStorage(world.entropyRate(), rng), world.tickCount(),
            mouthsPerOrganism,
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
            makeActuatorOrganism(nextId_++, wx, wz, wy,
                                 chaosInitialStorage(world.entropyRate(), rng), world.tickCount());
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
        return makeCamperOrganism(nextId_++, wx, wz, wy,
                                  chaosInitialStorage(world.entropyRate(), rng),
                                   world.tickCount(), nominalBoneLength(cellSize), spawnYaw);
      },
      [&world, cellSize, heightScale](Organism& organism, Rng& rng) {
        (void)rng;
        initializeArticulatedSpawnPose(organism, world, cellSize, heightScale, organism.heading);
        organism.landAdjacent =
            organismLandAdjacent(world, organism.rootWorldX(), organism.rootWorldZ(), cellSize);
      });
}

namespace {

// The draws of one gen-0 spawn at a site, after the site: the height above the surface, the
// heading, the store; then the gen-0 body and its seeds (finalizeSpawn).
Organism spawnGen0Camper(Rng& rng, std::uint32_t id, float wx, float wz, float surfaceY,
                         std::uint64_t tick, float cellSize, float entropyRate) {
  const float wy = surfaceY + chaosJitterFloat(kSpawnSurfaceYOffset, entropyRate, rng);
  const float spawnYaw = chaosSpawnHeading(rng);
  Organism organism = makeCamperOrganism(id, wx, wz, wy, chaosInitialStorage(entropyRate, rng),
                                         tick, nominalBoneLength(cellSize), spawnYaw);
  organism.finalizeSpawn(entropyRate, rng);
  return organism;
}

}  // namespace

Genome gen0SpawnGenome(std::uint64_t seed, float cellSize, float entropyRate) {
  Rng rng = chaosSpawnRng(seed, kChaosSaltCamper);
  const Organism organism = spawnGen0Camper(rng, 1, 0.0f, 0.0f, 0.0f, 0, cellSize, entropyRate);
  return extractGenome(organism);
}

bool CellPopulation::seedCamperAt(const BarrenWorld& world, float cellSize, float heightScale,
                                  float wx, float wz, std::uint64_t seed) {
  if (!world.isWetWorld(wx, wz, cellSize)) {
    return false;
  }
  Rng rng = chaosSpawnRng(seed, kChaosSaltCamper);
  const WaterColumn column = sampleWaterColumn(world, wx, wz, cellSize, heightScale);
  Organism organism =
      spawnGen0Camper(rng, nextId_++, wx, wz, column.surfaceY, world.tickCount(), cellSize,
                      world.entropyRate());
  initializeArticulatedSpawnPose(organism, world, cellSize, heightScale, organism.heading);
  organism.landAdjacent =
      organismLandAdjacent(world, organism.rootWorldX(), organism.rootWorldZ(), cellSize);
  organisms_.push_back(std::move(organism));
  stampAndRecord();  // D129
  return true;
}

bool CellPopulation::seedGenomeAt(const BarrenWorld& world, float cellSize, float heightScale,
                                  float wx, float wz, const Genome& genome, std::uint64_t seed) {
  if (!world.isWetWorld(wx, wz, cellSize)) {
    return false;
  }
  // The same spawn stream and draws as seedCamperAt (height, heading, store); the body is the
  // genome's, unseeded and unjittered (spawnOrganismFromGenome).
  Rng rng = chaosSpawnRng(seed, kChaosSaltCamper);
  const WaterColumn column = sampleWaterColumn(world, wx, wz, cellSize, heightScale);
  const float wy =
      column.surfaceY + chaosJitterFloat(kSpawnSurfaceYOffset, world.entropyRate(), rng);
  const float spawnYaw = chaosSpawnHeading(rng);
  Organism organism = spawnOrganismFromGenome(
      genome, nextId_++, wx, wz, wy, chaosInitialStorage(world.entropyRate(), rng),
      world.tickCount(), spawnYaw, world.entropyRate());
  if (organism.nodes.empty()) {
    return false;  // its program gives no birth (D187): no body
  }
  initializeArticulatedSpawnPose(organism, world, cellSize, heightScale, organism.heading);
  organism.landAdjacent =
      organismLandAdjacent(world, organism.rootWorldX(), organism.rootWorldZ(), cellSize);
  organisms_.push_back(std::move(organism));
  stampAndRecord();  // D129
  return true;
}

void CellPopulation::seedGenomes(const BarrenWorld& world, float cellSize, float heightScale,
                                 int count, const Genome& genome) {
  // seedCampers' sites and draws, each body built from the genome instead of gen-0's seeds.
  seedOnWetTerrain(
      world, cellSize, heightScale, count, kChaosSaltCamper, true, 100,
      [this, &world, &genome](float wx, float wz, float wy, Rng& rng) {
        const float spawnYaw = chaosSpawnHeading(rng);
        return spawnOrganismFromGenome(genome, nextId_++, wx, wz, wy,
                                       chaosInitialStorage(world.entropyRate(), rng),
                                       world.tickCount(), spawnYaw, world.entropyRate());
      },
      [&world, cellSize, heightScale](Organism& organism, Rng& rng) {
        (void)rng;
        initializeArticulatedSpawnPose(organism, world, cellSize, heightScale, organism.heading);
        organism.landAdjacent =
            organismLandAdjacent(world, organism.rootWorldX(), organism.rootWorldZ(), cellSize);
      },
      false);
}

namespace {
// The key of the founder pick stream, forked from the camper spawn stream (2026-12-11).
constexpr std::uint64_t kFounderPickKey = 0xF0DE5EEDULL;
}  // namespace

void CellPopulation::seedGenomePool(const BarrenWorld& world, float cellSize, float heightScale,
                                    int count, const std::vector<Genome>& pool,
                                    std::vector<std::size_t>* memberOf) {
  if (memberOf != nullptr) {
    memberOf->clear();
  }
  if (pool.empty()) {
    clear();
    return;
  }
  // One draw a build attempt (a member whose program gives no birth is not seeded, and the site
  // draws again with a new pick); the member is recorded only for a body that is kept.
  Rng pick = chaosSpawnRng(world.seed(), kChaosSaltCamper).fork(kFounderPickKey);
  const int last = static_cast<int>(pool.size()) - 1;
  std::size_t picked = 0;
  seedOnWetTerrain(
      world, cellSize, heightScale, count, kChaosSaltCamper, true, 100,
      [this, &world, &pool, &pick, &picked, last](float wx, float wz, float wy, Rng& rng) {
        picked = static_cast<std::size_t>(pick.range(0, last));
        const float spawnYaw = chaosSpawnHeading(rng);
        return spawnOrganismFromGenome(pool[picked], nextId_++, wx, wz, wy,
                                       chaosInitialStorage(world.entropyRate(), rng),
                                       world.tickCount(), spawnYaw, world.entropyRate());
      },
      [&world, cellSize, heightScale, memberOf, &picked](Organism& organism, Rng& rng) {
        (void)rng;
        initializeArticulatedSpawnPose(organism, world, cellSize, heightScale, organism.heading);
        organism.landAdjacent =
            organismLandAdjacent(world, organism.rootWorldX(), organism.rootWorldZ(), cellSize);
        if (memberOf != nullptr) {
          memberOf->push_back(picked);
        }
      },
      false);
}

void CellPopulation::tick(const BarrenWorld& world, EnergonField& energon, float cellSize,
                          float heightScale, float sunIntensity) {
  const float halfExtent = worldHalfExtent(world, cellSize);
  const std::uint64_t simTick = world.tickCount();
  const float entropyRate = world.entropyRate();  // the world's (D138), one value for every pass
  energon.prepareSpatialQueries(cellSize, halfExtent, world);

  // No pass may depend on where an organism sits in the vector (law 2: population order is a
  // hidden global). The physics passes are simultaneous (the cross-body pass and the shore clip
  // of its shoves). The passes that take the organisms one after another and share the world
  // (bites on one blob, mouth anchors, energy released to the field) take them in an order
  // derived from what they are: by id, through this index; the vector itself is left as it is.
  std::vector<std::size_t> byId(organisms_.size());
  for (std::size_t i = 0; i < byId.size(); ++i) {
    byId[i] = i;
  }
  std::stable_sort(byId.begin(), byId.end(), [&](std::size_t a, std::size_t b) {
    return organisms_[a].id < organisms_[b].id;
  });

  // One random stream per organism per tick, derived from the world's tick seed and the
  // organism's id: independent of iteration order and of every other organism's draws.
  std::vector<Rng> streams;
  streams.reserve(organisms_.size());
  for (const Organism& organism : organisms_) {
    streams.push_back(world.random().stream(organism.id));
  }

  // The shore for the water now (D97): rebuilt only when the wet mask changed. Updated before
  // the receptors since D162 (touch and the cone read it; no pass before them moves a body).
  shore_.update(world, cellSize);
  // The contact senses (D162): touch in every cell and the perceptor's cone over solid, read off
  // where every body is (simultaneous: no body's reading depends on another's this tick).
  capacity::senseContacts(organisms_, &shore_, cellSize, sunIntensity);
  // One pipeline for every organism: the generic stem-cell core plus each cell's capacities.
  for (const std::size_t i : byId) {
    Organism& organism = organisms_[i];
    if (organism.alive) {
      stem::beginTick(organism);
      stem::computeActivations(organism, streams[i]);  // drives from last tick's delivered bytes
      capacity::runReceptors(organism, energon, cellSize, sunIntensity, streams[i]);
    }
  }
  for (const std::size_t i : byId) {
    // One organism at a time, in id order, without copying it (a braced {organisms_[i]} built a
    // one-element vector: a deep copy of the whole body, stores included, every tick).
    energon.applyMouthStickiness(std::span<const Organism>(&organisms_[i], 1), cellSize);
  }
  energon.syncMouthAttachments(organisms_, world, cellSize, heightScale);
  nonFinite_.checkAll(organisms_, simTick, "start of tick");
  // Where every cell starts the tick's motion: the cross-body pass sweeps from here.
  capturePopulationStartPose(organisms_, stericScratch_);
  for (const std::size_t i : byId) {
    Organism& organism = organisms_[i];
    if (organism.alive) {
      capacity::runIngestion(organism, energon, cellSize, streams[i]);
      stem::emitSignals(organism, simTick, entropyRate, streams[i]);
      capacity::runLocomotion(organism, world, cellSize, heightScale, halfExtent, streams[i],
                              &shore_, &nonFinite_);
    }
  }
  // Excluded volume between bodies, once every body has moved (before anchored food follows
  // its mouth, so the food follows the corrected mouth). A shove is motion too: the shore stops
  // it like a body's own move (a rigid shove, clipped rigidly). Both are simultaneous: every
  // body's shove comes from the same pose, and each body's clip is its own.
  preShove_.resize(organisms_.size());
  for (std::size_t i = 0; i < organisms_.size(); ++i) {
    preShove_[i].capture(organisms_[i]);
  }
  lastSteric_ =
      resolvePopulationStericExclusion(organisms_, world, cellSize, heightScale, stericScratch_);
  nonFinite_.checkAll(organisms_, simTick, "cross-body exclusion");
  if (lastSteric_.bodiesMoved > 0) {
    for (std::size_t i = 0; i < organisms_.size(); ++i) {
      if (organisms_[i].alive) {
        const engine::core::collision::Vec2 shove{stericScratch_.organismShoveX[i],
                                                  stericScratch_.organismShoveZ[i]};
        clipRigidMoveAtShore(organisms_[i], shore_, preShove_[i], shove, world, cellSize,
                             heightScale);
      }
    }
  }
  nonFinite_.checkAll(organisms_, simTick, "shore clip of shoves");
  energon.syncMouthAttachments(organisms_, world, cellSize, heightScale);
  energon.pruneMouthAnchors(organisms_, cellSize);

  // Shearing (D124, D204, D234): once every body has moved (its own bone solve and the shore's; the
  // shove is rigid and stretches no bone), every bundle stretched past kBoneYieldStrain loses one
  // fibre with chance the world's entropy rate x (strain - yield) / its seated fibres, on a stream
  // per bundle (the body's shear stream forked by its pair of cell ids; stem::shearBones). A broken
  // axon goes before the push and its holdings go into the water; a body left in pieces is split by
  // the dead-tissue pass at the end of the tick (D55's split).
  lastShear_ = ShearPassReport{};
  for (const std::size_t i : byId) {
    Organism& organism = organisms_[i];
    if (organism.alive) {
      const Rng shearBase =
          world.random().stream(engine::core::random::derive(organism.id, kChaosSaltShear));
      const stem::ShearReport sheared = stem::shearBones(organism, energon, entropyRate, shearBase);
      lastShear_.bonesBroken += sheared.bonesBroken;
      lastShear_.bodiesSheared += sheared.bonesBroken > 0 ? 1 : 0;
      lastShear_.structureReleased += sheared.structureReleased;
    }
  }

  // The strands (poop, Paul 2026-12-14): every attached poop, by its organism. Indices into the
  // field's blobs: within the loop below the field only grows (emissions, releases at the back),
  // so they hold; each use checks the strand's owner.
  energon.collectStrands(strandsScratch_);
  static const std::vector<std::size_t> kNoStrands;
  for (const std::size_t i : byId) {
    Organism& organism = organisms_[i];
    if (organism.alive) {
      stem::push(organism, simTick, entropyRate, streams[i]);  // register push v2 (D57)
      // The strand pass (stem::tendStrands): each attached poop's strain, its shear draw, and the
      // tether, closed this tick and split by drag between the poop and the body (the body's
      // share a rigid move, stopped at the shore as a shove); on the body's own strand stream,
      // forked per socket.
      const auto found = strandsScratch_.find(organism.id);
      std::vector<std::size_t> mine = found != strandsScratch_.end() ? std::move(found->second)
                                                                      : kNoStrands;
      if (found != strandsScratch_.end()) {
        strandsScratch_.erase(found);
      }
      const Rng strandBase =
          world.random().stream(engine::core::random::derive(organism.id, kChaosSaltStrand));
      stem::tendStrands(organism, world, energon, mine, entropyRate, strandBase, &shore_,
                        cellSize, heightScale);
      // The emission phase (D70, D73, D74, D101-D103, D107): what the push sent into the water
      // (vent tapes, open-tip bleeds, sac leaks) goes there, and a flagellum's thrust is queued
      // for the next body step; on the body's own stream for it, so no other draw moves.
      Rng emissionRng = world.random().stream(
          engine::core::random::derive(organism.id, kChaosSaltEmission));
      stem::releaseEmissions(organism, world, energon, emissionRng, &mine);
      stem::payUpkeep(organism, energon, entropyRate, streams[i]);
    }
    if (organism.alive) {
      stem::learn(organism, entropyRate, streams[i]);
    }
  }
  // Attached poops whose organism was not in the pass (dead, or ended by a split: its pieces
  // have new ids) lose their anchor: free blobs.
  for (auto& [organismId, indices] : strandsScratch_) {
    for (const std::size_t i : indices) {
      if (i < energon.blobs().size()) {
        if (EnergonBlob* poop = energon.blobById(energon.blobs()[i].id, i);
            poop != nullptr && poop->strandOrganism == organismId) {
          energon.releaseStrand(*poop, EnergonField::StrandEnd::AnchorLost, simTick);
        }
      }
    }
  }
  strandsScratch_.clear();
  // The passes below take the population as a whole and resolve it in vector order (buds and
  // pieces given the next ids, docks and fusions, deletions releasing to the field), so the
  // vector is put in id order first. Newborns and pieces get higher ids and are appended, so it
  // stays in that order and this is one check a tick, except after a caller has reordered it.
  const auto idLess = [](const Organism& a, const Organism& b) { return a.id < b.id; };
  if (!std::is_sorted(organisms_.begin(), organisms_.end(), idLess)) {
    std::stable_sort(organisms_.begin(), organisms_.end(), idLess);
  }
  // Reproduction runs before the dock pass, so a placenta that died this tick is released (or
  // left attached by a failed cut) before any open end it leaves can dock.
  lastReproduction_ = tickParthenogenesisPass(organisms_, energon, world, cellSize, heightScale,
                                              simTick, nextId_, reproductionOptions_);
  nonFinite_.checkAll(organisms_, simTick, "reproduction");
  energon.purgeDepletedBlobs();
  // HGT is fusion (D259): a loose axon tip docking into another body joins the two into one,
  // under a new id (both old ones end, their books to the world ledger below).
  lastHgt_ = tickHgtDockPass(organisms_, energon, world, cellSize, heightScale, simTick, nextId_);
  nonFinite_.checkAll(organisms_, simTick, "dock (HGT)");
  // Dead cells are deleted (D55, 2026-11-26), after every pass that can kill a cell this tick
  // (upkeep, bud release). D236 (2026-12-11): a cell dies in stages: it
  // pushes its store out over ticks and is deleted on the tick its push moved nothing, what it
  // still holds and its structure going into the water. Before that, withering axons retract to
  // their makers and withdrawn placentas go back up their cords. A body left without a bone
  // between two of its parts (a deletion, a shear, a dock, a withered axon: every axon is a bone)
  // is split by its bones.
  lastDisposal_ = disposeDeadTissuePass(organisms_, energon, world, cellSize, heightScale, simTick,
                                        nextId_);
  nonFinite_.checkAll(organisms_, simTick, "dead-tissue disposal");
  // The books of organisms a split ended stay in the world ledger (D129), as a dead one's do.
  retired_.add(lastReproduction_.endedBooks);
  retired_.add(lastHgt_.endedBooks);
  retired_.add(lastDisposal_.endedBooks);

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
  // Every cell, axon and plan made this tick gets its world id (D129), in id order.
  stampAndRecord();
}

void PopulationEnergyAudit::add(const Organism& organism) {
  for (const SkeletonNode& node : organism.nodes) {
    held += static_cast<std::int64_t>(node.store.size());
  }
  held += static_cast<std::int64_t>(stem::organismStructuralMass(organism));
  held += static_cast<std::int64_t>(stem::organismSacStore(organism));  // bud sacs (push v2)
  held += static_cast<std::int64_t>(stem::organismEmissionUnits(organism));  // to the water
  endowment += organism.ledgerEndowment;
  fromField += organism.ledgerFromField;
  entropy += organism.ledgerEntropy;
  toField += organism.ledgerReleasedToField;
}

void PopulationEnergyAudit::add(const EndedOrganismBooks& ended) {
  endowment += ended.endowment;
  fromField += ended.fromField;
  entropy += ended.entropy;
  toField += ended.toField;
}

void PopulationEnergyAudit::add(const PopulationEnergyAudit& other) {
  held += other.held;
  endowment += other.endowment;
  fromField += other.fromField;
  entropy += other.entropy;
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

const Organism* CellPopulation::findByLineage(std::uint32_t id) const {
  if (const Organism* organism = findById(id)) {
    return organism;
  }
  const auto root = rootCellOf_.find(id);
  if (root == rootCellOf_.end()) {
    return nullptr;
  }
  for (const Organism& organism : organisms_) {
    for (const SkeletonNode& node : organism.nodes) {
      if (node.uid == root->second && node.alive) {
        return &organism;
      }
    }
  }
  return nullptr;
}

Organism* CellPopulation::findByLineage(std::uint32_t id) {
  return const_cast<Organism*>(static_cast<const CellPopulation&>(*this).findByLineage(id));
}

}  // namespace evolab
