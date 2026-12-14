#pragma once

// The clean room (D19) of the life tests and the seed search, as a harness: still water (no tide,
// tide advection off for the body), constant sun (1.0), supply 0 (no vent flux; the feed bag is the only food:
// a food blob kept at the mouth on the ticks its schedule feeds, FeedbagHarness.hpp), a single
// body at the open-water site with the most clearance. The world ledger (PopulationEnergyAudit) and
// every cell ledger are checked on every tick.
//
// The same tank as tests/archive/support/CleanTank.hpp (same world, field, site search and tick order), so
// a run here reproduces a run there tick for tick at room seed 42; this one lives in the harness
// library so the seed search (evo-lab-search) can run it without the tests.
//
// The room seed (D130 (1)): one number for the whole of the room's randomness: the world's
// randomness (its tick seeds and every keyed stream the population draws: emission, shear,
// tissue, HGT, per-organism streams), the field's seed (the energon field's own stream) and the
// body's spawn stream (its height, heading, starting store and spawn jitter). The terrain is the
// tank, not a draw: it is generated from the terrain seed (42 unless a harness option says
// otherwise), so every room is the same still pond at the same site, with different luck. Room 42
// on terrain 42 is the clean room every test used until 2026-11-29 (world 42, field 42, spawn 42).

#include "harness/FeedbagHarness.hpp"
#include "harness/LifeObjectives.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/SimConfig.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace evolab::harness {

class FoodPatch;

class CleanRoom {
public:
  // `entropyRate`: the room's world's entropy rate (D138), a per-world setting in (0, 1).
  explicit CleanRoom(std::uint64_t roomSeed = 42, std::uint64_t terrainSeed = 42,
                     float entropyRate = kEntropyRate);

  // A body built from `genome` at the site (spawn stream `seed`); 0 if the site is dry.
  std::uint32_t seedGenome(const Genome& genome, std::uint64_t seed);

  // One tick: the world, the field, the feed bag, the fixtures, the population; then the ledgers.
  void step();

  bool blockBudding = false;
  // The stage-2 food patch (FoodPatch.hpp, D158), not owned; null in every other run (then the
  // tick is exactly as before). It lays its string after the feed bag and keeps its accounts
  // around the population's tick.
  FoodPatch* patch = nullptr;

  std::uint64_t roomSeed = 42;
  SimConfig config;  // config.seed: the terrain seed (the world is built on it, then reseeded)
  BarrenWorld world;
  EnergonField energon;
  CellPopulation population;
  FeedbagHarness feedbag;
  float siteX = 0.0f;
  float siteZ = 0.0f;
  // The world ledger, every tick: ticks checked, ticks with drift, the largest |drift|; the
  // per-cell ledgers likewise.
  std::uint64_t auditTicks = 0;
  std::uint64_t auditBadTicks = 0;
  std::int64_t auditWorst = 0;
  std::uint64_t ledgerBadCellTicks = 0;
  // Bud-off telemetry: drives the fixture forced to 0 (template-socket entries, summed over ticks)
  // and the bytes held in sacs at the end of each tick (summed over ticks; 0 when no sac fills).
  std::uint64_t budDrivesForced = 0;
  std::uint64_t sacByteTicks = 0;
  std::uint64_t budsEver = 0;
};

// One clean-room life (life 1 cornucopia, life 2 intermittent feeding): the parameters of a run.
struct LifeConfig {
  std::uint64_t horizonTicks = 0;
  bool fed = true;            // the feed bag attached to the body
  FoodSchedule schedule{};    // when it feeds (default: every tick)
  bool blockBudding = true;   // the bud-off fixture (on for stage 1, D106)
  std::uint64_t roomSeed = 42;  // the world's randomness, the field and the spawn (D130 (1))
  std::uint64_t terrainSeed = 42;  // the tank's terrain (and so its site)
  float entropyRate = kEntropyRate;  // the world's entropy rate (D138)
};

struct LifeRun {
  std::uint64_t roomSeed = 0;
  std::uint64_t terrainSeed = 0;
  float entropyRate = kEntropyRate;
  std::uint32_t organismId = 0;
  CellRecorder cells{0};
  std::uint64_t lastTick = 0;
  std::uint64_t ticks = 0;
  std::uint64_t auditBadTicks = 0;
  std::int64_t auditWorst = 0;
  std::uint64_t ledgerBadCellTicks = 0;
  std::uint64_t budDrivesForced = 0;
  std::uint64_t sacByteTicks = 0;
  std::uint64_t budsEver = 0;
  bool bodyAliveAtEnd = false;
};

// Run `genome` in a fresh clean room for config.horizonTicks ticks, recording every cell every
// tick. Deterministic: the same genome and config give the same run, on any thread.
LifeRun runLife(const Genome& genome, const LifeConfig& config);

}  // namespace evolab::harness
