#pragma once

// Feedbag harness: an external food supply for experiments, tests and demo runs.
//
// It is NOT part of the camper. It sits above the simulation, keeps its own list of the
// organisms it feeds, and its only action is to place food in the energon field next to their
// mouths. It never reads or writes organism stores, axons, gains, tick phases or reproduction
// rules, and nothing in evolab_sim knows it exists. Delete this library and the camper behaves
// exactly the same, minus the food.
//
// Usage: once per tick, call supply() before CellPopulation::tick().

#include <cstdint>
#include <vector>

namespace evolab {
class CellPopulation;
class EnergonField;
struct SkeletonNode;
}  // namespace evolab

namespace evolab::harness {

// The byte the bag's strings are made of (moved here from FeedbagHarness.cpp, 2026-12-01, so the
// stage-2 food patch lays the same string; value unchanged).
inline constexpr std::uint8_t kFeedbagFoodByte = 0xAA;

// When the harness supplies food. Default: always. With offTicks > 0, food is on for onTicks,
// then off for offTicks, repeating; offset shifts the cycle (e.g. out of phase with day/night).
struct FoodSchedule {
  int onTicks = 0;
  int offTicks = 0;
  int offset = 0;

  bool foodOn(std::uint64_t tick) const;
};

// Place one Bigmouth-sized (kChompFieldBytes) wet food string at the mouth if no food is already
// within contact range. Touches only the energon field.
void placeFoodAtMouth(EnergonField& field, const SkeletonNode& mouth, float cellSize);

class FeedbagHarness {
public:
  FeedbagHarness() = default;
  explicit FeedbagHarness(FoodSchedule schedule) : schedule_(schedule) {}

  // Feed the first live camper in the population. Returns its id, or 0 if there is none.
  std::uint32_t attachFirstCamper(const CellPopulation& population);
  void attach(std::uint32_t organismId);
  void clear();

  bool feeds(std::uint32_t organismId) const;
  bool empty() const { return organismIds_.empty(); }
  const std::vector<std::uint32_t>& organismIds() const { return organismIds_; }

  const FoodSchedule& schedule() const { return schedule_; }
  void setSchedule(FoodSchedule schedule) { schedule_ = schedule; }

  // Food at every attached, live organism's mouth when the schedule says food is on.
  void supply(const CellPopulation& population, EnergonField& field, float cellSize,
              std::uint64_t tick) const;

private:
  FoodSchedule schedule_{};
  std::vector<std::uint32_t> organismIds_;
};

}  // namespace evolab::harness
