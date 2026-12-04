#include "harness/Stage3.hpp"

#include "sim/Organism.hpp"

#include <algorithm>

namespace evolab::harness {

ReproRun runReproduction(const Genome& genome, const Stage1Params& params, std::uint64_t roomSeed,
                         float entropyRate, const std::string& reproCsv,
                         const std::string& parentCsv) {
  CleanRoom room(roomSeed, params.terrainFor(roomSeed), entropyRate);
  room.blockBudding = false;  // D182: stage 3 never blocks budding
  ReproRun out;
  LifeRun& run = out.run;
  run.roomSeed = roomSeed;
  run.terrainSeed = params.terrainFor(roomSeed);
  run.entropyRate = entropyRate;
  run.organismId = room.seedGenome(genome, roomSeed);
  if (run.organismId == 0) {
    return out;
  }
  room.feedbag.attach(run.organismId);  // fed every tick (life 1); the child is not fed
  run.cells = CellRecorder(run.organismId);
  run.cells.baseline(room.population);
  ReproRecorder repro(run.organismId, params.childHorizonTicks);
  // The run length; a child born within it is followed for its horizon (D151).
  std::uint64_t horizon = params.reproTicks;
  bool extended = false;
  for (std::uint64_t t = 0; t < horizon; ++t) {
    room.step();
    const std::uint64_t tick = room.world.tickCount();
    repro.sample(room.population, tick, room.world.entropyRate());
    if (t < params.reproTicks) {
      run.cells.sample(room.population, tick, room.world.entropyRate());
      run.lastTick = tick;
    }
    if (!extended && repro.childId() != 0) {
      horizon = std::max(params.reproTicks, t + 1 + params.childHorizonTicks);
      extended = true;
    }
  }
  out.ticksRun = horizon;
  run.ticks = room.auditTicks;
  run.auditBadTicks = room.auditBadTicks;
  run.auditWorst = room.auditWorst;
  run.ledgerBadCellTicks = room.ledgerBadCellTicks;
  run.budDrivesForced = room.budDrivesForced;
  run.sacByteTicks = room.sacByteTicks;
  run.budsEver = room.budsEver;
  out.sacByteTicks = room.sacByteTicks;
  const Organism* body = room.population.findByLineage(run.organismId);
  run.bodyAliveAtEnd = body != nullptr && body->alive;
  out.outcome = reproOutcome(repro.ticks());
  const TickWindow w = life1Window(run.lastTick, params.reproTicks);
  out.parent = rung1Regulation(run.cells.ticks(), w.first, w.last);
  if (!reproCsv.empty()) {
    repro.writeCsv(reproCsv);
  }
  if (!parentCsv.empty()) {
    run.cells.writeCsv(parentCsv);
  }
  return out;
}

}  // namespace evolab::harness
