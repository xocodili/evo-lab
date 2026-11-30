#include "harness/FeedbagHarness.hpp"

#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonString.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/Organism.hpp"

#include <algorithm>

namespace evolab::harness {

namespace {

constexpr std::uint8_t kFeedbagFoodByte = 0xAA;

}  // namespace

bool FoodSchedule::foodOn(std::uint64_t tick) const {
  if (offTicks <= 0) {
    return true;
  }
  const std::int64_t period = static_cast<std::int64_t>(onTicks) + offTicks;
  const std::int64_t shifted = static_cast<std::int64_t>(tick) + offset;
  const std::int64_t phase = ((shifted % period) + period) % period;
  return phase < onTicks;
}

// Fed means fed (Paul, 2026-11-30): on every fed tick the bag lays one fresh string at the mouth,
// whatever is already within its reach (the body's own pellets, earlier food rotting under D139).
// Until 2026-11-30 it refilled only when nothing at all was in contact range (QA 2026-11-29 minor 11).
void placeFoodAtMouth(EnergonField& field, const SkeletonNode& mouth, float /*cellSize*/) {
  field.injectBlob(
      makeWetSunfallBlob(mouth.worldX, mouth.worldZ, kChompFieldBytes, kFeedbagFoodByte));
}

std::uint32_t FeedbagHarness::attachFirstCamper(const CellPopulation& population) {
  for (const Organism& organism : population.organisms()) {
    if (organism.alive && organism.isCamper()) {
      attach(organism.id);
      return organism.id;
    }
  }
  return 0;
}

void FeedbagHarness::attach(std::uint32_t organismId) {
  if (!feeds(organismId)) {
    organismIds_.push_back(organismId);
  }
}

void FeedbagHarness::clear() { organismIds_.clear(); }

bool FeedbagHarness::feeds(std::uint32_t organismId) const {
  return std::find(organismIds_.begin(), organismIds_.end(), organismId) != organismIds_.end();
}

void FeedbagHarness::supply(const CellPopulation& population, EnergonField& field,
                            float cellSize, std::uint64_t tick) const {
  if (organismIds_.empty() || !schedule_.foodOn(tick)) {
    return;
  }
  for (const std::uint32_t id : organismIds_) {
    // The body it feeds, followed through splits (D129: a split renames every piece; the piece
    // holding its root cell is fed, as the piece that kept the id was until then).
    const Organism* organism = population.findByLineage(id);
    if (organism == nullptr || !organism->alive) {
      continue;
    }
    const SkeletonNode* mouth = findNeuronNode(*organism, NeuronType::Mouth, true);
    if (mouth != nullptr) {
      placeFoodAtMouth(field, *mouth, cellSize);
    }
  }
}

}  // namespace evolab::harness
