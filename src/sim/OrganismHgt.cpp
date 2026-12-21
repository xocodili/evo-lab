#include "sim/OrganismHgt.hpp"
#include "sim/StemPhysics.hpp"

#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/StemBinding.hpp"
#include "sim/AxonBones.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/StemPhysics.hpp"

#include "engine/core/collision/Collision.hpp"
#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <random>
#include <unordered_map>
#include <unordered_set>

namespace evolab {

namespace {

float distSqXZ(float ax, float az, float bx, float bz) {
  const float dx = ax - bx;
  const float dz = az - bz;
  return dx * dx + dz * dz;
}

// `owner` holds the open axon. Node ids are unique only within one organism, so the self-loop
// check (an open end re-docking onto its own live-end cell) applies only to an internal dock; for
// a fusion a touched id equal to the owner's live-end id means nothing. The
// axon's own live cell is never a candidate: an autapse (D76) comes only as the entropy share of
// a re-dock onto another cell of the body that the tip touches.
bool compatibleDockTarget(const NeuralAxon& axon, const Organism& owner,
                          const Organism& recipient, const SkeletonNode& target,
                          std::uint32_t liveEndId) {
  if (!target.alive || target.neuron == NeuronType::None) {
    return false;
  }
  if (&owner == &recipient && target.id == liveEndId) {
    return false;
  }
  if (recipient.neuralAxons.size() >= kOrganismAxonCeiling) {
    return false;
  }
  if (!stemGlueMatches(kStemGlueLabel, kStemGlueLabel)) {
    return false;
  }
  // Type-blind: an open axon end may dock onto any live cell.
  return true;
}

// The insertion is building (D55; D145, Paul 2026-11-30: an attachment needs a bone). The bone is
// built at the moment of contact at the full bone price (D143: stem::lengthBuildCost on its
// length), in whole bytes by stochastic rounding on a stream forked from `rng` by `key`, so no
// other draw moves. `node` is the payer. For a re-dock, D145 as amended by Paul 2026-12-06 ("a
// bare computer with one axon hanging off brushes against a live organism, and the computer pays
// the cost to dock"): the ARRIVING cell pays, the live end of the open axon (until 2026-12-06 the
// receiving cell paid). A fusion (D259) pays by the same rule: the arriving cell, the live end of
// the loose axon that docks, never the touched cell. It pays
// up front from its store, and that is the bone's structural mass; what it cannot pay becomes its
// debt by the usual rule (payOrOwe; D3, D134: the debt may kill it). No affordability gate.
// Returns the bytes paid into the bone; the caller books them on the axon as structural mass. (A
// debt paid later is paid as upkeep is, not into the bone.)
std::uint32_t payInsertionCost(Organism& organism, SkeletonNode& node, float length,
                               const Rng& rng, std::uint64_t key) {
  Rng costRng = rng.fork(key);
  const std::uint32_t price = costRng.roundStochastic(stem::lengthBuildCost(length));
  const auto paid = static_cast<std::uint32_t>(std::min<std::size_t>(node.store.size(), price));
  stem::tryBuildFromCell(organism, node, paid);
  node.debtBytes += price - paid;  // payOrOwe's rule: the store is spent, the rest is owed
  return paid;
}

// A docked or fused axon is an ordinary energy axon, whatever it was before (a former placenta
// join, the cord's role until 2026-12-19, or an open one left by a failed cut, is no bud's join any
// more). Its telemetry is cleared; it carries
// whatever its sender's register drives on its socket (push v2).
void becomeOrdinaryEnergyAxon(NeuralAxon& axon) {
  axon.placentaJoin = false;
  axon.lastDrive = 0.0f;
  axon.lastCarriedBytes = 0;
  axon.lastDeliveredBytes = 0;
  axon.lastBandwidthBytes = 0;
}

// --- Re-dock (D76, settled by Paul 2026-11-27) -----------------------------------------------
// The rule is in OrganismHgt.hpp (tickHgtDockPass). No new constant: the rates are the world
// entropy rate, room is the collision physics (GrowthPlacement.hpp's overlap rule), the socket
// pick is nearestFreeSocket in the touched cell's own frame (D98). A re-dock moves one axon end,
// not a cell: no cell's frame changes.

namespace col = engine::core::collision;

// The free junction socket of `cellId` nearest the direction from the cell to (towardX,
// towardZ), ties along the cell's count (D98); kNoSocket if the cell has no free junction. Free: no
// axon end of the body sits in it (socketEmpty). Only a junction holds a bond (D71).
std::uint8_t freeJunctionNearest(const Organism& organism, const SkeletonNode& cell,
                                 float towardX, float towardZ) {
  const std::size_t count = socketCount(cell);
  SocketMask taken(count, false);
  bool any = false;
  for (std::size_t si = 0; si < count; ++si) {
    const auto s = static_cast<std::uint8_t>(si);
    const bool free = cell.socketTypes[s] == SocketType::Junction &&
                      socketEmpty(organism, cell.id, s);
    taken[s] = !free;
    any = any || free;
  }
  if (!any) {
    return kNoSocket;
  }
  const float turn = worldDirectionToFrameTurn(
      organism, cell.id, std::atan2(towardX - cell.worldX, towardZ - cell.worldZ));
  return nearestFreeSocket(linkToLocalTurn(cellSocketFrame(cell), turn), count, &taken);
}

enum class RedockOutcome { Docked, NoRoom };

// One re-dock event of the open `axon` of `owner` onto `target` (the touched cell, or for an
// autapse the axon's own live cell), with its open end's tip at (tipX, tipZ).
RedockOutcome redockOpenEnd(Organism& owner, NeuralAxon& axon, SkeletonNode& target,
                            float tipX, float tipZ, float cellSize, const Rng& rng) {
  const std::uint32_t liveEndId = axonLiveEndNodeId(owner, axon);
  SkeletonNode* live = owner.findNode(liveEndId);  // the arriving cell: it pays (D145 amended)
  const bool openAtSrc = axon.uncappedNodeId == axon.srcNodeId;
  if (live == nullptr || (!openAtSrc && axon.uncappedNodeId != axon.dstNodeId)) {
    return RedockOutcome::NoRoom;
  }
  const bool autapse = target.id == liveEndId;
  const std::uint8_t socket = freeJunctionNearest(owner, target, tipX, tipZ);
  if (socket == kNoSocket) {
    return RedockOutcome::NoRoom;
  }
  NeuralAxon docked = axon;
  (openAtSrc ? docked.srcNodeId : docked.dstNodeId) = target.id;
  if (!autapse) {
    if (distSqXZ(live->worldX, live->worldZ, target.worldX, target.worldZ) <= 1.0e-10f ||
        !newBoneClear(owner, *live, target, cellSize)) {
      return RedockOutcome::NoRoom;  // no side to run the bone on, or no room for it
    }
    // The bond's bone where its cells are now (seatAxonBone; the axon itself is still the free
    // stick, so it is on no pair of the body yet).
    docked.boneRestLength = -1.0f;
    seatAxonBone(owner, docked);
  }
  // The insertion is priced by the length the bond is seated with (D84 rule; its stream is a
  // fork of the dock stream by the axon, so no draw of the stream moves). D145 amended (Paul
  // 2026-12-06): the live end, the cell that brings the axon, pays; an autapse's is the same
  // cell either way. (axonLiveEndNodeId names only a live cell, so the payer is alive.)
  const std::uint32_t insertionMass =
      payInsertionCost(owner, *live, stem::axonBoneLength(docked), rng, axon.id);  // D145
  (openAtSrc ? axon.srcNodeId : axon.dstNodeId) = target.id;
  (openAtSrc ? axon.srcSocket : axon.dstSocket) = socket;
  axon.boneRestLength = docked.boneRestLength;
  axon.boneAngle = docked.boneAngle;
  axon.boneMuscle = docked.boneMuscle;
  axon.uncappedNodeId = 0;
  axon.uncappedNeuronTypeRaw = 0;
  axon.transitArrearsTicks = 0;
  axon.structuralMass += insertionMass;  // the insertion it was paid (D55), priced by length
  becomeOrdinaryEnergyAxon(axon);
  owner.kinematicsSkeletonScratchValid_ = false;
  return RedockOutcome::Docked;
}

// --- Fusion (HGT is fusion, D259, Paul 2026-12-19) -------------------------------------------
// Replaced the one-cell graft (D22, D24: the cell holding the stub's live end left its body and
// joined the touched one). Now no cell moves: the two bodies become one. The rule is in
// OrganismHgt.hpp (tickHgtDockPass).

struct FusionRequest {
  std::uint32_t ownerId = 0;   // the body whose loose axon touched, as the pass began
  std::uint32_t axonId = 0;    // that axon, in the owner's ids as the pass began
  std::uint32_t targetOrganismId = 0;
  std::uint32_t targetNodeId = 0;
  float tipX = 0.0f;  // the open end's tip at the pose the tick ended in
  float tipZ = 0.0f;
  Rng rng;  // the open end's dock stream, after its draw (the insertion forks it)
};

// Where a body of the pass start is now: its id, and how far its cell and axon ids were moved up
// by the fusions that took it in (0 for the docking body's own ids).
struct Forward {
  std::uint32_t id = 0;
  std::uint32_t cellShift = 0;
  std::uint32_t axonShift = 0;
};

Forward forwarded(const std::unordered_map<std::uint32_t, Forward>& forward, std::uint32_t id) {
  const auto it = forward.find(id);
  return it != forward.end() ? it->second : Forward{id, 0, 0};
}

std::size_t indexOfLive(const std::vector<Organism>& population, std::uint32_t id) {
  for (std::size_t i = 0; i < population.size(); ++i) {
    if (population[i].id == id && population[i].alive) {
      return i;
    }
  }
  return population.size();
}

void noteMax(std::uint32_t& max, std::uint32_t id) { max = std::max(max, id); }

// The highest cell id and axon id anything of `organism` names (its cells, its axons' ends, its
// buds, sacs, withdrawals, emissions and impulses), so ids shifted past them meet none of them.
void highestIds(const Organism& organism, std::uint32_t& cell, std::uint32_t& axon) {
  cell = 0;
  axon = organism.lastAxonId;
  for (const SkeletonNode& node : organism.nodes) {
    noteMax(cell, node.id);
  }
  for (const NeuralAxon& a : organism.neuralAxons) {
    noteMax(axon, a.id);
    noteMax(cell, a.srcNodeId);
    noteMax(cell, a.dstNodeId);
    noteMax(cell, a.uncappedNodeId);
  }
  for (const BudState& bud : organism.buds) {
    noteMax(cell, bud.hubNodeId);
    noteMax(cell, bud.placentaNodeId);
    for (std::uint32_t id : bud.builtNodeIds) {
      noteMax(cell, id);
    }
    noteMax(cell, bud.builder.head.cursor);
    noteMax(cell, bud.builder.lastCell);
    for (const auto& [id, lengths] : bud.builder.lengths) {
      noteMax(cell, id);
    }
    noteMax(axon, bud.joinAxonId);
    noteMax(axon, bud.cordAxonId);
    noteMax(axon, bud.builder.wireHoldAxon);
    noteMax(axon, bud.builder.lastAxon);
  }
  for (const BudSac& sac : organism.sacs) {
    noteMax(cell, sac.cellId);
  }
  for (const PlacentaWithdrawal& w : organism.withdrawals) {
    noteMax(cell, w.hubNodeId);
    noteMax(cell, w.placentaNodeId);
    noteMax(axon, w.joinAxonId);
  }
  for (const EmissionParcel& p : organism.emissions) {
    noteMax(cell, p.nodeId);
    noteMax(axon, p.axonId);
  }
  for (const Organism::QueuedImpulse& q : organism.queuedImpulses) {
    noteMax(cell, q.nodeId);
  }
  noteMax(cell, organism.rootNodeId);
  noteMax(cell, organism.computerNodeId);
  noteMax(cell, organism.pendingImpulseNodeId);
}

void shiftId(std::uint32_t& id, std::uint32_t by) {
  if (id != 0) {
    id += by;
  }
}

// The body `b` as it goes into C: every cell id it names moved up by `cellShift` and every axon id
// by `axonShift`, and every turn it holds in its own link frame re-expressed in C's (`frameTurn`:
// its link frame less C's). A cell's frame turn is a turn from the link frame (D98), so it takes
// the difference; every other turn of a cell (bones, cone, sockets) is in the cell's own frame and
// is unchanged. A bone whose source cell is not in the body (an open axon whose maker was deleted)
// is in the link frame itself (AxonBones.cpp nodeFrame) and takes it too. Nothing moves in the
// world: every bone's direction and every cell's facing stay as they were.
void shiftBodyIds(Organism& b, std::uint32_t cellShift, std::uint32_t axonShift, float frameTurn) {
  std::unordered_set<std::uint32_t> present;
  for (SkeletonNode& node : b.nodes) {
    present.insert(node.id);
    shiftId(node.id, cellShift);
    node.socketFrameTurn =
        engine::core::kinematics::normalizeAngle(node.socketFrameTurn + frameTurn);
  }
  for (NeuralAxon& axon : b.neuralAxons) {
    if (present.count(axon.srcNodeId) == 0) {
      const SocketFrame none{};
      axon.boneAngle =
          linkToLocalTurn(none, localToLinkTurn(none, axon.boneAngle) + frameTurn);
    }
    shiftId(axon.id, axonShift);
    shiftId(axon.srcNodeId, cellShift);
    shiftId(axon.dstNodeId, cellShift);
    shiftId(axon.uncappedNodeId, cellShift);
  }
  for (BudState& bud : b.buds) {
    shiftId(bud.hubNodeId, cellShift);
    shiftId(bud.placentaNodeId, cellShift);
    for (std::uint32_t& id : bud.builtNodeIds) {
      shiftId(id, cellShift);
    }
    shiftId(bud.builder.head.cursor, cellShift);
    shiftId(bud.builder.lastCell, cellShift);
    std::map<std::uint32_t, std::vector<float>> lengths;
    for (auto& [id, planned] : bud.builder.lengths) {
      lengths[id != 0 ? id + cellShift : 0] = std::move(planned);
    }
    bud.builder.lengths = std::move(lengths);
    shiftId(bud.joinAxonId, axonShift);
    shiftId(bud.cordAxonId, axonShift);
    shiftId(bud.builder.wireHoldAxon, axonShift);
    shiftId(bud.builder.lastAxon, axonShift);
  }
  for (BudSac& sac : b.sacs) {
    shiftId(sac.cellId, cellShift);
  }
  for (PlacentaWithdrawal& w : b.withdrawals) {
    shiftId(w.hubNodeId, cellShift);
    shiftId(w.placentaNodeId, cellShift);
    shiftId(w.joinAxonId, axonShift);
  }
  for (EmissionParcel& p : b.emissions) {
    shiftId(p.nodeId, cellShift);
    shiftId(p.axonId, axonShift);
  }
  for (Organism::QueuedImpulse& q : b.queuedImpulses) {
    shiftId(q.nodeId, cellShift);
  }
  for (StemChainRecord& r : b.stemAssembly.chains) {
    shiftId(r.parentNodeId, cellShift);
    shiftId(r.childNodeId, cellShift);
  }
  for (StemBindRecord& r : b.stemAssembly.binds) {
    shiftId(r.hubNodeId, cellShift);
    shiftId(r.peripheralNodeId, cellShift);
  }
  shiftId(b.rootNodeId, cellShift);
  shiftId(b.computerNodeId, cellShift);
  b.lastAxonId += b.lastAxonId != 0 ? axonShift : 0;
}

enum class FusionOutcome { Fused, NoSocket, NoRoom, Ceiling, Stale };

// One fusion: the open `axonId` of population[ia] (A) docks into cell `targetNodeId` of
// population[ib] (B), its tip at (tipX, tipZ). On Fused, C is in A's slot and B's slot is an empty
// husk (no cells, not alive; removed with the dead at the end of the tick), and `shiftOut` says
// where B's ids went.
FusionOutcome fuse(std::vector<Organism>& population, std::size_t ia, std::size_t ib,
                   std::uint32_t axonId, std::uint32_t targetNodeId, float tipX, float tipZ,
                   const Rng& rng, EnergonField& field, const BarrenWorld& world, float cellSize,
                   float heightScale, std::uint64_t simTick, std::uint32_t& nextOrganismId,
                   EndedOrganismBooks& ended, Forward& shiftOut) {
  Organism& a = population[ia];
  Organism& b = population[ib];
  const NeuralAxon* open = a.findNeuralAxonById(axonId);
  if (open == nullptr || !axonIsDangling(*open)) {
    return FusionOutcome::Stale;
  }
  const std::uint32_t liveEndId = axonLiveEndNodeId(a, *open);
  const SkeletonNode* live = a.findNode(liveEndId);
  const bool openAtSrc = open->uncappedNodeId == open->srcNodeId;
  if (live == nullptr || !live->alive ||
      (!openAtSrc && open->uncappedNodeId != open->dstNodeId)) {
    return FusionOutcome::Stale;
  }
  const SkeletonNode* touched = b.findNode(targetNodeId);
  if (touched == nullptr || !touched->alive || touched->neuron == NeuronType::None) {
    return FusionOutcome::Stale;
  }
  // The tip goes into a free junction socket of the touched cell (a receptor, Paul 2026-12-19:
  // plug and socket), the one nearest the tip, as a re-dock's (D76, D101).
  const std::uint8_t socket = freeJunctionNearest(b, *touched, tipX, tipZ);
  if (socket == kNoSocket) {
    return FusionOutcome::NoSocket;
  }
  // One body is held to the organism ceilings like any other (CellConstants.hpp).
  if (a.nodes.size() + b.nodes.size() > kOrganismCellCeiling ||
      a.neuralAxons.size() + b.neuralAxons.size() > kOrganismAxonCeiling) {
    return FusionOutcome::Ceiling;
  }

  // C: A as it is, with B's ids moved up past every id A names.
  std::uint32_t cellShift = 0;
  std::uint32_t axonShift = 0;
  highestIds(a, cellShift, axonShift);
  Organism incoming = b;
  shiftBodyIds(incoming, cellShift, axonShift,
               engine::core::kinematics::normalizeAngle(b.linkFrameYaw - a.linkFrameYaw));
  Organism c = a;
  const bool tideByCell = a.nodeTideVelX.size() == a.nodes.size() &&
                          a.nodeTideVelZ.size() == a.nodes.size() &&
                          b.nodeTideVelX.size() == b.nodes.size() &&
                          b.nodeTideVelZ.size() == b.nodes.size();
  for (SkeletonNode& node : incoming.nodes) {
    c.nodes.push_back(std::move(node));
  }
  for (NeuralAxon& axon : incoming.neuralAxons) {
    c.neuralAxons.push_back(std::move(axon));
  }
  for (BudState& bud : incoming.buds) {
    c.buds.push_back(std::move(bud));
  }
  for (BudSac& sac : incoming.sacs) {
    c.sacs.push_back(std::move(sac));
  }
  for (const PlacentaWithdrawal& w : incoming.withdrawals) {
    c.withdrawals.push_back(w);
  }
  for (EmissionParcel& p : incoming.emissions) {
    c.emissions.push_back(std::move(p));
  }
  for (const Organism::QueuedImpulse& q : incoming.queuedImpulses) {
    c.queuedImpulses.push_back(q);
  }
  for (const ColonyAxon& colony : incoming.colonyAxons) {
    c.colonyAxons.push_back(colony);
  }
  for (const StemChainRecord& r : incoming.stemAssembly.chains) {
    c.stemAssembly.chains.push_back(r);
  }
  for (const StemBindRecord& r : incoming.stemAssembly.binds) {
    c.stemAssembly.binds.push_back(r);
  }
  if (tideByCell) {
    c.nodeTideVelX.insert(c.nodeTideVelX.end(), b.nodeTideVelX.begin(), b.nodeTideVelX.end());
    c.nodeTideVelZ.insert(c.nodeTideVelZ.end(), b.nodeTideVelZ.begin(), b.nodeTideVelZ.end());
  } else {
    c.nodeTideVelX.clear();
    c.nodeTideVelZ.clear();
  }
  c.lastAxonId = std::max(c.lastAxonId, incoming.lastAxonId);
  c.retractRefundTotal += b.retractRefundTotal;
  c.withdrawRefundTotal += b.withdrawRefundTotal;
  c.boneGraphValid_ = false;
  c.kinematicsSkeletonScratchValid_ = false;

  // The bond's bone needs room, as a re-dock's (the bone half of the growth-room rule): it may
  // overlap nothing of C it would respond to.
  SkeletonNode* arriving = c.findNode(liveEndId);
  SkeletonNode* host = c.findNode(targetNodeId + cellShift);
  NeuralAxon* bond = c.findNeuralAxonById(axonId);
  if (arriving == nullptr || host == nullptr || bond == nullptr) {
    return FusionOutcome::Stale;
  }
  if (distSqXZ(arriving->worldX, arriving->worldZ, host->worldX, host->worldZ) <= 1.0e-10f ||
      !newBoneClear(c, *arriving, *host, cellSize)) {
    return FusionOutcome::NoRoom;
  }

  // Identity (D129): A and B end, their books to the world ledger's; C starts its own.
  const std::uint32_t idA = a.id;
  const std::uint32_t idB = b.id;
  c.ledgerEntropy = 0;
  c.ledgerReleasedToField = 0;
  c.ledgerEndowment = 0;
  c.ledgerFromField = 0;
  c.id = nextOrganismId++;
  c.parentOrganismId = idA;
  c.fusionParentOrganismId = idB;
  c.origin = OrganismOrigin::Fusion;
  c.originTick = simTick;
  c.createdAtTick = simTick;
  c.offspringSpawnedCount = 0;
  ended.takeFrom(a);
  ended.takeFrom(b);

  // The bond (D145, D205): seated where its two cells are now (its rest length the distance it
  // spans, its direction measured; passive), built at contact at the full bone price on that
  // length, paid by the ARRIVING cell (the loose axon's live end; D145 as amended by Paul
  // 2026-12-06, as a re-dock); what its store cannot pay is its debt.
  NeuralAxon seated = *bond;
  (openAtSrc ? seated.srcNodeId : seated.dstNodeId) = host->id;
  seated.uncappedNodeId = 0;
  seated.boneRestLength = -1.0f;
  seatAxonBone(c, seated);
  const std::uint32_t insertionMass =
      payInsertionCost(c, *arriving, stem::axonBoneLength(seated), rng, bond->id);
  (openAtSrc ? bond->srcNodeId : bond->dstNodeId) = host->id;
  (openAtSrc ? bond->srcSocket : bond->dstSocket) = socket;
  bond->boneRestLength = seated.boneRestLength;
  bond->boneAngle = seated.boneAngle;
  bond->boneMuscle = false;
  bond->uncappedNodeId = 0;
  bond->uncappedNeuronTypeRaw = 0;
  bond->transitArrearsTicks = 0;
  bond->structuralMass += insertionMass;
  becomeOrdinaryEnergyAxon(*bond);

  // The computer and the root by the existing rules: A's while they live.
  if (const SkeletonNode* computer = c.findNode(c.computerNodeId);
      computer == nullptr || !computer->alive) {
    c.computerNodeId = 0;
    for (const SkeletonNode& node : c.nodes) {
      if (node.alive && node.neuron == NeuronType::Computer) {
        c.computerNodeId = node.id;
        break;
      }
    }
  }
  ensureKinematicRootNodeId(c);
  c.kinematicsSkeletonScratchValid_ = false;
  // No cell moves: C's joint state is measured from where its cells are, as a split piece's.
  c.adoptKinematicStateFromWorldPose(world, cellSize, heightScale);
  c.landAdjacent = organismLandAdjacent(world, c.rootWorldX(), c.rootWorldZ(), cellSize);

  // What the water holds for A and B (attached poops, mouth-held blobs) follows them into C.
  const auto bleed = static_cast<std::uint8_t>(EmissionKind::Bleed);
  field.reassignOrganism(idA, c.id, 0, 0, bleed);
  field.reassignOrganism(idB, c.id, cellShift, axonShift, bleed);

  shiftOut = Forward{c.id, cellShift, axonShift};
  population[ia] = std::move(c);
  // B is empty: everything it had is in C. Not alive, it is removed at the end of the tick.
  Organism& husk = population[ib];
  husk.nodes.clear();
  husk.neuralAxons.clear();
  husk.buds.clear();
  husk.sacs.clear();
  husk.withdrawals.clear();
  husk.emissions.clear();
  husk.queuedImpulses.clear();
  husk.colonyAxons.clear();
  husk.alive = false;
  husk.boneGraphValid_ = false;
  return FusionOutcome::Fused;
}

float effectiveDockRate(const HgtDockPassOptions& options, float entropyRate) {
  if (options.dockRateOverride >= 0.0f && options.dockRateOverride <= 1.0f) {
    return options.dockRateOverride;
  }
  return axonDockRate(entropyRate);
}

// Re-dock (D76): entropy applies to everything.
float effectiveRedockRate(const HgtDockPassOptions& options, float entropyRate) {
  if (options.dockRateOverride >= 0.0f && options.dockRateOverride <= 1.0f) {
    return options.dockRateOverride;
  }
  return entropyRate;
}

float effectiveAutapseRate(const HgtDockPassOptions& options, float entropyRate) {
  if (options.autapseRateOverride >= 0.0f && options.autapseRateOverride <= 1.0f) {
    return options.autapseRateOverride;
  }
  return entropyRate;
}

struct DockCandidate {
  std::size_t recipientIndex = 0;
  Organism* recipient = nullptr;
  SkeletonNode* node = nullptr;
  float distSq = 0.0f;
};

// Each open end draws on its own stream, keyed by its axon id: twins on the same end cells are
// separate wires and draw independently.
std::uint64_t axonDockSalt(const NeuralAxon& axon) {
  return static_cast<std::uint64_t>(axon.id) << 32;
}

constexpr std::uint8_t kDockCellLayer = 0;
constexpr std::uint8_t kDockBoneLayer = 1;

// Only a live cell against an open bone: of another body, or of the bone's own body but not its
// live cell (the self-loop; the open end's own cell is dead, so never a target).
struct DockPairFilter {
  bool operator()(const col::Collider& a, const col::Collider& b) const {
    if (a.layer == b.layer) {
      return false;
    }
    const col::Collider& cell = a.layer == kDockCellLayer ? a : b;
    const col::Collider& bone = a.layer == kDockCellLayer ? b : a;
    return cell.body != bone.body || cell.keyA != bone.keyA;
  }
};

}  // namespace

HgtDockPassReport tickHgtDockPass(std::vector<Organism>& population, EnergonField& field,
                                  const BarrenWorld& world, float cellSize, float heightScale,
                                  std::uint64_t simTick, std::uint32_t& nextOrganismId,
                                  const HgtDockPassOptions& options) {
  HgtDockPassReport report;
  const float entropyRate = world.entropyRate();  // the world's (D138)
  const engine::core::random::WorldRandom& random = world.random();
  const float dockRate = effectiveDockRate(options, entropyRate);
  const float redockRate = effectiveRedockRate(options, entropyRate);
  const float autapseRate = effectiveAutapseRate(options, entropyRate);

  // Queued fusions name their open axon by id: make every id in the pass unique first (axons
  // placed directly, e.g. by a harness, may carry none).
  for (Organism& organism : population) {
    organism.ensureUniqueAxonIds();
  }

  // Colliders at the pose the tick ended in: every live cell that can take a dock, and every
  // open bone (live cell -> open end).
  struct CellRef {
    std::size_t organism = 0;
    std::size_t node = 0;
  };
  struct BoneRef {
    std::size_t organism = 0;
    std::size_t axon = 0;
  };
  std::vector<col::Collider> colliders;
  std::vector<CellRef> cells;  // by collider index (cells first)
  std::vector<BoneRef> bones;  // by collider index - cells.size()
  const float cellRadius = cellColliderRadius(cellSize) + kContactTouchTolerance;
  for (std::size_t o = 0; o < population.size(); ++o) {
    const Organism& organism = population[o];
    if (!organism.alive) {
      continue;
    }
    for (std::size_t n = 0; n < organism.nodes.size(); ++n) {
      const SkeletonNode& node = organism.nodes[n];
      if (!node.alive || node.neuron == NeuronType::None) {
        continue;
      }
      const col::Vec2 at{node.worldX, node.worldZ};
      colliders.push_back(col::Collider::circle(at, at, cellRadius, static_cast<std::uint32_t>(o),
                                                node.id, kDockCellLayer));
      cells.push_back({o, n});
    }
  }
  const std::size_t cellCount = colliders.size();
  for (std::size_t o = 0; o < population.size(); ++o) {
    const Organism& organism = population[o];
    if (!organism.alive) {
      continue;
    }
    for (std::size_t k = 0; k < organism.neuralAxons.size(); ++k) {
      const NeuralAxon& axon = organism.neuralAxons[k];
      if (!axonIsDangling(axon)) {
        continue;
      }
      const std::uint32_t liveEndId = axonLiveEndNodeId(organism, axon);
      const SkeletonNode* live = organism.findNode(liveEndId);
      if (liveEndId == 0 || live == nullptr) {
        continue;
      }
      // The segment the bone's tip region lies on (AxonBones.hpp): its stick to a free tip, or
      // the tree edge reaching the dead cell at its open end.
      float x0 = 0.0f;
      float z0 = 0.0f;
      float x1 = 0.0f;
      float z1 = 0.0f;
      if (!openBoneEndSegment(organism, axon, x0, z0, x1, z1)) {
        continue;
      }
      const col::Vec2 a{x0, z0};
      const col::Vec2 b{x1, z1};
      colliders.push_back(col::Collider::capsule(a, b, a, b, kBoneColliderRadius,
                                                 static_cast<std::uint32_t>(o), liveEndId,
                                                 axon.uncappedNodeId, kDockBoneLayer));
      bones.push_back({o, k});
    }
  }

  // Per open bone (in population, then axon order): the touching cell nearest its tip, among
  // the cells touching the tip region.
  std::vector<DockCandidate> best(bones.size());
  std::vector<bool> has(bones.size(), false);
  if (!bones.empty() && cellCount > 0) {
    col::ContactScratch scratch;
    col::CollectParams params;
    params.detection = col::Detection::Discrete;
    params.cellSize = cellSize;
    col::collectContacts(std::span<const col::Collider>(colliders), DockPairFilter{}, params,
                         scratch);
    for (const col::Contact& contact : scratch.contacts) {
      const bool boneIsA = contact.a >= cellCount;
      const std::size_t boneIndex = (boneIsA ? contact.a : contact.b) - cellCount;
      const std::size_t cellIndex = boneIsA ? contact.b : contact.a;
      const float param = boneIsA ? contact.paramA : contact.paramB;
      if (param < 1.0f - kAxonDockTipFraction) {
        continue;  // touching the base of the bone, not its tip
      }
      // The capsule's first end may be the tree neighbour of the open end, not the live cell (a
      // loop-closing bone): the self-loop rule is on the live cell (DockPairFilter, keyA).
      const BoneRef& ref = bones[boneIndex];
      Organism& owner = population[ref.organism];
      const NeuralAxon& axon = owner.neuralAxons[ref.axon];
      const CellRef& target = cells[cellIndex];
      Organism& recipient = population[target.organism];
      SkeletonNode& node = recipient.nodes[target.node];
      if (!compatibleDockTarget(axon, owner, recipient, node, axonLiveEndNodeId(owner, axon))) {
        continue;
      }
      const col::Collider& bone = colliders[cellCount + boneIndex];
      const float distSq = distSqXZ(bone.p1.x, bone.p1.z, node.worldX, node.worldZ);
      DockCandidate& slot = best[boneIndex];
      const bool better =
          !has[boneIndex] || distSq < slot.distSq ||
          (distSq == slot.distSq &&
           (target.organism < slot.recipientIndex ||
            (target.organism == slot.recipientIndex && &node < slot.node)));
      if (better) {
        slot.recipientIndex = target.organism;
        slot.recipient = &recipient;
        slot.node = &node;
        slot.distSq = distSq;
        has[boneIndex] = true;
      }
    }
  }

  std::vector<FusionRequest> fusions;
  for (std::size_t i = 0; i < bones.size(); ++i) {
    if (!has[i]) {
      continue;
    }
    ++report.candidates;
    Organism& owner = population[bones[i].organism];
    NeuralAxon& axon = owner.neuralAxons[bones[i].axon];
    if (!axonIsDangling(axon)) {
      continue;
    }
    const bool internal = best[i].recipient == &owner;
    report.internalCandidates += internal ? 1 : 0;
    Rng rng = random.stream(engine::core::random::derive(
        static_cast<std::uint64_t>(owner.id) ^ axonDockSalt(axon), kChaosSaltHgtDock));
    if (!chaosBernoulli(internal ? redockRate : dockRate, rng)) {
      continue;
    }
    if (!internal) {
      // Another body's cell: a fusion, applied after the pass (it changes both bodies).
      ++report.fusionEvents;
      const col::Collider& bone = colliders[cellCount + i];
      FusionRequest request;
      request.ownerId = owner.id;
      request.axonId = axon.id;
      request.targetOrganismId = best[i].recipient->id;
      request.targetNodeId = best[i].node->id;
      request.tipX = bone.p1.x;
      request.tipZ = bone.p1.z;
      request.rng = rng;
      fusions.push_back(request);
      continue;
    }
    // A re-dock (D76). Its autapse draw is the stream's second, made only now, so no other draw
    // of the world moves.
    ++report.redockEvents;
    const bool autapse = chaosBernoulli(autapseRate, rng);
    const std::uint32_t liveEndId = axonLiveEndNodeId(owner, axon);
    SkeletonNode* target = autapse ? owner.findNode(liveEndId) : best[i].node;
    const col::Collider& bone = colliders[cellCount + i];
    const RedockOutcome outcome =
        target == nullptr ? RedockOutcome::NoRoom
                          : redockOpenEnd(owner, axon, *target, bone.p1.x, bone.p1.z, cellSize,
                                        rng);
    if (outcome == RedockOutcome::Docked) {
      ++report.internalDocks;
      report.autapses += autapse ? 1 : 0;
    } else if (outcome == RedockOutcome::NoRoom) {
      ++report.redockNoRoom;
    }
  }
  if (fusions.empty()) {
    return report;
  }

  // The fusions, in (organism id, axon id) order (ids as the pass began), so a chain in one tick
  // resolves the same way every run. A body an earlier fusion took in is found where it went.
  std::stable_sort(fusions.begin(), fusions.end(),
                   [](const FusionRequest& x, const FusionRequest& y) {
                     return x.ownerId != y.ownerId ? x.ownerId < y.ownerId : x.axonId < y.axonId;
                   });
  std::int64_t energyBefore = 0;
  for (const Organism& organism : population) {
    energyBefore += stem::organismEnergy(organism);
  }
  std::unordered_map<std::uint32_t, Forward> forward;
  for (const FusionRequest& request : fusions) {
    const Forward owner = forwarded(forward, request.ownerId);
    const Forward target = forwarded(forward, request.targetOrganismId);
    const std::size_t ia = indexOfLive(population, owner.id);
    const std::size_t ib = indexOfLive(population, target.id);
    if (owner.id == target.id || ia >= population.size() || ib >= population.size()) {
      ++report.fusionStale;  // already one body, or gone
      continue;
    }
    Forward moved;
    const FusionOutcome outcome =
        fuse(population, ia, ib, request.axonId + owner.axonShift,
             request.targetNodeId + target.cellShift, request.tipX, request.tipZ, request.rng,
             field, world, cellSize, heightScale, simTick, nextOrganismId, report.endedBooks,
             moved);
    switch (outcome) {
      case FusionOutcome::Fused: {
        ++report.fusions;
        // Every body of the pass start that is now in A or B is now in C.
        for (auto& [id, where] : forward) {
          if (where.id == owner.id) {
            where.id = moved.id;
          } else if (where.id == target.id) {
            where.id = moved.id;
            where.cellShift += moved.cellShift;
            where.axonShift += moved.axonShift;
          }
        }
        forward[owner.id] = Forward{moved.id, 0, 0};
        forward[target.id] = moved;
        break;
      }
      case FusionOutcome::NoSocket:
        ++report.fusionNoSocket;
        break;
      case FusionOutcome::NoRoom:
        ++report.fusionNoRoom;
        break;
      case FusionOutcome::Ceiling:
        ++report.fusionCeiling;
        break;
      case FusionOutcome::Stale:
        ++report.fusionStale;
        break;
    }
  }
  if (report.fusions > 0) {
    std::int64_t energyAfter = report.endedBooks.energy();
    for (const Organism& organism : population) {
      energyAfter += stem::organismEnergy(organism);
    }
    report.energyDrift = energyAfter - energyBefore;
    // C took a new id in its first parent's slot: the population back in id order (the passes
    // after this one resolve it in vector order).
    std::stable_sort(population.begin(), population.end(),
                     [](const Organism& x, const Organism& y) { return x.id < y.id; });
  }
  return report;
}

int countDanglingAxons(const Organism& organism) {
  // Open ends anchored on a live cell (the ones that can dock). An open axon with no live end
  // (both its cells dead) is a bone of dead tissue, not a dangling axon (2026-11-26).
  int count = 0;
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axonIsDangling(axon) && axonLiveEndNodeId(organism, axon) != 0) {
      ++count;
    }
  }
  return count;
}

}  // namespace evolab
