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
// a cross-organism graft a recipient id equal to the donor's live-end id means nothing.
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

// The insertion is building (D55): the touching cell pays kHgtInsertionCostBytes from its store
// and the docked axon holds it as structural mass (the caller books it on the axon).
bool tryPayInsertionCost(Organism& organism, SkeletonNode& node) {
  return stem::tryBuildFromCell(organism, node, kHgtInsertionCostBytes);
}

// A docked or grafted axon is an ordinary energy axon, whatever it was before (a former cord, an
// open cord left by a failed cut, is no bud's cord any more). Its telemetry is cleared; it carries
// whatever its sender's register drives on its socket (push v2).
void becomeOrdinaryEnergyAxon(NeuralAxon& axon) {
  axon.cord = false;
  axon.lastDrive = 0.0f;
  axon.lastCarriedBytes = 0;
}

bool completeInternalDock(Organism& organism, NeuralAxon& axon, std::uint32_t dockNodeId) {
  if (axon.uncappedNodeId == axon.srcNodeId) {
    axon.srcNodeId = dockNodeId;
  } else if (axon.uncappedNodeId == axon.dstNodeId) {
    axon.dstNodeId = dockNodeId;
  } else {
    return false;
  }
  axon.uncappedNodeId = 0;
  axon.uncappedNeuronTypeRaw = 0;
  axon.transitArrearsTicks = 0;
  axon.structuralMass += kHgtInsertionCostBytes;  // the insertion it was paid (D55)
  becomeOrdinaryEnergyAxon(axon);
  // The docked end sits in a socket of its new cell (push v2): its neighbour's socket if the
  // cell already has one for it (a twin), else the nearest free one to the bone's direction.
  reseatAxonEndSocket(organism, axon, dockNodeId);
  return true;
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
  edge.lastSentByte = 0;
  resetAxonShortTermState(edge);
  becomeOrdinaryEnergyAxon(edge);
  return edge;
}

// A literal graft (horizontal transfer of a cell): the donor cell that holds the stub's live end
// moves, whole, onto the recipient. It keeps its store, genes and debt; the stub becomes the axon
// joining it to the recipient cell it touched. The recipient's touching cell pays the insertion,
// and the move itself is a conversion, so the grafted store pays the world entropy rate as heat.
struct GraftRequest {
  std::size_t donorIndex = 0;
  std::size_t recipientIndex = 0;
  std::uint32_t stubAxonId = 0;  // the stub itself (a twin shares its end cells, not its id)
  std::uint32_t dockNodeId = 0;
};

bool applyGraft(std::vector<Organism>& population, EnergonField& field,
                const GraftRequest& request, const engine::core::random::WorldRandom& random) {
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
  if (!tryPayInsertionCost(recipient, *dockNode)) {
    return false;
  }

  const bool liveEndIsSrc = stub->srcNodeId == liveEndId;
  const NeuralAxon stubCopy = *stub;
  // An id no cell and no axon end of the recipient uses (a deleted cell's id stays on its
  // dangling axons).
  const std::uint32_t newId = recipient.freshNodeId();

  // The cell, as it is. Its store moves with it (booked as graft out / graft in).
  SkeletonNode grafted = *donorCell;
  grafted.id = newId;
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
  // Its register is indexed by its own sockets, so it comes as it is (push v2); the joining axon
  // keeps the stub's socket at this cell.
  grafted.registerUpkeepPaidTotal = 0;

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

  // Attach: the stub becomes the joining axon, and its bone the grafted cell's bone (bones are
  // axons, 2026-11-26): its own rest length; a random direction from the touching cell (the draw
  // as before); passive, as a graft's bone was.
  Rng rng = random.stream(engine::core::random::derive(
      (static_cast<std::uint64_t>(recipient.id) << 32) ^ newId, kChaosSaltHgtDock));
  const float boneDirection = rng.signedUnit() * 3.14159265f;  // dock -> grafted, link frame
  recipient.nodes.push_back(grafted);
  // The stub joins the recipient under a fresh id of the recipient's body.
  NeuralAxon joined = liveEndIsSrc ? cloneAxonMotif(stubCopy, newId, request.dockNodeId)
                                   : cloneAxonMotif(stubCopy, request.dockNodeId, newId);
  const float offset = engine::core::kinematics::normalizeAngle(boneDirection - recipient.linkFrameYaw);
  joined.boneAngle = liveEndIsSrc ? engine::core::kinematics::normalizeAngle(
                                        offset + engine::core::kinematics::kPi)
                                  : offset;
  if (joined.boneRestLength < 0.0f) {
    joined.boneRestLength = nominalBoneLength(kWorldCellSize);
  }
  joined.boneMuscle = false;
  // The recipient's end is new: seated by addNeuralAxon (push v2). The grafted cell's end keeps
  // the stub's socket.
  (liveEndIsSrc ? joined.dstSocket : joined.srcSocket) = kNoSocket;
  joined.structuralMass += kHgtInsertionCostBytes;  // the stub's own mass came with it (D55)
  recipient.addNeuralAxon(joined);
  recipient.kinematicsSkeletonScratchValid_ = false;

  // Entropy of the move: the world rate of the grafted store is lost as heat.
  SkeletonNode& placed = recipient.nodes.back();
  const auto loss = static_cast<std::uint32_t>(
      rng.roundStochastic(static_cast<float>(placed.store.size()) * kConversionLossRate));
  if (loss > 0) {
    stem::trySpendFromCell(recipient, placed, std::min<std::uint32_t>(
                                                  loss, static_cast<std::uint32_t>(placed.store.size())));
  }

  // The donor lost a cell, so the organism-death rule applies to it as on any other death path:
  // left with no live functional cell, it is dead and what its nodes still hold goes to the field.
  stem::settleOrganismDeath(donor, field, rng);
  return true;
}

float effectiveDockRate(const HgtDockPassOptions& options) {
  if (options.dockRateOverride >= 0.0f && options.dockRateOverride <= 1.0f) {
    return options.dockRateOverride;
  }
  return kAxonDockRate;
}

struct DockCandidate {
  std::size_t recipientIndex = 0;
  Organism* recipient = nullptr;
  SkeletonNode* node = nullptr;
  float distSq = 0.0f;
};

// Internal docks (an organism reconnecting its own open end) apply now. Foreign contact is
// queued as a graft and applied after the pass, because a graft changes the donor's and the
// recipient's cell and axon lists.
bool tryUncappedDock(Organism& owner, NeuralAxon& axon, Organism& recipient,
                     SkeletonNode& dockTarget, std::vector<GraftRequest>& grafts,
                     std::size_t ownerIndex, std::size_t recipientIndex) {
  const std::uint32_t liveEndId = axonLiveEndNodeId(owner, axon);
  if (liveEndId == 0 ||
      !compatibleDockTarget(axon, owner, recipient, dockTarget, liveEndId)) {
    return false;
  }

  if (&owner == &recipient) {
    // An internal dock may give an existing pair of cells a twin (D46, 2026-11-26: duplicate
    // axons are a feature). Only the self-loop is refused (compatibleDockTarget).
    if (!tryPayInsertionCost(owner, dockTarget)) {
      return false;
    }
    return completeInternalDock(owner, axon, dockTarget.id);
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

namespace col = engine::core::collision;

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
                                  float cellSize, const engine::core::random::WorldRandom& random,
                                  const HgtDockPassOptions& options) {
  HgtDockPassReport report;
  const float dockRate = effectiveDockRate(options);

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
    Rng rng = random.stream(engine::core::random::derive(
        static_cast<std::uint64_t>(owner.id) ^ axonDockSalt(axon), kChaosSaltHgtDock));
    if (!chaosBernoulli(dockRate, rng)) {
      continue;
    }
    const bool internal = best[i].recipient == &owner;
    if (tryUncappedDock(owner, axon, *best[i].recipient, *best[i].node, grafts,
                        bones[i].organism, best[i].recipientIndex) &&
        internal) {
      ++report.internalDocks;
    }
  }
  for (const GraftRequest& graft : grafts) {
    report.grafts += applyGraft(population, field, graft, random) ? 1 : 0;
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
