#pragma once

// The food patch of the stage-2 seed search (D158, 2026-12-01): one place in the clean room where
// food lands, some distance from the body's mouth, for the behaviour tests (Stage2.hpp). Like the
// feed bag (FeedbagHarness.hpp) it sits above the simulation and only places food in the energon
// field: it never reads or writes a store, an axon or a gene. It also keeps the accounts the
// behaviour score needs (how close the mouth came, how much of the patch it ate), from what any
// observer of the room could measure.
//
// The rule as built (test parameters, recorded with every result; none is a world constant):
// - Where: test A (first steps) straight ahead of the mouth: the patch's centre lies `distance`
//   world units from the mouth at spawn, along the body's forward axis (actuator -> mouth, the
//   kite's long axis). Test B (find the bearing) at the same distance on a bearing drawn uniformly
//   on [-pi, pi) from the forward axis, from the room's seed (its own keyed stream: no draw of the
//   world's or the field's is moved). The body's spawn heading is drawn from the room seed too, so
//   the patch lies elsewhere in the tank in every room.
// - What: the feed bag's string (makeWetSunfallBlob, kChompFieldBytes bytes of the bag's byte),
//   one fresh string a tick, each at a point drawn uniformly in the patch's disk of `radius` from
//   the same stream: life 1's supply (fed every tick), laid at the patch instead of at the mouth.
//   It is finite: one string a tick for the run's horizon. The strings rot as any free string does
//   (D139); a fresh one keeps landing, so the patch is there whenever the body arrives.
// - The accounts, every tick: the gap (the mouth's distance to the patch's edge, never below 0)
//   and its smallest value; the patch's value laid (each byte at stem::maxUnitsFromFieldByte); and
//   the patch's value eaten: summed over the ticks, the smaller of (a) the body's intake by bites
//   that tick (the change in its ledgerFromField) and (b) the value the strings in the patch's
//   zone (its disk widened by one world cell, where a string laid in the disk can be dragged or
//   snipped to) lost during the bodies' phase of that tick (the population's tick: bites, the
//   mouth's drag, the wake's carry, less the body's own emissions landing there), never below 0.
//   Rot happens in the field's phase and is not counted. So nothing counts as eaten that the body
//   did not take by bites (a), and a bite away from the patch (its own pellets) moves nothing in
//   the zone (b). (A first version summed (b) with sign over the run: the body's pellets drifting
//   into the zone's edge then ran it to -2,000 units in a day with the body 4 units away, a debt
//   the body would have had to eat off before any credit; dropped 2026-12-01.)

#include <cstdint>

namespace evolab {
class CellPopulation;
class EnergonField;
struct Organism;
}  // namespace evolab

namespace evolab::harness {

enum class BehaviourTest : char { FirstSteps = 'A', FindBearing = 'B' };

struct PatchParams {
  BehaviourTest test = BehaviourTest::FirstSteps;
  float distance = 4.0f;  // mouth at spawn to the patch's centre, world units
  float radius = 1.2f;    // the disk the strings land in (one world cell, kWorldCellSize)
};

class FoodPatch {
public:
  FoodPatch() = default;
  // Place the patch from the body's pose at spawn and the room's seed.
  void place(const Organism& body, std::uint64_t roomSeed, const PatchParams& params);
  bool placed() const { return placed_; }

  // The tick's string, before the bodies' phase (after the field's own tick).
  void supply(EnergonField& field);
  // Around the bodies' phase of the tick: the zone's value before, then the accounts after.
  void beforeBodies(const CellPopulation& population, const EnergonField& field);
  void afterBodies(const CellPopulation& population, const EnergonField& field,
                   std::uint64_t tick);

  // The value of the strings whose centre lies in the patch's zone (stem::maxUnitsFromFieldByte).
  double zoneValue(const EnergonField& field) const;

  PatchParams params;
  std::uint64_t roomSeed = 0;
  std::uint32_t organismId = 0;  // the body it measures (followed through splits)
  float centreX = 0.0f;
  float centreZ = 0.0f;
  float bearing = 0.0f;   // from the body's forward axis, radians (0 for test A)
  float forward = 0.0f;   // the body's forward axis at spawn, world yaw atan2(dx, dz)
  float zoneRadius = 0.0f;
  // Accounts.
  double gapStart = 0.0;  // the mouth's distance to the patch's edge at spawn
  double gapMin = 0.0;    // its smallest value over the run
  double gapEnd = 0.0;
  double laidValue = 0.0;  // the patch's value laid so far
  std::uint64_t stringsLaid = 0;
  double intake = 0.0;     // the body's intake by bites over the run (units)
  double zoneDrop = 0.0;   // the zone's net loss in the bodies' phases, with sign (telemetry)
  std::int64_t firstEatTick = -1;  // the first tick that credited food eaten from the patch
  std::uint64_t ticks = 0;
  // The value eaten from the patch (the per-tick credits), never above laidValue.
  double eaten() const;
  // Whether a point lies in the patch's zone (its disk widened by one world cell).
  bool inZone(float x, float z) const;

  // A second body to account for (stage 3's patch-fed run, 2026-12-10: the parent's child), by
  // its lineage id; 0: none (every stage-2 run; then nothing below moves). Its tick's credit is
  // the smaller of its bites that tick and the zone's loss beyond the first body's credit (never
  // below 0), so a string counts for one body only.
  std::uint32_t secondLineage = 0;
  double secondIntake = 0.0;   // its bites while accounted (units)
  double secondEaten = 0.0;    // its credits
  std::int64_t secondFirstEatTick = -1;

private:
  bool placed_ = false;
  double eaten_ = 0.0;
  std::uint64_t streamState_ = 0;
  double zoneBefore_ = 0.0;
  std::uint64_t ledgerBefore_ = 0;
  std::uint32_t bodyIdBefore_ = 0;
  std::uint64_t secondLedgerBefore_ = 0;
  std::uint32_t secondIdBefore_ = 0;
  double uniform();
};

}  // namespace evolab::harness

namespace evolab::harness {

// The behaviour scores of one run (D158), two of them, each graded so near-misses count, in [0, 1]
// (Paul 2026-12-02: "now that we've led them to water, make sure they are actually drinking"):
//   eatenShare = the patch's value eaten / its value laid over the run (FoodPatch::eaten): the
//                stage's main gradient, how much of the patch the body consumed;
//   approach   = (gapStart - gapMin) / gapStart: the share of the distance to the patch's edge the
//                mouth closed at best (D164; 1 once it reached the edge; 1 if it started there).
// They are never blended: the search gives NSGA-II each as its own objective (Stage1Evaluation,
// SeedSearch.cpp), each the worst over rooms x rates. Paul expects approach to be vestigial and
// dropped later.
struct BehaviourScore {
  double eatenShare = 0.0;
  double approach = 0.0;
  double gapStart = 0.0;
  double gapMin = 0.0;
  double gapEnd = 0.0;
  double eaten = 0.0;
  double laid = 0.0;
  double intake = 0.0;
  double zoneDrop = 0.0;
  std::int64_t firstEatTick = -1;  // ticks after spawn (-1: never)
  float bearing = 0.0f;
  float centreX = 0.0f;
  float centreZ = 0.0f;
  bool bodyAliveAtEnd = false;
};
BehaviourScore behaviourScore(const FoodPatch& patch, std::uint64_t spawnTick);

}  // namespace evolab::harness
