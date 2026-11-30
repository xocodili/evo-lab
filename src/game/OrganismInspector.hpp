#pragma once

#include "sim/Organism.hpp"

#include <cstdint>
#include <string>

namespace evolab::game {

// Prices at the world's entropy rate (D138).
std::string formatOrganismArchitectureLabel(const Organism& organism, std::uint64_t simTick,
                                            float entropyRate);
std::string formatOrganismHoverSummary(const Organism& organism, float entropyRate);

}  // namespace evolab::game
