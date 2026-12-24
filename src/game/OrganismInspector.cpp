#include "game/OrganismInspector.hpp"

#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"

#include <cstdio>
#include <sstream>

namespace evolab::game {

namespace {

// D202: a signal as its six senses' levels over their tops ("l/top", "-" for a sense not carried).
std::string senseLevelsText(const std::array<std::uint32_t, kSignalBits>& level,
                            const SignalLayout& width) {
  std::string text;
  for (std::size_t s = 0; s < kSignalBits; ++s) {
    text += s == 0 ? "" : ",";
    text += width[s] == 0 ? std::string("-")
                          : std::to_string(level[s]) + "/" + std::to_string(fieldLevelMax(width[s]));
  }
  return text;
}

std::string ownSignalText(const OwnSignal& own) {
  std::array<std::uint32_t, kSignalBits> level{};
  for (std::size_t s = 0; s < kSignalBits; ++s) {
    level[s] = own.level(s);
  }
  return senseLevelsText(level, own.width);
}

std::string axonSignalText(const NeuralAxon& axon) {
  std::array<std::uint32_t, kSignalBits> level{};
  for (std::size_t s = 0; s < kSignalBits; ++s) {
    level[s] = fieldLevel(axon.lastReceived.word, axon.layout, s);
  }
  return senseLevelsText(level, axon.layout);
}

const char* cellTypeLabel(NeuronType type) {
  switch (type) {
    case NeuronType::Perceptor:
      return "P";
    case NeuronType::Mouth:
      return "M";
    case NeuronType::Computer:
      return "C";
    case NeuronType::Actuator:
      return "A";
    case NeuronType::Placenta:
      return "placenta";
    default:
      return "-";
  }
}

// Upkeep per tick, by the sim's own rules (stem::meanUpkeepPerTick): every live cell's basal
// with its socket rent, register and taste upkeep, and every paid axon's length-scaled rent; the
// mean of what payUpkeep charges. Activity costs (scan, stroke, plasticity) are not upkeep.
float upkeepPerTick(const Organism& organism, float entropyRate) {
  return stem::meanUpkeepPerTick(organism, entropyRate);
}

float daysOfEnergon(const Organism& organism, float entropyRate) {
  const float upkeep = upkeepPerTick(organism, entropyRate);
  if (upkeep <= 0.0f) {
    return 0.0f;
  }
  return static_cast<float>(organism.totalFuelBytes()) /
         (static_cast<float>(upkeep) * static_cast<float>(kTicksPerDay));
}

}  // namespace

// Type-blind inspector: every cell and axon is shown the same way.
std::string formatOrganismArchitectureLabel(const Organism& organism, std::uint64_t simTick,
                                            float entropyRate) {
  std::ostringstream out;
  char line[256];
  const std::uint64_t age = simTick > organism.createdAtTick ? simTick - organism.createdAtTick : 0;
  std::snprintf(line, sizeof(line),
                "Camper #%u  age %llu ticks  fuel %zu (%.1f days at %.2f/tick)  entropy %llu\n",
                organism.id, static_cast<unsigned long long>(age), organism.totalFuelBytes(),
                daysOfEnergon(organism, entropyRate),
                static_cast<double>(upkeepPerTick(organism, entropyRate)),
                static_cast<unsigned long long>(organism.ledgerEntropy));
  out << line;
  // Its origin and generation (D129).
  {
    static const char* const kOrigins[] = {"gen-0", "birth", "split", "colony separation"};
    const auto origin = static_cast<std::size_t>(organism.origin);
    const Genome* plan = fruitingPlan(organism);
    std::snprintf(line, sizeof(line), "Origin %s of #%u at tick %llu  generation %u  plan %llu\n",
                  origin < 4 ? kOrigins[origin] : "?", organism.parentOrganismId,
                  static_cast<unsigned long long>(organism.originTick), organismGeneration(organism),
                  static_cast<unsigned long long>(plan != nullptr ? plan->lineage.planId : 0));
    out << line;
  }
  out << "Cells: id uid type store/tank/cap  activation  debt  level (0-63)  change paid  capacity size\n";
  for (const SkeletonNode& node : organism.nodes) {
    if (node.neuron == NeuronType::None && node.store.empty()) {
      continue;
    }
    // Its capacities in cell-equivalents (D125, D126; capacity::specialtySize).
    const float size =
        capacity::specialtySize(node, stem::registerSlotCount(organism, node), entropyRate).total();
    std::snprintf(line, sizeof(line),
                  "  %u u%llu %s %zu/%u/%zu  a=%.2f  debt=%u  signal=%s  change=%llu  S=%.2f%s\n",
                  node.id, static_cast<unsigned long long>(node.uid), cellTypeLabel(node.neuron),
                  node.store.size(), static_cast<unsigned>(node.tankBytes),  // D157
                  capacity::storeCapacity(organism, node), node.activation, node.debtBytes,
                  ownSignalText(node.lastEmitted).c_str(),
                  static_cast<unsigned long long>(node.changeCostPaidTotal), size,
                  node.alive ? "" : " (dead)");
    out << line;
  }
  out << "Axons: uid src>dst  believe  feed  carried  last signal (per sense)\n";
  for (const NeuralAxon& axon : organism.neuralAxons) {
    std::snprintf(line, sizeof(line), "  u%llu %u>%u  w=%+.2f  f=%.2f  %u  %s%s\n",
                  static_cast<unsigned long long>(axon.uid), axon.srcNodeId, axon.dstNodeId, axon.believeWeight, axon.feedWeight, axon.lastCarriedBytes,
                  axonSignalText(axon).c_str(),
                  axon.uncappedNodeId != 0 ? " (open)" : "");
    out << line;
  }
  std::snprintf(line, sizeof(line), "Offspring %u  stroke %s  scan %s  ate %s\n",
                organism.offspringSpawnedCount, organism.lastStrokePaid ? "yes" : "no",
                organism.lastPerceptScanPaid ? "yes" : "no",
                organism.lastMouthHadFoodContact ? "contact" : "no contact");
  out << line;
  return out.str();
}

std::string formatOrganismHoverSummary(const Organism& organism, float entropyRate) {
  char line[128];
  std::snprintf(line, sizeof(line), "#%u fuel %zu (%.1f d)", organism.id,
                organism.totalFuelBytes(), daysOfEnergon(organism, entropyRate));
  return line;
}

}  // namespace evolab::game
