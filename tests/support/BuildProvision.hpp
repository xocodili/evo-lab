#pragma once

// What a test fixture puts in a placenta to build a whole child at once (2026-11-30, D143): the
// child's endowment (kParthenogenesisChildEndowmentBytes, added by the caller) and its build at
// today's prices. The build is read off the parent, not pinned: a parent holds as structure what
// building its body cost (gen-0 is endowed as if born, D117; its placenta and cord are counted
// too, a margin), plus the 10,000 allowance the fixtures used before D143 for the copy's jitter
// and rounding. Test infrastructure only: it reads the body, it changes nothing.

#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"

#include <cstdint>

namespace evolab::testsupport {

inline std::uint32_t provisionForBuild(const Organism& parent) {
  return static_cast<std::uint32_t>(stem::organismStructuralMass(parent)) + 10000u;
}

}  // namespace evolab::testsupport
