#pragma once

// Where a body can grow (2026-11-27, review blocker B1, approved by Paul).
//
// The build plan says where things grow, and a cell's routing (its drives on its sockets) says
// where energy goes. A spot only counts as somewhere a cell can grow if there is physical room
// there, and room is decided by the collision physics (engine::core::collision with the sim's
// response rules, CollisionRules.hpp, and the existing collider radii): no new rule and no new
// constant.
//
// A new cell placed at (x, z) off an attach cell is clear when, at the body's current pose,
//   - the new cell (a circle of cellColliderRadius) overlaps no collider of its own body that
//     the response rules make solid against it: every cell (bonded neighbours, the attach cell
//     and dead cells still in the body included) and every bone capsule (tree edges; a free-tipped
//     stick touches nothing of its own body, D55, so it does not block);
//   - its new bone (a capsule of kBoneColliderRadius from the attach cell to it) overlaps no
//     collider of the body it would respond to (it ignores its own end cells and the bones
//     sharing a cell with it).
// "Overlap" is a penetration deeper than kContactTouchTolerance: two shapes the exclusion left
// exactly in contact are touching, not overlapping.
//
// Every place a new cell is put into a body uses it: a sac's placenta (and a push into an empty
// socket, which fills a sac only where its placenta would fit) and each fruiting build step.

#include "sim/Genome.hpp"

#include <cstdint>
#include <vector>

namespace evolab {

class Organism;
struct SkeletonNode;

// World direction of a turn from the body's link frame (a bone or socket direction read through a
// cell's frame: axonBoneLinkTurn, socketLinkTurn; D98), at one cell: the turn plus the link frame plus that cell's measured
// link-to-world rotation (cellLinkToWorldYaw, from where its bones actually are).
float frameTurnToWorldDirection(const Organism& organism, std::uint32_t cellId, float turn);

// A world direction (atan2(dx, dz)) as a turn in `cellId`'s link frame (the inverse of
// frameTurnToWorldDirection).
float worldDirectionToFrameTurn(const Organism& organism, std::uint32_t cellId,
                                float worldDirection);

// Room for a new bone between two cells already in the body (the bone half of the growth-room
// rule: no cell is placed): its capsule overlaps, deeper than the touch tolerance, no collider of
// the body the response rules make solid against it (every other cell, dead ones still in the body
// included; bones of one body never respond to each other, D80, and a free-tipped stick touches
// nothing of its own body, D55). Used by a re-dock (D76) and an axon's growth into a cell it hit
// (D99, AxonGrowth.hpp).
bool newBoneClear(const Organism& organism, const SkeletonNode& a, const SkeletonNode& b,
                  float cellSize);

// True if a new cell at (x, z), joined by a new bone to `attachId`, would overlap nothing of the
// body (rules above).
bool growthSpotClear(const Organism& organism, std::uint32_t attachId, float x, float z,
                     float cellSize);

// The same test for a cell already put into a (trial) body with its axons: the cell `newId` and
// every bone collider with it as an end (its tree edges in the body as it now is) against every
// other collider of the body. Used where placing the cell adds several bones and so can change
// the tree (a fruiting build step); for a cell joined by one new bone it is growthSpotClear.
bool newCellClear(const Organism& withCell, std::uint32_t newId, float cellSize);

// Where a new cell one `restLength` out from `cellId` in `socket`'s direction would sit.
void socketGrowthSpot(const Organism& organism, std::uint32_t cellId, std::uint8_t socket,
                      float restLength, float& x, float& z);

// A socket of a cell is available for growth if it is empty (socketEmpty) and a cell placed one
// rest bone length out in its direction is clear (growthSpotClear).
bool socketAvailableForGrowth(const Organism& organism, std::uint32_t cellId, std::uint8_t socket,
                              float restLength, float cellSize);

// The placenta's join to the mother (Paul 2026-12-19): one world cell width (kWorldCellSize,
// touching; D47), no gene. Until then the placenta hung one cord length gene out.
float placentaJoinLength();
// The bone a placenta would grow on from a socket: its join, placentaJoinLength (since 2026-12-19;
// before, the body's own cord length gene). A push into an empty socket judges the socket by it.
float placentaBoneLength(const Organism& organism);
// The factory genes a cell fruits by (D123: no organism-wide genome): its own plan's; a cell never
// given a plan (a body assembled by hand, tests) the body's, as budGenome reads its plan from the
// body.
const FruitingGenes& cellFruitingGenes(const Organism& organism, const SkeletonNode& cell);
// The bone a placenta would grow on from a socket of `cell`: its join, placentaJoinLength (since
// 2026-12-19; before, its own plan's cord length gene). The push into its empty bud site and the
// sac's pre-check judge the socket by it.
float placentaBoneLength(const Organism& organism, const SkeletonNode& cell);

// The planned layout of a genome (D67, 2026-11-27): the body the genome describes
// (buildBodyFromGenome), laid out along its build tree (D177: the program's, else the guess), each
// cell one planned length out from the cell it grows from, radially along that cell's socket
// (planBuildAttach; D185, 2026-12-04: as GROW places it; until D185 along the bone graph's
// spanning tree at the bones' mean directions), in the genome's own frame (link frame 0, no turn),
// the anchor at the origin. Only the anchor's piece of the build tree is kept: a cell not joined
// to it is placed against the placenta, not against this piece, so its spot is not known from the
// genome. Used where the genome copy seats a new locus by geometry. False if
// `anchorId` is not a locus of the genome.
//
// With `placenta` known (PlacentaPlan, Genome.hpp: natural births), the factory's placenta is put
// in too when the first-built cell (the genome's build order) is in the piece. The child grows
// back from its mouth (D88, 2026-11-27): its frame follows the cord, so its north (turn 0, the
// first cell's socket 0) points from the first-built cell to the placenta. In the genome's frame
// the placenta is therefore one feed-bone length (its feed-axon gene's rest length) due north of
// the first-built cell, joined to it by its feed axon (a bone running south, placenta -> cell,
// seated in that cell's socket nearest it, as a build step seats it: its socket 0, D98), whatever
// socket of the hub the cord leaves. The placenta counts from its cord (its socket 0) and its
// feed leaves its planned feed socket (plannedPlacentaSockets), so its frame is turned so that
// socket faces the first cell. Its id is kPlannedPlacentaId. It is the placenta a child's cells are built against in gestation.
bool plannedLayout(const Genome& genome, std::uint32_t anchorId, Organism& out,
                   const PlacentaPlan& placenta = {});

// The id of the placenta in a planned layout (no locus has it).
inline constexpr std::uint32_t kPlannedPlacentaId = 0xFFFFFF00u;

// The placenta's planned sockets (build plans, D71; the placenta feeds only the child's first
// cell, D89, 2026-11-27): where its cord ends and where its one feed axon, into the first cell of
// the build order (the cell it attaches to), sits. The placenta counts from its cord (D98,
// LocalFrames.hpp): the cord ends in its socket 0, its attachment. The feed socket is in the plan
// (D122, Paul 2026-11-29): its feed-axon gene's srcSocket, a socket of the placenta's own count,
// renumbered with its record by a socket-count change like every bond end (D98, D100), so the
// feed drive and junction seeded on it stay on it and the child's first cell, which hangs off it,
// swings with it like any limb. (Until 2026-11-29 the feed was derived as the free socket nearest
// the half-turn from the cord, which a count change left off its drive: QA M-1.) Both are
// independent of the bud site the cord leaves. False if the genome has no locus; `feed` is
// kNoSocket if the plan has no feed socket within the placenta's count.
struct PlacentaSockets {
  std::uint8_t join = 0xFFu;  // socket 0: the join to the mother (the cord's end until 2026-12-19)
  std::uint8_t feed = 0xFFu;
};
bool plannedPlacentaSockets(const Genome& genome, PlacentaSockets& out);
// The same read off a factory's genes alone (D128: the placenta its parent prices and builds).
PlacentaSockets placentaSocketsOf(const FruitingGenes& factory);

// The gen-0 seed of the feed socket (D122): the free socket (the cord's socket 0 taken) nearest
// the half-turn from the cord in a placenta of `count` sockets (socket 1 of 2, 4 of 8). Used only to seed
// a feed socket the plan never had (seedGen0FruitingGenes; seatPlacentaFeed).
std::uint8_t placentaFeedSeedSocket(std::size_t count);
// Seat a plan's feed socket that was never seated (kNoSocket, or outside the placenta's count),
// as normaliseAxonSockets seats a never-seated axon end: at its gen-0 seed. A seated one is kept.
void seatPlacentaFeed(Genome& genome);
// The feed bone's rest length in the plan (D122): the feed-axon gene's, nominal if never set.
float placentaFeedLength(const Genome& genome);

}  // namespace evolab
