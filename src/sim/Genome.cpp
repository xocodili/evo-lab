#include "sim/Genome.hpp"

#include "sim/CellConstants.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Organism.hpp"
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

// --- Energy register genes ------------------------------------------------------------------

// Copy error of one gate slot: the preferred byte moves additively by up to the rate of the
// template scale, the width multiplicatively; sign and bias are signed genes (additive).
void jitterGateSlot(GateSlot& slot, float rate, Rng& rng) {
  if (rate <= 0.0f) {
    return;
  }
  slot.preferred =
      std::clamp(slot.preferred + rng.range(-rate, rate) * kGateByteScale, 0.0f, kGateByteScale);
  slot.width = std::max(1.0f, jitterScale(slot.width, rate, rng));
  slot.sign = std::clamp(jitterSigned(slot.sign, rate, rng), -1.0f, 1.0f);
  slot.bias = jitterSigned(slot.bias, rate, rng);
}

void jitterRegister(EnergyRegister& reg, float rate, Rng& rng) {
  for (GateTemplate& t : reg.templates) {
    jitterGateSlot(t.defaults, rate, rng);
    for (GateSlot& slot : t.slots) {
      jitterGateSlot(slot, rate, rng);
    }
  }
}

// Structural copy errors of the template stack (each template of the source has one chance):
// deletion (never the last template), duplication, insertion of a novel template (a copy whose
// preferred bytes are redrawn over the template scale) and copy (gene conversion: the template
// is overwritten by another template of the same stack). No ceiling: every template's slots pay
// upkeep, so a longer stack costs more to keep.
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
  const std::vector<GateTemplate> source = reg.templates;
  const std::size_t n = source.size();
  std::vector<GateTemplate> out;
  for (std::size_t i = 0; i < n; ++i) {
    const GateTemplate& t = source[i];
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
        GateTemplate novel = t;
        novel.defaults.preferred = rng.range(0.0f, kGateByteScale);
        for (GateSlot& slot : novel.slots) {
          slot.preferred = rng.range(0.0f, kGateByteScale);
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

// Every register in the genome: drop the slots on one neighbour locus.
void eraseSlotsFor(Genome& genome, std::uint32_t neighbourId) {
  for (LocusGenes& locus : genome.loci) {
    for (GateTemplate& t : locus.energyRegister.templates) {
      t.slots.erase(std::remove_if(t.slots.begin(), t.slots.end(),
                                   [&](const GateSlot& g) { return g.neighbourId == neighbourId; }),
                    t.slots.end());
    }
  }
}

// Every register in the genome: a slot on `sourceId` gains a twin on `copyId` (a duplicated
// locus repeats the source's wiring, so its neighbours hold a slot for it as for the source).
void twinSlotsFor(Genome& genome, std::uint32_t sourceId, std::uint32_t copyId) {
  for (LocusGenes& locus : genome.loci) {
    for (GateTemplate& t : locus.energyRegister.templates) {
      const std::size_t count = t.slots.size();
      for (std::size_t k = 0; k < count; ++k) {
        if (t.slots[k].neighbourId == sourceId) {
          GateSlot twin = t.slots[k];
          twin.neighbourId = copyId;
          t.slots.push_back(twin);
        }
      }
    }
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

float bindOffset(const StemBindRecord& bind) {
  return hubSocketAngleRad(0.0f, bind.hubSlot);
}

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
  eraseSlotsFor(genome, id);

  // Bones: the deleted locus's neighbours are bridged to one anchor (its own parent if it has
  // one, else its first child), so the body stays one piece. Bridged bones keep their angle as a
  // chain offset.
  std::uint32_t anchor = 0;
  for (const StemChainRecord& c : genome.morphology.chains) {
    if (c.childNodeId == id) {
      anchor = c.parentNodeId;
      break;
    }
  }
  if (anchor == 0) {
    for (const StemBindRecord& b : genome.morphology.binds) {
      if (b.peripheralNodeId == id) {
        anchor = b.hubNodeId;
        break;
      }
    }
  }
  std::vector<StemChainRecord> bridged;
  for (const StemChainRecord& c : genome.morphology.chains) {
    if (c.parentNodeId == id) {
      bridged.push_back(c);
    }
  }
  for (const StemBindRecord& b : genome.morphology.binds) {
    if (b.hubNodeId == id) {
      StemChainRecord c;
      c.parentNodeId = b.hubNodeId;
      c.childNodeId = b.peripheralNodeId;
      c.segmentAngleOffset = bindOffset(b);
      c.restLength = b.restLength;
      c.muscleBundle = b.muscleBundle;
      bridged.push_back(c);
    }
  }
  auto& chains = genome.morphology.chains;
  chains.erase(std::remove_if(chains.begin(), chains.end(),
                              [id](const StemChainRecord& c) {
                                return c.parentNodeId == id || c.childNodeId == id;
                              }),
               chains.end());
  auto& binds = genome.morphology.binds;
  binds.erase(std::remove_if(binds.begin(), binds.end(),
                             [id](const StemBindRecord& b) {
                               return b.hubNodeId == id || b.peripheralNodeId == id;
                             }),
              binds.end());
  if (anchor == 0 && !bridged.empty()) {
    anchor = bridged.front().childNodeId;
  }
  for (StemChainRecord c : bridged) {
    if (c.childNodeId == anchor) {
      continue;
    }
    c.parentNodeId = anchor;
    chains.push_back(c);
  }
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

  // A bone where the source hangs, now holding the copy too (slightly off the source's angle);
  // a source that hangs from nothing holds its copy itself.
  StemChainRecord bone;
  bool placed = false;
  for (const StemChainRecord& c : genome.morphology.chains) {
    if (c.childNodeId == sourceId) {
      bone = c;
      placed = true;
      break;
    }
  }
  if (!placed) {
    for (const StemBindRecord& b : genome.morphology.binds) {
      if (b.peripheralNodeId == sourceId) {
        bone.parentNodeId = b.hubNodeId;
        bone.segmentAngleOffset = bindOffset(b);
        bone.restLength = b.restLength;
        bone.muscleBundle = b.muscleBundle;
        placed = true;
        break;
      }
    }
  }
  if (!placed) {
    bone.parentNodeId = sourceId;
    bone.segmentAngleOffset = 0.0f;
    bone.restLength = 0.0f;
    bone.muscleBundle = true;
    for (const StemChainRecord& c : genome.morphology.chains) {
      if (c.parentNodeId == sourceId) {
        bone.restLength = c.restLength;
        bone.muscleBundle = c.muscleBundle;
        break;
      }
    }
  }
  bone.childNodeId = newId;
  bone.segmentAngleOffset = normalizeAngle(
      bone.segmentAngleOffset + rng.range(-kDuplicateBoneAngleJitter, kDuplicateBoneAngleJitter));

  // The copy repeats the source's wiring.
  const std::size_t axonCount = genome.axons.size();
  for (std::size_t i = 0; i < axonCount && genome.axons.size() < kOrganismAxonCeiling; ++i) {
    const AxonGenes axon = genome.axons[i];
    if (axon.srcLocusId == sourceId) {
      AxonGenes copy = axon;
      copy.srcLocusId = newId;
      genome.axons.push_back(copy);
    }
    if (axon.dstLocusId == sourceId && genome.axons.size() < kOrganismAxonCeiling) {
      AxonGenes copy = axon;
      copy.dstLocusId = newId;
      genome.axons.push_back(copy);
    }
  }
  twinSlotsFor(genome, sourceId, newId);
  genome.morphology.loci.push_back(copySpec);
  genome.loci.push_back(copyGenes);
  genome.morphology.chains.push_back(bone);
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
  remapRegisterSlots(genes.energyRegister, {});  // no axons yet: no neighbour slots
  StemChainRecord bone;
  bone.parentNodeId = sourceId;
  bone.childNodeId = newId;
  bone.segmentAngleOffset = rng.range(-kDuplicateBoneAngleJitter, kDuplicateBoneAngleJitter);
  bone.muscleBundle = true;
  genome.morphology.loci.push_back({newId, type});
  genome.loci.push_back(genes);
  genome.morphology.chains.push_back(bone);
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
      AxonGenes reversed = genome.axons[index];
      std::swap(reversed.srcLocusId, reversed.dstLocusId);
      const bool exists = std::any_of(genome.axons.begin(), genome.axons.end(),
                                      [&](const AxonGenes& a) {
                                        return a.srcLocusId == reversed.srcLocusId &&
                                               a.dstLocusId == reversed.dstLocusId;
                                      });
      if (!exists) {
        genome.axons.push_back(reversed);
      }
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
  // Per-cell genes; register slots only on neighbours that are part of this genome.
  std::unordered_map<std::uint32_t, std::uint32_t> inGenome;
  for (std::uint32_t id : ids) {
    inGenome[id] = id;
  }
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    const SkeletonNode* node = organism.findNode(locus.nodeId);
    LocusGenes genes;
    genes.locusId = locus.nodeId;
    genes.activationBias = node->activationBias;
    genes.stemStateFuelWeight = node->stemStateFuelWeight;
    genes.tasteRadiusFactor = node->tasteRadiusFactor;
    genes.energyRegister = node->energyRegister;
    remapRegisterSlots(genes.energyRegister, inGenome);
    genome.loci.push_back(std::move(genes));
  }

  for (const SkeletonLink& link : organism.links) {
    if (ids.count(link.parentNodeId) == 0 || ids.count(link.childNodeId) == 0) {
      continue;
    }
    const StemBindRecord* bind = nullptr;
    for (const StemBindRecord& record : organism.stemAssembly.binds) {
      if (record.hubNodeId == link.parentNodeId && record.peripheralNodeId == link.childNodeId) {
        bind = &record;
        break;
      }
    }
    if (bind != nullptr) {
      StemBindRecord record = *bind;
      record.restLength = link.restLength;
      record.muscleBundle = link.muscleBundle;
      genome.morphology.binds.push_back(record);
      continue;
    }
    StemChainRecord record;
    record.parentNodeId = link.parentNodeId;
    record.childNodeId = link.childNodeId;
    record.segmentAngleOffset = normalizeAngle(link.jointAngle - organism.linkFrameYaw);
    record.restLength = link.restLength;
    record.muscleBundle = link.muscleBundle;
    genome.morphology.chains.push_back(record);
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
  g.pumpGain = organism.pumpGain;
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
  g.pumpGain = std::max(0.0f, jitterScale(g.pumpGain, r, rng));

  for (LocusGenes& locus : copy.loci) {
    locus.activationBias = clamp01f(jitterSigned(locus.activationBias, r, rng));
    locus.stemStateFuelWeight = clamp01f(jitterScale(locus.stemStateFuelWeight, r, rng));
    // Positive, so multiplicative; >= 0 is only an engineering guard.
    locus.tasteRadiusFactor = std::max(0.0f, jitterScale(locus.tasteRadiusFactor, r, rng));
    jitterRegister(locus.energyRegister, r, rng);
  }
  for (AxonGenes& a : copy.axons) {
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
  for (StemChainRecord& c : copy.morphology.chains) {
    c.restLength = jitterScale(c.restLength, r, rng);
    c.segmentAngleOffset = r > 0.0f ? normalizeAngle(jitterSigned(c.segmentAngleOffset, r, rng))
                                    : c.segmentAngleOffset;
  }
  for (StemBindRecord& b : copy.morphology.binds) {
    b.restLength = jitterScale(b.restLength, r, rng);
  }

  applyStructuralErrors(copy, rates.structural, rng);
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
    // Slots are keyed by locus ids here; a builder that gives cells other ids re-keys them.
    node.energyRegister = genes->energyRegister;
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
  // Learned state starts at the genes; short-term state at rest.
  axon.believeWeight = genes.believeWeightGene;
  axon.feedWeight = genes.feedWeightGene;
  resetAxonShortTermState(axon);
  return axon;
}

SkeletonLink buildBone(const StemBindRecord& record, float frameYaw) {
  SkeletonLink link;
  link.parentNodeId = record.hubNodeId;
  link.childNodeId = record.peripheralNodeId;
  link.restLength = record.restLength > 0.0f ? record.restLength : nominalBoneLength(kWorldCellSize);
  link.jointAngle = hubSocketAngleRad(frameYaw, record.hubSlot);
  link.energyEta = 0.0f;
  link.muscleBundle = record.muscleBundle;
  return link;
}

SkeletonLink buildBone(const StemChainRecord& record, float frameYaw) {
  SkeletonLink link;
  link.parentNodeId = record.parentNodeId;
  link.childNodeId = record.childNodeId;
  link.restLength = record.restLength > 0.0f ? record.restLength : nominalBoneLength(kWorldCellSize);
  link.jointAngle = normalizeAngle(frameYaw + record.segmentAngleOffset);
  link.energyEta = 0.0f;
  link.muscleBundle = record.muscleBundle;
  return link;
}

void remapRegisterSlots(EnergyRegister& reg,
                        const std::unordered_map<std::uint32_t, std::uint32_t>& idMap) {
  for (GateTemplate& t : reg.templates) {
    std::vector<GateSlot> kept;
    for (GateSlot slot : t.slots) {
      const auto it = idMap.find(slot.neighbourId);
      if (it != idMap.end()) {
        slot.neighbourId = it->second;
        kept.push_back(slot);
      }
    }
    t.slots = std::move(kept);
  }
}

namespace {

GateSlot seedSlot(float preferred, float width, float sign, float bias) {
  GateSlot slot;
  slot.preferred = preferred;
  slot.width = width;
  slot.sign = sign;
  slot.bias = bias;
  return slot;
}

}  // namespace

void seedGen0CellGenes(SkeletonNode& node, Rng& rng) {
  // Gen-0 seed only (authored starting values, approved by Paul 2026-11-25); evolution moves
  // every one of them from here.
  float fuelWeight = kStemStateFuelWeightSeed;
  std::vector<GateSlot> defaults;
  switch (node.neuron) {
    case NeuronType::Mouth:
      defaults.push_back(seedSlot(kGateMouthPreferredSeed, kGateMouthWidthSeed, kGateMouthSignSeed,
                                  kGateMouthBiasSeed));
      break;
    case NeuronType::Computer:
      defaults.push_back(seedSlot(kGateComputerFeedPreferredSeed, kGateComputerFeedWidthSeed,
                                  kGateComputerFeedSignSeed, kGateComputerFeedBiasSeed));
      defaults.push_back(seedSlot(kGateComputerStarvePreferredSeed, kGateComputerStarveWidthSeed,
                                  kGateComputerStarveSignSeed, kGateComputerStarveBiasSeed));
      break;
    case NeuronType::Perceptor:
      fuelWeight = kStemStateFuelWeightSeedPerceptor;
      defaults.push_back(seedSlot(kGatePerceptorPreferredSeed, kGatePerceptorWidthSeed,
                                  kGatePerceptorSignSeed, kGatePerceptorBiasSeed));
      break;
    case NeuronType::Actuator:
      defaults.push_back(seedSlot(kGateActuatorPreferredSeed, kGateActuatorWidthSeed,
                                  kGateActuatorSignSeed, kGateActuatorBiasSeed));
      break;
    default:
      break;
  }
  node.stemStateFuelWeight = clamp01f(chaosJitterFloat(fuelWeight, rng));
  node.tasteRadiusFactor = std::max(0.0f, chaosJitterFloat(kStemTasteRadiusSeedFactor, rng));
  node.energyRegister.templates.clear();
  for (const GateSlot& seed : defaults) {
    GateTemplate t;
    t.defaults = seed;
    jitterGateSlot(t.defaults, kChaosJitterRate, rng);
    node.energyRegister.templates.push_back(std::move(t));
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
  organism.pumpGain = g.pumpGain;
}

Organism buildBodyFromGenome(const Genome& genome) {
  Organism body;
  body.alive = true;
  applyOrganismGenes(body, genome.organism);
  body.stemAssembly = genome.morphology;
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    body.nodes.push_back(buildCell(genome, locus, locus.nodeId));
    if (locus.type == NeuronType::Computer && body.computerNodeId == 0) {
      body.computerNodeId = locus.nodeId;
    }
  }
  for (const StemChainRecord& record : genome.morphology.chains) {
    body.links.push_back(buildBone(record, body.linkFrameYaw));
  }
  for (const StemBindRecord& record : genome.morphology.binds) {
    body.links.push_back(buildBone(record, body.linkFrameYaw));
  }
  for (const AxonGenes& genes : genome.axons) {
    body.neuralAxons.push_back(buildAxon(genes, genes.srcLocusId, genes.dstLocusId));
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
