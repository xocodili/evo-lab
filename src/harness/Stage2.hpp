#pragma once

// Stage 2 of the seed search (D158, Paul 2026-12-01): single-organism behaviour. The lone
// clean-room body (no feed bag, budding blocked by the bud-off fixture as in stage 1, no
// reproduction) and one food patch (FoodPatch.hpp): test A, first steps (the patch straight ahead
// of the mouth), or test B, find the bearing (the patch on a bearing drawn from the room seed).
// Objectives (NSGA-II, as stage 1; Paul 2026-12-02): (1) the share of the patch eaten and (2) the
// share of the gap closed (FoodPatch.hpp, BehaviourScore: eatenShare and approach, never blended),
// (3) homeostasis, stage 1's life-2 score (D137); each the worst over rooms x entropy rates (D130,
// D135, D152, D153). Stage1Params carries the stage, the patch and the horizon
// (Stage1Params::stage, patch, behaviourTicks), so evaluateStage1Room, evaluateBatch and the
// search run either stage.
//
// Test parameters (not world constants; recorded in state.txt with every search):
//   distance 4 world units (the brief's start: about one body length plus a cell; 8 and 16
//            measured as the scaling), radius 1.2 (one world cell), horizon 1 day (1,800 ticks:
//            under D159-D161's body physics a full flagellum swims about 0.48 units a tick, so
//            16 units take some 35 ticks at full thrust; the day leaves room for finding the
//            bearing and for eating, not for the swim); one fresh feed-bag string a tick (life 1's
//            supply).

#include "harness/CleanRoom.hpp"
#include "harness/FoodPatch.hpp"
#include "harness/Stage1.hpp"
#include "sim/Genome.hpp"

#include <cstdint>

namespace evolab::harness {

struct BehaviourRun {
  LifeRun run;  // the laws and the body's cells, as a life run
  BehaviourScore score;
};

// One behaviour run of `genome` in room `roomSeed` at `entropyRate`: params.behaviourTicks ticks,
// the patch params.patch, the bud-off fixture as params.blockBudding, no feed bag. Deterministic.
BehaviourRun runBehaviour(const Genome& genome, const Stage1Params& params,
                          std::uint64_t roomSeed, float entropyRate);

}  // namespace evolab::harness
