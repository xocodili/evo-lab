#pragma once

// Axon bones (2026-11-26, collision-and-axon-bones-v1 step 2, approved by Paul).
//
// Every axon is both a wire and a structural bone between its two cells: the body is one graph.
// There is no separate bone list. An axon's bone genes are its rest length, its direction (a
// turn in its source cell's local frame, D98) and whether its joint is a muscle (NeuralAxon::bone*,
// AxonGenes::bone*). Each bone end sits in the socket of its cell nearest the bone's direction
// at that end (its cell's sockets: 8 at gen-0, heritable, D92; boneEndSocket).
//
// Kinematic graph (derived from the axons, cached on the organism: Organism::bonePairs and
// Organism::skeletonLinks):
//   - one edge per pair of cells joined by at least one axon whose both ends are in the body,
//     in either direction. Twins and reverse axons are each a bone of their own; on one pair they
//     overlap exactly.
//   - The edge's rest length is the mean of the pair's bones and its bind direction their
//     circular mean, a reverse axon turned by pi (D52: the fibre bundle is averaged). Directions
//     within kBoneAngleSnapRad of the first are the same direction (float round trip of a turn
//     by pi), so the mean of agreeing bones is exactly their value. The edge is a muscle if any
//     bone on it is; a cord never is.
//   - The articulated solver needs a tree: it is the minimum spanning tree of the edges by mean
//     rest length (ties: the pair whose first axon by id comes first; D105). Every other edge closes a loop
//     (e.g. the gen-0 kite is wired every cell to every other: three of its four sides are the
//     tree, its fourth side and both diagonals close loops). Every bone is held (D79,
//     2026-11-27): a loop-closing edge is held at its rest length by the body's bone solve, in
//     the same sweep as the tree's edges (engine LoopBone), and it is a capsule like a tree edge.
//     Bones of one body do not collide with each other (D80, CollisionRules.hpp), so the kite's
//     two diagonals cross at its centre. Until 2026-11-27 loop edges were not held, had no
//     collider and lay along the tree path (the torpedo's long-range wires).
//   - An edge points parent -> child the way of the first of its axons that points within a
//     quarter turn of the link frame's forward (else the first axon's way). This only sets the
//     walk order.
//
// Open ends (NeuralAxon::uncappedNodeId):
//   - while the dead cell is still in the body (the rest of the tick it died in), the open bone
//     holds it like any other bone (a dying cell keeps its bones, 2026-11-26 (d));
//   - with no cell at the open end (dead-cell deletion, D55, step 3; or a test), the bone is a
//     passive stick fixed at its live cell, a leaf: its free tip is one rest length from the live
//     cell, rigid at its direction relative to the live cell (cellLinkToWorldYaw). No drag. It
//     collides with other bodies, not with its own (CollisionRules.hpp).

#include <cstdint>
#include <vector>

namespace evolab {

class Organism;
struct NeuralAxon;
struct SkeletonLink;
enum class Handedness : std::uint8_t;  // Genome.hpp

// Directions within this of each other are one direction when bones are averaged (engineering
// tolerance for the float round trip of a reversed direction, not physics).
inline constexpr float kBoneAngleSnapRad = 1.0e-5f;

// The axon's bone direction leaving `fromNodeId` (one of its ends), as a turn from the link frame:
// its bone (a turn in its source cell's local frame, D98) through that cell's frame
// (localToLinkTurn, LocalFrames.hpp), turned by pi from the destination. A source cell not in the
// body is read at frame 0, right-handed.
float axonBoneLinkTurn(const Organism& organism, const NeuralAxon& axon, std::uint32_t fromNodeId);
// The inverse: the bone gene (source-local) of a direction src -> dst given as a link-frame turn.
float axonBoneFromLinkTurn(const Organism& organism, const NeuralAxon& axon, float linkTurn);

// The socket (0..its socket count - 1, in `nodeId`'s own count) nearest the bone's direction
// leaving `nodeId` (geometry only; where the end actually sits is axonEndSocket).
std::uint8_t boneEndSocket(const Organism& organism, const NeuralAxon& axon, std::uint32_t nodeId);

// --- Sockets (push v2, D57, 2026-11-26) --------------------------------------------------------
// Every axon end sits in one of its cell's sockets (NeuralAxon::srcSocket / dstSocket, genes in
// AxonGenes), numbered in that cell's own count (D98, LocalFrames.hpp: socket 0 toward the cell it
// grew from, counted in its hand). The register's input slots and routing vector are indexed by
// the same sockets. Rule:
//   - an end whose cell already has an axon (either direction, any state) to the same neighbour
//     takes that neighbour's socket: twins and reverse axons share it;
//   - otherwise it takes the free socket nearest its bone direction in the cell's frame (free: no
//     other neighbour's axon end in it); between two equally near sockets the one further along
//     the cell's count (nearestFreeSocket, LocalFrames.hpp: D67's tie, right-handed clockwise);
//     if all are taken, the nearest (shared), ties the same way.
//   - a gen-0 body is seated in one batch (seatAxonSocketsFromAssembly): per cell, its neighbours
//     in order of their bone's rest length (shortest first; ties by neighbour id), so the direct
//     bone of a chain takes the socket on its line and a longer bone along the same line takes
//     the next free one.
// The socket of the end of `axon` at `nodeId` (kNoSocket if not seated, or not an end).
std::uint8_t axonEndSocket(const NeuralAxon& axon, std::uint32_t nodeId);
// Seat every unseated end of `axon` (already in, or about to join, `organism`).
void seatAxonSockets(const Organism& organism, NeuralAxon& axon);
// Re-seat one end (e.g. after an internal dock moved it to another cell).
void reseatAxonEndSocket(const Organism& organism, NeuralAxon& axon, std::uint32_t nodeId);
// Gen-0 batch rule (above): clears and seats every axon end of the body.
void seatAxonSocketsFromAssembly(Organism& organism);
// True if no axon end of the body sits in that socket of that cell.
bool socketEmpty(const Organism& organism, std::uint32_t nodeId, std::uint8_t socket);

// Derived graph (see above). `pairs` is every edge in first-axon order (axons by id, D105) with inTree set; `tree`
// the tree's edges in the same order.
void buildBoneGraph(const Organism& organism, std::vector<SkeletonLink>& pairs,
                    std::vector<SkeletonLink>& tree);
// Everything the graph depends on: node ids, every axon's ends and bone genes, the link frame.
std::uint64_t boneGraphFingerprint(const Organism& organism);

// Rotation from the link frame to the world at one cell: the circular mean, over its tree edges,
// of each edge's measured world direction less its bind direction. A cell with no edge takes the
// body's (root yaw, or heading before birth, less the link frame).
float cellLinkToWorldYaw(const Organism& organism, std::uint32_t nodeId);

// An open axon whose open end has no cell in the body (and whose other end does).
bool axonHasFreeTip(const Organism& organism, const NeuralAxon& axon);
// The free tip's rigid pose: its live cell plus one rest length along its direction there.
bool freeBoneTipPose(const Organism& organism, const NeuralAxon& axon, float& x, float& z);
// Write every free tip's pose into NeuralAxon::uncappedWorldX/Z.
void updateFreeBoneTips(Organism& organism);

// The open end of an open bone, as the segment its tip region lies on (dock on contact,
// OrganismHgt.hpp): from (x0, z0) to the open end (x1, z1). A free tip: its stick, live cell to
// tip. An open end at a dead cell still in the body: the bone itself, live cell to dead cell
// (every bone is held straight, D79; before 2026-11-27 a loop-closing bone lay along the tree
// path and its last stretch was taken). False if the axon is not open.
bool openBoneEndSegment(const Organism& organism, const NeuralAxon& axon, float& x0, float& z0,
                        float& x1, float& z1);

// The core segment of every bone collider of the body: one per pair edge (both cells; the tree's
// and the loop-closing ones, D79), one per free-tipped axon (keyB = 0: no cell at the tip).
struct BoneSegment {
  std::uint32_t keyA = 0;    // first end cell (the live cell of a free tip)
  std::uint32_t keyB = 0;    // second end cell; 0 = free tip
  std::uint32_t axonId = 0;  // free tip: its axon; tree edge: 0
  float ax = 0.0f;
  float az = 0.0f;
  float bx = 0.0f;
  float bz = 0.0f;
};
void collectBoneSegments(const Organism& organism, std::vector<BoneSegment>& out);

// Give an axon not yet seated (boneRestLength < 0) its bone: the mean of the bones already on
// its pair, or where its cells are now (length, and the direction written in its source cell's
// local frame; nominal length if they are on one spot). Not a muscle.
void seatAxonBone(const Organism& organism, NeuralAxon& axon);

// Gen-0 assembly: every axon's bone from the body's assembly records (stemAssembly chains and
// binds, as bound). An axon on a recorded pair takes that bone (turned by pi when it runs the
// other way; the record's muscle flag); any other axon takes the rest geometry between its cells
// along the recorded bones (length and direction of the straight line; it keeps its own muscle
// flag, false for a fresh axon). Used where gen-0 bodies are built and after their spawn jitter.
void seatAxonBonesFromAssembly(Organism& organism);
// Drops the stem-assembly bind and chain records with an end that is no longer one of the body's
// cells (2026-12-21: a split or a disposal removes cells; their records go with them).
void pruneStemRecords(Organism& organism);

// A bone holds its rest angle (D156, Paul 2026-11-30: entropy prevails). A joint is passive tissue
// in water without momentum: bent, it does not swing back, it creeps back. Each axon across the
// bone (its fibre bundle, D48) undoes the world's entropy rate (D138) of the bend each tick, so a
// bundle of n fibres keeps (1 - rate)^n of it: at 3%, a one-axon cord or feed bone undoes 3% a
// tick (half the bend gone in about 23 ticks), a two-axon bone 5.9%. No other number. The length
// solve and excluded volume still have the last word (a triangle's angles are set by its lengths).
float jointBendKeptPerTick(int fibres, float entropyRate);

}  // namespace evolab
