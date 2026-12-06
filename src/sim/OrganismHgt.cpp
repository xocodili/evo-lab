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

#include "engine/core/collision/Collision.hpp"
#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>
#include <random>

namespace evolab {

namespace {

float distSqXZ(float ax, float az, float bx, float bz) {
  const float dx = ax - bx;
  const float dz = az - bz;
  return dx * dx + dz * dz;
}

// `owner` holds the open axon. Node ids are unique only within one organism, so the self-loop
// check (an open end re-docking onto its own live-end cell) applies only to an internal dock; for
// a cross-organism graft a recipient id equal to the donor's live-end id means nothing. The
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
// other draw moves. D145 as amended by Paul 2026-12-06 ("a bare computer with one axon hanging
// off brushes against a live organism, and the computer pays the cost to dock"): the ARRIVING
// cell pays, the cell that brings the axon, at the axon's live end (for a re-dock: the live end
// of the open axon; for a graft: the grafted cell, the donor's cell that held the stub), never
// the cell it lands on (until 2026-12-06 the receiving cell paid). `node` is that payer. It pays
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

// A docked or grafted axon is an ordinary energy axon, whatever it was before (a former cord, an
// open cord left by a failed cut, is no bud's cord any more). Its telemetry is cleared; it carries
// whatever its sender's register drives on its socket (push v2).
void becomeOrdinaryEnergyAxon(NeuralAxon& axon) {
  axon.cord = false;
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

NeuralAxon cloneAxonMotif(const NeuralAxon& stub, std::uint32_t newSrc, std::uint32_t newDst) {
  NeuralAxon edge = stub;
  edge.srcNodeId = newSrc;
  edge.dstNodeId = newDst;
  edge.uncappedNodeId = 0;
  edge.uncappedNeuronTypeRaw = 0;
  edge.transitArrearsTicks = 0;
  edge.pendingSend = {};
  edge.lastReceived = {};
  edge.lastSentWord = 0;
  becomeOrdinaryEnergyAxon(edge);
  return edge;
}

// A literal graft (horizontal transfer of a cell): the donor cell that holds the stub's live end
// moves, whole, onto the recipient. It keeps its store, genes and debt; the stub becomes the axon
// joining it to the recipient cell it touched. The grafted cell, which brings the stub, pays the
// insertion (D145 amended, Paul 2026-12-06; the recipient's touching cell paid until then), and
// the move itself is a conversion, so the grafted store pays the world entropy rate as entropy.
struct GraftRequest {
  std::size_t donorIndex = 0;
  std::size_t recipientIndex = 0;
  std::uint32_t stubAxonId = 0;  // the stub itself (a twin shares its end cells, not its id)
  std::uint32_t dockNodeId = 0;
};

bool applyGraft(std::vector<Organism>& population, EnergonField& field,
                const GraftRequest& request, const engine::core::random::WorldRandom& random,
                float cellSize, float entropyRate) {
  Organism& donor = population[request.donorIndex];
  Organism& recipient = population[request.recipientIndex];
  if (!donor.alive || !recipient.alive || &donor == &recipient) {
    return false;
  }
  NeuralAxon* stub = donor.findNeuralAxonById(request.stubAxonId);
  if (stub == nullptr || !axonIsDangling(*stub)) {
    return false;  // already used, or rewired earlier in this pass
  }
  const std::uint32_t liveEndId = axonLiveEndNodeId(donor, *stub);
  SkeletonNode* donorCell = donor.findNode(liveEndId);
  SkeletonNode* dockNode = recipient.findNode(request.dockNodeId);
  if (donorCell == nullptr || !donorCell->alive || donorCell->neuron == NeuronType::None ||
      dockNode == nullptr || !dockNode->alive || dockNode->neuron == NeuronType::None) {
    return false;
  }
  if (recipient.nodes.size() >= kOrganismCellCeiling ||
      recipient.neuralAxons.size() >= kOrganismAxonCeiling) {
    return false;
  }

  // Where the grafted cell sits (2026-11-27): at the stub's tip end, on the side away from the
  // toucher. The stub's tip docks on the touching cell; the stub, at its own rest length, runs
  // from there toward where the donor cell actually is. Its bone's direction is that measured
  // direction (before: a random direction, which FK then snapped the cell to). With no room for
  // the cell there in the recipient's body (GrowthPlacement.hpp), the graft does not happen this
  // tick and nothing is paid.
  const float restLength =
      stub->boneRestLength >= 0.0f ? stub->boneRestLength : nominalBoneLength(kWorldCellSize);
  const float awayX = donorCell->worldX - dockNode->worldX;
  const float awayZ = donorCell->worldZ - dockNode->worldZ;
  const float away = std::hypot(awayX, awayZ);
  if (away <= 1.0e-5f) {
    return false;  // no side to be on
  }
  const float seatX = dockNode->worldX + awayX / away * restLength;
  const float seatZ = dockNode->worldZ + awayZ / away * restLength;
  if (!growthSpotClear(recipient, dockNode->id, seatX, seatZ, cellSize)) {
    return false;
  }
  // The bone's direction dock -> grafted as a turn from the recipient's link frame, at the dock
  // cell as it lies (the inverse of frameTurnToWorldDirection).
  const float worldDirection = std::atan2(awayX, awayZ);
  const float offset = engine::core::kinematics::normalizeAngle(
      worldDirection - frameTurnToWorldDirection(recipient, dockNode->id, 0.0f));

  // An id no cell and no axon end of the recipient uses (a deleted cell's id stays on its
  // dangling axons).
  const std::uint32_t newId = recipient.freshNodeId();
  // The graft's own stream (its first draw is still the old random direction, below); the
  // insertion's price is drawn on a fork of it, so its draws are unchanged.
  Rng rng = random.stream(engine::core::random::derive(
      (static_cast<std::uint64_t>(recipient.id) << 32) ^ newId, kChaosSaltHgtDock));

  const bool liveEndIsSrc = stub->srcNodeId == liveEndId;
  const NeuralAxon stubCopy = *stub;

  // The cell, as it is. Its store moves with it (booked as graft out / graft in).
  SkeletonNode grafted = *donorCell;
  grafted.id = newId;
  grafted.worldX = seatX;
  grafted.worldZ = seatZ;
  grafted.ledgerIngested = 0;
  grafted.ledgerAxonIn = 0;
  grafted.ledgerAxonOut = 0;
  grafted.ledgerSpent = 0;
  grafted.ledgerReleased = 0;
  grafted.ledgerBirthIn = 0;
  grafted.ledgerBirthOut = 0;
  grafted.ledgerDiscarded = 0;
  grafted.ledgerGraftOut = 0;
  grafted.ledgerBuiltOut = 0;
  grafted.ledgerGraftIn = grafted.store.size();
  // Its structural mass goes with it, whole (D55).
  grafted.ledgerStructureIn = grafted.structuralMass;
  grafted.ledgerStructureOut = 0;
  grafted.ateThisTick = false;
  grafted.registerUpkeepPaidTotal = 0;
  grafted.changeCostPaidTotal = 0;
  // It counts from its graft bond (D98): the stub's socket at this cell becomes its socket 0,
  // facing the dock cell, and it counts in the recipient's hand. Every per-socket gene it holds
  // (types, register, cone) is re-indexed so each socket keeps its place on the cell's rim
  // relative to the bond (mirrored in its order when the hands differ).
  {
    const std::uint8_t graftSocket = axonEndSocket(*stub, liveEndId);
    const SocketFrame donorFrame = cellSocketFrame(*donorCell);
    // Its rim as it lay on the donor, turned so the graft socket points along the new frame.
    const std::size_t count = socketCount(grafted);
    const SocketFrame from{engine::core::kinematics::normalizeAngle(
                               -countSign(donorFrame.hand) *
                               socketLocalTurn(graftSocket < count ? graftSocket : std::uint8_t{0},
                                               count)),
                           donorFrame.hand, count};
    const SocketFrame to{0.0f, recipient.handedness, count};
    changeCellGenes(grafted, from, to);
    setCellSocketFrame(grafted, SocketFrame{engine::core::kinematics::normalizeAngle(offset + engine::core::kinematics::kPi),
                                            recipient.handedness});
  }

  // The donor loses the cell: its slot stays as a dead placeholder for the rest of this tick, so
  // the donor's other axons on it follow the ordinary death rules; the deletion pass then removes
  // it like any dead cell (D55): dangling if their far end lives, else deleted. It holds no
  // structural mass: the cell left whole.
  donorCell->ledgerGraftOut += donorCell->store.size();
  donorCell->store.clear();
  donorCell->debtBytes = 0;
  donorCell->ledgerStructureOut += donorCell->structuralMass;
  donorCell->structuralMass = 0;
  // Only the stub leaves the donor (it becomes the joining axon); a twin on the same end cells
  // is another wire and follows the ordinary death rules below like any other axon on the cell.
  donor.neuralAxons.erase(
      std::remove_if(donor.neuralAxons.begin(), donor.neuralAxons.end(),
                     [&](const NeuralAxon& axon) { return axon.id == stubCopy.id; }),
      donor.neuralAxons.end());
  transitionAxonsOnNeuronDeath(donor, *donorCell);
  donorCell->alive = false;
  donorCell->neuron = NeuronType::None;
  donorCell->uid = 0;  // the cell (and its world id, D129) went with the graft: only the slot stays

  // Attach: the stub becomes the joining axon, and its bone the grafted cell's bone (bones are
  // axons, 2026-11-26): its own rest length; the direction it is seated in (above); passive, as a
  // graft's bone was. The stream's first draw was the old random direction: it is still drawn,
  // unused, so the move's entropy draw below is unchanged.
  (void)rng.signedUnit();
  recipient.nodes.push_back(grafted);
  // D145 amended (Paul 2026-12-06): the arriving cell pays to dock. The grafted cell (it held the
  // stub's live end) pays the insertion from the store it arrived with, in the recipient's body
  // where the bone now is (so the recipient's ledger books both the build and the bone); what it
  // cannot pay is its debt. Drawn on the same fork as before (keyed by the stub), so no other draw
  // moves. Then the move's entropy is taken on what it still holds.
  const std::uint32_t insertionMass =
      payInsertionCost(recipient, recipient.nodes.back(), restLength, rng, stubCopy.id);  // D145
  // The stub joins the recipient under a fresh id of the recipient's body.
  NeuralAxon joined = liveEndIsSrc ? cloneAxonMotif(stubCopy, newId, request.dockNodeId)
                                   : cloneAxonMotif(stubCopy, request.dockNodeId, newId);
  // Its bone in its source's frame (D98): from the grafted cell straight along its socket 0; from
  // the dock cell, the measured direction in the dock's frame.
  joined.boneAngle = liveEndIsSrc ? 0.0f
                                  : linkToLocalTurn(cellSocketFrame(*recipient.findNode(
                                                        request.dockNodeId)),
                                                    offset);
  joined.boneRestLength = restLength;
  joined.boneMuscle = false;
  // The recipient's end is new: seated by addNeuralAxon (push v2). The grafted cell's end is its
  // socket 0, the graft bond (D98).
  (liveEndIsSrc ? joined.dstSocket : joined.srcSocket) = kNoSocket;
  (liveEndIsSrc ? joined.srcSocket : joined.dstSocket) = 0;
  joined.structuralMass += insertionMass;  // the stub's own mass came with it (D55)
  recipient.addNeuralAxon(joined);
  recipient.kinematicsSkeletonScratchValid_ = false;

  // Entropy of the move: the world rate of the grafted store is lost as entropy.
  SkeletonNode& placed = recipient.nodes.back();
  const auto loss = static_cast<std::uint32_t>(
      rng.roundStochastic(static_cast<float>(placed.store.size()) *
                          conversionLossRate(entropyRate)));
  if (loss > 0) {
    stem::trySpendFromCell(recipient, placed, std::min<std::uint32_t>(
                                                  loss, static_cast<std::uint32_t>(placed.store.size())));
  }

  // The donor lost a cell, so the organism-death rule applies to it as on any other death path:
  // left with no live functional cell, it is dead and what its nodes still hold goes to the field.
  stem::settleOrganismDeath(donor, field, entropyRate, rng);
  return true;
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

// Foreign contact is queued as a graft and applied after the pass, because a graft changes the
// donor's and the recipient's cell and axon lists. (Contact with the axon's own body is a
// re-dock, redockOpenEnd.)
bool queueGraft(Organism& owner, NeuralAxon& axon, Organism& recipient,
                SkeletonNode& dockTarget, std::vector<GraftRequest>& grafts,
                std::size_t ownerIndex, std::size_t recipientIndex) {
  const std::uint32_t liveEndId = axonLiveEndNodeId(owner, axon);
  if (liveEndId == 0 || &owner == &recipient ||
      !compatibleDockTarget(axon, owner, recipient, dockTarget, liveEndId)) {
    return false;
  }

  GraftRequest request;
  request.donorIndex = ownerIndex;
  request.recipientIndex = recipientIndex;
  request.stubAxonId = axon.id;
  request.dockNodeId = dockTarget.id;
  grafts.push_back(request);
  return true;
}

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
                                  float cellSize, float entropyRate,
                                  const engine::core::random::WorldRandom& random,
                                  const HgtDockPassOptions& options) {
  HgtDockPassReport report;
  const float dockRate = effectiveDockRate(options, entropyRate);
  const float redockRate = effectiveRedockRate(options, entropyRate);
  const float autapseRate = effectiveAutapseRate(options, entropyRate);

  // Queued grafts name their stub by axon id: make every id in the pass unique first (axons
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

  std::vector<GraftRequest> grafts;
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
      queueGraft(owner, axon, *best[i].recipient, *best[i].node, grafts, bones[i].organism,
                 best[i].recipientIndex);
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
  for (const GraftRequest& graft : grafts) {
    report.grafts += applyGraft(population, field, graft, random, cellSize, entropyRate) ? 1 : 0;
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

int countForeignInsertions(const Organism& recipient, std::size_t baselineAxonCount) {
  if (recipient.neuralAxons.size() <= baselineAxonCount) {
    return 0;
  }
  return static_cast<int>(recipient.neuralAxons.size() - baselineAxonCount);
}

}  // namespace evolab
