#include "harness/CleanRoom.hpp"

#include "harness/FoodPatch.hpp"

#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace evolab::harness {

namespace {

TideConfig stillWaterTide() {
  TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

EnergonConfig noSupplyEnergon() {
  EnergonConfig config;
  config.supply = 0.0f;  // D19: no vent flux
  return config;
}

SimConfig roomConfig(std::uint64_t terrainSeed, float entropyRate) {
  SimConfig config;
  config.seed = terrainSeed;
  config.entropyRate = entropyRate;
  return config;
}

// The drives the bud-off fixture zeroed for one tick, to put back after it. The cell is found
// again by its world-unique id (D129), wherever it is after the tick (a split may move it into a
// piece that is not the root's; QA 2026-11-29 minor 9); a cell with no id yet (before the first
// identity pass) by its node id in its body or in any piece a split of that body made this tick
// (every piece records the old organism as its parent, and keeps its cells' node ids).
struct ForcedDrive {
  std::uint32_t organismId = 0;
  std::uint32_t nodeId = 0;
  std::uint64_t nodeUid = 0;
  std::size_t templateIndex = 0;
  std::size_t socket = 0;
  SocketLevels::value_type gene = 0;  // the valve level (D116)
};

SkeletonNode* findForcedNode(CellPopulation& population, const ForcedDrive& f) {
  if (f.nodeUid != 0) {
    for (const Organism& o : population.organisms()) {
      Organism* organism = population.findById(o.id);
      for (SkeletonNode& node : organism->nodes) {
        if (node.uid == f.nodeUid) {
          return &node;
        }
      }
    }
    return nullptr;
  }
  for (const Organism& o : population.organisms()) {
    if (o.id != f.organismId && o.parentOrganismId != f.organismId) {
      continue;
    }
    Organism* organism = population.findById(o.id);
    if (SkeletonNode* node = organism->findNode(f.nodeId); node != nullptr) {
      return node;
    }
  }
  return nullptr;
}

}  // namespace

CleanRoom::CleanRoom(std::uint64_t seed, std::uint64_t terrainSeed, float entropyRate)
    : roomSeed(seed),
      config(roomConfig(terrainSeed, entropyRate)),
      world(config.seed, config.resolution, Tide(stillWaterTide()), config.entropyRate),
      energon(seed, noSupplyEnergon()) {
  world.reseedRandom(seed);  // the room's luck on the tank's terrain (D130 (1))
  // The open-water site with the most clearance (the archived tests' CleanTank search (tests/archive/support/CleanTank.hpp)).
  const float cell = kWorldCellSize;
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * cell * 0.5f;
  float bestClear = 0.0f;
  for (float x = -half; x <= half; x += cell) {
    for (float z = -half; z <= half; z += cell) {
      if (!world.isWetWorld(x, z, cell)) {
        continue;
      }
      float clear = 1.0e9f;
      for (int i = 0; i < 16; ++i) {
        const float angle = static_cast<float>(i) * 6.2831853f / 16.0f;
        for (float r = cell; r < 30.0f; r += cell) {
          const float px = x + std::sin(angle) * r;
          const float pz = z + std::cos(angle) * r;
          if (std::abs(px) > half || std::abs(pz) > half || !world.isWetWorld(px, pz, cell)) {
            clear = std::min(clear, r);
            break;
          }
        }
      }
      if (clear > bestClear) {
        bestClear = clear;
        siteX = x;
        siteZ = z;
      }
    }
  }
}

std::uint32_t CleanRoom::seedGenome(const Genome& genome, std::uint64_t seed) {
  if (!population.seedGenomeAt(world, kWorldCellSize, kTerrainHeightScale, siteX, siteZ, genome,
                               seed)) {
    return 0;
  }
  Organism* organism = population.findById(population.organisms().back().id);
  organism->disableTideAdvection = true;
  return organism->id;
}

void CleanRoom::step() {
  world.tick();
  energon.tick(world, kWorldCellSize, kTerrainHeightScale);
  feedbag.supply(population, energon, kWorldCellSize, world.tickCount());
  std::vector<ForcedDrive> forced;
  if (blockBudding) {
    for (const Organism& o : population.organisms()) {
      Organism* organism = population.findById(o.id);
      for (SkeletonNode& node : organism->nodes) {
        for (std::size_t s = 0; s < node.socketTypes.size(); ++s) {
          if (node.socketTypes[s] != SocketType::BudSite) {
            continue;
          }
          for (std::size_t t = 0; t < node.energyRegister.templates.size(); ++t) {
            RegisterTemplate& tpl = node.energyRegister.templates[t];
            if (s < tpl.drive.size()) {
              forced.push_back({organism->id, node.id, node.uid, t, s, tpl.drive[s]});
              tpl.drive[s] = 0;
            }
          }
        }
      }
    }
    budDrivesForced += forced.size();
  }
  if (patch != nullptr) {
    patch->supply(energon);
    patch->beforeBodies(population, energon);
  }
  population.tick(world, energon, kWorldCellSize, kTerrainHeightScale, 1.0f);
  if (patch != nullptr) {
    patch->afterBodies(population, energon, world.tickCount());
  }
  // Put the genes back (the fixture is the tick's, not the body's).
  for (const ForcedDrive& f : forced) {
    SkeletonNode* node = findForcedNode(population, f);
    if (node != nullptr && f.templateIndex < node->energyRegister.templates.size() &&
        f.socket < node->energyRegister.templates[f.templateIndex].drive.size()) {
      node->energyRegister.templates[f.templateIndex].drive[f.socket] = f.gene;
    }
  }
  const std::int64_t drift = population.energyAudit().drift();
  ++auditTicks;
  auditBadTicks += drift != 0 ? 1 : 0;
  auditWorst = std::max(auditWorst, std::abs(drift));
  for (const Organism& organism : population.organisms()) {
    ledgerBadCellTicks += static_cast<std::uint64_t>(stem::ledgerImbalancedNodes(organism));
    for (const BudSac& sac : organism.sacs) {
      sacByteTicks += sac.store.size() + sac.built;  // with its tissue (D146)
    }
  }
  budsEver += static_cast<std::uint64_t>(population.lastReproductionReport().budsStarted);
}

LifeRun runLife(const Genome& genome, const LifeConfig& config) {
  CleanRoom room(config.roomSeed, config.terrainSeed, config.entropyRate);
  room.blockBudding = config.blockBudding;
  room.feedbag.setSchedule(config.schedule);
  LifeRun run;
  run.roomSeed = config.roomSeed;
  run.terrainSeed = config.terrainSeed;
  run.entropyRate = config.entropyRate;
  run.organismId = room.seedGenome(genome, config.roomSeed);
  if (run.organismId == 0) {
    return run;
  }
  if (config.fed) {
    room.feedbag.attach(run.organismId);
  }
  run.cells = CellRecorder(run.organismId);
  run.cells.baseline(room.population);
  for (std::uint64_t t = 0; t < config.horizonTicks; ++t) {
    room.step();
    run.cells.sample(room.population, room.world.tickCount(), room.world.entropyRate());
  }
  run.lastTick = room.world.tickCount();
  run.ticks = room.auditTicks;
  run.auditBadTicks = room.auditBadTicks;
  run.auditWorst = room.auditWorst;
  run.ledgerBadCellTicks = room.ledgerBadCellTicks;
  run.budDrivesForced = room.budDrivesForced;
  run.sacByteTicks = room.sacByteTicks;
  run.budsEver = room.budsEver;
  const Organism* body = room.population.findByLineage(run.organismId);  // through splits (D129)
  run.bodyAliveAtEnd = body != nullptr && body->alive;
  return run;
}

}  // namespace evolab::harness
