#pragma once

// Test-side drivers of a bud's builder head (D173, D177, 2026-12-04). The old builder
// (tryBuildStep: one locus a step, with all its plan axons) is gone; a bud is built by its
// placenta running the bud's program, one instruction a tick (build::stepBud). These run that
// head without a world pass, paying from the placenta as the pass does. The instruction caps are
// the tests' own guards against a test that would hang (not physics).
// D206 (axons grow over ticks, 2026-12-06): growth happens in the push, which these drivers never
// run, so by default they build with growth complete (build::stepBud's growthComplete: each cell
// at its planned length, each WIRE grown at once and paid by its instruction, as before D206).
// Pass growthComplete = false to step the world's rule (cells born touching, WIREs as cones).

#include "sim/BuildProgram.hpp"
#include "sim/Organism.hpp"

#include <cstddef>
#include <vector>

namespace evolab::testsupport {

// Run the bud's head until a GROW is executed (true: a cell was grown), or a GROW fizzles (false;
// `blocked` set: no room, a held socket, a locus already grown), or an instruction waits (false:
// the placenta cannot pay), or the head reaches its launch or halts (false). Costs drawn on `rng`.
inline bool growNextBudCell(Organism& organism, std::size_t budIndex, float entropyRate,
                            const Rng& rng, bool* blocked = nullptr, int maxInstructions = 10000,
                            bool growthComplete = true) {
  if (blocked != nullptr) {
    *blocked = false;
  }
  for (int i = 0; i < maxInstructions; ++i) {
    if (budIndex >= organism.buds.size() || build::budAtLaunch(organism, budIndex)) {
      return false;
    }
    const build::BudStep s =
        build::stepBud(organism, budIndex, entropyRate, rng, nullptr, growthComplete);
    if (s.outcome != build::StepOutcome::Executed) {
      return false;
    }
    if (s.op == build::Op::Grow) {
      if (s.fizzled) {
        if (blocked != nullptr) {
          *blocked = true;
        }
        return false;
      }
      return true;
    }
  }
  return false;
}

// Run the bud's head to its launch (build::budAtLaunch): every cell grown and wired as its program
// builds them. True when it got there; false when an instruction waited (the placenta could not
// pay) or the cap was hit. The number of instructions executed in `executed`, if given.
inline bool buildBudToLaunch(Organism& organism, std::size_t budIndex, float entropyRate,
                             const Rng& rng, int* executed = nullptr,
                             int maxInstructions = 100000, bool growthComplete = true) {
  int n = 0;
  bool ok = false;
  for (int i = 0; i < maxInstructions; ++i) {
    if (budIndex >= organism.buds.size() || build::budAtLaunch(organism, budIndex)) {
      ok = budIndex < organism.buds.size();
      break;
    }
    if (build::stepBud(organism, budIndex, entropyRate, rng, nullptr, growthComplete).outcome !=
        build::StepOutcome::Executed) {
      break;
    }
    ++n;
  }
  if (executed != nullptr) {
    *executed = n;
  }
  return ok;
}

// True when two genomes' programs grow their loci on different build trees (programGrowths:
// another parent or parent socket for some locus, or another set of loci grown). Since D177 the
// build tree is the program's, so a program mutation can re-frame cells (D98): a census reading a
// copy in its source's frames leaves such copies out, as it leaves out a swung limb.
inline bool programTreeChanged(const Genome& a, const Genome& b) {
  const std::vector<ProgramGrowth> x = programGrowths(a);
  const std::vector<ProgramGrowth> y = programGrowths(b);
  if (x.size() != y.size()) {
    return true;
  }
  for (std::size_t i = 0; i < x.size(); ++i) {
    if (x[i].locusId != y[i].locusId || x[i].parentId != y[i].parentId ||
        x[i].parentSocket != y[i].parentSocket) {
      return true;
    }
  }
  return false;
}

}  // namespace evolab::testsupport
