#include "sim/AxonGrowth.hpp"

#include "sim/AxonBones.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"

#include "engine/core/collision/NarrowPhase.hpp"
#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace evolab {

namespace {

namespace col = engine::core::collision;
using engine::core::kinematics::kPi;
using engine::core::kinematics::normalizeAngle;

}  // namespace

float spannedRestLength(const Organism& body, std::uint32_t srcId, std::uint32_t dstId,
                        float fallback) {
  const SkeletonNode* src = body.findNode(srcId);
  const SkeletonNode* dst = body.findNode(dstId);
  if (src == nullptr || dst == nullptr || src == dst) {
    return fallback;
  }
  const float distance = std::hypot(dst->worldX - src->worldX, dst->worldZ - src->worldZ);
  return distance > 0.0f ? distance : fallback;
}

AxonGrowthResult castAxonRay(const Organism& body, std::uint32_t srcId, float linkTurn,
                             float reach, std::uint32_t targetId, float cellSize, float start) {
  AxonGrowthResult result;
  reach = std::max(0.0f, reach);
  start = std::clamp(start, 0.0f, reach);
  result.grownLength = reach;
  const SkeletonNode* src = body.findNode(srcId);
  if (src == nullptr) {
    return result;
  }
  const float direction = frameTurnToWorldDirection(body, srcId, linkTurn);
  const col::Vec2 from{src->worldX + std::sin(direction) * start,
                       src->worldZ + std::cos(direction) * start};
  const col::Vec2 tip{src->worldX + std::sin(direction) * reach,
                      src->worldZ + std::cos(direction) * reach};
  // The growing axon: its bone's capsule from the source (from its tip as grown so far, D206),
  // its tip swept out to the reach.
  const col::Collider growing =
      col::Collider::capsule(from, from, from, tip, kBoneColliderRadius, 0, srcId, 0,
                             static_cast<std::uint8_t>(ColliderClass::Bone));
  const float cellRadius = cellColliderRadius(cellSize);
  float firstToi = 2.0f;
  const SkeletonNode* hit = nullptr;
  for (const SkeletonNode& node : body.nodes) {
    if (node.id == srcId || !node.alive) {
      continue;
    }
    const col::Vec2 p{node.worldX, node.worldZ};
    const col::Collider cell = col::Collider::circle(p, p, cellRadius, 0, node.id,
                                                     static_cast<std::uint8_t>(ColliderClass::Cell));
    col::Contact contact;
    if (col::intersectSwept(growing, cell, contact) && contact.toi < firstToi) {
      firstToi = contact.toi;  // ties: the first in the body's node order
      hit = &node;
    }
  }
  if (hit == nullptr) {
    result.outcome = AxonGrowthOutcome::Nothing;
    return result;
  }
  result.hitNodeId = hit->id;
  result.hitLength = start + (reach - start) * std::clamp(firstToi, 0.0f, 1.0f);
  if (targetId != 0 && hit->id == targetId) {
    result.outcome = AxonGrowthOutcome::Target;
    result.grownLength = 0.0f;  // a bond as planned: its length is its gene
    return result;
  }
  // Another cell: a bond there if a junction faces the axon. The socket of that cell nearest the
  // ray's incoming direction (the turn back along the ray, read in its own count) must be a
  // junction with room (empty, and the new bone clear: the re-dock rule, D76).
  const float incoming = worldDirectionToFrameTurn(body, hit->id, normalizeAngle(direction + kPi));
  const std::uint8_t socket = nearestFreeSocket(linkToLocalTurn(cellSocketFrame(*hit), incoming),
                                                socketCount(*hit), nullptr);
  if (socket < hit->socketTypes.size() && hit->socketTypes[socket] == SocketType::Junction &&
      socketEmpty(body, hit->id, socket) && newBoneClear(body, *src, *hit, cellSize)) {
    result.outcome = AxonGrowthOutcome::OtherCell;
    result.hitSocket = socket;
    result.grownLength = 0.0f;  // seated where the cells are
    return result;
  }
  result.outcome = AxonGrowthOutcome::Surface;
  result.grownLength = result.hitLength;
  return result;
}

// --- D206: growth over ticks ------------------------------------------------------------------

float axonReach(const NeuralAxon& axon) {
  return axon.boneReach >= 0.0f ? axon.boneReach : axon.boneRestLength;
}

bool axonGrowing(const NeuralAxon& axon) {
  return axon.growing && !axon.placentaJoin && axon.boneRestLength >= 0.0f && axon.boneReach >= 0.0f;
}

double axonGrowthShare(const NeuralAxon& axon) {
  return static_cast<double>(axon.growthShare) / static_cast<double>(kSignalLevelMax);
}

double axonStructureOwed(const NeuralAxon& axon) {
  return std::max(0.0, static_cast<double>(stem::axonBuildCost(axon, axon.boneRestLength)) -
                           static_cast<double>(axon.structuralMass));
}

std::uint8_t wireBondSocket(const Organism& body, const SkeletonNode& src, const SkeletonNode& hit,
                            float direction, float cellSize) {
  // The facing socket, as castAxonRay finds it; room as WIRE judges it (prepareWire, SharePair).
  const float incoming = worldDirectionToFrameTurn(body, hit.id, normalizeAngle(direction + kPi));
  const std::uint8_t socket =
      nearestFreeSocket(linkToLocalTurn(cellSocketFrame(hit), incoming), socketCount(hit), nullptr);
  if (socket >= hit.socketTypes.size() || hit.socketTypes[socket] != SocketType::Junction) {
    return kNoSocket;
  }
  for (const NeuralAxon& a : body.neuralAxons) {
    const bool inSocket = (a.srcNodeId == hit.id && a.srcSocket == socket) ||
                          (a.dstNodeId == hit.id && a.dstSocket == socket);
    const bool samePair = (a.srcNodeId == hit.id && a.dstNodeId == src.id) ||
                          (a.dstNodeId == hit.id && a.srcNodeId == src.id);
    if (inSocket && !samePair) {
      return kNoSocket;
    }
  }
  return newBoneClear(body, src, hit, cellSize) ? socket : kNoSocket;
}

AxonGrowthPlan planAxonGrowth(const Organism& body, const NeuralAxon& axon, float cellSize) {
  AxonGrowthPlan plan;
  plan.growing = axonGrowing(axon);
  if (!plan.growing) {
    return plan;
  }
  const float rest = axon.boneRestLength;
  const float reach = axon.boneReach;
  // A bonded axon lengthens to its reach; one already at or past it (a cone that connected at a
  // span beyond its reach, D205, or a GROW's bone born touching with a gene below that) keeps its
  // rest length and only pays what it is (D207).
  plan.limit = std::max(rest, reach);
  if (axon.uncappedNodeId != 0) {
    // A loose tip: only an open axon whose source is a live cell of the body grows (its open end
    // is no cell: a free stick).
    const SkeletonNode* src = body.findNode(axon.srcNodeId);
    if (src == nullptr || !src->alive || axon.uncappedNodeId != axon.dstNodeId ||
        body.findNode(axon.dstNodeId) != nullptr) {
      plan.growing = false;
      return plan;
    }
    const float linkTurn = axonBoneLinkTurn(body, axon, axon.srcNodeId);
    const AxonGrowthResult ray =
        castAxonRay(body, axon.srcNodeId, linkTurn, reach, 0u, cellSize, rest);
    if (ray.outcome != AxonGrowthOutcome::Nothing) {
      plan.touches = true;
      plan.hitNodeId = ray.hitNodeId;
      plan.limit = std::max(rest, ray.hitLength);
    }
  }
  plan.grows = plan.limit > rest;
  // D207: what it owes for the length it already is (the build price of its rest length less the
  // structure it holds), then the price of lengthening to this tick's limit: together the build
  // price of the limit less what it holds.
  plan.owed = axonStructureOwed(axon);
  plan.due = std::max(0.0, static_cast<double>(stem::axonBuildCost(axon, plan.limit)) -
                               static_cast<double>(axon.structuralMass));
  // Complete: at (or past) its reach, paid for the length it is, and (a loose axon) its tip
  // touching nothing. It takes no share from now on.
  plan.complete = rest >= reach && plan.due <= 0.0 && !plan.touches;
  return plan;
}

bool applyAxonGrowth(Organism& body, NeuralAxon& axon, const AxonGrowthPlan& plan,
                     std::uint32_t paid, bool completes, float cellSize) {
  (void)paid;  // already booked as its structure (stem::push)
  if (!plan.growing) {
    return false;
  }
  if (plan.complete) {
    axon.growing = false;
    return false;
  }
  // D207: its rest length is the length its structure pays for (the build price's inverse,
  // stem::axonLengthAtPrice), once what it already is has been paid; up to this tick's limit
  // (all of it when the push covered the whole due: exact in the mean); never shrinking.
  const float rest = axon.boneRestLength;
  const float paidFor =
      completes ? plan.limit
                : std::min(plan.limit, stem::axonLengthAtPrice(
                                           axon, static_cast<double>(axon.structuralMass)));
  axon.boneRestLength = std::max(rest, paidFor);
  if (completes && axon.boneRestLength >= axon.boneReach && !plan.touches) {
    axon.growing = false;  // complete: at its reach and paid for what it is
    return false;
  }
  if (axon.uncappedNodeId == 0 || !plan.touches || axon.boneRestLength < plan.limit) {
    return false;
  }
  // Its tip touches a cell: a bond where WIRE's rule allows one (judged now: another axon may
  // have taken the junction this tick), its rest length the span (D205; what the jump adds is
  // owed, D207); else it waits at the surface.
  const SkeletonNode* src = body.findNode(axon.srcNodeId);
  const SkeletonNode* hit = body.findNode(plan.hitNodeId);
  if (src == nullptr || hit == nullptr || !hit->alive || hit == src) {
    return false;
  }
  const float direction =
      frameTurnToWorldDirection(body, src->id, axonBoneLinkTurn(body, axon, src->id));
  const std::uint8_t socket = wireBondSocket(body, *src, *hit, direction, cellSize);
  if (socket == kNoSocket) {
    return false;
  }
  axon.dstNodeId = hit->id;
  axon.dstSocket = socket;
  axon.uncappedNodeId = 0;
  axon.uncappedNeuronTypeRaw = 0;
  axon.boneRestLength = spannedRestLength(body, src->id, hit->id, axon.boneRestLength);
  body.kinematicsSkeletonScratchValid_ = false;
  return true;
}

AxonGrowthResult growAxon(const Organism& body, NeuralAxon& axon, float cellSize) {
  const std::uint32_t srcId = axon.srcNodeId;
  const std::uint32_t targetId = axon.dstNodeId;
  const float reach = stem::axonBoneLength(axon);
  const float linkTurn = axonBoneLinkTurn(body, axon, srcId);
  const AxonGrowthResult result = castAxonRay(body, srcId, linkTurn, reach, targetId, cellSize);
  switch (result.outcome) {
    case AxonGrowthOutcome::Target:
      // A bond as planned (its direction and muscle genes as they are); its rest length the
      // distance it spans (D205).
      axon.boneReach = reach;
      axon.boneRestLength = spannedRestLength(body, srcId, result.hitNodeId, axon.boneRestLength);
      break;
    case AxonGrowthOutcome::OtherCell: {
      axon.dstNodeId = result.hitNodeId;
      axon.dstSocket = result.hitSocket;
      axon.uncappedNodeId = 0;
      // Its bone's direction where its cells are (a twin: its pair's), passive, as a re-dock
      // seats it; its rest length the distance it spans (D205), not its pair's mean.
      axon.boneRestLength = -1.0f;
      seatAxonBone(body, axon);
      axon.boneReach = reach;
      axon.boneRestLength = spannedRestLength(body, srcId, result.hitNodeId, axon.boneRestLength);
      break;
    }
    case AxonGrowthOutcome::Surface:
    case AxonGrowthOutcome::Nothing: {
      // A loose axon: open at an id no cell of the body has; its stick the length grown.
      const std::uint32_t openId = body.freshNodeId();
      axon.dstNodeId = openId;
      axon.uncappedNodeId = openId;
      axon.uncappedNeuronTypeRaw = 0;
      axon.dstSocket = kNoSocket;
      axon.boneRestLength = result.grownLength;
      axon.boneMuscle = false;
      const SkeletonNode* src = body.findNode(srcId);
      if (src != nullptr) {
        const float direction = frameTurnToWorldDirection(body, srcId, linkTurn);
        axon.uncappedWorldX = src->worldX + std::sin(direction) * result.grownLength;
        axon.uncappedWorldZ = src->worldZ + std::cos(direction) * result.grownLength;
      }
      break;
    }
  }
  return result;
}

Organism growGenomeAtPlan(const Genome& genome, std::vector<AxonGrowthResult>* outcomes,
                          float cellSize) {
  Organism body;
  body.alive = true;
  applyOrganismGenes(body, genome.organism);
  body.fruiting = genome.fruiting;
  body.stemAssembly.loci = genome.morphology.loci;
  body.linkFrameYaw = 0.0f;
  body.heading = 0.0f;
  if (outcomes != nullptr) {
    outcomes->assign(genome.axons.size(), AxonGrowthResult{});
    for (AxonGrowthResult& r : *outcomes) {
      r.grownLength = 0.0f;
      r.grown = false;
    }
  }
  Genome ordered = genome;
  normaliseBuildOrder(ordered);
  const std::vector<std::uint32_t>& order = ordered.fruiting.buildOrder;
  if (order.empty()) {
    return body;
  }
  Organism layout;
  if (!plannedLayout(genome, order.front(), layout)) {
    return body;
  }
  const GenomeFrames frames = genomeFrames(genome);
  std::vector<bool> grown(genome.axons.size(), false);
  // A loose end's id must be one no cell of the genome will have: the cells not placed yet are
  // not in the body, so the body's fresh id alone could be one of theirs.
  std::uint32_t nextOpenId = 1;
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    nextOpenId = std::max(nextOpenId, locus.nodeId + 1);
  }
  const auto placed = [&](std::uint32_t id) { return id != 0 && body.findNode(id) != nullptr; };
  for (std::uint32_t id : order) {
    const SkeletonNode* at = layout.findNode(id);
    const StemLocusSpec* locus = genomeLocus(genome, id);
    if (at == nullptr || locus == nullptr) {
      continue;  // not in the first cell's piece: its place is not known from the genome
    }
    SkeletonNode cell = buildCell(genome, *locus, id);
    setCellSocketFrame(cell, locusSocketFrame(genome, frames, id));
    cell.worldX = at->worldX;
    cell.worldZ = at->worldZ;
    body.nodes.push_back(std::move(cell));
    if (body.rootNodeId == 0) {
      body.rootNodeId = id;
    }
    if (locus->type == NeuronType::Computer && body.computerNodeId == 0) {
      body.computerNodeId = id;
    }
    const std::uint32_t parent = [&] {
      const LocusFrame* f = findLocusFrame(frames, id);
      return f != nullptr ? f->parentId : 0u;
    }();
    // This step's axons: between the new cell and the cells placed, and its unended genes. The
    // axons on its attachment pair first (they are its seat, D67), then the rest, each grown.
    for (const bool seat : {true, false}) {
      for (std::size_t i = 0; i < genome.axons.size(); ++i) {
        const AxonGenes& genes = genome.axons[i];
        if (grown[i]) {
          continue;
        }
        const bool unended = genes.dstLocusId == 0;
        const bool step = unended ? genes.srcLocusId == id
                                  : (genes.srcLocusId == id || genes.dstLocusId == id) &&
                                        placed(genes.srcLocusId) && placed(genes.dstLocusId);
        if (!step) {
          continue;
        }
        const bool onSeat = !unended && parent != 0 &&
                            ((genes.srcLocusId == id && genes.dstLocusId == parent) ||
                             (genes.dstLocusId == id && genes.srcLocusId == parent));
        if (onSeat != seat) {
          continue;
        }
        const SkeletonNode* srcCell = body.findNode(genes.srcLocusId);
        NeuralAxon axon = buildAxon(genes, genes.srcLocusId, genes.dstLocusId,
                                    srcCell != nullptr ? socketCount(*srcCell) : 0);
        AxonGrowthResult result;
        result.outcome = AxonGrowthOutcome::Target;
        result.hitNodeId = genes.dstLocusId;
        result.grownLength = 0.0f;
        if (!onSeat && genes.srcLocusId != genes.dstLocusId) {
          result = growAxon(body, axon, cellSize);
          if (result.loose()) {
            const std::uint32_t openId = std::max(nextOpenId, body.freshNodeId());
            axon.dstNodeId = openId;
            axon.uncappedNodeId = openId;
            nextOpenId = openId + 1;
          }
        }
        body.addNeuralAxon(std::move(axon));
        body.kinematicsSkeletonScratchValid_ = false;
        grown[i] = true;
        if (outcomes != nullptr) {
          (*outcomes)[i] = result;
        }
      }
    }
  }
  updateFreeBoneTips(body);
  // Every cell carries the plan it was given (D53, D123): what growth did is somatic.
  const auto plan = std::make_shared<const Genome>(genome);
  for (SkeletonNode& node : body.nodes) {
    node.plan = plan;
  }
  return body;
}

}  // namespace evolab
