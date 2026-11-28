#pragma once

// A bug detector, not physics (2026-11-28). A cell position that is not a finite number has no
// meaning in the world: every pass that moves cells is meant to keep them finite. CellPopulation
// checks every body after each pass that can move a cell and records the first non-finite
// position it ever sees: the tick, the organism, the cell and the pass that left it. That first
// one is written once to stderr when it is found, so a run reports it instead of crashing in a
// later query (the engine's queries answer and terminate on non-finite input, and assert on it in
// a debug build). Nothing in the world reads the watch; it changes nothing it finds.

#include "sim/Organism.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace evolab {

struct NonFiniteReport {
  bool found = false;
  std::uint64_t tick = 0;
  std::uint32_t organismId = 0;
  std::uint32_t nodeId = 0;
  const char* pass = "";
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

class NonFiniteWatch {
 public:
  // True if any cell of the organism has a non-finite position; the first ever is recorded.
  bool check(const Organism& organism, std::uint64_t tick, const char* pass) {
    for (const SkeletonNode& node : organism.nodes) {
      if (std::isfinite(node.worldX) && std::isfinite(node.worldY) &&
          std::isfinite(node.worldZ)) {
        continue;
      }
      ++events_;
      if (!first_.found) {
        first_.found = true;
        first_.tick = tick;
        first_.organismId = organism.id;
        first_.nodeId = node.id;
        first_.pass = pass;
        first_.x = node.worldX;
        first_.y = node.worldY;
        first_.z = node.worldZ;
        if (reportToStderr_) {
          std::fprintf(stderr,
                       "evo-lab: first non-finite cell position: tick %llu, organism %u, cell %u, "
                       "after pass '%s' (x %g, y %g, z %g)\n",
                       static_cast<unsigned long long>(tick), organism.id, node.id, pass,
                       static_cast<double>(node.worldX), static_cast<double>(node.worldY),
                       static_cast<double>(node.worldZ));
        }
      }
      return true;
    }
    return false;
  }

  void checkAll(const std::vector<Organism>& organisms, std::uint64_t tick, const char* pass) {
    for (const Organism& organism : organisms) {
      check(organism, tick, pass);
    }
  }

  const NonFiniteReport& first() const { return first_; }
  // How many (organism, pass) checks found a non-finite position.
  std::uint64_t eventCount() const { return events_; }
  void setReportToStderr(bool report) { reportToStderr_ = report; }

 private:
  NonFiniteReport first_{};
  std::uint64_t events_ = 0;
  bool reportToStderr_ = true;
};

}  // namespace evolab
