#include "game/OrganismInspector.hpp"

#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/WorldConstants.hpp"

#include <cstdio>
#include <sstream>

namespace evolab::game {

namespace {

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
    default:
      return "-";
  }
}

// Fixed upkeep per tick: every live cell's basal plus every connected axon's upkeep.
std::size_t upkeepPerTick(const Organism& organism) {
  std::size_t upkeep = 0;
  for (const SkeletonNode& node : organism.nodes) {
    if (node.alive && node.neuron != NeuronType::None) {
      upkeep += kStemCellBasalCostPerTick;
    }
  }
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.uncappedNodeId == 0) {
      upkeep += kAxonTransitBasalCostPerTick;
    }
  }
  return upkeep;
}

float daysOfEnergon(const Organism& organism) {
  const std::size_t upkeep = upkeepPerTick(organism);
  if (upkeep == 0) {
    return 0.0f;
  }
  return static_cast<float>(organism.totalFuelBytes()) /
         (static_cast<float>(upkeep) * static_cast<float>(kTicksPerDay));
}

}  // namespace

// Type-blind inspector: every cell and axon is shown the same way.
std::string formatOrganismArchitectureLabel(const Organism& organism, std::uint64_t simTick) {
  std::ostringstream out;
  char line[256];
  const std::uint64_t age = simTick > organism.createdAtTick ? simTick - organism.createdAtTick : 0;
  std::snprintf(line, sizeof(line),
                "Camper #%u  age %llu ticks  fuel %zu (%.1f days at %zu/tick)  heat %llu\n",
                organism.id, static_cast<unsigned long long>(age), organism.totalFuelBytes(),
                daysOfEnergon(organism), upkeepPerTick(organism),
                static_cast<unsigned long long>(organism.ledgerHeat));
  out << line;
  out << "Cells: type store/cap  activation  debt  emitted\n";
  for (const SkeletonNode& node : organism.nodes) {
    if (node.neuron == NeuronType::None && node.store.empty()) {
      continue;
    }
    std::snprintf(line, sizeof(line), "  %u %s %zu/%zu  a=%.2f  debt=%u  byte=%u%s\n", node.id,
                  cellTypeLabel(node.neuron), node.store.size(),
                  capacity::storeCapacity(organism, node), node.activation, node.debtBytes,
                  static_cast<unsigned>(node.lastEmittedByte), node.alive ? "" : " (dead)");
    out << line;
  }
  out << "Axons: src>dst  believe  feed  carried  last byte\n";
  for (const NeuralAxon& axon : organism.neuralAxons) {
    std::snprintf(line, sizeof(line), "  %u>%u  w=%+.2f  f=%.2f  %u  %u%s\n", axon.srcNodeId,
                  axon.dstNodeId, axon.believeWeight, axon.feedWeight, axon.lastCarriedBytes,
                  static_cast<unsigned>(axon.lastReceived.byte),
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

std::string formatOrganismHoverSummary(const Organism& organism) {
  char line[128];
  std::snprintf(line, sizeof(line), "#%u fuel %zu (%.1f d)", organism.id,
                organism.totalFuelBytes(), daysOfEnergon(organism));
  return line;
}

}  // namespace evolab::game
