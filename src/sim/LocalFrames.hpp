#pragma once

// Local frames (D98, 2026-11-28, Paul): there is no global compass inside a body.
//
// Every cell counts its sockets from the cell it grew from: socket 0 is the socket facing its
// attachment, and the cell's handedness (D67) sets the counting direction. Right-handed cells
// count clockwise from 0, left-handed anticlockwise (widdershins). Clockwise runs right (Paul,
// 2026-11-28): north -> east as the body's own compass shows it, a positive turn of the link
// frame (the docs' compass, +x east of north; until 2026-11-28 the mirrored top-view reading, a
// negative turn, was used). Everything a cell stores per socket is written in
// that count: its socket types, its register's input slots and routing vector, the socket of each
// axon end on it, the bone of each axon leaving it (a turn from its socket 0, counted in its hand)
// and its sense-cone direction (D94). A handedness flip therefore builds the mirror-image body
// (snail coiling): chirality is a universal rule, not a seating tie-break.
//
// The attachment (type-blind):
//   - a cell built in a build step: the cell it was placed off (planBuildAttach, the build tree
//     of the genome: in build order, the built cell with the shortest plan edge). The bond is
//     socket to socket: its socket 0 points straight back at the attachment's socket that holds
//     the bond (so every cell's sockets stay on its first cell's 45-degree lattice; a bone's
//     copy jitter moves the bone, not the cell's rim);
//   - the first cell of the build order (and any cell with no plan bone to a built cell): the
//     placenta, so its socket 0 faces the placenta (D88 becomes a case of this rule). In a born
//     body that is the body's forward axis (the newborn faces where the placenta was); gen-0,
//     which has no placenta, uses the same forward socket, so the kite's mouth counts from north;
//   - the placenta: its cord (its socket 0 faces the hub, and the child's first cell hangs off its
//     cord socket (seed 1 of 2, 2026-12-24), straight on; so a moved bud site cannot move its feed socket);
//   - (until 2026-12-19 a grafted cell counted from its graft bond; HGT is now fusion, D259,
//     and no cell moves: a fused body's cells keep their frames);
//   - a re-dock moves one axon end, not a cell, so no frame changes.
//
// The one conversion between a cell's count and the body's geometry is localToLinkTurn (and its
// inverse). A cell's frame on a body is SkeletonNode::socketFrameTurn (the link-frame turn its
// socket 0 points along) and SkeletonNode::socketHand. In a genome the frames are not stored:
// they follow from the build tree (genomeFrames), so a structural copy error that changes a
// cell's attachment re-expresses that cell in its new frame, keeping the planned geometry
// (reanchorGenome); reading a genome off a body does the same where the body has changed since it
// was built (a dead cell).
//
// Even spacing (D100, 2026-11-28, Paul): a cell with n sockets (its heritable socket count, D92:
// LocusGenes::socketTypes) has them 360/n degrees apart, socket i at the local turn i x 360/n
// from socket 0, counted in its hand. Membrane physics decides the spacing (the minimum-energy
// arrangement of n mutually repelling sites on a circle, with socket 0 pinned by the attachment),
// not a per-socket angle gene, so a socket inserted or deleted changes n and moves every socket's
// angle. Every socket-to-turn conversion below takes the cell's count (SocketFrame::count).

#include "sim/Genome.hpp"

#include <cstdint>
#include <utility>
#include <vector>

namespace evolab {

struct SkeletonNode;

// One step of the count as a turn of the link frame: right +1 (clockwise: north -> east), left -1.
float countSign(Handedness hand);

// A cell's socket frame: where its socket 0 points (a turn from the body's link frame), the hand
// it counts in, and how many sockets it has (D92; they are 360/count apart, D100). A frame built
// only to read turns (no socket) may leave the count at the base.
struct SocketFrame {
  float turn = 0.0f;
  Handedness hand = Handedness::Right;
  std::size_t count = kRegisterSocketCount;
};

// A cell's socket count (D92): the length of its socket types (at least 1, its attachment, in
// any cell the genome builds; a cell nothing seeded has the base, allVents).
std::size_t socketCount(const SkeletonNode& cell);
std::size_t socketCount(const LocusGenes& genes);
std::size_t socketCount(const SocketTypes& types);
// The angle between neighbouring sockets of a cell with `count` sockets (D100): 2 pi / count.
float socketSeparation(std::size_t count);
// Sockets held by other ends, one flag per socket of a cell (nearestFreeSocket's `taken`).
using SocketMask = std::vector<bool>;

// The conversion (the only place a cell's count meets the body's geometry).
float localToLinkTurn(const SocketFrame& frame, float localTurn);
float linkToLocalTurn(const SocketFrame& frame, float linkTurn);
// Socket k of `count`, as a local turn (k x 360/count degrees, D100) and, in a frame (its own
// count), as a link-frame turn.
float socketLocalTurn(std::uint8_t socket, std::size_t count);
float socketLinkTurn(const SocketFrame& frame, std::uint8_t socket);
// A bone's direction at its source (D185, Paul 2026-12-04: a bone grows radially outward from its
// socket, perpendicular to the membrane): its source socket's direction, a local turn normalised
// to (-pi, pi] as every bone turn is held; 0 for an unseated socket (kNoSocket or past the count).
float radialBoneTurn(std::uint8_t socket, std::size_t count);

SocketFrame cellSocketFrame(const SkeletonNode& cell);
void setCellSocketFrame(SkeletonNode& cell, const SocketFrame& frame);
// A cell's sense-cone direction (D94, written in its frame) as a turn from the link frame.
float senseConeLinkTurn(const SkeletonNode& cell);

// The free socket of a cell with `count` sockets nearest a local turn (`taken[s]` marks sockets
// other neighbours hold; nullptr: none). Between two equally near sockets, the one further along
// the count (D67's tie in the cell's own hand: right-handed takes the clockwise one, left-handed
// the anticlockwise one). If all are taken, the nearest (shared), ties the same way.
std::uint8_t nearestFreeSocket(float localTurn, std::size_t count, const SocketMask* taken);
// "Around the clock in the hand" (D67's searches) is one socket further along the count.
inline constexpr int kCountStep = 1;
// (s + k * kCountStep) mod count.
std::uint8_t socketAlongCount(std::uint8_t socket, int steps, std::size_t count);

// Re-expressing a cell from one frame to another, keeping each socket where it physically is:
// socket k becomes sign * k + shift (mod count; sign = -1 when the hands differ). Turns are
// carried exactly through the link frame; the sockets move by whole sockets (the nearest), so a
// frame change that is not a multiple of the cell's socket spacing turns the socket ring by the
// remainder.
struct FrameChange {
  int sign = 1;
  int shift = 0;
  std::size_t count = kRegisterSocketCount;
};
FrameChange frameChange(const SocketFrame& from, const SocketFrame& to);
std::uint8_t changeSocket(const FrameChange& change, std::uint8_t socket);
float changeTurn(const SocketFrame& from, const SocketFrame& to, float localTurn);
// A cell's per-socket genes re-indexed (types, register slots and drives) and its cone turned.
void changeLocusGenes(LocusGenes& genes, const SocketFrame& from, const SocketFrame& to);
void changeCellGenes(SkeletonNode& cell, const SocketFrame& from, const SocketFrame& to);

// --- Genome frames --------------------------------------------------------------------------
// The build tree: for each locus in build order (normalised: loci missing from the order come
// after it in morphology order), the locus it is placed off (0: none, it hangs off the placenta).
struct BuildTreeEdge {
  std::uint32_t locusId = 0;
  std::uint32_t parentId = 0;
};
using BuildTree = std::vector<BuildTreeEdge>;
BuildTree genomeBuildTree(const Genome& genome);

struct LocusFrame {
  std::uint32_t locusId = 0;
  std::uint32_t parentId = 0;
  SocketFrame frame;
};
using GenomeFrames = std::vector<LocusFrame>;  // build order
// Every locus's frame in the genome's own frame, the cells with no parent at `rootTurn` (0: the
// first cell's socket 0 is the genome frame's forward). The hand is the genome's; the count each
// locus's own (D92).
GenomeFrames genomeFrames(const Genome& genome, float rootTurn = 0.0f);
GenomeFrames genomeFramesOnTree(const Genome& genome, const BuildTree& tree, float rootTurn = 0.0f);
const LocusFrame* findLocusFrame(const GenomeFrames& frames, std::uint32_t locusId);
// A locus's frame (the genome's frame, root at 0; a locus not found: turn 0, the genome's hand).
SocketFrame locusSocketFrame(const Genome& genome, const GenomeFrames& frames,
                             std::uint32_t locusId);

// Re-express every locus whose frame `before` (what its genes are written in now) differs from
// the frame the genome's build tree gives it, keeping the planned geometry: the target frames are
// read from the bones as `before` places them (the root's at 0), then each changed locus's
// sockets, register, cone, axon ends and outbound bones are re-expressed (changeLocusGenes). A
// locus missing from `before` is taken as already in its frame. No draws.
// With `tree`, the target frames follow that build tree instead of the genome's own (tests: a
// copy read in its source's frames, to compare genes index by index).
void reanchorGenome(Genome& genome, const GenomeFrames& before, const BuildTree* tree = nullptr);
// The re-expression itself: every locus written in `from` rewritten in `to` (a locus missing from
// `to` is left as it is), keeping each socket where it physically is (changeLocusGenes) and each
// outbound bone's direction.
void reexpressGenome(Genome& genome, const GenomeFrames& from, const GenomeFrames& to);

}  // namespace evolab
