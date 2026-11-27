#include "sim/Genome.hpp"

#include "sim/AxonBones.hpp"
#include "sim/CellConstants.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/WorldBinding.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace evolab {

namespace {

using engine::core::kinematics::normalizeAngle;

float clamp01f(float v) { return std::clamp(v, 0.0f, 1.0f); }

// Multiplicative copy error in [1 - rate, 1 + rate] (the world's chaos jitter).
float jitterScale(float value, float rate, Rng& rng) {
  return rate > 0.0f ? value * rng.range(1.0f - rate, 1.0f + rate) : value;
}

// Additive copy error for signed genes (a multiplicative error cannot move a zero).
float jitterSigned(float value, float rate, Rng& rng) {
  return rate > 0.0f ? value + rng.range(-rate, rate) : value;
}

// --- Energy register genes (push v2, D57) ----------------------------------------------------

constexpr float kByteScale = static_cast<float>(kNeuronConfidenceMax);
// Engineering guard on a template's width (a width of 0 would divide by zero).
constexpr float kMinTemplateWidth = 1.0e-2f;

// Fold a value back into [0, 1] by reflection at both ends (below 0, -x becomes +x; above 1,
// 1 + x becomes 1 - x). Never a clamp: a clamp piles values on the bound and biases a gene that
// sits near it.
float reflectUnit(float x) {
  x = std::fmod(std::fabs(x), 2.0f);
  return x > 1.0f ? 2.0f - x : x;
}

// Copy of one drive (a valve; Paul, 2026-11-27): a closed socket is part of the inherited
// geometry, so a drive copies exactly unless a mutation event fires, with probability `rate` per
// drive per copy (the rare-event model of the structural genes). Then it moves additively by a
// uniform amount in [-rate, rate) and reflects off 0 and 1. One draw per drive, as the additive
// jitter it replaces made, so no other gene's draw moves: the event fires when u < rate, and given
// that, u / rate is uniform on [0, 1), so the step 2u - rate is uniform on [-rate, rate).
float copyDrive(float d, float rate, Rng& rng) {
  const float u = rng.unit();
  if (u >= rate) {
    return d;
  }
  return reflectUnit(d + (2.0f * u - rate));
}

// Copy error of one template: every expected value moves additively by up to the rate of the
// byte scale (kept on the scale), the width multiplicatively, and every drive by a rare event
// (copyDrive): a drive of 0 stays exactly 0 unless its event fires, and then it opens a little.
void jitterTemplate(RegisterTemplate& t, float rate, Rng& rng) {
  if (rate <= 0.0f) {
    return;
  }
  for (float& e : t.expected) {
    e = std::clamp(e + rng.range(-rate, rate) * kByteScale, 0.0f, kByteScale);
  }
  t.width = std::max(kMinTemplateWidth, jitterScale(t.width, rate, rng));
  for (float& d : t.drive) {
    d = copyDrive(d, rate, rng);
  }
}

void jitterRegister(EnergyRegister& reg, float rate, Rng& rng) {
  for (RegisterTemplate& t : reg.templates) {
    jitterTemplate(t, rate, rng);
  }
}

// Structural copy errors of the template stack (each template of the source has one chance):
// deletion (never the last template), duplication, insertion of a novel template (a copy whose
// expected pattern is redrawn over the byte scale) and copy (gene conversion: the template is
// overwritten by another template of the same stack). No ceiling: every template pays upkeep on
// every wired socket, so a longer stack costs more to keep.
enum class TemplateOp : std::uint8_t { Deletion, Duplication, Insertion, Copy };

TemplateOp drawTemplateOp(Rng& rng) {
  const float roll = rng.range(0.0f, 1.0f);
  if (roll < 0.50f) {
    return TemplateOp::Deletion;
  }
  if (roll < 0.85f) {
    return TemplateOp::Duplication;
  }
  if (roll < 0.925f) {
    return TemplateOp::Insertion;
  }
  return TemplateOp::Copy;
}

void applyRegisterStructuralErrors(EnergyRegister& reg, float rate, Rng& rng) {
  if (rate <= 0.0f || reg.templates.empty()) {
    return;
  }
  const std::vector<RegisterTemplate> source = reg.templates;
  const std::size_t n = source.size();
  std::vector<RegisterTemplate> out;
  for (std::size_t i = 0; i < n; ++i) {
    const RegisterTemplate& t = source[i];
    if (!rng.chance(rate)) {
      out.push_back(t);
      continue;
    }
    switch (drawTemplateOp(rng)) {
      case TemplateOp::Deletion:
        if (out.size() + (n - i - 1) == 0) {
          out.push_back(t);  // the stack keeps at least one template
        }
        break;
      case TemplateOp::Duplication:
        out.push_back(t);
        out.push_back(t);
        break;
      case TemplateOp::Insertion: {
        out.push_back(t);
        RegisterTemplate novel = t;
        for (float& e : novel.expected) {
          e = rng.range(0.0f, kByteScale);
        }
        out.push_back(novel);
        break;
      }
      case TemplateOp::Copy: {
        if (n < 2) {
          out.push_back(t);
          break;
        }
        std::size_t j = static_cast<std::size_t>(rng.range(0, static_cast<int>(n) - 2));
        if (j >= i) {
          ++j;  // any other template of the stack
        }
        out.push_back(source[j]);
        break;
      }
    }
  }
  reg.templates = std::move(out);
}

// Copy error of one cell's genes (the per-locus genes; the placenta's per-cell genes too).
void jitterLocusGenes(LocusGenes& locus, float r, Rng& rng) {
  locus.activationBias = clamp01f(jitterSigned(locus.activationBias, r, rng));
  locus.stemStateFuelWeight = clamp01f(jitterScale(locus.stemStateFuelWeight, r, rng));
  // Positive, so multiplicative; >= 0 is only an engineering guard.
  locus.tasteRadiusFactor = std::max(0.0f, jitterScale(locus.tasteRadiusFactor, r, rng));
  // Sense cone (D94): the direction is a signed turn (additive, like boneAngle); the half-angle
  // and the range are positive (multiplicative; [0, pi] and >= 0 are only engineering guards).
  locus.senseConeDirection = r > 0.0f
                                 ? normalizeAngle(jitterSigned(locus.senseConeDirection, r, rng))
                                 : locus.senseConeDirection;
  locus.senseConeHalfAngle =
      std::clamp(jitterScale(locus.senseConeHalfAngle, r, rng), 0.0f, 3.14159265f);
  locus.senseConeRangeFactor = std::max(0.0f, jitterScale(locus.senseConeRangeFactor, r, rng));
  jitterRegister(locus.energyRegister, r, rng);
}

// Copy error of one axon's genes (every plan axon; the cord's and the placenta's feed axon too).
void jitterAxonGenes(AxonGenes& a, float r, Rng& rng) {
  a.believeWeightGene = std::clamp(jitterSigned(a.believeWeightGene, r, rng), -1.0f, 1.0f);
  a.believeLearnRate = std::max(0.0f, jitterScale(a.believeLearnRate, r, rng));
  a.ruleA = jitterSigned(a.ruleA, r, rng);
  a.ruleB = jitterSigned(a.ruleB, r, rng);
  a.ruleC = jitterSigned(a.ruleC, r, rng);
  a.ruleD = jitterSigned(a.ruleD, r, rng);
  a.feedWeightGene = std::clamp(jitterScale(a.feedWeightGene, r, rng), 0.01f, 1.0f);
  a.feedLearnRate = std::clamp(jitterScale(a.feedLearnRate, r, rng), 0.0f, 1.0f);
  a.stpUse = std::clamp(jitterScale(a.stpUse, r, rng), 1.0e-4f, 1.0f);
  a.stpRecoveryTicks = std::max(jitterScale(a.stpRecoveryTicks, r, rng), 1.0e-2f);
  a.stpFacilitationTicks = std::max(jitterScale(a.stpFacilitationTicks, r, rng), 1.0e-2f);
}

// Copy errors of the fruiting factory genes (D33). Drawn after every other gene's, so adding
// them left the other genes' copy errors as they were.
void copyFruitingGenes(Genome& copy, const GenomeCopyRates& rates, Rng& rng) {
  const float r = rates.jitter;
  FruitingGenes& f = copy.fruiting;
  // Positive genes: multiplicative jitter.
  f.cord.restLength = std::max(0.0f, jitterScale(f.cord.restLength, r, rng));
  jitterAxonGenes(f.cord.axon, r, rng);
  f.placenta.storeCapacity = std::max(1.0f, jitterScale(f.placenta.storeCapacity, r, rng));
  jitterLocusGenes(f.placenta.cell, r, rng);
  jitterAxonGenes(f.placenta.feedAxon, r, rng);
  for (LocusGenes& locus : copy.loci) {
    locus.startingStore = std::max(0.0f, jitterScale(locus.startingStore, r, rng));
  }

  // Discrete genes: structural copy errors, one chance per copy each.
  normaliseBuildOrder(copy);  // loci deleted, duplicated or inserted by the structural errors
  const float s = rates.structural;
  if (s > 0.0f && kWorldHubSocketCount > 1 && rng.chance(s)) {
    // The cord's first-tried socket moves to any other socket.
    const int shift = rng.range(1, static_cast<int>(kWorldHubSocketCount) - 1);
    f.cord.exitSocket = static_cast<std::uint8_t>((f.cord.exitSocket + shift) % kWorldHubSocketCount);
  }
  std::vector<std::uint32_t>& order = f.buildOrder;
  if (s > 0.0f && order.size() >= 2 && rng.chance(s)) {
    // Transposition: two adjacent build steps swap places.
    const auto i = static_cast<std::size_t>(rng.range(0, static_cast<int>(order.size()) - 2));
    std::swap(order[i], order[i + 1]);
  }
}

bool contains(const std::vector<std::uint32_t>& ids, std::uint32_t id) {
  return std::find(ids.begin(), ids.end(), id) != ids.end();
}

std::uint32_t maxLocusId(const Genome& genome) {
  std::uint32_t maxId = 0;
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    maxId = std::max(maxId, locus.nodeId);
  }
  return maxId;
}

// --- Structural copy errors (same op mix as the retired parthenogenesis pipeline) ------------

enum class StructuralOp : std::uint8_t { Duplication, Deletion, Insertion };

StructuralOp drawStructuralOp(Rng& rng) {
  const float roll = rng.range(0.0f, 1.0f);
  if (roll < 0.50f) {
    return StructuralOp::Deletion;
  }
  if (roll < 0.85f) {
    return StructuralOp::Duplication;
  }
  return StructuralOp::Insertion;
}

// Joint jitter of a duplicated / inserted bone (value of the retired pipeline, unchanged). Since
// D67 (2026-11-27) a new locus is seated by geometry: the draw is still made, so no later draw of
// the copy moves; a duplicate does not use it, an insertion uses it only to name its first socket.
constexpr float kDuplicateBoneAngleJitter = 0.35f;

constexpr float kHalfTurn = 3.14159265358979323846f;

void deleteLocus(Genome& genome, std::uint32_t id) {
  auto& loci = genome.morphology.loci;
  loci.erase(std::remove_if(loci.begin(), loci.end(),
                            [id](const StemLocusSpec& l) { return l.nodeId == id; }),
             loci.end());
  genome.loci.erase(std::remove_if(genome.loci.begin(), genome.loci.end(),
                                   [id](const LocusGenes& l) { return l.locusId == id; }),
                    genome.loci.end());
  genome.axons.erase(std::remove_if(genome.axons.begin(), genome.axons.end(),
                                    [id](const AxonGenes& a) {
                                      return a.srcLocusId == id || a.dstLocusId == id;
                                    }),
                     genome.axons.end());
  // No bridge: bones are axons (2026-11-26), so the locus's bones went with its axons. Its
  // neighbours are held by the axons that remain (gen-0 wiring joins every cell to every other).
}

// --- Seating a new locus by geometry (D67, 2026-11-27, Paul) ---------------------------------
// A duplicated or inserted locus is seated on its attach cell at the nearest socket that has room
// in the planned layout of the child (GrowthPlacement.hpp: plannedLayout, the geometry the genome
// describes, not any body's current pose). The search starts at the reference socket and runs
// around the clock in the genome's hand: right-handed clockwise (socket - 1, - 2, ...),
// left-handed anticlockwise. A socket has room when
//   - it is empty in the layout (no axon end of the attach cell in it: socketEmpty), and
//   - a cell one bone length out along it is clear of the planned body with the normal collision
//     radii (growthSpotClear: the new cell and its bone against every cell and tree-bone capsule),
//     and
//   - with the new cell and all its bones in place (the layout re-built, since its bones can
//     change the tree), the new cell and its bones overlap nothing (newCellClear, the test a
//     fruiting build step makes).
// The new cell's bone to its attach cell runs along the socket at that bone's rest length; every
// other bone of it takes the straight rest geometry between its two cells in the layout (as the
// gen-0 long-range wires do), so the bones agree with each other and whichever of them the tree
// takes puts the cell on the same spot. If no socket has room the locus is not inserted (the copy
// error is lost). No draws.

struct NewLocusSeat {
  std::uint8_t socket = kNoSocket;
  float x = 0.0f;
  float z = 0.0f;
};

// The rest-geometry bone from (sx, sz) to (dx, dz): length and direction as a turn from the frame.
void straightBone(float sx, float sz, float dx, float dz, AxonGenes& a) {
  const float vx = dx - sx;
  const float vz = dz - sz;
  a.boneRestLength = std::hypot(vx, vz);
  a.boneAngle = normalizeAngle(std::atan2(vx, vz));
}

// Give `axons` (each with `newId` at one end) the bones of a cell at (x, z) on `layout`: along
// `socketAngle` on the attach pair (each keeps its own rest length), straight to every other
// neighbour.
void boneNewLocusAxons(const Organism& layout, std::uint32_t newId, std::uint32_t attachId,
                       float socketAngle, float x, float z, std::vector<AxonGenes>& axons) {
  for (AxonGenes& a : axons) {
    const bool out = a.srcLocusId == newId;
    const std::uint32_t other = out ? a.dstLocusId : a.srcLocusId;
    if (other == newId) {
      continue;  // a self-loop on the new cell: no bone to seat
    }
    if (other == attachId) {
      // attach -> new runs along the socket; new -> attach the other way.
      a.boneAngle = out ? normalizeAngle(socketAngle + kHalfTurn) : normalizeAngle(socketAngle);
      continue;
    }
    const SkeletonNode* n = layout.findNode(other);
    if (n == nullptr) {
      continue;
    }
    if (out) {
      straightBone(x, z, n->worldX, n->worldZ, a);
    } else {
      straightBone(n->worldX, n->worldZ, x, z, a);
    }
  }
}

// Find the seat (rule above). `axons` are the new locus's axons (src or dst = newId), bones
// unset; `restLength` the attach bone's.
bool findNewLocusSeat(const Genome& genome, std::uint32_t attachId, std::uint8_t startSocket,
                      float restLength, std::uint32_t newId, NeuronType type,
                      const std::vector<AxonGenes>& axons, NewLocusSeat& seat,
                      const PlacentaPlan& placenta) {
  Organism layout;
  if (!plannedLayout(genome, attachId, layout, placenta)) {
    return false;
  }
  const SkeletonNode* attach = layout.findNode(attachId);
  if (attach == nullptr) {
    return false;
  }
  const int step = handSocketStep(genome.organism.handedness);
  const int n = static_cast<int>(kWorldHubSocketCount);
  for (int k = 0; k < n; ++k) {
    const auto socket = static_cast<std::uint8_t>(((static_cast<int>(startSocket) + k * step) % n + n) % n);
    if (!socketEmpty(layout, attachId, socket)) {
      continue;
    }
    const float angle = hubSocketAngleRad(0.0f, socket);
    const float x = attach->worldX + std::sin(angle) * restLength;
    const float z = attach->worldZ + std::cos(angle) * restLength;
    if (!growthSpotClear(layout, attachId, x, z, kWorldCellSize)) {
      continue;
    }
    // With the cell and all its bones in place.
    Organism trial = layout;
    SkeletonNode cell;
    cell.id = newId;
    cell.neuron = type;
    cell.alive = true;
    cell.worldX = x;
    cell.worldZ = z;
    trial.nodes.push_back(cell);
    std::vector<AxonGenes> boned = axons;
    boneNewLocusAxons(layout, newId, attachId, angle, x, z, boned);
    for (const AxonGenes& a : boned) {
      if (trial.findNode(a.srcLocusId) == nullptr || trial.findNode(a.dstLocusId) == nullptr) {
        continue;
      }
      NeuralAxon axon = buildAxon(a, a.srcLocusId, a.dstLocusId);
      axon.srcSocket = 0;  // sockets play no part in the room test
      axon.dstSocket = 0;
      trial.addNeuralAxon(std::move(axon));
    }
    trial.kinematicsSkeletonScratchValid_ = false;
    if (!newCellClear(trial, newId, kWorldCellSize)) {
      continue;
    }
    seat.socket = socket;
    seat.x = x;
    seat.z = z;
    return true;
  }
  return false;
}

// The socket at `cellId` of its axon end toward `other` in the genome (kNoSocket if none).
std::uint8_t genomeEndSocket(const Genome& genome, std::uint32_t cellId, std::uint32_t other) {
  for (const AxonGenes& a : genome.axons) {
    if (a.srcLocusId == cellId && a.dstLocusId == other && a.srcSocket < kWorldHubSocketCount) {
      return a.srcSocket;
    }
    if (a.dstLocusId == cellId && a.srcLocusId == other && a.dstSocket < kWorldHubSocketCount) {
      return a.dstSocket;
    }
  }
  return kNoSocket;
}

// Seat the new locus's ends on its neighbours: at the attach cell the seat's socket; at every
// other neighbour the free socket nearest the bone's direction there (ties by the hand). Its own
// ends keep the sockets they carry (a duplicate: the source's, so its register still routes by
// the same sockets; an inserted cell: set by the caller).
void seatNewLocusNeighbourEnds(const Genome& genome, std::uint32_t newId, std::uint32_t attachId,
                               std::uint8_t attachSocket, std::vector<AxonGenes>& axons) {
  std::vector<std::pair<std::uint32_t, std::uint8_t>> seated;  // neighbour -> socket there
  for (AxonGenes& a : axons) {
    const bool out = a.srcLocusId == newId;
    const std::uint32_t other = out ? a.dstLocusId : a.srcLocusId;
    if (other == newId) {
      continue;
    }
    std::uint8_t& socket = out ? a.dstSocket : a.srcSocket;
    const auto it = std::find_if(seated.begin(), seated.end(),
                                 [&](const auto& s) { return s.first == other; });
    if (it != seated.end()) {
      socket = it->second;  // twins and reverse axons share the neighbour's socket
      continue;
    }
    if (other == attachId) {
      socket = attachSocket;
    } else {
      bool taken[kWorldHubSocketCount] = {};
      for (const AxonGenes& g : genome.axons) {
        if (g.srcLocusId == other && g.srcSocket < kWorldHubSocketCount) {
          taken[g.srcSocket] = true;
        }
        if (g.dstLocusId == other && g.dstSocket < kWorldHubSocketCount) {
          taken[g.dstSocket] = true;
        }
      }
      const float fromOther = out ? normalizeAngle(a.boneAngle + kHalfTurn) : a.boneAngle;
      socket = nearestFreeSocket(fromOther, taken, genome.organism.handedness);
    }
    seated.emplace_back(other, socket);
  }
}

bool duplicateLocus(Genome& genome, std::uint32_t sourceId, Rng& rng,
                    const PlacentaPlan& placenta) {
  const StemLocusSpec* source = genomeLocus(genome, sourceId);
  const LocusGenes* sourceGenes = genomeLocusGenes(genome, sourceId);
  if (source == nullptr || sourceGenes == nullptr ||
      genome.morphology.loci.size() >= kOrganismCellCeiling) {
    return false;
  }
  const std::uint32_t newId = maxLocusId(genome) + 1;
  const StemLocusSpec copySpec{newId, source->type};
  LocusGenes copyGenes = *sourceGenes;
  copyGenes.locusId = newId;

  // The old duplicate bone's joint jitter: still drawn, so the copy's later draws do not move,
  // and unused: the copy is seated by geometry (D67).
  (void)rng.range(-kDuplicateBoneAngleJitter, kDuplicateBoneAngleJitter);

  // The copy repeats the source's wiring (same neighbours, same axon genes).
  std::vector<AxonGenes> axons;
  const std::size_t room =
      genome.axons.size() < kOrganismAxonCeiling ? kOrganismAxonCeiling - genome.axons.size() : 0;
  for (const AxonGenes& axon : genome.axons) {
    if (axon.srcLocusId == sourceId && axons.size() < room) {
      AxonGenes copy = axon;
      copy.srcLocusId = newId;
      axons.push_back(copy);
    }
    if (axon.dstLocusId == sourceId && axons.size() < room) {
      AxonGenes copy = axon;
      copy.dstLocusId = newId;
      axons.push_back(copy);
    }
  }

  // Its attach cell: the source's neighbour whose edge (mean rest length of the source's bones on
  // the pair) is shortest, ties the first in genome order: the cell a fruiting build step places
  // the copy off (planNextStep). The reference socket: the source's socket on it.
  struct Edge {
    std::uint32_t other = 0;
    float sum = 0.0f;
    int count = 0;
  };
  std::vector<Edge> edges;
  for (const AxonGenes& a : genome.axons) {
    const bool out = a.srcLocusId == sourceId;
    const bool in = a.dstLocusId == sourceId;
    if (out == in) {
      continue;
    }
    const std::uint32_t other = out ? a.dstLocusId : a.srcLocusId;
    auto it = std::find_if(edges.begin(), edges.end(), [&](const Edge& e) { return e.other == other; });
    if (it == edges.end()) {
      edges.push_back({other, 0.0f, 0});
      it = edges.end() - 1;
    }
    it->sum += a.boneRestLength;
    ++it->count;
  }
  const Edge* attach = nullptr;
  for (const Edge& e : edges) {
    if (attach == nullptr || e.sum / static_cast<float>(e.count) <
                                 attach->sum / static_cast<float>(attach->count)) {
      attach = &e;
    }
  }
  if (attach == nullptr) {
    return false;  // no neighbour to be seated on: the duplication is lost
  }
  const std::uint32_t attachId = attach->other;
  const float restLength = attach->sum / static_cast<float>(attach->count);
  std::uint8_t start = genomeEndSocket(genome, attachId, sourceId);
  if (start >= kWorldHubSocketCount) {
    start = 0;
  }
  NewLocusSeat seat;
  if (!findNewLocusSeat(genome, attachId, start, restLength, newId, source->type, axons, seat,
                        placenta)) {
    return false;  // no socket has room: the duplication is lost (Paul, D67)
  }
  Organism layout;
  plannedLayout(genome, attachId, layout, placenta);
  boneNewLocusAxons(layout, newId, attachId, hubSocketAngleRad(0.0f, seat.socket), seat.x, seat.z,
                    axons);
  seatNewLocusNeighbourEnds(genome, newId, attachId, seat.socket, axons);
  genome.axons.insert(genome.axons.end(), axons.begin(), axons.end());
  genome.morphology.loci.push_back(copySpec);
  genome.loci.push_back(copyGenes);
  return true;
}

bool insertLocus(Genome& genome, std::uint32_t sourceId, Rng& rng, const PlacentaPlan& placenta) {
  const LocusGenes* sourceGenes = genomeLocusGenes(genome, sourceId);
  if (sourceGenes == nullptr || genome.morphology.loci.size() >= kOrganismCellCeiling) {
    return false;
  }
  static constexpr NeuronType kPool[] = {NeuronType::Perceptor, NeuronType::Mouth,
                                         NeuronType::Computer, NeuronType::Actuator};
  const NeuronType type = kPool[rng.range(0, 3)];
  const std::uint32_t newId = maxLocusId(genome) + 1;
  LocusGenes genes = *sourceGenes;
  genes.locusId = newId;
  // Its bone is an axon (2026-11-26: bones are axons): one source -> new axon at the axon gene
  // seeds, a nominal muscle bone. The old inserted bone's joint jitter is still drawn; it now only
  // names the reference socket (the one nearest it, ties by the hand), from which the new cell is
  // seated by geometry like a duplicate (D67). Within ±0.35 rad that is always socket 0.
  AxonGenes bone = axonGenesAtSeed();
  bone.srcLocusId = sourceId;
  bone.dstLocusId = newId;
  const float drawn = rng.range(-kDuplicateBoneAngleJitter, kDuplicateBoneAngleJitter);
  bone.boneMuscle = true;
  if (genome.axons.size() >= kOrganismAxonCeiling) {
    return false;  // a cell with no bone could not be seated: the insertion is lost
  }
  const bool none[kWorldHubSocketCount] = {};
  const std::uint8_t start = nearestFreeSocket(drawn, none, genome.organism.handedness);
  std::vector<AxonGenes> axons{bone};
  NewLocusSeat seat;
  if (!findNewLocusSeat(genome, sourceId, start, bone.boneRestLength, newId, type, axons, seat,
                        placenta)) {
    return false;  // no socket has room: the insertion is lost (Paul, D67)
  }
  const float angle = hubSocketAngleRad(0.0f, seat.socket);
  axons.front().boneAngle = normalizeAngle(angle);
  axons.front().srcSocket = seat.socket;
  // The new cell's end: the socket nearest the bone's direction back to its attach cell.
  axons.front().dstSocket =
      nearestFreeSocket(normalizeAngle(angle + kHalfTurn), none, genome.organism.handedness);
  genome.morphology.loci.push_back({newId, type});
  genome.loci.push_back(genes);
  genome.axons.push_back(axons.front());
  return true;
}

void mutateAxon(Genome& genome, std::size_t index, StructuralOp op) {
  switch (op) {
    case StructuralOp::Deletion:
      genome.axons.erase(genome.axons.begin() + static_cast<std::ptrdiff_t>(index));
      return;
    case StructuralOp::Duplication:
      if (genome.axons.size() < kOrganismAxonCeiling) {
        genome.axons.push_back(genome.axons[index]);
      }
      return;
    case StructuralOp::Insertion: {
      if (genome.axons.size() >= kOrganismAxonCeiling) {
        return;
      }
      // The reversed copy of an axon (B -> A from A -> B). If a B -> A already exists the copy
      // is its twin (D46, 2026-11-26: duplicate axons are a feature; duplicate a cord, reverse
      // the copy, and there is artery and vein).
      AxonGenes reversed = genome.axons[index];
      std::swap(reversed.srcLocusId, reversed.dstLocusId);
      std::swap(reversed.srcSocket, reversed.dstSocket);  // the same ends, the same sockets
      // The same bone, run the other way.
      reversed.boneAngle = normalizeAngle(reversed.boneAngle + kHalfTurn);
      genome.axons.push_back(reversed);
      return;
    }
  }
}

void applyStructuralErrors(Genome& genome, float rate, Rng& rng, const PlacentaPlan& placenta) {
  if (rate <= 0.0f) {
    return;
  }
  // Each record of the source has one chance; records added by an error are not re-drawn.
  std::vector<std::uint32_t> locusIds;
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    locusIds.push_back(locus.nodeId);
  }
  for (LocusGenes& locus : genome.loci) {
    applyRegisterStructuralErrors(locus.energyRegister, rate, rng);
  }
  for (std::uint32_t id : locusIds) {
    if (!rng.chance(rate) || genomeLocus(genome, id) == nullptr) {
      continue;
    }
    switch (drawStructuralOp(rng)) {
      case StructuralOp::Deletion:
        if (genome.morphology.loci.size() > 1) {
          deleteLocus(genome, id);
        }
        break;
      case StructuralOp::Duplication:
        duplicateLocus(genome, id, rng, placenta);
        break;
      case StructuralOp::Insertion:
        insertLocus(genome, id, rng, placenta);
        break;
    }
  }
  const std::size_t axonCount = genome.axons.size();
  std::size_t index = 0;
  for (std::size_t drawn = 0; drawn < axonCount && index < genome.axons.size(); ++drawn) {
    if (!rng.chance(rate)) {
      ++index;
      continue;
    }
    const StructuralOp op = drawStructuralOp(rng);
    mutateAxon(genome, index, op);
    if (op != StructuralOp::Deletion) {
      ++index;
    }
  }
}

// --- Socket types (D71, D72, 2026-11-27) ------------------------------------------------------

// Copy of one socket's type: exact unless a rare mutation event fires (probability `rate`), then
// one of the other three types with equal odds. One draw per socket whatever happens, so the draw
// count of a copy does not depend on the types or on which events fire: the event fires when
// u < rate, and given that u / rate is uniform on [0, 1), so floor(3 u / rate) picks the new type.
bool copySocketType(SocketType& type, float rate, Rng& rng) {
  const float u = rng.unit();
  if (u >= rate) {
    return false;
  }
  const int pick = std::min(2, static_cast<int>(3.0f * u / rate));
  int other = 0;
  for (int t = 0; t < static_cast<int>(kSocketTypeCount); ++t) {
    if (t == static_cast<int>(type)) {
      continue;
    }
    if (other == pick) {
      type = static_cast<SocketType>(t);
      return true;
    }
    ++other;
  }
  return false;
}

int copySocketTypes(SocketTypes& types, float rate, Rng& rng) {
  int flips = 0;
  for (SocketType& t : types) {
    flips += copySocketType(t, rate, rng) ? 1 : 0;
  }
  return flips;
}

bool axonJoins(const AxonGenes& a, std::uint32_t x, std::uint32_t y) {
  return (a.srcLocusId == x && a.dstLocusId == y) || (a.srcLocusId == y && a.dstLocusId == x);
}

}  // namespace

void normaliseSocketTypes(Genome& genome) {
  for (LocusGenes& locus : genome.loci) {
    for (const AxonGenes& a : genome.axons) {
      if (a.srcLocusId == a.dstLocusId) {
        continue;
      }
      if (a.srcLocusId == locus.locusId && a.srcSocket < kWorldHubSocketCount) {
        locus.socketTypes[a.srcSocket] = SocketType::Junction;
      }
      if (a.dstLocusId == locus.locusId && a.dstSocket < kWorldHubSocketCount) {
        locus.socketTypes[a.dstSocket] = SocketType::Junction;
      }
    }
  }
}

// --- A mutated junction migrates (D72, D83; 2026-11-27 (g), corrected (h)) ------------------
// A planned bond between cells X and Y (every axon between them, either way: twins and reverse
// axons share one socket at each end) whose socket s at X is no longer a junction "wiggles about
// and finds its way to the next junction" (Paul): its X end moves to the nearest socket of X with
// room, of any type (bud site included), searched around the clock from s in the genome's hand
// (the child's: the hand's flip is drawn before; right: s - 1, s - 2, ...; left: s + 1, ...); the
// first socket with room is taken (D83). The types swap: that socket becomes a junction and s
// takes its old type, so the mutation at s is discarded and X's multiset of socket types is
// unchanged by the move. (Before (g) only an existing empty junction would do, and gen-0 cells
// have none spare, so most such bonds failed; from (g) to (h) s kept its mutated type and the
// cell's only bud site was passed over while another socket had room.) Room is judged by the
// growth-placement check on the child's planned layout without the bond (plannedLayout, with the
// factory's placenta when known), as the seating of a duplicated locus (D67) judges it:
//   - the socket must be empty in that layout (socketEmpty);
//   - if the bond is a bridge (Y's piece hangs off X by this bond alone), Y's piece moves: Y sits
//     one bond length out along the new socket. The spot must be clear (growthSpotClear), and with
//     the bond re-seated every cell of Y's piece must be clear of everything (newCellClear). The
//     bond's bones then run along the socket (X -> Y at the socket's direction, Y -> X the other
//     way), each keeping its rest length;
//   - if the bond closes a loop (Y is laid out by other bones), no cell moves: the bond keeps its
//     bones (the straight rest geometry between its cells) and its X end takes the socket.
// With no socket with room the bond fails (no type changes): its axons are removed and the child
// is built without them (a body left in pieces is split by the existing rules). Y's end keeps its socket. Ends are handled in genome order (cells, then their
// neighbours in axon order) until none is left on a non-junction. No draws.
void reseatMutatedJunctions(Genome& genome, const PlacentaPlan& placenta,
                            GenomeCopyReport* report) {
  const int step = handSocketStep(genome.organism.handedness);
  const int n = static_cast<int>(kWorldHubSocketCount);
  for (bool changed = true; changed;) {
    changed = false;
    for (const StemLocusSpec& locus : genome.morphology.loci) {
      const std::uint32_t x = locus.nodeId;
      const LocusGenes* xGenes = genomeLocusGenes(genome, x);
      if (xGenes == nullptr) {
        continue;
      }
      // X's bonds: neighbour and X's socket for it, in first-axon order.
      std::vector<std::pair<std::uint32_t, std::uint8_t>> bonds;
      for (const AxonGenes& a : genome.axons) {
        if (a.srcLocusId == a.dstLocusId || (a.srcLocusId != x && a.dstLocusId != x)) {
          continue;
        }
        const bool out = a.srcLocusId == x;
        const std::uint32_t y = out ? a.dstLocusId : a.srcLocusId;
        const std::uint8_t socket = out ? a.srcSocket : a.dstSocket;
        if (std::none_of(bonds.begin(), bonds.end(), [&](const auto& b) { return b.first == y; })) {
          bonds.emplace_back(y, socket);
        }
      }
      for (const auto& [y, s] : bonds) {
        if (s >= kWorldHubSocketCount || xGenes->socketTypes[s] == SocketType::Junction) {
          continue;
        }
        const SocketTypes types = xGenes->socketTypes;
        // The layout without the bond.
        Genome without = genome;
        without.axons.erase(std::remove_if(without.axons.begin(), without.axons.end(),
                                           [&](const AxonGenes& a) { return axonJoins(a, x, y); }),
                            without.axons.end());
        Organism layout;
        plannedLayout(without, x, layout, placenta);
        const SkeletonNode* xCell = layout.findNode(x);
        const bool bridge = layout.findNode(y) == nullptr;
        float sum = 0.0f;
        int count = 0;
        for (const AxonGenes& a : genome.axons) {
          if (axonJoins(a, x, y)) {
            sum += a.boneRestLength;
            ++count;
          }
        }
        const float restLength = count > 0 ? sum / static_cast<float>(count)
                                           : nominalBoneLength(kWorldCellSize);
        // The bond re-seated at socket c (its X end in c; a bridge's bones along c).
        const auto reseated = [&](std::uint8_t c) {
          Genome g = genome;
          const float angle = normalizeAngle(hubSocketAngleRad(0.0f, c));
          for (AxonGenes& a : g.axons) {
            if (!axonJoins(a, x, y)) {
              continue;
            }
            const bool out = a.srcLocusId == x;
            (out ? a.srcSocket : a.dstSocket) = c;
            if (bridge) {
              a.boneAngle = out ? angle : normalizeAngle(angle + kHalfTurn);
            }
          }
          return g;
        };
        int found = -1;
        for (int k = 1; k < n && xCell != nullptr; ++k) {
          const auto c = static_cast<std::uint8_t>(((static_cast<int>(s) + k * step) % n + n) % n);
          if (!socketEmpty(layout, x, c)) {
            continue;
          }
          if (bridge) {
            const float angle = hubSocketAngleRad(0.0f, c);
            const float sx = xCell->worldX + std::sin(angle) * restLength;
            const float sz = xCell->worldZ + std::cos(angle) * restLength;
            if (!growthSpotClear(layout, x, sx, sz, kWorldCellSize)) {
              continue;
            }
            Organism trial;
            plannedLayout(reseated(c), x, trial, placenta);
            bool clear = trial.findNode(y) != nullptr;
            for (const SkeletonNode& cell : trial.nodes) {
              if (clear && layout.findNode(cell.id) == nullptr) {
                clear = newCellClear(trial, cell.id, kWorldCellSize);  // Y's piece
              }
            }
            if (!clear) {
              continue;
            }
          }
          found = c;
          break;
        }
        if (found >= 0) {
          genome = reseated(static_cast<std::uint8_t>(found));
          // The types swap: the socket it took becomes a junction and s takes that socket's old
          // type (the mutation at s is discarded; X's multiset of types is unchanged).
          for (LocusGenes& l : genome.loci) {
            if (l.locusId == x) {
              l.socketTypes[s] = types[static_cast<std::size_t>(found)];
              l.socketTypes[static_cast<std::size_t>(found)] = SocketType::Junction;
            }
          }
          if (report != nullptr) {
            ++report->bondsReseated;
          }
        } else {
          const std::size_t before = genome.axons.size();
          genome.axons.erase(std::remove_if(genome.axons.begin(), genome.axons.end(),
                                            [&](const AxonGenes& a) { return axonJoins(a, x, y); }),
                             genome.axons.end());
          if (report != nullptr) {
            ++report->bondsFailed;
            report->axonsRemoved += static_cast<int>(before - genome.axons.size());
          }
        }
        changed = true;
        break;  // the bonds changed: start again
      }
      if (changed) {
        break;
      }
    }
  }
}

// --- Extract --------------------------------------------------------------------------------

Genome extractGenome(const Organism& organism, const std::vector<std::uint32_t>& exclude) {
  Genome genome;
  std::unordered_set<std::uint32_t> ids;
  for (const SkeletonNode& node : organism.nodes) {
    if (!node.alive || node.neuron == NeuronType::None || contains(exclude, node.id)) {
      continue;
    }
    ids.insert(node.id);
    genome.morphology.loci.push_back({node.id, node.neuron});
  }
  // Per-cell genes.
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    const SkeletonNode* node = organism.findNode(locus.nodeId);
    LocusGenes genes;
    genes.locusId = locus.nodeId;
    genes.activationBias = node->activationBias;
    genes.stemStateFuelWeight = node->stemStateFuelWeight;
    genes.tasteRadiusFactor = node->tasteRadiusFactor;
    genes.senseConeDirection = node->senseConeDirection;
    genes.senseConeHalfAngle = node->senseConeHalfAngle;
    genes.senseConeRangeFactor = node->senseConeRangeFactor;
    genes.energyRegister = node->energyRegister;  // indexed by socket: nothing to re-key
    genes.socketTypes = node->socketTypes;
    genes.startingStore = node->startingStoreGene;
    genome.loci.push_back(std::move(genes));
  }

  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.cord || axon.uncappedNodeId != 0 || ids.count(axon.srcNodeId) == 0 ||
        ids.count(axon.dstNodeId) == 0) {
      continue;
    }
    AxonGenes genes;
    genes.srcLocusId = axon.srcNodeId;
    genes.dstLocusId = axon.dstNodeId;
    genes.believeWeightGene = axon.believeWeightGene;
    genes.believeLearnRate = axon.believeLearnRate;
    genes.ruleA = axon.ruleA;
    genes.ruleB = axon.ruleB;
    genes.ruleC = axon.ruleC;
    genes.ruleD = axon.ruleD;
    genes.feedWeightGene = axon.feedWeightGene;
    genes.feedLearnRate = axon.feedLearnRate;
    genes.stpUse = axon.stpUse;
    genes.stpRecoveryTicks = axon.stpRecoveryTicks;
    genes.stpFacilitationTicks = axon.stpFacilitationTicks;
    genes.upkeepGraceGene = axon.upkeepGraceGene;
    genes.boneRestLength =
        axon.boneRestLength >= 0.0f ? axon.boneRestLength : nominalBoneLength(kWorldCellSize);
    genes.boneAngle = axon.boneAngle;
    genes.boneMuscle = axon.boneMuscle;
    genes.srcSocket = axon.srcSocket;
    genes.dstSocket = axon.dstSocket;
    genome.axons.push_back(genes);
  }

  OrganismGenes& g = genome.organism;
  g.peripheralStoreCapFactor = organism.peripheralStoreCapFactor;
  g.hubStoreCapFactor = organism.hubStoreCapFactor;
  g.tumbleRateFactor = organism.tumbleRateFactor;
  g.tumbleTurnFactor = organism.tumbleTurnFactor;
  g.tumbleChiralityBias = organism.tumbleChiralityBias;
  g.perceptorLightWeight = organism.perceptorLightWeight;
  g.eligibilityTicks = organism.eligibilityTicks;
  g.forgetTicks = organism.forgetTicks;
  g.handedness = organism.handedness;

  // The fruiting factory genes; the build order is read in this genome's locus ids.
  genome.fruiting = organism.fruiting;
  normaliseBuildOrder(genome);
  normaliseAxonSockets(genome);  // only a body whose axons were never seated
  normaliseSocketTypes(genome);  // build plans: every planned bond's socket is a junction
  seedStartingStores(genome);  // only loci never seeded (a body made without finalizeSpawn)
  return genome;
}

// --- Copy with entropy ----------------------------------------------------------------------

Genome copyGenomeWithEntropy(const Genome& source, Rng& rng, const GenomeCopyRates& rates,
                             const PlacentaPlan& placenta, GenomeCopyReport* report) {
  Genome copy = source;
  const float r = rates.jitter;

  OrganismGenes& g = copy.organism;
  g.peripheralStoreCapFactor = clampWalletCapFactor(jitterScale(g.peripheralStoreCapFactor, r, rng));
  g.hubStoreCapFactor = clampWalletCapFactor(jitterScale(g.hubStoreCapFactor, r, rng));
  g.tumbleRateFactor = jitterScale(g.tumbleRateFactor, r, rng);
  g.tumbleTurnFactor = jitterScale(g.tumbleTurnFactor, r, rng);
  // Signed, gen-0 value 0: additive copy error (a multiplicative one would hold it at 0).
  g.tumbleChiralityBias = std::clamp(jitterSigned(g.tumbleChiralityBias, r, rng),
                                     -kTumbleChiralityBiasMax, kTumbleChiralityBiasMax);
  g.perceptorLightWeight = clamp01f(jitterScale(g.perceptorLightWeight, r, rng));
  g.eligibilityTicks = std::max(1.0f, jitterScale(g.eligibilityTicks, r, rng));
  g.forgetTicks = std::max(1.0f, jitterScale(g.forgetTicks, r, rng));

  for (LocusGenes& locus : copy.loci) {
    jitterLocusGenes(locus, r, rng);
  }
  for (AxonGenes& a : copy.axons) {
    jitterAxonGenes(a, r, rng);
  }
  // Bone genes (each axon's bone; before 2026-11-26 one record per bone, drawn here).
  for (AxonGenes& a : copy.axons) {
    a.boneRestLength = jitterScale(a.boneRestLength, r, rng);
    a.boneAngle = r > 0.0f ? normalizeAngle(jitterSigned(a.boneAngle, r, rng)) : a.boneAngle;
  }

  // Handedness (D67): a discrete gene, copied exactly unless its rare mutation event fires (one
  // chance per copy at the structural rate, kMisalignmentRate = kEntropyRate by default). Drawn
  // here, before the structural errors (2026-11-27 (e); it was the last draw), so every seating in
  // the copy uses the child's hand, not the parent's. The draw count is unchanged; every draw from
  // the structural errors on comes one draw later in the stream than before.
  if (rates.structural > 0.0f && rng.chance(rates.structural)) {
    g.handedness = g.handedness == Handedness::Right ? Handedness::Left : Handedness::Right;
  }
  // Structural errors, seated in the child's hand, with the factory's placenta in the planned
  // layout when its position is known (natural births).
  applyStructuralErrors(copy, rates.structural, rng, placenta);
  normaliseAxonSockets(copy);  // ends the genome left unseated (no draws)
  normaliseSocketTypes(copy);  // build plans: every planned bond's socket is a junction (no draws)
  copyFruitingGenes(copy, rates, rng);
  // Socket types (D71): one draw per socket per cell at the structural rate, appended after every
  // other draw of the copy (the loci in genome order, then the placenta's cell), so no other
  // gene's draw moved when they were added. None at rate 0.
  if (rates.structural > 0.0f) {
    int flips = 0;
    for (LocusGenes& locus : copy.loci) {
      flips += copySocketTypes(locus.socketTypes, rates.structural, rng);
    }
    flips += copySocketTypes(copy.fruiting.placenta.cell.socketTypes, rates.structural, rng);
    if (report != nullptr) {
      report->socketTypeFlips += flips;
    }
    // A mutated junction migrates to the nearest socket with room, or its bond fails (D72, (g); no
    // draws).
    if (flips > 0) {
      reseatMutatedJunctions(copy, placenta, report);
    }
  }
  // Grace genes (D95, 2026-11-27): positive, so multiplicative jitter, one draw per axon gene
  // (the plan axons in genome order, then the cord's and the placenta's feed axon), appended after
  // every other draw of the copy so no other gene's draw moved. None at rate 0.
  for (AxonGenes& a : copy.axons) {
    a.upkeepGraceGene = std::max(0.0f, jitterScale(a.upkeepGraceGene, r, rng));
  }
  copy.fruiting.cord.axon.upkeepGraceGene =
      std::max(0.0f, jitterScale(copy.fruiting.cord.axon.upkeepGraceGene, r, rng));
  copy.fruiting.placenta.feedAxon.upkeepGraceGene =
      std::max(0.0f, jitterScale(copy.fruiting.placenta.feedAxon.upkeepGraceGene, r, rng));
  return copy;
}

bool duplicateGenomeLocus(Genome& genome, std::uint32_t sourceId, Rng& rng,
                          const PlacentaPlan& placenta) {
  return duplicateLocus(genome, sourceId, rng, placenta);
}

bool insertGenomeLocus(Genome& genome, std::uint32_t sourceId, Rng& rng,
                       const PlacentaPlan& placenta) {
  return insertLocus(genome, sourceId, rng, placenta);
}

// --- Build ----------------------------------------------------------------------------------

BuildAttach planBuildAttach(const Genome& genome, std::uint32_t locusId,
                            const std::function<std::uint32_t(std::uint32_t)>& builtNode) {
  struct Edge {
    std::uint32_t otherLocus = 0;
    std::uint32_t other = 0;
    float refLength = 0.0f;
    float refTurn = 0.0f;  // other -> new, a turn from the frame
    float sumLength = 0.0f;
    float sumTurn = 0.0f;
    int count = 0;
  };
  std::vector<Edge> edges;
  for (const AxonGenes& genes : genome.axons) {
    const bool out = genes.srcLocusId == locusId;
    const bool in = genes.dstLocusId == locusId;
    if (out == in) {
      continue;
    }
    const std::uint32_t otherLocus = out ? genes.dstLocusId : genes.srcLocusId;
    const std::uint32_t other = builtNode(otherLocus);
    if (other == 0) {
      continue;
    }
    // Direction other -> new: an inbound gene (other -> new) as written, an outbound one turned.
    const float turn = in ? genes.boneAngle : normalizeAngle(genes.boneAngle + kHalfTurn);
    auto it = std::find_if(edges.begin(), edges.end(),
                           [&](const Edge& e) { return e.other == other; });
    if (it == edges.end()) {
      edges.push_back({otherLocus, other, genes.boneRestLength, turn, 0.0f, 0.0f, 0});
      it = edges.end() - 1;
    }
    float d = normalizeAngle(turn - it->refTurn);
    if (std::fabs(d) < kBoneAngleSnapRad) {
      d = 0.0f;
    }
    it->sumTurn += d;
    it->sumLength += genes.boneRestLength - it->refLength;
    ++it->count;
  }
  const Edge* chosen = nullptr;
  float chosenLength = 0.0f;
  for (const Edge& e : edges) {
    const float length = e.sumLength == 0.0f
                             ? e.refLength
                             : e.refLength + e.sumLength / static_cast<float>(e.count);
    if (chosen == nullptr || length < chosenLength) {
      chosen = &e;
      chosenLength = length;
    }
  }
  BuildAttach attach;
  if (chosen == nullptr) {
    return attach;
  }
  attach.found = true;
  attach.attachLocusId = chosen->otherLocus;
  attach.attachNodeId = chosen->other;
  attach.restLength = chosenLength;
  attach.turn = chosen->sumTurn == 0.0f
                    ? chosen->refTurn
                    : normalizeAngle(chosen->refTurn +
                                     chosen->sumTurn / static_cast<float>(chosen->count));
  return attach;
}

const StemLocusSpec* genomeLocus(const Genome& genome, std::uint32_t locusId) {
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    if (locus.nodeId == locusId) {
      return &locus;
    }
  }
  return nullptr;
}

const LocusGenes* genomeLocusGenes(const Genome& genome, std::uint32_t locusId) {
  for (const LocusGenes& locus : genome.loci) {
    if (locus.locusId == locusId) {
      return &locus;
    }
  }
  return nullptr;
}

SkeletonNode buildCell(const Genome& genome, const StemLocusSpec& locus, std::uint32_t nodeId) {
  SkeletonNode node;
  node.id = nodeId;
  node.neuron = locus.type;
  node.alive = true;
  if (const LocusGenes* genes = genomeLocusGenes(genome, locus.nodeId)) {
    node.activationBias = genes->activationBias;
    node.stemStateFuelWeight = genes->stemStateFuelWeight;
    node.tasteRadiusFactor = genes->tasteRadiusFactor;
    node.senseConeDirection = genes->senseConeDirection;
    node.senseConeHalfAngle = genes->senseConeHalfAngle;
    node.senseConeRangeFactor = genes->senseConeRangeFactor;
    node.energyRegister = genes->energyRegister;
    node.socketTypes = genes->socketTypes;
    node.startingStoreGene = genes->startingStore;
  }
  return node;
}

NeuralAxon buildAxon(const AxonGenes& genes, std::uint32_t srcNodeId, std::uint32_t dstNodeId) {
  NeuralAxon axon = makeDevelopmentalAxon(srcNodeId, dstNodeId);
  axon.believeWeightGene = genes.believeWeightGene;
  axon.believeLearnRate = genes.believeLearnRate;
  axon.ruleA = genes.ruleA;
  axon.ruleB = genes.ruleB;
  axon.ruleC = genes.ruleC;
  axon.ruleD = genes.ruleD;
  axon.feedWeightGene = genes.feedWeightGene;
  axon.feedLearnRate = genes.feedLearnRate;
  axon.stpUse = genes.stpUse;
  axon.stpRecoveryTicks = genes.stpRecoveryTicks;
  axon.stpFacilitationTicks = genes.stpFacilitationTicks;
  axon.upkeepGraceGene = genes.upkeepGraceGene;
  axon.boneRestLength = genes.boneRestLength;
  axon.boneAngle = genes.boneAngle;
  axon.boneMuscle = genes.boneMuscle;
  axon.srcSocket = genes.srcSocket;
  axon.dstSocket = genes.dstSocket;
  // Learned state starts at the genes; short-term state at rest.
  axon.believeWeight = genes.believeWeightGene;
  axon.feedWeight = genes.feedWeightGene;
  resetAxonShortTermState(axon);
  return axon;
}

namespace {

RegisterTemplate anyPatternTemplate(float drive) {
  RegisterTemplate t;
  t.expected.fill(kPushAnyPatternExpectedSeed);
  t.width = kPushAnyPatternWidthSeed;
  t.drive.fill(drive);
  return t;
}

// Spawn jitter of a gen-0 template: the pattern and width as in a copy; the drives
// multiplicatively, so a drive seeded at 0 (an empty socket) stays exactly 0 and gen-0 does not
// fruit; in a copy it stays 0 unless its rare mutation event fires (copyDrive).
void jitterSeedTemplate(RegisterTemplate& t, Rng& rng) {
  const float rate = kChaosJitterRate;
  for (float& e : t.expected) {
    e = std::clamp(e + rng.range(-rate, rate) * kByteScale, 0.0f, kByteScale);
  }
  t.width = std::max(kMinTemplateWidth, jitterScale(t.width, rate, rng));
  for (float& d : t.drive) {
    d = clamp01f(jitterScale(d, rate, rng));
  }
}

// The cell type a socket of this cell sends to (its first outbound axon there to a live cell).
NeuronType outboundTypeAt(const Organism& organism, const SkeletonNode& node, std::uint8_t socket) {
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.srcNodeId != node.id || axon.srcSocket != socket || axon.uncappedNodeId != 0) {
      continue;
    }
    const SkeletonNode* dst = organism.findNode(axon.dstNodeId);
    if (dst != nullptr && dst->alive) {
      return dst->neuron;
    }
  }
  return NeuronType::None;
}

bool hasOutboundAt(const Organism& organism, const SkeletonNode& node, std::uint8_t socket) {
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.srcNodeId == node.id && axon.srcSocket == socket && axon.uncappedNodeId == 0) {
      const SkeletonNode* dst = organism.findNode(axon.dstNodeId);
      if (dst != nullptr && dst->alive) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace

float gen0SenseConeDirection(const Organism& organism, const SkeletonNode& node) {
  // Paul (D94): "the perceptor looks at the placenta when it is built". A child is built from
  // its mouth, which sits at the placenta with its forward axis (socket 0) toward it, one bond
  // (a nominal bone, as gestation places the first cell) away. From the body's own bone
  // geometry: the cell's position is its bone from the mouth; the placenta is one bond forward
  // of the mouth; the seed is the direction from the cell to the placenta, as a turn from the
  // body's forward axis. (For the gen-0 kite's perceptor that is pi/8, 22.5 degrees east of
  // forward.) The mouth, and a cell with no bone from the mouth, look forward.
  const SkeletonNode* mouth = nullptr;
  for (const SkeletonNode& n : organism.nodes) {
    if (n.alive && n.neuron == NeuronType::Mouth) {
      mouth = &n;
      break;
    }
  }
  if (mouth == nullptr || mouth->id == node.id) {
    return 0.0f;
  }
  const float forward = hubSocketAngleRad(0.0f, 0);
  const float bond = nominalBoneLength(kWorldCellSize);
  const float placentaX = std::sin(forward) * bond;
  const float placentaZ = std::cos(forward) * bond;
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.srcNodeId != mouth->id || axon.dstNodeId != node.id || axon.uncappedNodeId != 0 ||
        axon.boneRestLength <= 0.0f) {
      continue;
    }
    const float cellX = std::sin(axon.boneAngle) * axon.boneRestLength;
    const float cellZ = std::cos(axon.boneAngle) * axon.boneRestLength;
    return normalizeAngle(std::atan2(placentaX - cellX, placentaZ - cellZ));
  }
  return 0.0f;
}

void seedGen0CellGenes(const Organism& organism, SkeletonNode& node, Rng& rng) {
  // Gen-0 seed only (authored starting values, D57); evolution moves every one of them from here.
  // The routing is written by socket: the seed reads which cell type each socket sends to.
  float fuelWeight = kStemStateFuelWeightSeed;
  std::vector<RegisterTemplate> seeds;
  const auto typedRouting = [&](auto driveForType) {
    RegisterTemplate t = anyPatternTemplate(kPushEmptySocketDriveSeed);
    for (std::uint8_t s = 0; s < kRegisterSocketCount; ++s) {
      t.drive[s] = driveForType(outboundTypeAt(organism, node, s));
    }
    return t;
  };
  switch (node.neuron) {
    case NeuronType::Mouth:
      seeds.push_back(typedRouting([](NeuronType type) {
        switch (type) {
          case NeuronType::Computer:
            return kPushMouthDriveToComputerSeed;
          case NeuronType::Perceptor:
            return kPushMouthDriveToPerceptorSeed;
          case NeuronType::Actuator:
            return kPushMouthDriveToActuatorSeed;
          default:
            return kPushEmptySocketDriveSeed;
        }
      }));
      break;
    case NeuronType::Perceptor:
      fuelWeight = kStemStateFuelWeightSeedPerceptor;
      [[fallthrough]];
    case NeuronType::Actuator:
      seeds.push_back(typedRouting([](NeuronType type) {
        return type == NeuronType::Computer ? kPushPeripheralDriveToComputerSeed
                                            : kPushEmptySocketDriveSeed;
      }));
      break;
    case NeuronType::Computer: {
      RegisterTemplate hungry;
      RegisterTemplate full;
      hungry.expected.fill(kPushComputerHungryExpectedSeed);
      full.expected.fill(kPushComputerFullExpectedSeed);
      hungry.expected[kRegisterOwnSlot] = kPushComputerOwnExpectedSeed;
      full.expected[kRegisterOwnSlot] = kPushComputerOwnExpectedSeed;
      hungry.width = kPushComputerWidthSeed;
      full.width = kPushComputerWidthSeed;
      for (std::uint8_t s = 0; s < kRegisterSocketCount; ++s) {
        const bool wired = hasOutboundAt(organism, node, s);
        hungry.drive[s] = wired ? kPushComputerHungryDriveSeed : kPushEmptySocketDriveSeed;
        full.drive[s] = wired ? kPushComputerFullDriveSeed : kPushEmptySocketDriveSeed;
      }
      seeds.push_back(hungry);
      seeds.push_back(full);
      break;
    }
    default:
      break;
  }
  // Socket types (D71, gen-0 seed, no draws): a socket holding a bond (any axon end of the cell)
  // is a junction; the computer's kComputerBudSiteSocketSeed is its bud site unless a bond holds
  // it; every other socket keeps the type its factory built it with (since 2026-11-27 the gen-0
  // kite's genome, which gives the actuator its flagellum on socket 4; all vents for a body made
  // without a genome).
  if (node.neuron == NeuronType::Computer && kComputerBudSiteSocketSeed < kRegisterSocketCount) {
    node.socketTypes[kComputerBudSiteSocketSeed] = SocketType::BudSite;
  }
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.srcNodeId == axon.dstNodeId) {
      continue;
    }
    if (axon.srcNodeId == node.id && axon.srcSocket < kRegisterSocketCount) {
      node.socketTypes[axon.srcSocket] = SocketType::Junction;
    }
    if (axon.dstNodeId == node.id && axon.dstSocket < kRegisterSocketCount) {
      node.socketTypes[axon.dstSocket] = SocketType::Junction;
    }
  }
  node.stemStateFuelWeight = clamp01f(chaosJitterFloat(fuelWeight, rng));
  node.tasteRadiusFactor = std::max(0.0f, chaosJitterFloat(kStemTasteRadiusSeedFactor, rng));
  // Sense cone (D94): the seeds of LocusGenes (Genome.hpp), jittered as the copy jitters them;
  // the direction looks at where the cell's placenta is built (gen0SenseConeDirection).
  node.senseConeDirection = normalizeAngle(gen0SenseConeDirection(organism, node) +
                                           rng.range(-kSignedGeneJitter, kSignedGeneJitter));
  node.senseConeHalfAngle =
      std::clamp(chaosJitterFloat(kPerceptorFocusHalfAngle, rng), 0.0f, 3.14159265f);
  node.senseConeRangeFactor = std::max(
      0.0f, chaosJitterFloat(senseConeRangeSeedFactor(kPerceptorFocusHalfAngle), rng));
  node.energyRegister.templates.clear();
  for (RegisterTemplate& t : seeds) {
    jitterSeedTemplate(t, rng);
    node.energyRegister.templates.push_back(t);
  }
}

LocusGenes placentaCellGenesAtSeed() {
  // The computer's hungry / full pair (its gen-0 patterns and widths). Drives (Paul, Question 12,
  // 2026-11-27): the convention of every gen-0 cell, a socket with no outbound axon at seed time
  // seeds kPushEmptySocketDriveSeed (0). At seed time (when it is built) a placenta's only axon is
  // its cord, which runs into it (hub -> placenta), so every drive seeds 0; a drive on the cord's
  // socket would move nothing anyway (no outbound axon there, and the socket is not empty). Before,
  // the hungry template drove all 8 sockets at 1.0, so a placenta pushed its store into sacs on its
  // empty sockets and every placenta fruited (2026-11-27 (c)). Unjittered.
  LocusGenes genes;
  RegisterTemplate hungry;
  RegisterTemplate full;
  hungry.expected.fill(kPushComputerHungryExpectedSeed);
  full.expected.fill(kPushComputerFullExpectedSeed);
  hungry.expected[kRegisterOwnSlot] = kPushComputerOwnExpectedSeed;
  full.expected[kRegisterOwnSlot] = kPushComputerOwnExpectedSeed;
  hungry.width = kPushComputerWidthSeed;
  full.width = kPushComputerWidthSeed;
  hungry.drive.fill(kPushEmptySocketDriveSeed);
  full.drive.fill(kPushEmptySocketDriveSeed);
  genes.energyRegister.templates.push_back(hungry);
  genes.energyRegister.templates.push_back(full);
  return genes;
}

void normaliseAxonSockets(Genome& genome) {
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    const std::uint32_t id = locus.nodeId;
    std::vector<std::pair<std::uint32_t, std::uint8_t>> held;  // neighbour -> socket
    bool taken[kWorldHubSocketCount] = {};
    for (AxonGenes& a : genome.axons) {
      if (a.srcLocusId == a.dstLocusId) {
        continue;
      }
      for (const bool src : {true, false}) {
        if ((src ? a.srcLocusId : a.dstLocusId) != id) {
          continue;
        }
        const std::uint32_t other = src ? a.dstLocusId : a.srcLocusId;
        std::uint8_t& socket = src ? a.srcSocket : a.dstSocket;
        const auto it = std::find_if(held.begin(), held.end(),
                                     [&](const auto& h) { return h.first == other; });
        if (it != held.end()) {
          socket = it->second;  // twins and reverse axons share the neighbour's socket
          continue;
        }
        if (socket >= kWorldHubSocketCount || taken[socket]) {
          const float direction =
              src ? a.boneAngle : normalizeAngle(a.boneAngle + kHalfTurn);
          socket = nearestFreeSocket(direction, taken, genome.organism.handedness);
        }
        taken[socket] = true;
        held.emplace_back(other, socket);
      }
    }
  }
}

AxonGenes axonGenesAtSeed() {
  AxonGenes genes;
  genes.believeWeightGene = kBelieveWeightSeed;
  genes.believeLearnRate = kBelieveLearnRateSeed;
  genes.ruleA = kRuleASeed;
  genes.ruleB = kRuleBSeed;
  genes.ruleC = kRuleCSeed;
  genes.ruleD = kRuleDSeed;
  genes.feedWeightGene = kFeedWeightSeed;
  genes.feedLearnRate = kFeedLearnRateSeed;
  genes.stpUse = kAxonStpUseSeed;
  genes.stpRecoveryTicks = kAxonStpRecoveryTicksSeed;
  genes.stpFacilitationTicks = kAxonStpFacilitationTicksSeed;
  genes.upkeepGraceGene = 1.0f;  // D95 seed: the grace every axon had before
  return genes;
}

void normaliseBuildOrder(Genome& genome) {
  std::vector<std::uint32_t> order;
  order.reserve(genome.morphology.loci.size());
  for (std::uint32_t id : genome.fruiting.buildOrder) {
    if (genomeLocus(genome, id) != nullptr && !contains(order, id)) {
      order.push_back(id);
    }
  }
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    if (!contains(order, locus.nodeId)) {
      order.push_back(locus.nodeId);
    }
  }
  genome.fruiting.buildOrder = std::move(order);
}

void seedStartingStores(Genome& genome) {
  const bool unseeded = std::any_of(genome.loci.begin(), genome.loci.end(),
                                    [](const LocusGenes& l) { return l.startingStore < 0.0f; });
  if (!unseeded) {
    return;
  }
  // The old fixed endowment, water-filled across the genome's cells by capacity, as the factory
  // split it before the split was a gene. Used only here, as the gen-0 seed.
  Organism sizing = buildBodyFromGenome(genome);
  stem::endowOrganism(sizing, kParthenogenesisChildEndowmentBytes);
  for (LocusGenes& locus : genome.loci) {
    if (locus.startingStore >= 0.0f) {
      continue;
    }
    const SkeletonNode* cell = sizing.findNode(locus.locusId);
    locus.startingStore = cell != nullptr ? static_cast<float>(cell->store.size()) : 0.0f;
  }
}

void seedGen0FruitingGenes(Organism& organism) {
  organism.fruiting.buildOrder.clear();
  for (SkeletonNode& node : organism.nodes) {
    node.startingStoreGene = -1.0f;
    if (node.alive && node.neuron != NeuronType::None) {
      organism.fruiting.buildOrder.push_back(node.id);
    }
  }
  const Genome genome = extractGenome(organism);  // seeds every starting store
  for (const LocusGenes& locus : genome.loci) {
    if (SkeletonNode* node = organism.findNode(locus.locusId)) {
      node->startingStoreGene = locus.startingStore;
    }
  }
  // The placenta's gen-0 seed (Question 12 revisited with socket types, 2026-11-27 (e)): read off
  // the plan of the body's own fruiting from its computer's bud site (the first from the cord's
  // exit-socket gene upward). Junctions on the placenta's sockets toward its cord and toward the
  // child's first cell, the only cell it feeds (D89, 2026-11-27); the hungry template drives the
  // latter at the computer's hungry drive (1.0), every other drive 0; every other socket a vent
  // (no bud site). An empty junction moves nothing, so the feed socket carries nothing until the
  // first cell exists. A body with no bud site keeps
  // the unseeded placenta genes (every drive 0, every socket a vent).
  const SkeletonNode* hub = organism.findNode(organism.computerNodeId);
  if (hub == nullptr) {
    return;
  }
  int budSite = -1;
  for (std::size_t k = 0; k < kRegisterSocketCount && budSite < 0; ++k) {
    const std::size_t s = (organism.fruiting.cord.exitSocket + k) % kRegisterSocketCount;
    if (hub->socketTypes[s] == SocketType::BudSite) {
      budSite = static_cast<int>(s);
    }
  }
  if (budSite < 0) {
    return;
  }
  PlacentaSockets planned;
  if (!plannedPlacentaSockets(genome, static_cast<std::uint8_t>(budSite), planned)) {
    return;
  }
  LocusGenes& placenta = organism.fruiting.placenta.cell;
  placenta.socketTypes = kAllVents;
  if (planned.cord < kRegisterSocketCount) {
    placenta.socketTypes[planned.cord] = SocketType::Junction;
  }
  for (RegisterTemplate& t : placenta.energyRegister.templates) {
    t.drive.fill(kPushEmptySocketDriveSeed);
  }
  // The placenta feeds only the child's first cell (D89): one feed junction, driven.
  if (planned.feed < kRegisterSocketCount) {
    placenta.socketTypes[planned.feed] = SocketType::Junction;
    if (!placenta.energyRegister.templates.empty()) {
      placenta.energyRegister.templates.front().drive[planned.feed] = kPushComputerHungryDriveSeed;
    }
  }
}

void applyOrganismGenes(Organism& organism, const OrganismGenes& g) {
  organism.peripheralStoreCapFactor = g.peripheralStoreCapFactor;
  organism.hubStoreCapFactor = g.hubStoreCapFactor;
  organism.tumbleRateFactor = g.tumbleRateFactor;
  organism.tumbleTurnFactor = g.tumbleTurnFactor;
  organism.tumbleChiralityBias = g.tumbleChiralityBias;
  organism.perceptorLightWeight = g.perceptorLightWeight;
  organism.eligibilityTicks = g.eligibilityTicks;
  organism.forgetTicks = g.forgetTicks;
  organism.handedness = g.handedness;
}

Organism buildBodyFromGenome(const Genome& genome) {
  Organism body;
  body.alive = true;
  applyOrganismGenes(body, genome.organism);
  body.fruiting = genome.fruiting;
  body.stemAssembly.loci = genome.morphology.loci;  // bones are on the axons
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    body.nodes.push_back(buildCell(genome, locus, locus.nodeId));
    if (locus.type == NeuronType::Computer && body.computerNodeId == 0) {
      body.computerNodeId = locus.nodeId;
    }
  }
  for (const AxonGenes& genes : genome.axons) {
    body.addNeuralAxon(buildAxon(genes, genes.srcLocusId, genes.dstLocusId));  // twins: one each
  }
  body.rootNodeId = body.computerNodeId;
  for (const SkeletonNode& node : body.nodes) {
    if (node.neuron == NeuronType::Mouth) {
      body.rootNodeId = node.id;
      break;
    }
  }
  if (body.rootNodeId == 0 && !body.nodes.empty()) {
    body.rootNodeId = body.nodes.front().id;
  }
  return body;
}

}  // namespace evolab
