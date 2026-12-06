#include "sim/LocalFrames.hpp"

#include "sim/Organism.hpp"
#include "sim/WorldBinding.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>

namespace evolab {

namespace {

using engine::core::kinematics::normalizeAngle;

constexpr float kHalfTurn = 3.14159265358979323846f;

int wrap(int k, std::size_t count) {
  const int n = static_cast<int>(std::max<std::size_t>(1, count));
  return ((k % n) + n) % n;
}

std::size_t countOf(const Genome& genome, std::uint32_t locusId) {
  const LocusGenes* genes = genomeLocusGenes(genome, locusId);
  return genes != nullptr ? socketCount(*genes) : kRegisterSocketCount;
}

// The circular mean of turns the way the bone graph takes it (D52): the first as reference, the
// others as signed deltas from it (deltas within kBoneAngleSnapRad snap to 0), so agreeing turns
// keep the exact value.
struct TurnMean {
  bool any = false;
  float ref = 0.0f;
  float sum = 0.0f;
  int count = 0;
  void add(float turn) {
    if (!any) {
      any = true;
      ref = turn;
    }
    float d = normalizeAngle(turn - ref);
    if (std::fabs(d) < 1.0e-5f) {  // kBoneAngleSnapRad (AxonBones.hpp)
      d = 0.0f;
    }
    sum += d;
    ++count;
  }
  float value() const {
    return sum == 0.0f ? ref : normalizeAngle(ref + sum / static_cast<float>(count));
  }
};

const SocketFrame* frameOf(const GenomeFrames& frames, std::uint32_t id) {
  const LocusFrame* f = findLocusFrame(frames, id);
  return f != nullptr ? &f->frame : nullptr;
}

// The frame of `id` placed off `parentId` (frames of earlier loci in `frames`): socket to socket,
// its socket 0 faces the parent's socket that holds the bond (the parent's end of the first axon
// on the pair whose end there is seated). With no such end, `rootTurn`. (Until D185 an unseated
// first end fell back on the mean of the bone-angle genes leaving the parent toward it; a bone's
// direction is now its socket's, so an unseated pair has none.)
float childFrameTurnFrom(const Genome& genome, std::uint32_t id, std::uint32_t parentId,
                         const SocketFrame& parent, float rootTurn) {
  for (const AxonGenes& a : genome.axons) {
    const bool out = a.srcLocusId == parentId && a.dstLocusId == id;
    const bool in = a.srcLocusId == id && a.dstLocusId == parentId;
    if (!out && !in) {
      continue;
    }
    const std::uint8_t socket = out ? a.srcSocket : a.dstSocket;
    if (socket < parent.count) {
      return normalizeAngle(socketLinkTurn(parent, socket) + kHalfTurn);
    }
  }
  return rootTurn;
}

}  // namespace

// Clockwise runs right (Paul, 2026-11-28): a right-handed cell counts turning to the right as the
// body's own compass shows it, north -> east, which is a positive turn of the link frame (the
// docs' compass: +x east of north). Left-handed (widdershins) counts the other way.
float countSign(Handedness hand) { return hand == Handedness::Right ? 1.0f : -1.0f; }

float localToLinkTurn(const SocketFrame& frame, float localTurn) {
  return normalizeAngle(frame.turn + countSign(frame.hand) * localTurn);
}

float linkToLocalTurn(const SocketFrame& frame, float linkTurn) {
  return normalizeAngle(countSign(frame.hand) * (linkTurn - frame.turn));
}

std::size_t socketCount(const SocketTypes& types) { return types.size(); }
std::size_t socketCount(const SkeletonNode& cell) { return socketCount(cell.socketTypes); }
std::size_t socketCount(const LocusGenes& genes) { return socketCount(genes.socketTypes); }

// The same float expression as kWorldHubSocketSeparationRad (kTwoPi / count), so at the base
// count every socket turn is bit-identical to before D100 and gen-0 geometry is unchanged.
float socketSeparation(std::size_t count) {
  return kTwoPi / static_cast<float>(std::max<std::size_t>(1, count));
}

// Even spacing (D100): socket i of n at i x 2 pi / n from socket 0, counted in the hand.
float socketLocalTurn(std::uint8_t socket, std::size_t count) {
  const std::size_t n = std::max<std::size_t>(1, count);
  return static_cast<float>(socket % n) * socketSeparation(n);
}

float radialBoneTurn(std::uint8_t socket, std::size_t count) {
  return socket < count ? normalizeAngle(socketLocalTurn(socket, count)) : 0.0f;
}

float socketLinkTurn(const SocketFrame& frame, std::uint8_t socket) {
  return localToLinkTurn(frame, socketLocalTurn(socket, frame.count));
}

SocketFrame cellSocketFrame(const SkeletonNode& cell) {
  return SocketFrame{cell.socketFrameTurn, cell.socketHand, socketCount(cell)};
}

float senseConeLinkTurn(const SkeletonNode& cell) {
  return localToLinkTurn(cellSocketFrame(cell), cell.senseConeDirection);
}

void setCellSocketFrame(SkeletonNode& cell, const SocketFrame& frame) {
  cell.socketFrameTurn = frame.turn;
  cell.socketHand = frame.hand;
}

std::uint8_t nearestFreeSocket(float localTurn, std::size_t count, const SocketMask* taken) {
  constexpr float kTieRad = 1.0e-4f;  // engineering tolerance for float round trips of angles
  const int sockets = static_cast<int>(std::max<std::size_t>(1, count));
  const auto isTaken = [&](int slot) {
    return taken != nullptr && static_cast<std::size_t>(slot) < taken->size() &&
           (*taken)[static_cast<std::size_t>(slot)];
  };
  bool anyFree = false;
  for (int slot = 0; slot < sockets; ++slot) {
    anyFree = anyFree || !isTaken(slot);
  }
  int best = -1;
  float bestAbs = 0.0f;
  float bestSigned = 0.0f;
  for (int slot = 0; slot < sockets; ++slot) {
    if (anyFree && isTaken(slot)) {
      continue;
    }
    const float delta = normalizeAngle(
        socketLocalTurn(static_cast<std::uint8_t>(slot), static_cast<std::size_t>(sockets)) -
        localTurn);
    const float a = std::fabs(delta);
    const bool nearer = best < 0 || a < bestAbs - kTieRad;
    // Equally near: the one further along the count (D67 in the cell's own hand).
    const bool tieWins = best >= 0 && std::fabs(a - bestAbs) <= kTieRad && delta > bestSigned;
    if (nearer || tieWins) {
      best = slot;
      bestAbs = a;
      bestSigned = delta;
    }
  }
  return static_cast<std::uint8_t>(best < 0 ? 0 : best);
}

std::uint8_t socketAlongCount(std::uint8_t socket, int steps, std::size_t count) {
  return static_cast<std::uint8_t>(wrap(static_cast<int>(socket) + steps * kCountStep, count));
}

FrameChange frameChange(const SocketFrame& from, const SocketFrame& to) {
  FrameChange change;
  change.count = to.count;  // one cell: its count does not change with its frame
  const float toSign = countSign(to.hand);
  change.sign = static_cast<int>(toSign * countSign(from.hand));
  change.shift = wrap(static_cast<int>(std::lround(toSign * normalizeAngle(from.turn - to.turn) /
                                                   socketSeparation(change.count))),
                      change.count);
  return change;
}

std::uint8_t changeSocket(const FrameChange& change, std::uint8_t socket) {
  if (socket >= change.count) {
    return socket;
  }
  return static_cast<std::uint8_t>(
      wrap(change.sign * static_cast<int>(socket) + change.shift, change.count));
}

float changeTurn(const SocketFrame& from, const SocketFrame& to, float localTurn) {
  return linkToLocalTurn(to, localToLinkTurn(from, localTurn));
}

namespace {

template <typename Types, typename Reg>
void changePerSocket(Types& types, Reg& reg, float& cone, const SocketFrame& from,
                     const SocketFrame& to) {
  SocketFrame toCounted = to;
  toCounted.count = types.size();  // the cell's own count (D92)
  const FrameChange change = frameChange(from, toCounted);
  const Types oldTypes = types;
  for (std::size_t k = 0; k < oldTypes.size(); ++k) {
    types[changeSocket(change, static_cast<std::uint8_t>(k))] = oldTypes[k];
  }
  for (RegisterTemplate& t : reg.templates) {
    const RegisterTemplate old = t;
    for (std::size_t k = 0; k < oldTypes.size() && k < old.drive.size() &&
                            1 + k < old.expected.size() && 1 + k < old.care.size();
         ++k) {
      const std::uint8_t n = changeSocket(change, static_cast<std::uint8_t>(k));
      t.drive[n] = old.drive[k];
      t.expected[1 + n] = old.expected[1 + k];  // D165, D202: the slot's levels follow its socket
      t.care[1 + n] = old.care[1 + k];
    }
  }
  cone = changeTurn(from, to, cone);
}

}  // namespace

void changeLocusGenes(LocusGenes& genes, const SocketFrame& from, const SocketFrame& to) {
  changePerSocket(genes.socketTypes, genes.energyRegister, genes.senseConeDirection, from, to);
}

void changeCellGenes(SkeletonNode& cell, const SocketFrame& from, const SocketFrame& to) {
  changePerSocket(cell.socketTypes, cell.energyRegister, cell.senseConeDirection, from, to);
}

// --- Genome frames --------------------------------------------------------------------------

BuildTree genomeBuildTree(const Genome& genome) {
  std::vector<std::uint32_t> order;
  for (std::uint32_t id : genome.fruiting.buildOrder) {
    if (genomeLocus(genome, id) != nullptr &&
        std::find(order.begin(), order.end(), id) == order.end()) {
      order.push_back(id);
    }
  }
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    if (std::find(order.begin(), order.end(), locus.nodeId) == order.end()) {
      order.push_back(locus.nodeId);
    }
  }
  BuildTree tree;
  std::vector<std::uint32_t> built;
  // D177: a genome with a program takes the program's tree (one dry run for the whole tree).
  const std::vector<ProgramGrowth> growths = programGrowths(genome);
  for (std::uint32_t id : order) {
    const BuildAttachChoice choice = chooseBuildAttach(
        genome, id,
        [&](std::uint32_t other) {
          return std::find(built.begin(), built.end(), other) != built.end();
        },
        &growths);
    tree.push_back({id, choice.found ? choice.attachLocusId : 0u});
    built.push_back(id);
  }
  return tree;
}

GenomeFrames genomeFramesOnTree(const Genome& genome, const BuildTree& tree, float rootTurn) {
  GenomeFrames frames;
  const Handedness hand = genome.organism.handedness;
  for (const BuildTreeEdge& edge : tree) {
    LocusFrame f;
    f.locusId = edge.locusId;
    f.parentId = edge.parentId;
    f.frame.hand = hand;
    f.frame.turn = rootTurn;
    f.frame.count = countOf(genome, edge.locusId);
    const SocketFrame* parent = edge.parentId != 0 ? frameOf(frames, edge.parentId) : nullptr;
    if (parent != nullptr) {
      f.frame.turn = childFrameTurnFrom(genome, edge.locusId, edge.parentId, *parent, rootTurn);
    } else {
      f.parentId = 0;
    }
    frames.push_back(f);
  }
  return frames;
}

GenomeFrames genomeFrames(const Genome& genome, float rootTurn) {
  return genomeFramesOnTree(genome, genomeBuildTree(genome), rootTurn);
}

const LocusFrame* findLocusFrame(const GenomeFrames& frames, std::uint32_t locusId) {
  for (const LocusFrame& f : frames) {
    if (f.locusId == locusId) {
      return &f;
    }
  }
  return nullptr;
}

SocketFrame locusSocketFrame(const Genome& genome, const GenomeFrames& frames,
                             std::uint32_t locusId) {
  const SocketFrame* f = frameOf(frames, locusId);
  return f != nullptr ? *f
                      : SocketFrame{0.0f, genome.organism.handedness, countOf(genome, locusId)};
}

void reanchorGenome(Genome& genome, const GenomeFrames& before, const BuildTree* tree) {
  const GenomeFrames current = genomeFrames(genome);
  const auto beforeOf = [&](std::uint32_t id) {
    if (const SocketFrame* f = frameOf(before, id)) {
      return *f;
    }
    return locusSocketFrame(genome, current, id);
  };
  // Target frames: the build tree as it is now, each cell's socket 0 read from the bones as the
  // `before` frames place them (the geometry is kept).
  const Handedness hand = genome.organism.handedness;
  GenomeFrames target;
  for (const BuildTreeEdge& edge : tree != nullptr ? *tree : genomeBuildTree(genome)) {
    LocusFrame f;
    f.locusId = edge.locusId;
    f.parentId = edge.parentId;
    f.frame.hand = hand;
    f.frame.count = countOf(genome, edge.locusId);
    if (edge.parentId != 0 && findLocusFrame(target, edge.parentId) != nullptr) {
      f.frame.turn = childFrameTurnFrom(genome, edge.locusId, edge.parentId,
                                        beforeOf(edge.parentId), 0.0f);
    }
    target.push_back(f);
  }
  GenomeFrames from;
  for (const LocusFrame& c : current) {
    from.push_back({c.locusId, c.parentId, beforeOf(c.locusId)});
  }
  reexpressGenome(genome, from, target);
}

void reexpressGenome(Genome& genome, const GenomeFrames& from, const GenomeFrames& to) {
  const auto fromOf = [&](std::uint32_t id) {
    const SocketFrame* f = frameOf(from, id);
    return f != nullptr ? *f : SocketFrame{0.0f, genome.organism.handedness, countOf(genome, id)};
  };
  const auto toOf = [&](std::uint32_t id) {
    const SocketFrame* f = frameOf(to, id);
    return f != nullptr ? *f : fromOf(id);
  };
  const auto changed = [&](std::uint32_t id) {
    const SocketFrame b = fromOf(id);
    const SocketFrame t = toOf(id);
    return b.hand != t.hand || b.turn != t.turn;
  };
  // The change of a locus's sockets, in its own count (D92; frames read from another genome may
  // carry another count).
  const auto changeOf = [&](std::uint32_t id) {
    SocketFrame to = toOf(id);
    to.count = countOf(genome, id);
    return frameChange(fromOf(id), to);
  };
  for (AxonGenes& a : genome.axons) {
    if (changed(a.srcLocusId)) {
      a.srcSocket = changeSocket(changeOf(a.srcLocusId), a.srcSocket);
    }
    if (changed(a.dstLocusId)) {
      a.dstSocket = changeSocket(changeOf(a.dstLocusId), a.dstSocket);
    }
  }
  for (LocusGenes& genes : genome.loci) {
    if (changed(genes.locusId)) {
      changeLocusGenes(genes, fromOf(genes.locusId), toOf(genes.locusId));
    }
  }
}

}  // namespace evolab
