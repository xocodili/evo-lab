#include "harness/Stage2.hpp"

#include "sim/Organism.hpp"

namespace evolab::harness {

BehaviourRun runBehaviour(const Genome& genome, const Stage1Params& params,
                          std::uint64_t roomSeed, float entropyRate) {
  CleanRoom room(roomSeed, params.terrainFor(roomSeed), entropyRate);
  room.blockBudding = params.blockBudding;
  BehaviourRun out;
  LifeRun& run = out.run;
  run.roomSeed = roomSeed;
  run.terrainSeed = params.terrainFor(roomSeed);
  run.entropyRate = entropyRate;
  run.organismId = room.seedGenome(genome, roomSeed);
  if (run.organismId == 0) {
    return out;
  }
  FoodPatch patch;
  patch.place(*room.population.findById(run.organismId), roomSeed, params.patch);
  room.patch = &patch;
  const std::uint64_t spawnTick = room.world.tickCount();
  for (std::uint64_t t = 0; t < params.behaviourTicks; ++t) {
    room.step();
  }
  room.patch = nullptr;
  run.lastTick = room.world.tickCount();
  run.ticks = room.auditTicks;
  run.auditBadTicks = room.auditBadTicks;
  run.auditWorst = room.auditWorst;
  run.ledgerBadCellTicks = room.ledgerBadCellTicks;
  run.budDrivesForced = room.budDrivesForced;
  run.sacByteTicks = room.sacByteTicks;
  run.budsEver = room.budsEver;
  const Organism* body = room.population.findByLineage(run.organismId);
  run.bodyAliveAtEnd = body != nullptr && body->alive;
  out.score = behaviourScore(patch, spawnTick);
  out.score.bodyAliveAtEnd = run.bodyAliveAtEnd;
  return out;
}

}  // namespace evolab::harness
