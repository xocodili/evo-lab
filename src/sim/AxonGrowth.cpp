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

AxonGrowthResult castAxonRay(const Organism& body, std::uint32_t srcId, float linkTurn,
                             float reach, std::uint32_t targetId, float cellSize) {
  AxonGrowthResult result;
  reach = std::max(0.0f, reach);
  result.grownLength = reach;
  const SkeletonNode* src = body.findNode(srcId);
  if (src == nullptr) {
    return result;
  }
  const float direction = frameTurnToWorldDirection(body, srcId, linkTurn);
  const col::Vec2 from{src->worldX, src->worldZ};
  const col::Vec2 tip{src->worldX + std::sin(direction) * reach,
                      src->worldZ + std::cos(direction) * reach};
  // The growing axon: its bone's capsule from the source, its tip swept from the source out to
  // the reach.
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
  result.grownLength = reach * std::clamp(firstToi, 0.0f, 1.0f);
  return result;
}

AxonGrowthResult growAxon(const Organism& body, NeuralAxon& axon, float cellSize) {
  const std::uint32_t srcId = axon.srcNodeId;
  const std::uint32_t targetId = axon.dstNodeId;
  const float reach = stem::axonBoneLength(axon);
  const float linkTurn = axonBoneLinkTurn(body, axon, srcId);
  const AxonGrowthResult result = castAxonRay(body, srcId, linkTurn, reach, targetId, cellSize);
  switch (result.outcome) {
    case AxonGrowthOutcome::Target:
      break;  // a bond as planned
    case AxonGrowthOutcome::OtherCell: {
      axon.dstNodeId = result.hitNodeId;
      axon.dstSocket = result.hitSocket;
      axon.uncappedNodeId = 0;
      // Its bone where its cells are (a twin: its pair's bone), passive, as a re-dock seats it.
      axon.boneRestLength = -1.0f;
      seatAxonBone(body, axon);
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
