#include "sim/Genome.hpp"

#include "sim/AxonBones.hpp"
#include "sim/CellConstants.hpp"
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

// Copy error of one template: every expected value moves additively by up to the rate of the
// byte scale (kept on the scale), the width multiplicatively, and every drive additively by up to
// the rate (kept in [0, 1]), so a drive of 0 can move (a multiplicative error would hold it at 0).
void jitterTemplate(RegisterTemplate& t, float rate, Rng& rng) {
  if (rate <= 0.0f) {
    return;
  }
  for (float& e : t.expected) {
    e = std::clamp(e + rng.range(-rate, rate) * kByteScale, 0.0f, kByteScale);
  }
  t.width = std::max(kMinTemplateWidth, jitterScale(t.width, rate, rng));
  for (float& d : t.drive) {
    d = clamp01f(jitterSigned(d, rate, rng));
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

// Joint jitter of a duplicated / inserted bone (value of the retired pipeline, unchanged).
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

void duplicateLocus(Genome& genome, std::uint32_t sourceId, Rng& rng) {
  const StemLocusSpec* source = genomeLocus(genome, sourceId);
  const LocusGenes* sourceGenes = genomeLocusGenes(genome, sourceId);
  if (source == nullptr || sourceGenes == nullptr ||
      genome.morphology.loci.size() >= kOrganismCellCeiling) {
    return;
  }
  const std::uint32_t newId = maxLocusId(genome) + 1;
  const StemLocusSpec copySpec{newId, source->type};
  LocusGenes copyGenes = *sourceGenes;
  copyGenes.locusId = newId;

  // The copy repeats the source's wiring, and with it the source's bones, turned together by one
  // draw (the old duplicate bone's joint jitter), so it hangs beside the source.
  const float turn = rng.range(-kDuplicateBoneAngleJitter, kDuplicateBoneAngleJitter);
  const std::size_t axonCount = genome.axons.size();
  for (std::size_t i = 0; i < axonCount && genome.axons.size() < kOrganismAxonCeiling; ++i) {
    const AxonGenes axon = genome.axons[i];
    if (axon.srcLocusId == sourceId) {
      AxonGenes copy = axon;
      copy.srcLocusId = newId;
      copy.boneAngle = normalizeAngle(copy.boneAngle + turn);
      genome.axons.push_back(copy);
    }
    if (axon.dstLocusId == sourceId && genome.axons.size() < kOrganismAxonCeiling) {
      AxonGenes copy = axon;
      copy.dstLocusId = newId;
      copy.boneAngle = normalizeAngle(copy.boneAngle + turn);
      genome.axons.push_back(copy);
    }
  }
  // The copy's ends on its neighbours carry the source's sockets there; normaliseAxonSockets
  // moves them to the nearest free socket (each neighbour now has one more neighbour).
  genome.morphology.loci.push_back(copySpec);
  genome.loci.push_back(copyGenes);
}

void insertLocus(Genome& genome, std::uint32_t sourceId, Rng& rng) {
  const LocusGenes* sourceGenes = genomeLocusGenes(genome, sourceId);
  if (sourceGenes == nullptr || genome.morphology.loci.size() >= kOrganismCellCeiling) {
    return;
  }
  static constexpr NeuronType kPool[] = {NeuronType::Perceptor, NeuronType::Mouth,
                                         NeuronType::Computer, NeuronType::Actuator};
  const NeuronType type = kPool[rng.range(0, 3)];
  const std::uint32_t newId = maxLocusId(genome) + 1;
  LocusGenes genes = *sourceGenes;
  genes.locusId = newId;
  // Its bone is an axon (2026-11-26: bones are axons): one source -> new axon at the axon gene
  // seeds, a nominal muscle bone at the old inserted bone's joint jitter.
  AxonGenes bone = axonGenesAtSeed();
  bone.srcLocusId = sourceId;
  bone.dstLocusId = newId;
  bone.boneAngle = rng.range(-kDuplicateBoneAngleJitter, kDuplicateBoneAngleJitter);
  bone.boneMuscle = true;
  bone.srcSocket = kNoSocket;  // seated by normaliseAxonSockets
  bone.dstSocket = kNoSocket;
  genome.morphology.loci.push_back({newId, type});
  genome.loci.push_back(genes);
  if (genome.axons.size() < kOrganismAxonCeiling) {
    genome.axons.push_back(bone);
  }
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

void applyStructuralErrors(Genome& genome, float rate, Rng& rng) {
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
        duplicateLocus(genome, id, rng);
        break;
      case StructuralOp::Insertion:
        insertLocus(genome, id, rng);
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

}  // namespace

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
    genes.energyRegister = node->energyRegister;  // indexed by socket: nothing to re-key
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
  g.senseRadiusFactor = organism.senseRadiusFactor;
  g.tumbleRateFactor = organism.tumbleRateFactor;
  g.tumbleTurnFactor = organism.tumbleTurnFactor;
  g.tumbleChiralityBias = organism.tumbleChiralityBias;
  g.perceptorLightWeight = organism.perceptorLightWeight;
  g.eligibilityTicks = organism.eligibilityTicks;
  g.forgetTicks = organism.forgetTicks;

  // The fruiting factory genes; the build order is read in this genome's locus ids.
  genome.fruiting = organism.fruiting;
  normaliseBuildOrder(genome);
  normaliseAxonSockets(genome);  // only a body whose axons were never seated
  seedStartingStores(genome);  // only loci never seeded (a body made without finalizeSpawn)
  return genome;
}

// --- Copy with entropy ----------------------------------------------------------------------

Genome copyGenomeWithEntropy(const Genome& source, Rng& rng, const GenomeCopyRates& rates) {
  Genome copy = source;
  const float r = rates.jitter;

  OrganismGenes& g = copy.organism;
  g.peripheralStoreCapFactor = clampWalletCapFactor(jitterScale(g.peripheralStoreCapFactor, r, rng));
  g.hubStoreCapFactor = clampWalletCapFactor(jitterScale(g.hubStoreCapFactor, r, rng));
  g.senseRadiusFactor = jitterScale(g.senseRadiusFactor, r, rng);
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

  applyStructuralErrors(copy, rates.structural, rng);
  normaliseAxonSockets(copy);  // a duplicated or inserted locus's new ends (no draws)
  copyFruitingGenes(copy, rates, rng);
  return copy;
}

// --- Build ----------------------------------------------------------------------------------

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
    node.energyRegister = genes->energyRegister;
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
// fruit; a copy error later moves it additively (jitterTemplate).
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
  node.stemStateFuelWeight = clamp01f(chaosJitterFloat(fuelWeight, rng));
  node.tasteRadiusFactor = std::max(0.0f, chaosJitterFloat(kStemTasteRadiusSeedFactor, rng));
  node.energyRegister.templates.clear();
  for (RegisterTemplate& t : seeds) {
    jitterSeedTemplate(t, rng);
    node.energyRegister.templates.push_back(t);
  }
}

LocusGenes placentaCellGenesAtSeed() {
  // The computer's hungry / full pair (its gen-0 seeds), on every socket: the placenta feeds the
  // bud cells it is wired to while they read hungry and saves while they read full. Unjittered.
  LocusGenes genes;
  RegisterTemplate hungry;
  RegisterTemplate full;
  hungry.expected.fill(kPushComputerHungryExpectedSeed);
  full.expected.fill(kPushComputerFullExpectedSeed);
  hungry.expected[kRegisterOwnSlot] = kPushComputerOwnExpectedSeed;
  full.expected[kRegisterOwnSlot] = kPushComputerOwnExpectedSeed;
  hungry.width = kPushComputerWidthSeed;
  full.width = kPushComputerWidthSeed;
  hungry.drive.fill(kPushComputerHungryDriveSeed);
  full.drive.fill(kPushComputerFullDriveSeed);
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
          socket = nearestFreeSocket(direction, taken);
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
}

void applyOrganismGenes(Organism& organism, const OrganismGenes& g) {
  organism.peripheralStoreCapFactor = g.peripheralStoreCapFactor;
  organism.hubStoreCapFactor = g.hubStoreCapFactor;
  organism.senseRadiusFactor = g.senseRadiusFactor;
  organism.tumbleRateFactor = g.tumbleRateFactor;
  organism.tumbleTurnFactor = g.tumbleTurnFactor;
  organism.tumbleChiralityBias = g.tumbleChiralityBias;
  organism.perceptorLightWeight = g.perceptorLightWeight;
  organism.eligibilityTicks = g.eligibilityTicks;
  organism.forgetTicks = g.forgetTicks;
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
