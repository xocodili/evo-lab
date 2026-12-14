#pragma once

// Sockets and plans derived from a body's genes, for tests that used literal socket numbers of
// one morphology (the torpedo, then the kite: test-suite audit 2026-11-27, section 4). Test
// infrastructure only: it reads the body and the genome, it changes nothing.

#include "sim/Genome.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/Organism.hpp"
#include "sim/StemBinding.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace evolab::testsupport {

// An axon gene's bone direction at its source (D185: no angle gene; a bone runs radially out of
// its source socket): radialBoneTurn of its source socket in its source locus's count.
inline float geneBoneTurn(const Genome& genome, const AxonGenes& a) {
  const LocusGenes* src = genomeLocusGenes(genome, a.srcLocusId);
  return radialBoneTurn(a.srcSocket, src != nullptr ? socketCount(*src) : 0);
}

// The first socket of `cellId` whose type is a bud site (D71), kNoSocket if it has none.
inline std::uint8_t budSiteSocket(const Organism& organism, std::uint32_t cellId) {
  const SkeletonNode* cell = organism.findNode(cellId);
  if (cell == nullptr) {
    return kNoSocket;
  }
  for (std::size_t s = 0; s < cell->socketTypes.size(); ++s) {
    if (cell->socketTypes[s] == SocketType::BudSite) {
      return static_cast<std::uint8_t>(s);
    }
  }
  return kNoSocket;
}

// The placenta's planned cord and feed sockets (plannedPlacentaSockets, GrowthPlacement.hpp),
// read off the body's genome. The placenta counts from its cord (D98), so they do not depend on
// the bud site the cord leaves.
inline PlacentaSockets plannedPlacenta(const Organism& organism) {
  PlacentaSockets planned;
  plannedPlacentaSockets(extractGenome(organism), planned);
  return planned;
}

// The placenta's socket types as its plan builds them: junctions on its cord's socket and on its
// one feed socket (D89), a vent everywhere else, no bud site.
inline SocketTypes plannedPlacentaTypes(const PlacentaSockets& planned) {
  SocketTypes types = allVents();
  if (planned.cord < types.size()) {
    types[planned.cord] = SocketType::Junction;
  }
  if (planned.feed < types.size()) {
    types[planned.feed] = SocketType::Junction;
  }
  return types;
}

// The placenta's hungry drive: 1.0 (level 63, D116) on its feed socket, 0 elsewhere (D89,
// Question 12).
inline SocketLevels plannedPlacentaFeedDrive(const PlacentaSockets& planned) {
  SocketLevels drive(kRegisterSocketCount, 0);
  if (planned.feed < drive.size()) {
    drive[planned.feed] = valveLevel(1.0f);
  }
  return drive;
}

// The hand whose count is the body frame's count (socket k at k x 45 degrees from the body's
// forward, hubSocketAngleRad: north -> east, positive turns), derived from countSign, so a fixture
// authored in that count never encodes which hand runs which way (Paul, 2026-11-28: clockwise
// runs right, so today this is the right hand; until then it was the left).
inline Handedness bodyFrameCountHand() {
  return countSign(Handedness::Right) > 0.0f ? Handedness::Right : Handedness::Left;
}

// The socket of `cellId` that points along the body frame's socket `bodyFrameSocket` (socket k at
// k x 45 degrees from the body's forward, the count the gen-0 plans are authored in): a physical
// direction read in the cell's own count (D98).
inline std::uint8_t socketFacing(const Organism& organism, std::uint32_t cellId,
                                 std::uint8_t bodyFrameSocket) {
  const SkeletonNode* cell = organism.findNode(cellId);
  if (cell == nullptr) {
    return kNoSocket;
  }
  return nearestFreeSocket(
      linkToLocalTurn(cellSocketFrame(*cell), hubSocketAngleRad(0.0f, bodyFrameSocket)),
      socketCount(*cell), nullptr);
}

// The inverse: the body frame's socket a socket of `cellId`'s own count points along.
inline std::uint8_t bodyFrameSocketOf(const Organism& organism, std::uint32_t cellId,
                                      std::uint8_t localSocket) {
  const SkeletonNode* cell = organism.findNode(cellId);
  if (cell == nullptr) {
    return kNoSocket;
  }
  return nearestFreeSocket(linkToLocalTurn(SocketFrame{0.0f, bodyFrameCountHand()},
                                           socketLinkTurn(cellSocketFrame(*cell), localSocket)),
                           kRegisterSocketCount, nullptr);
}

// Whether a copy's socket-count errors (D92) changed the socket list of `locusId` (0: the
// placenta's cell), or of any cell. Such a cell's per-socket genes (types, register slots and
// drives, axon end sockets) are renumbered and no longer compare index by index with the
// source's; the ops are the copy's last draws, so leaving such cells (or copies) out of a census
// of the earlier draws does not bias it.
inline bool socketListChanged(const GenomeCopyReport& report, std::uint32_t locusId) {
  return std::find(report.socketListsChanged.begin(), report.socketListsChanged.end(), locusId) !=
         report.socketListsChanged.end();
}
inline bool anySocketListChanged(const GenomeCopyReport& report) {
  return !report.socketListsChanged.empty();
}

// A copy re-expressed in its source's frames (D98, reexpressGenome): every cell of the copy that
// the source has is rewritten from the frame the copy's build tree gives it into the frame it has
// in the source, so genes compare index by index with the source's. A copy error that re-counts a
// cell (on the kite a jittered rest length decides which of two equal sides P and C hang off; a
// transposition, a lost cell or a bond moved at a cell's attachment re-hangs or re-points it) is
// a lossless change of coordinates (the geometry is the same); this undoes it. Loci the source
// does not have keep their own frame. A copy whose hand flipped is compared in its own hand (the
// flip changes no gene of the count: it builds the mirror body), so its hand is set to the
// source's for the re-expression and restored after.
inline Genome inSourceFrames(Genome copy, const Genome& source) {
  const Handedness hand = copy.organism.handedness;
  copy.organism.handedness = source.organism.handedness;
  const GenomeFrames mine = genomeFrames(copy);
  reexpressGenome(copy, mine, genomeFrames(source));
  copy.organism.handedness = hand;
  return copy;
}

// A genome read off `body` re-expressed in the body's own cell frames (relative to its first
// cell's), so its per-socket genes compare index by index with the cells'. Reading a genome off a
// body re-counts a cell whose attachment the genome's build tree gives differently (on a spawned
// kite the jittered rest lengths decide whether P and C hang off M or A, D98); this undoes it.
inline Genome inBodyFrames(Genome genome, const Organism& body) {
  const GenomeFrames mine = genomeFrames(genome);
  GenomeFrames cells;
  const SkeletonNode* root =
      genome.fruiting.buildOrder.empty() ? nullptr : body.findNode(genome.fruiting.buildOrder.front());
  const float rootTurn = root != nullptr ? root->socketFrameTurn : 0.0f;
  for (const LocusFrame& f : mine) {
    const SkeletonNode* n = body.findNode(f.locusId);
    if (n == nullptr) {
      continue;
    }
    LocusFrame c = f;
    c.frame = cellSocketFrame(*n);
    c.frame.turn = rootTurn == 0.0f ? c.frame.turn : c.frame.turn - rootTurn;
    cells.push_back(c);
  }
  reexpressGenome(genome, mine, cells);
  return genome;
}

// The gen-0 emission seed valve (D74, D107; a level, D116) on `socket` of `locusId` in the cell's
// own count, as gen0KiteGenome authors it (its body-frame table: the actuator's flagellum and two
// waste vents); 0 on every other socket (every other vent sealed). The genome's frames are the
// gen-0 body's.
inline std::uint8_t gen0EmissionSeedDrive(std::uint32_t locusId, std::uint8_t socket) {
  const Genome genome = gen0KiteGenome();
  const LocusGenes* genes = genomeLocusGenes(genome, locusId);
  if (genes == nullptr || genes->energyRegister.templates.empty()) {
    return 0;
  }
  const SocketLevels& drive = genes->energyRegister.templates.front().drive;
  return socket < drive.size() ? drive[socket] : std::uint8_t{0};
}

// A plan as its bud carries it (D129): the same genes, one generation on, the plan its parent and
// its own world id not yet given (the world's identity pass gives it).
inline Genome nextGeneration(Genome plan) {
  plan.lineage = PlanLineage{plan.lineage.generation + 1, 0, plan.lineage.planId};
  return plan;
}

// A test's hand edits to a body's genes, made as mutations of its plan (D53, D123, 2026-11-29):
// a cell buds from the plan it carries (SkeletonNode::plan), not from its body, so a test that
// edits genes on a body to give its children those genes writes the edited body into the plan of
// every cell of the body (its buds' cells are not part of it).
inline void writeBodyIntoPlan(Organism& organism) {
  std::vector<std::uint32_t> buds;
  for (const BudState& bud : organism.buds) {
    buds.push_back(bud.placentaNodeId);
    for (std::uint32_t id : bud.builtNodeIds) {
      if (id != 0) {
        buds.push_back(id);
      }
    }
  }
  const auto plan = std::make_shared<const Genome>(extractGenome(organism, buds));
  for (SkeletonNode& node : organism.nodes) {
    if (std::find(buds.begin(), buds.end(), node.id) == buds.end()) {
      node.plan = plan;
    }
  }
}

}  // namespace evolab::testsupport
