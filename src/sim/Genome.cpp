#include "sim/Genome.hpp"

#include "sim/AxonBones.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/WorldBinding.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <set>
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

// The old numeric patterns (before D165) were on the signal-level scale, 0..kSignalLevelMax (64 levels,
// D60/D69).
constexpr float kByteScale = static_cast<float>(kSignalLevelMax);
// The field's byte scale (an energon byte's value, up to 255): the emission pattern's (D73).
constexpr float kFieldByteScale = 255.0f;
// The gen-0 register seeds in StemPhysicsConstants.hpp are written on the 8-level scale signals
// had before D60/D69 (0..kNeuronConfidenceMax = 7). They are carried over mechanically, times
// 63 / 7 = 9, so every old level b is the new level 9b and a gen-0 template matches the rescaled
// pattern exactly as it matched the old one (D68 seeds, nothing re-chosen). Drive seeds are written
// as drives in [0, 1] and become valve levels by rounding once where they are seeded (valveLevel,
// D116), not by this rescale.
constexpr float kLegacySeedLevelScale =
    static_cast<float>(kSignalLevelMax) / static_cast<float>(kNeuronConfidenceMax);
constexpr float levelSeed(float oldScaleValue) { return oldScaleValue * kLegacySeedLevelScale; }

}  // namespace

float valveDrive(std::uint8_t level) {
  return static_cast<float>(level) / static_cast<float>(kSignalLevelMax);
}

std::uint8_t valveLevel(float drive) {
  return static_cast<std::uint8_t>(
      std::lround(clamp01f(drive) * static_cast<float>(kSignalLevelMax)));
}

// --- Gene precision (D121) -------------------------------------------------------------------

std::string geneDecimalText(float x) {
  // No locale (QA 2026-11-29 minor 16): integers and std::to_chars only, the same text as before.
  char buf[96];
  const double a = std::fabs(static_cast<double>(x));
  // From 2^23 up a float is a whole number, so it is held to 6 decimals already: its "%.6f" text
  // (std::to_chars with a precision is printf's, in the C locale whatever the global locale).
  if (a >= 8388608.0) {
    const std::to_chars_result r = std::to_chars(buf, buf + sizeof buf, static_cast<double>(x),
                                                 std::chars_format::fixed, kGeneDecimalPlaces);
    return std::string(buf, r.ptr);
  }
  // |x| x 10^6 < 2^43 is exact in a double, so the rounding (ties away from zero) is exact.
  double scale = 1.0;
  for (int i = 0; i < kGeneDecimalPlaces; ++i) {
    scale *= 10.0;
  }
  const auto q = static_cast<unsigned long long>(std::round(a * scale));
  const auto unit = static_cast<unsigned long long>(scale);
  std::string text = std::signbit(x) ? "-" : "";
  char* end = std::to_chars(buf, buf + sizeof buf, q / unit).ptr;
  text.append(buf, end);
  text += '.';
  end = std::to_chars(buf, buf + sizeof buf, q % unit).ptr;
  text.append(static_cast<std::size_t>(kGeneDecimalPlaces) - static_cast<std::size_t>(end - buf),
              '0');
  text.append(buf, end);
  return text;
}

float geneTextToFloat(const std::string& text) {
  // The nearest float (round to nearest), as strtof in the C locale, without a locale.
  float value = 0.0f;
  std::from_chars(text.data(), text.data() + text.size(), value);
  return value;
}

float geneDecimal(float x) {
  if (!std::isfinite(x)) {
    return x;
  }
  return geneTextToFloat(geneDecimalText(x));
}

unsigned signalLayoutBits(const SignalLayout& layout) {
  unsigned total = 0;
  for (const std::uint8_t w : layout) {
    total += w;
  }
  return total;
}

bool signalLayoutValid(const SignalLayout& layout) {
  for (const std::uint8_t w : layout) {
    if (w > kSignalWordBits) {
      return false;
    }
  }
  return signalLayoutBits(layout) <= kSignalWordBits;
}

float axonBoreShare(const SignalLayout& layout) {
  return static_cast<float>(signalLayoutBits(layout)) / static_cast<float>(kSignalBits);
}

std::uint8_t senseThresholdSeed() {
  // kPushAnyPatternExpectedSeed (old 0..7 scale) on the level scale: 31.5, rounded once (32).
  return static_cast<std::uint8_t>(std::lround(levelSeed(kPushAnyPatternExpectedSeed)));
}

std::uint8_t patternFromLevel(float level, const SenseThresholds& thresholds) {
  const long l = std::lround(std::clamp(level, 0.0f, kByteScale));
  std::uint8_t bits = 0;
  for (std::size_t b = 0; b < kSignalBits; ++b) {
    const std::uint8_t threshold = b == static_cast<std::size_t>(SenseBit::Touch)
                                       ? senseThresholdSeed()
                                       : thresholds[senseThresholdSlot(b)];
    if (l > 0 && l >= static_cast<long>(threshold)) {
      bits = static_cast<std::uint8_t>(bits | (1u << b));
    }
  }
  return bits;
}

SenseLevels levelsFromBits(std::uint8_t bits) {
  SenseLevels levels{};
  for (std::size_t b = 0; b < kSignalBits; ++b) {
    levels[b] = ((bits >> b) & 1u) != 0 ? kSignalBitMask : std::uint8_t{0};  // 63 x bit
  }
  return levels;
}

std::uint8_t bitsFromLevels(const SenseLevels& levels) {
  std::uint8_t bits = 0;
  for (std::size_t b = 0; b < kSignalBits; ++b) {
    if (levels[b] > kSignalBitMask / 2u) {  // 32..63: the upper half of the 6-bit register
      bits = static_cast<std::uint8_t>(bits | (1u << b));
    }
  }
  return bits;
}

void setTemplateFromLevels(RegisterTemplate& t, const std::vector<float>& expected,
                           const std::vector<bool>& wired, const SenseThresholds& thresholds) {
  t.expected.assign(expected.size(), SenseLevels{});
  t.care.assign(expected.size(), SenseLevels{});
  for (std::size_t i = 0; i < expected.size(); ++i) {
    if (i < wired.size() && wired[i]) {
      t.expected[i] = levelsFromBits(patternFromLevel(expected[i], thresholds));
      t.care[i] = levelsFromBits(kSignalBitMask);  // D202: care 63 on every sense
    }
  }
}

std::vector<bool> genomeWiredSlots(const Genome& genome, std::uint32_t locusId, std::size_t slots) {
  std::vector<bool> wired(slots, locusId == 0);
  if (slots > 0) {
    wired[kRegisterOwnSlot] = true;
  }
  for (const AxonGenes& a : genome.axons) {
    if (locusId != 0 && a.dstLocusId == locusId && a.srcLocusId != 0 &&
        a.srcLocusId != a.dstLocusId && 1u + a.dstSocket < slots) {
      wired[1u + a.dstSocket] = true;
    }
  }
  return wired;
}

std::uint8_t copyCareLevel(std::uint8_t level, float rate, Rng& rng) {
  // PROVISIONAL graded care (D202 question 5): the level jitter, as an expected level. (A yes/no
  // care would flip here instead: 63 - level on the same one draw.)
  return jitterLevel(level, rate, rng);
}

std::uint8_t flipBits(std::uint8_t bits, float rate, Rng& rng) {
  if (rate <= 0.0f) {
    return bits;
  }
  for (std::size_t b = 0; b < kSignalBits; ++b) {
    if (rng.unit() < rate) {
      bits = static_cast<std::uint8_t>(bits ^ (1u << b));
    }
  }
  return bits;
}

namespace {

void hold(float& x) { x = geneDecimal(x); }

void holdTemplate(RegisterTemplate& t) {
  auto& [expected, care, drive, emission] = t;  // exact field count
  (void)expected;                                // levels: integer genes (D202)
  (void)care;
  (void)drive;                                  // levels: integer genes (D116)
  for (float& e : emission) {
    hold(e);
  }
}

void holdRegister(EnergyRegister& reg) {
  auto& [templates] = reg;  // exact field count
  for (RegisterTemplate& t : templates) {
    holdTemplate(t);
  }
}

void holdLocus(LocusGenes& l) {
  auto& [locusId, activationBias, tasteRadiusFactor, senseConeDirection, senseConeHalfAngle,
         senseConeRangeFactor, energyRegister, socketTypes, startingStore, biteBytes,
         cellGraceGene, selfWeight, senseThresholds, storeCeiling] = l;  // exact field count
  (void)locusId;
  (void)socketTypes;
  (void)senseThresholds;  // levels: integer genes (D165)
  for (float* x : {&activationBias, &tasteRadiusFactor, &senseConeDirection,
                   &senseConeHalfAngle, &senseConeRangeFactor, &startingStore, &biteBytes,
                   &cellGraceGene, &selfWeight, &storeCeiling}) {
    hold(*x);
  }
  holdRegister(energyRegister);
}

void holdAxon(AxonGenes& a) {
  auto& [src, dst, believeWeightGene, believeLearnRate, ruleA, ruleB, ruleC, ruleD,
         feedWeightGene, feedLearnRate, upkeepGraceGene, boneRestLength, boneMuscle, srcSocket,
         dstSocket, layout, growthShare] = a;  // exact field count
  (void)src;
  (void)dst;
  (void)boneMuscle;
  (void)srcSocket;
  (void)dstSocket;
  (void)layout;       // widths: integer genes (D202)
  (void)growthShare;  // a level: an integer gene (D207)
  for (float* x : {&believeWeightGene, &believeLearnRate, &ruleA, &ruleB, &ruleC, &ruleD,
                   &feedWeightGene, &feedLearnRate, &upkeepGraceGene, &boneRestLength}) {
    hold(*x);
  }
}

void holdOrganism(OrganismGenes& g) {
  auto& [peripheralStoreCapFactor, hubStoreCapFactor, tumbleRateFactor, tumbleTurnFactor,
         tumbleChiralityBias, perceptorLightWeight, eligibilityTicks, forgetTicks, handedness] =
      g;  // exact field count
  (void)handedness;
  for (float* x : {&peripheralStoreCapFactor, &hubStoreCapFactor, &tumbleRateFactor,
                   &tumbleTurnFactor, &tumbleChiralityBias, &perceptorLightWeight,
                   &eligibilityTicks, &forgetTicks}) {
    hold(*x);
  }
}

void holdFruiting(FruitingGenes& f) {
  auto& [join, placenta, buildOrder] = f;  // exact field counts
  auto& [exitSocket, joinAxon] = join;
  auto& [storeCapacity, cell, cordAxon, headStrand] = placenta;
  (void)headStrand;  // an integer gene
  (void)buildOrder;
  (void)exitSocket;
  holdAxon(joinAxon);
  hold(storeCapacity);
  holdLocus(cell);
  holdAxon(cordAxon);
}

void holdRecords(StemAssemblyPlan& plan) {
  auto& [loci, binds, chains] = plan;  // exact field count
  (void)loci;
  for (StemBindRecord& r : binds) {
    auto& [hub, peripheral, hubSlot, face, restLength, muscle] = r;  // exact field count
    (void)hub;
    (void)peripheral;
    (void)hubSlot;
    (void)face;
    (void)muscle;
    hold(restLength);
  }
  for (StemChainRecord& r : chains) {
    auto& [parent, child, angle, restLength, muscle] = r;  // exact field count
    (void)parent;
    (void)child;
    (void)muscle;
    hold(angle);
    hold(restLength);
  }
}

}  // namespace

void holdGeneDecimals(Genome& genome) {
  auto& [morphology, loci, axons, organism, fruiting, lineage, program] = genome;  // exact field count
  (void)lineage;  // integers, not real genes (D129)
  for (build::Instruction& in : program) {
    hold(in.value);  // D173: SET, ADD and GE values are real genes
  }
  holdRecords(morphology);
  for (LocusGenes& l : loci) {
    holdLocus(l);
  }
  for (AxonGenes& a : axons) {
    holdAxon(a);
  }
  holdOrganism(organism);
  holdFruiting(fruiting);
}

void holdBodyGeneDecimals(Organism& organism) {
  // The body's genes are the fields extractGenome reads (and buildBodyFromGenome writes).
  for (SkeletonNode& n : organism.nodes) {
    for (float* x : {&n.activationBias, &n.tasteRadiusFactor,
                     &n.senseConeDirection, &n.senseConeHalfAngle, &n.senseConeRangeFactor,
                     &n.startingStoreGene, &n.biteBytesGene, &n.cellGraceGene,
                     &n.selfWeight}) {
      hold(*x);
    }
    holdRegister(n.energyRegister);
  }
  for (NeuralAxon& a : organism.neuralAxons) {
    for (float* x : {&a.believeWeightGene, &a.believeLearnRate, &a.ruleA, &a.ruleB, &a.ruleC,
                     &a.ruleD, &a.feedWeightGene, &a.feedLearnRate, &a.upkeepGraceGene,
                     &a.boneRestLength, &a.boneReach}) {
      hold(*x);  // its bone's direction is no gene (D185): its socket's, not held
    }
    // A spawned axon's learned weights start at its genes, as a built axon's do (buildAxon).
    a.believeWeight = a.believeWeightGene;
    a.feedWeight = a.feedWeightGene;
  }
  for (float* x : {&organism.peripheralStoreCapFactor, &organism.hubStoreCapFactor,
                   &organism.tumbleRateFactor, &organism.tumbleTurnFactor,
                   &organism.tumbleChiralityBias, &organism.perceptorLightWeight,
                   &organism.eligibilityTicks, &organism.forgetTicks}) {
    hold(*x);
  }
  holdFruiting(organism.fruiting);
  holdRecords(organism.stemAssembly);
}

namespace {

// Fold a value back into [lo, hi] by reflection at both ends.
float reflectInto(float x, float lo, float hi) {
  const float span = hi - lo;
  if (span <= 0.0f) {
    return lo;
  }
  float t = std::fmod(x - lo, 2.0f * span);
  if (t < 0.0f) {
    t += 2.0f * span;
  }
  return lo + (t <= span ? t : 2.0f * span - t);
}

// Copy of one valve (D116, 2026-11-29, Paul; refines D64): a valve is a 6-bit register, so it
// copies exactly unless a mutation event fires, with probability `rate` per valve per copy
// (kEntropyRate at the world's dial); then it moves one level up or down with equal chance,
// reflecting at 0 and 63 (0 -> 1, 63 -> 62). This is the signal-level jitter itself (jitterLevel,
// NeuronSignal.hpp, D60), one draw per valve as before, so no other gene's draw moves.
std::uint8_t copyDrive(std::uint8_t level, float rate, Rng& rng) {
  return jitterLevel(level, rate, rng);
}

// Copy error of one template: every valve by a rare event (copyDrive): a closed valve (level 0)
// stays closed unless its event fires, and then it opens one level. D165: the draws the retired
// numeric pattern took here (one per input slot, one for the width) are still made and discarded,
// so no other gene's draw moved; the pattern and care bits flip in a pass appended at the end of
// the copy (flipTemplateBits).
void jitterTemplate(RegisterTemplate& t, float rate, Rng& rng) {
  if (rate <= 0.0f) {
    return;
  }
  for (std::size_t k = 0; k < t.expected.size(); ++k) {
    (void)rng.range(-rate, rate);  // the retired expected level's draw
  }
  (void)jitterScale(1.0f, rate, rng);  // the retired width's draw
  for (std::uint8_t& d : t.drive) {
    d = copyDrive(d, rate, rng);
  }
  // The emission pattern (D73): like an expected byte, on the field byte scale, kept on the bytes
  // that exist (1..255; a 0 does not exist) by reflection at its bounds, as a valve's (D64: no
  // clamp, no creep at a bound).
  for (float& e : t.emission) {
    e = reflectInto(e + rng.range(-rate, rate) * kFieldByteScale, 1.0f, kFieldByteScale);
  }
}

// D202 step 4 (replaces D165's bit flips, on the same draws: one per level where there was one
// per bit, per template its expected slots in order, then its care slots, each slot's senses in
// order): every expected level by the level jitter (jitterLevel, +-1 at the rate, reflecting at
// 0 and 63, as a valve, D116), every care level by copyCareLevel.
void jitterTemplateLevels(EnergyRegister& reg, float rate, Rng& rng) {
  for (RegisterTemplate& t : reg.templates) {
    for (SenseLevels& e : t.expected) {
      for (std::uint8_t& level : e) {
        level = jitterLevel(level, rate, rng);
      }
    }
    for (SenseLevels& c : t.care) {
      for (std::uint8_t& level : c) {
        level = copyCareLevel(level, rate, rng);
      }
    }
  }
}

void jitterRegister(EnergyRegister& reg, float rate, Rng& rng) {
  for (RegisterTemplate& t : reg.templates) {
    jitterTemplate(t, rate, rng);
  }
}

// Structural copy errors of the template stack (each template of the source has one chance):
// deletion (never the last template), duplication, insertion of a novel template (a copy whose
// expected pattern is redrawn: every bit a fair coin, D165) and copy (gene conversion: the template is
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

}  // namespace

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
        for (SenseLevels& e : novel.expected) {  // D202: a random 6-bit pattern as levels
          e = levelsFromBits(
              static_cast<std::uint8_t>(rng.range(0, static_cast<int>(kSignalBitMask))));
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

namespace {

// Copy error of one cell's genes (the per-locus genes; the placenta's per-cell genes too).
// The bite gene's copy error (Paul 2026-11-29): multiplicative at the dial, reflected at 1 and at
// the world's string cap.
float copyBiteBytes(float bytes, float r, Rng& rng) {
  return reflectInto(jitterScale(bytes, r, rng), kBiteBytesMin, kBiteBytesMax);
}

// The gen-0 cell grace gene's spawn stream (D134; a stream key, not a tunable).
constexpr std::uint64_t kSaltCellGrace = 0x6EACE6EAULL;

// The program's own copy stream (forked from the copy's at its end, so no draw of the copy moved
// and the copy's stream is left as it was: a stream key, not a tunable).
constexpr std::uint64_t kSaltProgram = 0x9806A3B1D17E5EEDULL;

// The store ceilings' own copy stream (D194; forked from the copy's, so no draw of the copy moved:
// a stream key, not a tunable).
constexpr std::uint64_t kSaltStoreCeiling = 0x5C0BCE11ULL;

// D202 step 4: the axon layouts' own copy stream (forked from the copy's after every other draw,
// so no draw of the copy, of the program or of the ceilings moved, and the copy's stream is left
// as it was: a stream key, not a tunable).
constexpr std::uint64_t kSaltSignalLayout = 0x1A7055EDULL;
// The read head's strand (Paul 2026-12-24): its own stream, forked from the copy's.
constexpr std::uint64_t kSaltHeadStrand = 0x57A4D0EDULL;

// D202 step 4: an axon layout's copy error: per sense (SenseBit order), one draw at the rate; when
// it fires, the width moves one bit down or up with equal chance (jitterLevel's draw: u < rate,
// down when u < rate / 2), reflecting at 0 (0 -> 1) and at the word's total (an up step that
// would pass kSignalWordBits in all goes down instead; a width-0 sense of a full word stays).
void copySignalLayout(SignalLayout& layout, float rate, Rng& rng) {
  for (std::size_t s = 0; s < kSignalBits; ++s) {
    const float u = rng.unit();
    if (u >= rate) {
      continue;
    }
    bool down = u < 0.5f * rate;
    const unsigned total = signalLayoutBits(layout);
    if (down && layout[s] == 0) {
      down = false;  // reflect at 0
    }
    if (!down && total >= kSignalWordBits) {
      if (layout[s] == 0) {
        continue;  // nowhere to go
      }
      down = true;  // reflect at the word's total
    }
    layout[s] = static_cast<std::uint8_t>(down ? layout[s] - 1 : layout[s] + 1);
  }
}

// D194: a store ceiling's copy error: multiplicative at the dial, rounded to whole bytes, at least
// 1; none (0) stays none.
float copyStoreCeiling(float bytes, float r, Rng& rng) {
  if (bytes <= 0.0f) {
    return 0.0f;
  }
  return std::max(1.0f, std::round(jitterScale(bytes, r, rng)));
}


void jitterLocusGenes(LocusGenes& locus, float r, Rng& rng) {
  locus.activationBias = clamp01f(jitterSigned(locus.activationBias, r, rng));
  (void)jitterScale(1.0f, r, rng);  // D165: the retired fill weight's draw (no other draw moved)
  // Positive, so multiplicative; >= 0 is only an engineering guard.
  locus.tasteRadiusFactor = std::max(0.0f, jitterScale(locus.tasteRadiusFactor, r, rng));
  // Sense cone (D94): the direction is a signed turn (additive); the half-angle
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
}

// Copy errors of the fruiting factory genes (D33). Drawn after every other gene's, so adding
// them left the other genes' copy errors as they were.
void copyFruitingGenes(Genome& copy, const GenomeCopyRates& rates, Rng& rng) {
  const float r = rates.jitter;
  FruitingGenes& f = copy.fruiting;
  // Positive genes: multiplicative jitter.
  // The join has no length gene (fixed at one cell width, 2026-12-19): only its axon genes.
  jitterAxonGenes(f.join.axon, r, rng);
  f.placenta.storeCapacity = std::max(1.0f, jitterScale(f.placenta.storeCapacity, r, rng));
  jitterLocusGenes(f.placenta.cell, r, rng);
  jitterAxonGenes(f.placenta.cord, r, rng);
  for (LocusGenes& locus : copy.loci) {
    locus.startingStore = std::max(0.0f, jitterScale(locus.startingStore, r, rng));
  }

  // Discrete genes: structural copy errors, one chance per copy each.
  normaliseBuildOrder(copy);  // loci deleted, duplicated or inserted by the structural errors
  const float s = rates.structural;
  if (s > 0.0f && kWorldHubSocketCount > 1 && rng.chance(s)) {
    // The join's first-tried bud site (the cord's until 2026-12-19) moves to any other socket.
    const int shift = rng.range(1, static_cast<int>(kWorldHubSocketCount) - 1);
    f.join.exitSocket = static_cast<std::uint8_t>((f.join.exitSocket + shift) % kWorldHubSocketCount);
  }
  std::vector<std::uint32_t>& order = f.buildOrder;
  if (s > 0.0f && order.size() >= 2 && rng.chance(s)) {
    // D180 (2026-12-04): the build-order transposition is removed (the program's order is the
    // build order); its draws are still made, and discarded, so no other draw moved.
    (void)rng.range(0, static_cast<int>(order.size()) - 2);
  }
}

bool contains(const std::vector<std::uint32_t>& ids, std::uint32_t id) {
  return std::find(ids.begin(), ids.end(), id) != ids.end();
}

// A locus's socket count (D92; the base if the locus has no genes).
std::size_t locusSocketCount(const Genome& genome, std::uint32_t locusId) {
  const LocusGenes* genes = genomeLocusGenes(genome, locusId);
  return genes != nullptr ? socketCount(*genes) : kRegisterSocketCount;
}

// Sockets of `cellId` held by an axon end of the genome (optionally leaving out the ends of the
// axons between cellId and `except`).
SocketMask genomeTakenSockets(const Genome& genome, std::uint32_t cellId,
                              std::uint32_t except = 0) {
  SocketMask taken(locusSocketCount(genome, cellId), false);
  for (const AxonGenes& g : genome.axons) {
    if (except != 0 && ((g.srcLocusId == cellId && g.dstLocusId == except) ||
                        (g.dstLocusId == cellId && g.srcLocusId == except))) {
      continue;
    }
    if (g.srcLocusId == cellId && g.srcSocket < taken.size()) {
      taken[g.srcSocket] = true;
    }
    if (g.dstLocusId == cellId && g.dstSocket < taken.size()) {
      taken[g.dstSocket] = true;
    }
  }
  return taken;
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

bool axonJoins(const AxonGenes& a, std::uint32_t x, std::uint32_t y) {
  return (a.srcLocusId == x && a.dstLocusId == y) || (a.srcLocusId == y && a.dstLocusId == x);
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
  // No bridge: bones are axons (2026-11-26), so the locus's bones went with its axons. Its
  // neighbours are held by the axons that remain (gen-0 wiring joins every cell to every other).
}

// --- Seating a new locus by geometry (D67, 2026-11-27, Paul) ---------------------------------
// A duplicated or inserted locus is seated on its attach cell at the nearest socket that has room
// in the planned layout of the child (GrowthPlacement.hpp: plannedLayout, the geometry the genome
// describes, not any body's current pose). The search starts at the reference socket and runs
// around the clock along the attach cell's count (D98: socket + 1, + 2, ...; right-handed
// clockwise, left-handed anticlockwise, as D67 had it). A socket has room when
//   - it is empty in the layout (no axon end of the attach cell in it: socketEmpty), and
//   - a cell one bone length out along it is clear of the planned body with the normal collision
//     radii (growthSpotClear: the new cell and its bone against every cell and tree-bone capsule),
//     and
//   - with the new cell and its seat in place (its bones to the attach cell; the layout re-built,
//     since they can change the tree), the new cell and those bones overlap nothing (newCellClear,
//     the test a fruiting build step makes for the cell itself).
// D67 stands for the cell itself (D99, 2026-11-28): its other axons do not decide its seat; each
// grows by ray cast when it is placed (AxonGrowth.hpp), so one blocked by another cell (a
// duplicate's by its original) ends wired into that cell or loose. Until 2026-11-28 every bone of
// the new cell had to be clear here, and no duplicate of a gen-0 kite cell could be seated.
// The new cell's bone to its attach cell runs along the socket at that bone's rest length; every
// other bone of it takes the straight rest geometry between its two cells in the layout (as the
// gen-0 long-range wires do), so the bones agree with each other and whichever of them the tree
// takes puts the cell on the same spot. The new cell counts from its attach cell (D98): its
// socket 0 faces it, and its bones are written in that frame. If no socket has room the locus is
// not inserted and the copy reports it (GenomeCopyReport::lociUnseated): the duplication fails
// and the bud dies (D67, D99, Q24). No draws.

struct NewLocusSeat {
  std::uint8_t socket = kNoSocket;
  float x = 0.0f;
  float z = 0.0f;
};

// The rest-geometry bone from (sx, sz) to (dx, dz): its length, and its direction as a turn from
// the genome's frame (a link-frame turn), returned (D185: no gene holds it; it seats the far end).
float straightBone(float sx, float sz, float dx, float dz, AxonGenes& a) {
  const float vx = dx - sx;
  const float vz = dz - sz;
  a.boneRestLength = std::hypot(vx, vz);
  return normalizeAngle(std::atan2(vx, vz));
}

// The bones of `axons` (each with `newId` at one end) of a cell at (x, z) on `layout`: each keeps
// its own rest length on the attach pair, every other neighbour's takes the straight distance. Their
// directions, as link-frame turns from the source (`turns`, one per axon; 0 where none), are along
// `socketAngle` (link frame) on the attach pair and straight to every other neighbour: they seat
// the neighbours' ends (seatNewLocusNeighbourEnds). No direction is kept as a gene (D185).
void boneNewLocusAxons(const Organism& layout, std::uint32_t newId, std::uint32_t attachId,
                       float socketAngle, float x, float z, std::vector<AxonGenes>& axons,
                       std::vector<float>& turns) {
  turns.assign(axons.size(), 0.0f);
  for (std::size_t i = 0; i < axons.size(); ++i) {
    AxonGenes& a = axons[i];
    const bool out = a.srcLocusId == newId;
    const std::uint32_t other = out ? a.dstLocusId : a.srcLocusId;
    if (other == newId || other == 0) {
      continue;  // a self-loop on the new cell, or an unended gene (D102): no bone to seat
    }
    if (other == attachId) {
      // attach -> new runs along the socket; new -> attach the other way.
      turns[i] = out ? normalizeAngle(socketAngle + kHalfTurn) : normalizeAngle(socketAngle);
      continue;
    }
    const SkeletonNode* n = layout.findNode(other);
    if (n == nullptr) {
      continue;
    }
    turns[i] = out ? straightBone(x, z, n->worldX, n->worldZ, a)
                   : straightBone(n->worldX, n->worldZ, x, z, a);
  }
}

// The new cell's frame (D98): its socket 0 faces its attach cell, along the seat's socket.
SocketFrame newLocusFrame(const Genome& genome, float socketAngle) {
  return SocketFrame{normalizeAngle(socketAngle + kHalfTurn), genome.organism.handedness};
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
  const std::size_t count = socketCount(*attach);
  const int n = static_cast<int>(count);
  for (int k = 0; k < n; ++k) {
    const std::uint8_t socket = socketAlongCount(startSocket, k, count);
    if (!socketEmpty(layout, attachId, socket)) {
      continue;
    }
    const float angle = socketLinkTurn(cellSocketFrame(*attach), socket);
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
    setCellSocketFrame(cell, newLocusFrame(genome, angle));
    trial.nodes.push_back(cell);
    std::vector<AxonGenes> boned = axons;
    std::vector<float> turns;
    boneNewLocusAxons(layout, newId, attachId, angle, x, z, boned, turns);
    for (const AxonGenes& a : boned) {
      if (!axonJoins(a, newId, attachId) || trial.findNode(a.srcLocusId) == nullptr ||
          trial.findNode(a.dstLocusId) == nullptr) {
        continue;  // only the seat: the other axons grow by ray cast at placement (D99)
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
  const std::size_t count = locusSocketCount(genome, cellId);
  for (const AxonGenes& a : genome.axons) {
    if (a.srcLocusId == cellId && a.dstLocusId == other && a.srcSocket < count) {
      return a.srcSocket;
    }
    if (a.dstLocusId == cellId && a.srcLocusId == other && a.dstSocket < count) {
      return a.dstSocket;
    }
  }
  return kNoSocket;
}

// Seat the new locus's ends on its neighbours (`axons` with link-frame bones): at the attach cell
// the seat's socket; at every other neighbour the free socket nearest the bone's direction in
// that neighbour's frame (ties along its count). Its own ends keep the sockets they carry (a
// duplicate: the source's, so its register still routes by the same sockets, in its own count;
// an inserted cell: set by the caller).
void seatNewLocusNeighbourEnds(const Genome& genome, std::uint32_t newId, std::uint32_t attachId,
                               std::uint8_t attachSocket, std::vector<AxonGenes>& axons,
                               const std::vector<float>& turns) {
  const GenomeFrames frames = genomeFrames(genome);
  std::vector<std::pair<std::uint32_t, std::uint8_t>> seated;  // neighbour -> socket there
  for (std::size_t i = 0; i < axons.size(); ++i) {
    AxonGenes& a = axons[i];
    const float turn = i < turns.size() ? turns[i] : 0.0f;
    const bool out = a.srcLocusId == newId;
    const std::uint32_t other = out ? a.dstLocusId : a.srcLocusId;
    if (other == newId || other == 0) {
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
      const SocketMask taken = genomeTakenSockets(genome, other);
      const float fromOther = out ? normalizeAngle(turn + kHalfTurn) : turn;
      socket = nearestFreeSocket(
          linkToLocalTurn(locusSocketFrame(genome, frames, other), fromOther), taken.size(),
          &taken);
    }
    seated.emplace_back(other, socket);
  }
}

bool duplicateLocus(Genome& genome, std::uint32_t sourceId, Rng& rng,
                    const PlacentaPlan& placenta, bool* noRoom = nullptr) {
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
    if (out == in || (out && a.dstLocusId == 0)) {
      continue;  // a self-loop, or an unended gene (D102): no neighbour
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
  if (start >= locusSocketCount(genome, attachId)) {
    start = 0;
  }
  NewLocusSeat seat;
  if (!findNewLocusSeat(genome, attachId, start, restLength, newId, source->type, axons, seat,
                        placenta)) {
    // No socket has room: the duplication fails (D67) and the bud dies (D99, Q24, Paul
    // 2026-11-28): the copy reports it (GenomeCopyReport::lociUnseated); the genome is unchanged.
    if (noRoom != nullptr) {
      *noRoom = true;
    }
    return false;
  }
  Organism layout;
  plannedLayout(genome, attachId, layout, placenta);
  const SkeletonNode* attachCell = layout.findNode(attachId);
  const float angle =
      attachCell != nullptr ? socketLinkTurn(cellSocketFrame(*attachCell), seat.socket) : 0.0f;
  std::vector<float> turns;
  boneNewLocusAxons(layout, newId, attachId, angle, seat.x, seat.z, axons, turns);
  seatNewLocusNeighbourEnds(genome, newId, attachId, seat.socket, axons, turns);
  genome.axons.insert(genome.axons.end(), axons.begin(), axons.end());
  genome.morphology.loci.push_back(copySpec);
  genome.loci.push_back(copyGenes);
  return true;
}

bool insertLocus(Genome& genome, std::uint32_t sourceId, Rng& rng, const PlacentaPlan& placenta,
                 bool* noRoom = nullptr) {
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
  // The drawn turn names the first socket in the source's own count (D98).
  const std::size_t sourceCount = socketCount(*sourceGenes);
  const std::uint8_t start = nearestFreeSocket(drawn, sourceCount, nullptr);
  std::vector<AxonGenes> axons{bone};
  NewLocusSeat seat;
  if (!findNewLocusSeat(genome, sourceId, start, bone.boneRestLength, newId, type, axons, seat,
                        placenta)) {
    // No socket has room: as a duplicate (D67, D99), the new cell fails and the bud dies.
    if (noRoom != nullptr) {
      *noRoom = true;
    }
    return false;
  }
  // Its bone runs along the seat's socket (D185: its direction is that socket's), and the new
  // cell counts from its attach cell (D98): its end there is its socket 0.
  axons.front().srcSocket = seat.socket;
  axons.front().dstSocket = nearestFreeSocket(0.0f, socketCount(genes), nullptr);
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
      if (genome.axons.size() >= kOrganismAxonCeiling || genome.axons[index].dstLocusId == 0) {
        return;  // (an unended gene, D102, has no other end to run back from: the error is lost)
      }
      // The reversed copy of an axon (B -> A from A -> B). If a B -> A already exists the copy
      // is its twin (D46, 2026-11-26: duplicate axons are a feature; duplicate a cord, reverse
      // the copy, and there is artery and vein).
      AxonGenes reversed = genome.axons[index];
      std::swap(reversed.srcLocusId, reversed.dstLocusId);
      std::swap(reversed.srcSocket, reversed.dstSocket);  // the same ends, the same sockets
      // Its bone runs along its new source socket (D185).
      genome.axons.push_back(reversed);
      return;
    }
  }
}

void applyStructuralErrors(Genome& genome, float rate, Rng& rng, const PlacentaPlan& placenta,
                           GenomeCopyReport* report) {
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
  // D180 (Paul 2026-12-04): structural change comes only from the program mutating
  // (copyProgramWithEntropy). The old direct structural errors of the plan are removed: locus
  // duplication, deletion and insertion, and axon duplication, deletion and reversal. Their draws
  // are still made, and discarded, where they were (one chance per source locus, then per source
  // axon gene; the op's draw when it fires), so every other draw of the copy is where it was.
  // (A copy in which a locus duplication or insertion used to fire also drew that locus's seat
  // and genes; those draws are gone, so such a copy's later draws differ.)
  (void)placenta;
  (void)report;
  for (std::size_t i = 0; i < locusIds.size(); ++i) {
    if (rng.chance(rate)) {
      (void)drawStructuralOp(rng);
    }
  }
  const std::size_t axonCount = genome.axons.size();
  for (std::size_t i = 0; i < axonCount; ++i) {
    if (rng.chance(rate)) {
      (void)drawStructuralOp(rng);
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

}  // namespace

void normaliseSocketTypes(Genome& genome) {
  for (LocusGenes& locus : genome.loci) {
    for (const AxonGenes& a : genome.axons) {
      if (a.srcLocusId == a.dstLocusId || a.dstLocusId == 0) {
        continue;  // a self-loop, or an unended gene (D102): no planned bond
      }
      if (a.srcLocusId == locus.locusId && a.srcSocket < locus.socketTypes.size()) {
        locus.socketTypes[a.srcSocket] = SocketType::Junction;
      }
      if (a.dstLocusId == locus.locusId && a.dstSocket < locus.socketTypes.size()) {
        locus.socketTypes[a.dstSocket] = SocketType::Junction;
      }
    }
  }
}

// --- A mutated junction migrates (D72, D83; 2026-11-27 (g), corrected (h); the limb swings,
// 2026-11-28) ---------------------------------------------------------------------------------
// A planned bond between cells X and Y (every axon between them, either way: twins and reverse
// axons share one socket at each end) whose socket s at X is no longer a junction "wiggles about
// and finds its way to the next junction" (Paul): its X end moves to the first empty socket of X
// (no other axon end of X in it), of any type (bud site included), searched around the clock from
// s along X's count (D98: s + 1, s + 2, ...; right-handed clockwise, left-handed anticlockwise;
// D83). The types swap: that socket becomes a junction and s takes its old type, so the mutation
// at s is discarded and X's multiset of socket types is unchanged by the move. With no empty
// socket the bond fails (no type changes): its axons are removed and the child is built without
// them (a body left in pieces is split by the existing rules). What the move does to the plan
// geometry depends on whether the bond is an attachment of the build tree (genomeBuildTree):
//   - Y hangs off X (X is Y's attachment): Y's whole limb (Y and every cell downstream of it)
//     swings about X by the socket step, as one rigid piece. X's bones on the pair turn by the
//     step in X's count; Y's genes are untouched, and its frame, which faces X's socket holding
//     the bond (D98), follows the bond, so everything downstream turns with it.
//   - X hangs off Y (the bond is X's own attachment): the cell's 0 follows its attachment bond
//     (Paul, 2026-11-28, the literal reading of D98): X's count turns with the bond, so X keeps
//     the bond in socket s, facing Y, and X with everything downstream of it rotates by the step
//     about X: X's per-socket genes, its axon ends and its outbound bones are re-counted by the
//     step (reexpressGenome) and read in its unchanged frame.
//   - neither (the bond closes a loop): no cell moves; the bond keeps its bones and its X end
//     takes the socket.
// Room for a swung limb is judged where every cell is judged, at placement: if the swung limb
// has no room the build step waits, as any blocked step does (Paul, 2026-11-28). Until
// 2026-11-28 the search took the first socket with room in the planned layout, a bridge's piece
// was moved (not turned) to it, and a cell whose attachment socket moved was re-pointed keeping its
// geometry (its bond could end up in socket +-1). Ends are handled in genome order (cells, then
// their neighbours in axon order) until none is left on a non-junction. No draws.
void reseatMutatedJunctions(Genome& genome, const PlacentaPlan& /*placenta*/,
                            GenomeCopyReport* report) {
  for (bool changed = true; changed;) {
    changed = false;
    for (const StemLocusSpec& locus : genome.morphology.loci) {
      const std::uint32_t x = locus.nodeId;
      const LocusGenes* xGenes = genomeLocusGenes(genome, x);
      if (xGenes == nullptr) {
        continue;
      }
      // X's bonds: neighbour and X's socket for it, in first-axon order (an untargeted axon,
      // D102, is no bond).
      std::vector<std::pair<std::uint32_t, std::uint8_t>> bonds;
      for (const AxonGenes& a : genome.axons) {
        if (a.srcLocusId == a.dstLocusId || a.dstLocusId == 0 ||
            (a.srcLocusId != x && a.dstLocusId != x)) {
          continue;
        }
        const bool out = a.srcLocusId == x;
        const std::uint32_t y = out ? a.dstLocusId : a.srcLocusId;
        const std::uint8_t socket = out ? a.srcSocket : a.dstSocket;
        if (std::none_of(bonds.begin(), bonds.end(), [&](const auto& b) { return b.first == y; })) {
          bonds.emplace_back(y, socket);
        }
      }
      const std::size_t count = socketCount(*xGenes);
      const int n = static_cast<int>(count);
      for (const auto& [y, s] : bonds) {
        if (s >= count || xGenes->socketTypes[s] == SocketType::Junction) {
          continue;
        }
        const SocketTypes types = xGenes->socketTypes;
        // X's sockets held by any other axon end (the bond's own ends left out).
        const SocketMask taken = genomeTakenSockets(genome, x, y);
        int found = -1;
        for (int k = 1; k < n; ++k) {
          const std::uint8_t c = socketAlongCount(s, k, count);
          if (!taken[c]) {
            found = c;
            break;
          }
        }
        const GenomeFrames frames = genomeFrames(genome);
        if (found < 0) {
          const std::size_t before = genome.axons.size();
          genome.axons.erase(std::remove_if(genome.axons.begin(), genome.axons.end(),
                                            [&](const AxonGenes& a) { return axonJoins(a, x, y); }),
                             genome.axons.end());
          reanchorGenome(genome, frames);
          if (report != nullptr) {
            ++report->bondsFailed;
            report->axonsRemoved += static_cast<int>(before - genome.axons.size());
          }
          changed = true;
          break;  // the bonds changed: start again
        }
        const std::uint8_t c = static_cast<std::uint8_t>(found);
        const LocusFrame* xFrame = findLocusFrame(frames, x);
        const LocusFrame* yFrame = findLocusFrame(frames, y);
        const bool yHangsOffX = yFrame != nullptr && yFrame->parentId == x;
        const bool xHangsOffY = xFrame != nullptr && xFrame->parentId == y;
        // The bond's ends at X move to the new socket; its bones go with them (D185: a bone runs
        // along its socket).
        for (AxonGenes& a : genome.axons) {
          if (!axonJoins(a, x, y)) {
            continue;
          }
          const bool out = a.srcLocusId == x;
          (out ? a.srcSocket : a.dstSocket) = c;
        }
        for (LocusGenes& l : genome.loci) {
          if (l.locusId == x) {
            l.socketTypes[s] = types[c];
            l.socketTypes[c] = SocketType::Junction;
          }
        }
        if (xHangsOffY) {
          // X's count follows its attachment bond: re-count X by the step (every socket and
          // outbound bone of X keeps its place relative to the bond), then read in X's frame,
          // which still faces Y: X and its limb have turned by the step.
          const SocketFrame from = xFrame->frame;
          SocketFrame to = from;
          to.turn = normalizeAngle(socketLinkTurn(from, c) - socketLinkTurn(from, s) + from.turn);
          reexpressGenome(genome, GenomeFrames{{x, y, from}}, GenomeFrames{{x, y, to}});
        } else if (!yHangsOffX) {
          reanchorGenome(genome, frames);  // a loop bond: no frame follows it
        }
        if (report != nullptr) {
          ++report->bondsReseated;
          report->limbsSwung += yHangsOffX || xHangsOffY ? 1 : 0;
          if (xHangsOffY) {
            report->lociRecounted.push_back(x);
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
  holdGeneDecimals(genome);  // D121: a re-seated bond's bone turns held to 6 decimals
}

// --- Socket count (D92, D100, 2026-11-28, Paul) ----------------------------------------------
// "Socket count is heritable: 8 per cell is the base, and a copy can duplicate, insert or delete a
// socket at the entropy rate, like every other structural gene. An extra socket must be paid for;
// bad geometry is left to selection." (D92; the price is D93/D96: every socket pays kEntropyRate
// per tick as basal, stem::socketRentPerTick, which counts the cell's real sockets.)
//
// The records are the sockets: every socket of every cell (the genome's loci in genome order, then
// the placenta's cell) has one chance at the structural rate, and when it fires the op is drawn
// with the structural mix of loci and axons (drawStructuralOp: deletion, duplication, insertion).
// Records added by an op are not drawn again. On socket k:
//   - duplication: a copy of socket k is inserted next to it (at k + 1), with its type, its drive
//     in every template and its expected value in every template. Axon ends stay on the original,
//     so the copy is empty.
//   - insertion: a fresh socket at k + 1. Its type is drawn with equal odds over the four types
//     (one draw; the equal odds of a type flip, D71, with no old type to leave), its drive 0 in
//     every template (a closed valve, the empty-socket seed), its expected value redrawn over the
//     byte scale in every template (one draw each, as an inserted template's pattern is).
//   - deletion: socket k is removed, unless it is socket 0 (the attachment: a cell must have it)
//     or occupied (an axon end of the plan sits in it; on the placenta its planned cord and feed
//     sockets). Then the op is lost (the draw is still made). A bond is never deleted with its
//     socket: deletion would be a second structural event, a forced migration, folded into the
//     first; a held socket is anchored by its bone (D101: a held junction is occupied), and an
//     empty one is the free membrane that can be lost.
// Socket 0 is never moved: an insertion or duplication lands at k + 1 >= 1.
// No maximum constant: the only limit is the byte index (kNoSocket); a duplication or insertion
// that would reach it is lost. The minimum, 1, is structural (socket 0 cannot be deleted).
//
// Geometry (D100): with n sockets, socket i sits at i x 360/n from socket 0, in the cell's hand
// (socketLocalTurn). A count change renumbers the sockets after the op and moves every socket's
// angle. Every axon end stays in its socket (the record; its index is renumbered), so a bond's
// socket swings from its old angle to the new one by delta. The plan geometry follows as with a
// migrating junction's limb swing (2026-11-28 (c)):
//   - a cell Y hanging off X (X its build-tree attachment): X's bones to Y turn by delta in X's
//     count, and Y's frame, which faces X's socket holding the bond (D98), follows the socket, so
//     Y and everything downstream of it swing about X as one rigid piece;
//   - a loop bond (neither hangs off the other) and X's own attachment bond: no cell moves, the
//     bones are kept, and the end sits in its socket at the new angle (as a migrating loop bond's
//     end does). X's attachment bond is in its socket 0 (D98's socket-to-socket rule), which no op
//     moves.
//   - an unended axon (D102) keeps its bone (it is no bond).
// Room is judged where every cell is judged, at placement (growth needs room, D99): a swung limb
// with no room waits at its build step. The 2D packing limit (D49: neighbours need about 57
// degrees under steric exclusion) is not a rule here: a socket closer than that to a held one can
// exist and be paid for, but a cell grown there overlaps its neighbour and the room test refuses
// it, so selection, not a cap, decides how crowded a rim is worth keeping.

namespace {

// One socket of the rebuilt list: the old socket it continues (its axon ends follow it), a copy
// of an old socket (no ends), or a fresh one.
struct SocketRecord {
  int from = -1;          // the old socket whose type and template entries it takes (-1: fresh)
  bool keepsEnds = false;  // the old socket itself (its axon ends follow it)
  SocketType freshType = SocketType::Vent;
  std::vector<std::uint8_t> freshPattern;  // per template (fresh sockets only): 6 random bits
};

bool locusSocketOccupied(const Genome& genome, std::uint32_t locusId, std::uint8_t socket) {
  for (const AxonGenes& a : genome.axons) {
    if ((a.srcLocusId == locusId && a.srcSocket == socket) ||
        (a.dstLocusId == locusId && a.dstSocket == socket && a.dstLocusId != 0)) {
      return true;
    }
  }
  // The placenta's feed bond (D122): its feed-axon gene leaves locus 0 at its planned socket.
  const AxonGenes& feed = genome.fruiting.placenta.cord;
  return feed.srcLocusId == locusId && feed.srcSocket == socket;
}

// Apply a rebuilt socket list to one cell's genes (`locusId` 0: the placenta's cell, whose one
// planned bond end is its feed-axon gene's source, D122) and carry every axon end at the locus to
// its socket's new index, with the plan geometry following the moved sockets (rule above). `parents`: each locus's build-tree
// attachment before the change (the tree depends on lengths only, so the change cannot move it).
void rebuildCellSockets(Genome& genome, LocusGenes& cell, std::uint32_t locusId,
                        const std::vector<SocketRecord>& records, const GenomeFrames& parents,
                        GenomeCopyReport* report) {
  const std::size_t oldCount = cell.socketTypes.size();
  const std::size_t newCount = records.size();
  SocketTypes types(newCount, SocketType::Vent);
  std::vector<int> newOf(oldCount, -1);
  for (std::size_t i = 0; i < newCount; ++i) {
    const SocketRecord& r = records[i];
    types[i] = r.from >= 0 ? cell.socketTypes[static_cast<std::size_t>(r.from)] : r.freshType;
    if (r.keepsEnds) {
      newOf[static_cast<std::size_t>(r.from)] = static_cast<int>(i);
    }
  }
  for (std::size_t t = 0; t < cell.energyRegister.templates.size(); ++t) {
    RegisterTemplate& tpl = cell.energyRegister.templates[t];
    SocketLevels drive(newCount, 0);
    // D165: a kept or duplicated socket keeps its pattern and care mask; a fresh one gets random
    // pattern bits and no care (it is not wired: a care bit comes only by a bit flip). D202: as
    // levels (levelsFromBits).
    SlotSenseLevels pattern(1 + newCount, SenseLevels{});
    SlotSenseLevels care(1 + newCount, SenseLevels{});
    if (!tpl.expected.empty()) {
      pattern[kRegisterOwnSlot] = tpl.expected[kRegisterOwnSlot];
    }
    if (!tpl.care.empty()) {
      care[kRegisterOwnSlot] = tpl.care[kRegisterOwnSlot];
    }
    for (std::size_t i = 0; i < newCount; ++i) {
      const SocketRecord& r = records[i];
      if (r.from >= 0) {
        const auto k = static_cast<std::size_t>(r.from);
        drive[i] = k < tpl.drive.size() ? tpl.drive[k] : std::uint8_t{0};
        pattern[1 + i] = 1 + k < tpl.expected.size() ? tpl.expected[1 + k] : SenseLevels{};
        care[1 + i] = 1 + k < tpl.care.size() ? tpl.care[1 + k] : SenseLevels{};
      } else {
        drive[i] = valveLevel(kPushEmptySocketDriveSeed);  // a fresh socket's valve is closed
        pattern[1 + i] =
            levelsFromBits(t < r.freshPattern.size() ? r.freshPattern[t] : std::uint8_t{0});
      }
    }
    tpl.drive = std::move(drive);
    tpl.expected = std::move(pattern);
    tpl.care = std::move(care);
  }
  cell.socketTypes = std::move(types);
  // The axon ends at the locus follow their sockets; a bond to a cell hanging off this one turns
  // with its socket (D185: a bone runs along its socket), so that limb swings with it (D100).
  const auto deltaOf = [&](std::uint8_t oldSocket, int moved) {
    return moved < 0 ? 0.0f
                     : normalizeAngle(socketLocalTurn(static_cast<std::uint8_t>(moved), newCount) -
                                      socketLocalTurn(oldSocket, oldCount));
  };
  const auto note = [](std::vector<std::uint32_t>& ids, std::uint32_t id) {
    if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
      ids.push_back(id);
    }
  };
  std::vector<std::uint32_t> turned;  // neighbours whose bond's socket here moved
  std::vector<std::uint32_t> swung;   // of those, cells hanging off this one
  for (AxonGenes& a : genome.axons) {
    const bool selfLoop = a.srcLocusId == a.dstLocusId;
    if (a.srcLocusId == locusId && a.srcSocket < oldCount) {
      const int moved = newOf[a.srcSocket];
      const float delta = deltaOf(a.srcSocket, moved);
      a.srcSocket = static_cast<std::uint8_t>(moved >= 0 ? moved : kNoSocket);
      if (delta != 0.0f && a.dstLocusId != 0 && !selfLoop) {
        note(turned, a.dstLocusId);
        const LocusFrame* dst = findLocusFrame(parents, a.dstLocusId);
        if (dst != nullptr && dst->parentId == locusId) {
          note(swung, a.dstLocusId);  // the limb swings about this cell (its bone: its socket's)
        }
      }
    }
    if (a.dstLocusId == locusId && a.dstSocket < oldCount) {
      const int moved = newOf[a.dstSocket];
      if (deltaOf(a.dstSocket, moved) != 0.0f && !selfLoop) {
        note(turned, a.srcLocusId);
      }
      a.dstSocket = static_cast<std::uint8_t>(moved >= 0 ? moved : kNoSocket);
    }
  }
  // The placenta's feed bond follows its socket too (D122): the child's first cell hangs off it,
  // so the child swings with it like any limb (its own frame faces the feed, so no gene turns).
  AxonGenes& feed = genome.fruiting.placenta.cord;
  if (feed.srcLocusId == locusId && feed.srcSocket < oldCount) {
    const int moved = newOf[feed.srcSocket];
    if (deltaOf(feed.srcSocket, moved) != 0.0f && report != nullptr) {
      ++report->bondsTurnedByCount;
      ++report->limbsSwungByCount;
    }
    feed.srcSocket = static_cast<std::uint8_t>(moved >= 0 ? moved : kNoSocket);
  }
  if (report != nullptr) {
    report->bondsTurnedByCount += static_cast<int>(turned.size());
    report->limbsSwungByCount += static_cast<int>(swung.size());
  }
}

// The draws and ops of one cell (rule above).
void copyCellSocketCount(Genome& genome, LocusGenes& cell, std::uint32_t locusId, float rate,
                         Rng& rng, const GenomeFrames& parents, GenomeCopyReport* report) {
  const std::size_t n = cell.socketTypes.size();
  const std::size_t templates = cell.energyRegister.templates.size();
  std::vector<SocketRecord> records;
  records.reserve(n + 2);
  bool changed = false;
  for (std::size_t k = 0; k < n; ++k) {
    SocketRecord self;
    self.from = static_cast<int>(k);
    self.keepsEnds = true;
    if (!rng.chance(rate)) {
      records.push_back(self);
      continue;
    }
    const StructuralOp op = drawStructuralOp(rng);
    // The count the list would have with this op (records so far, this socket, the rest).
    const std::size_t after = records.size() + (n - k);
    switch (op) {
      case StructuralOp::Deletion: {
        const auto socket = static_cast<std::uint8_t>(k);
        const bool occupied = locusSocketOccupied(genome, locusId, socket);
        if (k == 0 || occupied) {
          records.push_back(self);  // the attachment, or a held socket: the deletion is lost
          if (report != nullptr) {
            ++report->socketDeletionsLost;
          }
        } else {
          changed = true;
          if (report != nullptr) {
            ++report->socketsDeleted;
          }
        }
        break;
      }
      case StructuralOp::Duplication: {
        records.push_back(self);
        if (after + 1 > kNoSocket) {
          break;  // the byte index is full: lost
        }
        SocketRecord copy;
        copy.from = static_cast<int>(k);
        records.push_back(copy);
        changed = true;
        if (report != nullptr) {
          ++report->socketsDuplicated;
        }
        break;
      }
      case StructuralOp::Insertion: {
        records.push_back(self);
        SocketRecord fresh;
        fresh.freshType = static_cast<SocketType>(rng.range(0, static_cast<int>(kSocketTypeCount) - 1));
        for (std::size_t t = 0; t < templates; ++t) {
          fresh.freshPattern.push_back(
              static_cast<std::uint8_t>(rng.range(0, static_cast<int>(kSignalBitMask))));
        }
        if (after + 1 > kNoSocket) {
          break;  // the byte index is full: lost (its draws were made)
        }
        records.push_back(fresh);
        changed = true;
        if (report != nullptr) {
          ++report->socketsInserted;
        }
        break;
      }
    }
  }
  if (changed) {
    rebuildCellSockets(genome, cell, locusId, records, parents, report);
    if (report != nullptr) {
      report->socketListsChanged.push_back(locusId);
    }
  }
}

LocusGenes* mutableLocusGenes(Genome& genome, std::uint32_t locusId) {
  for (LocusGenes& l : genome.loci) {
    if (l.locusId == locusId) {
      return &l;
    }
  }
  return nullptr;
}

// The records of `cell` unchanged except for one op on socket k.
std::vector<SocketRecord> identityRecords(const LocusGenes& cell) {
  std::vector<SocketRecord> records;
  for (std::size_t k = 0; k < cell.socketTypes.size(); ++k) {
    SocketRecord r;
    r.from = static_cast<int>(k);
    r.keepsEnds = true;
    records.push_back(r);
  }
  return records;
}

}  // namespace

void applySocketCountErrors(Genome& genome, float rate, Rng& rng, GenomeCopyReport* report) {
  if (rate <= 0.0f) {
    return;
  }
  const GenomeFrames parents = genomeFrames(genome);
  for (LocusGenes& locus : genome.loci) {
    copyCellSocketCount(genome, locus, locus.locusId, rate, rng, parents, report);
  }
  copyCellSocketCount(genome, genome.fruiting.placenta.cell, 0, rate, rng, parents, report);
  holdGeneDecimals(genome);  // D121
}

bool duplicateLocusSocket(Genome& genome, std::uint32_t locusId, std::uint8_t socket) {
  LocusGenes* cell = mutableLocusGenes(genome, locusId);
  if (cell == nullptr || socket >= cell->socketTypes.size() ||
      cell->socketTypes.size() + 1 > kNoSocket) {
    return false;
  }
  std::vector<SocketRecord> records = identityRecords(*cell);
  SocketRecord copy;
  copy.from = socket;
  records.insert(records.begin() + socket + 1, copy);
  rebuildCellSockets(genome, *cell, locusId, records, genomeFrames(genome), nullptr);
  holdGeneDecimals(genome);  // D121
  return true;
}

bool insertLocusSocket(Genome& genome, std::uint32_t locusId, std::uint8_t socket, Rng& rng) {
  LocusGenes* cell = mutableLocusGenes(genome, locusId);
  if (cell == nullptr || socket >= cell->socketTypes.size()) {
    return false;
  }
  SocketRecord fresh;
  fresh.freshType = static_cast<SocketType>(rng.range(0, static_cast<int>(kSocketTypeCount) - 1));
  for (std::size_t t = 0; t < cell->energyRegister.templates.size(); ++t) {
    fresh.freshPattern.push_back(
        static_cast<std::uint8_t>(rng.range(0, static_cast<int>(kSignalBitMask))));
  }
  if (cell->socketTypes.size() + 1 > kNoSocket) {
    return false;
  }
  std::vector<SocketRecord> records = identityRecords(*cell);
  records.insert(records.begin() + socket + 1, fresh);
  rebuildCellSockets(genome, *cell, locusId, records, genomeFrames(genome), nullptr);
  holdGeneDecimals(genome);  // D121
  return true;
}

bool deleteLocusSocket(Genome& genome, std::uint32_t locusId, std::uint8_t socket) {
  LocusGenes* cell = mutableLocusGenes(genome, locusId);
  if (cell == nullptr || socket == 0 || socket >= cell->socketTypes.size() ||
      locusSocketOccupied(genome, locusId, socket)) {
    return false;
  }
  std::vector<SocketRecord> records = identityRecords(*cell);
  records.erase(records.begin() + socket);
  rebuildCellSockets(genome, *cell, locusId, records, genomeFrames(genome), nullptr);
  holdGeneDecimals(genome);  // D121
  return true;
}

// --- Extract --------------------------------------------------------------------------------

namespace {

// D181 (Genome.hpp, extractGenome): every settable gene of a cell read off a body built by `plan`
// that holds exactly the value the plan's program leaves there at BIRTH is read back as the plan's
// recipe value. `genome` names the plan's parts (same loci, by id and kind). Shapes that differ
// (a socket count, a template count) are left as read.
void readThroughSetters(Genome& genome, const Genome& plan) {
  const std::vector<ProgramCellValues> born = programBirthValues(plan);
  for (LocusGenes& cell : genome.loci) {
    const LocusGenes* recipe = nullptr;
    for (const LocusGenes& l : plan.loci) {
      if (l.locusId == cell.locusId) recipe = &l;
    }
    const ProgramCellValues* at = nullptr;
    for (const ProgramCellValues& v : born) {
      if (v.locusId == cell.locusId) at = &v;
    }
    if (recipe == nullptr || at == nullptr) continue;
    if (cell.socketTypes.size() == recipe->socketTypes.size() &&
        cell.socketTypes.size() == at->types.size()) {
      for (std::size_t s = 0; s < cell.socketTypes.size(); ++s) {
        if (cell.socketTypes[s] == at->types[s]) cell.socketTypes[s] = recipe->socketTypes[s];
      }
    }
    std::vector<RegisterTemplate>& tpl = cell.energyRegister.templates;
    const std::vector<RegisterTemplate>& rtpl = recipe->energyRegister.templates;
    if (tpl.size() == rtpl.size() && tpl.size() == at->drives.size()) {
      for (std::size_t t = 0; t < tpl.size(); ++t) {
        SocketLevels& d = tpl[t].drive;
        if (d.size() != rtpl[t].drive.size() || d.size() != at->drives[t].size()) continue;
        for (std::size_t s = 0; s < d.size(); ++s) {
          if (d[s] == at->drives[t][s]) d[s] = rtpl[t].drive[s];
        }
      }
    }
    for (std::size_t k = 0; k < cell.senseThresholds.size(); ++k) {
      if (cell.senseThresholds[k] == at->thresholds[k]) {
        cell.senseThresholds[k] = recipe->senseThresholds[k];
      }
    }
    if (static_cast<std::uint32_t>(std::lround(cell.storeCeiling)) == at->ceiling) {
      cell.storeCeiling = recipe->storeCeiling;  // D194
    }
  }
}

}  // namespace

Genome extractGenome(const Organism& organism, const std::vector<std::uint32_t>& exclude,
                     SetterRead read) {
  Genome genome;
  std::unordered_set<std::uint32_t> ids;
  for (const SkeletonNode& node : organism.nodes) {
    if (!node.alive || !isBodyCellType(node.neuron) || contains(exclude, node.id)) {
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
    genes.tasteRadiusFactor = node->tasteRadiusFactor;
    genes.senseConeDirection = node->senseConeDirection;
    genes.senseConeHalfAngle = node->senseConeHalfAngle;
    genes.senseConeRangeFactor = node->senseConeRangeFactor;
    genes.energyRegister = node->energyRegister;  // indexed by socket: nothing to re-key
    genes.socketTypes = node->socketTypes;
    genes.startingStore = node->startingStoreGene;
    genes.biteBytes = node->biteBytesGene;
    genes.cellGraceGene = node->cellGraceGene;
    genes.selfWeight = node->selfWeight;  // D148
    genes.senseThresholds = node->senseThresholds;  // D165
    genes.storeCeiling = static_cast<float>(node->storeCeiling);  // D194
    genome.loci.push_back(std::move(genes));
  }

  for (const NeuralAxon& axon : organism.neuralAxons) {
    // Unended axons are heritable (D102, 2026-11-28): an open axon whose source is a cell read
    // here and whose open end has no cell in the body (a free stick: a loose axon, D99, or a stick
    // left by a deleted cell) is read as an axon gene with no target, its reach its rest length.
    // An open axon whose source is gone has no socket to grow from and is not read (as before).
    const bool unended = axon.uncappedNodeId != 0 && axon.uncappedNodeId == axon.dstNodeId &&
                         ids.count(axon.srcNodeId) != 0 && axonHasFreeTip(organism, axon);
    if (axon.placentaJoin || (axon.uncappedNodeId != 0 && !unended) || ids.count(axon.srcNodeId) == 0 ||
        (!unended && ids.count(axon.dstNodeId) == 0)) {
      continue;
    }
    AxonGenes genes;
    genes.srcLocusId = axon.srcNodeId;
    genes.dstLocusId = unended ? 0u : axon.dstNodeId;
    genes.believeWeightGene = axon.believeWeightGene;
    genes.believeLearnRate = axon.believeLearnRate;
    genes.ruleA = axon.ruleA;
    genes.ruleB = axon.ruleB;
    genes.ruleC = axon.ruleC;
    genes.ruleD = axon.ruleD;
    genes.feedWeightGene = axon.feedWeightGene;
    genes.feedLearnRate = axon.feedLearnRate;
    genes.upkeepGraceGene = axon.upkeepGraceGene;
    // A bond grown by ray cast holds its reach apart from the distance it spans (D205): the reach
    // is the gene.
    genes.boneRestLength = axon.boneReach >= 0.0f       ? axon.boneReach
                           : axon.boneRestLength >= 0.0f ? axon.boneRestLength
                                                         : nominalBoneLength(kWorldCellSize);
    genes.boneMuscle = axon.boneMuscle;  // its direction is no gene (D185): its socket's
    genes.srcSocket = axon.srcSocket;
    genes.dstSocket = unended ? kNoSocket : axon.dstSocket;
    genes.layout = axon.layout;  // D202
    genes.growthShare = axon.growthShare;  // D207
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
  // The build program (D173) is not on the body: it is the carried plan's. It is read with the
  // genome when the plan still names this genome's parts (the same loci, by id and kind, in the
  // same order, and as many axon genes), so its recipe indices still mean what they meant; then
  // the re-anchoring below follows the program's tree (D177). Otherwise none.
  for (const SkeletonNode& node : organism.nodes) {
    if (node.plan == nullptr || node.plan->program.empty()) {
      continue;
    }
    const Genome& plan = *node.plan;
    bool same = plan.morphology.loci.size() == genome.morphology.loci.size() &&
                plan.axons.size() == genome.axons.size();
    for (std::size_t i = 0; same && i < plan.morphology.loci.size(); ++i) {
      same = plan.morphology.loci[i].nodeId == genome.morphology.loci[i].nodeId &&
             plan.morphology.loci[i].type == genome.morphology.loci[i].type;
    }
    if (same) {
      genome.program = plan.program;
      if (read == SetterRead::Recipe) {
        readThroughSetters(genome, plan);  // D181
      }
    }
    break;
  }
  // Local frames (D98): every value was copied in its cell's own frame. Where the body has
  // changed since it was built (a dead cell gave a cell a new attachment, a graft, a re-rooted
  // build order, a colony's other half), a cell's frame is not the one this genome's build tree
  // gives it: it is re-expressed in that frame, keeping the body's geometry (relative to the
  // first cell's socket 0). A body built from a genome and unchanged since reads back exactly.
  if (!genome.fruiting.buildOrder.empty()) {
    const SkeletonNode* root = organism.findNode(genome.fruiting.buildOrder.front());
    const float rootTurn = root != nullptr ? root->socketFrameTurn : 0.0f;
    GenomeFrames before;
    for (const StemLocusSpec& locus : genome.morphology.loci) {
      const SkeletonNode* node = organism.findNode(locus.nodeId);
      LocusFrame f;
      f.locusId = locus.nodeId;
      f.frame.hand = node->socketHand;
      f.frame.count = socketCount(*node);
      f.frame.turn = rootTurn == 0.0f ? node->socketFrameTurn
                                      : normalizeAngle(node->socketFrameTurn - rootTurn);
      before.push_back(f);
    }
    reanchorGenome(genome, before);
  }
  normaliseAxonSockets(genome);  // only a body whose axons were never seated
  seatPlacentaFeed(genome);      // and a placenta feed never seated (D122)
  normaliseSocketTypes(genome);  // build plans: every planned bond's socket is a junction
  seedStartingStores(genome);  // only loci never seeded (a body made without finalizeSpawn)
  holdGeneDecimals(genome);  // D121: read off a body, its real genes held to 6 decimals
  return genome;
}

// --- Copy with entropy ----------------------------------------------------------------------

Genome copyGenomeWithEntropy(const Genome& source, Rng& rng, const GenomeCopyRates& rates,
                             const PlacentaPlan& placenta, GenomeCopyReport* report) {
  Genome copy = source;
  const float r = rates.jitter;
  // The build tree the source's genes are written on (D98): a copy error that changes a cell's
  // attachment re-expresses that cell in its new frame (reanchorGenome).
  const BuildTree sourceTree = genomeBuildTree(source);

  // The bite gene (Paul 2026-11-29), each cell on a stream forked from the copy's (fork does not
  // advance it, so no other draw of the copy moved); keyed by the locus id (0: the placenta's cell).
  {
    const Rng biteBase = rng.fork(kChaosSaltBiteBytes);
    for (LocusGenes& locus : copy.loci) {
      Rng biteRng = biteBase.fork(locus.locusId);
      locus.biteBytes = copyBiteBytes(locus.biteBytes, r, biteRng);
    }
    Rng placentaRng = biteBase.fork(0);
    copy.fruiting.placenta.cell.biteBytes =
        copyBiteBytes(copy.fruiting.placenta.cell.biteBytes, r, placentaRng);
  }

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
    if (r > 0.0f) {
      // D185: the retired bone-angle gene's draw, made and discarded (no other draw moved).
      (void)jitterSigned(0.0f, r, rng);
    }
  }
  // A jittered rest length can change which built cell a cell hangs off (a tie of two sides).
  reanchorGenome(copy, genomeFramesOnTree(copy, sourceTree));

  // Handedness (D67): a discrete gene, copied exactly unless its rare mutation event fires (one
  // chance per copy at the structural rate, kMisalignmentRate = kEntropyRate by default). Drawn
  // here, before the structural errors (2026-11-27 (e); it was the last draw). Every value is
  // written in its cell's count (D98), so the flip alone makes the child the mirror image of the
  // parent; the structural errors are then seated in the child's (mirrored) geometry, along its
  // cells' counts, which gives the mirror of the seats the parent's hand would give.
  if (rates.structural > 0.0f && rng.chance(rates.structural)) {
    g.handedness = g.handedness == Handedness::Right ? Handedness::Left : Handedness::Right;
  }
  // Structural errors, seated in the child's hand, with the factory's placenta in the planned
  // layout when its position is known (natural births).
  applyStructuralErrors(copy, rates.structural, rng, placenta, report);
  normaliseAxonSockets(copy);  // ends the genome left unseated (no draws)
  // D180 (2026-12-04): no normaliseSocketTypes here any more. It made every planned bond's socket
  // a junction, for the bonds the old structural errors added; with those gone it only undid an
  // earlier generation's socket-type flip under a planned bond (which the copy no longer
  // migrates): a socket's type is a recipe gene, and the program reads it as it is (IS).
  {
    // A build-order transposition can change attachments (D98).
    const GenomeFrames before = genomeFrames(copy);
    copyFruitingGenes(copy, rates, rng);
    reanchorGenome(copy, before);
  }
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
    // D180 (2026-12-04): a mutated junction no longer moves the plan's bonds (D72/D83's
    // migration, reseatMutatedJunctions, is out of the copy): bonds come from the program, which
    // reads the socket's type as it now is (IS). No draws were made there.
  }
  // Grace genes (D95, 2026-11-27): positive, so multiplicative jitter, one draw per axon gene
  // (the plan axons in genome order, then the cord's and the placenta's feed axon), appended after
  // every other draw of the copy so no other gene's draw moved. None at rate 0.
  for (AxonGenes& a : copy.axons) {
    a.upkeepGraceGene = std::max(0.0f, jitterScale(a.upkeepGraceGene, r, rng));
  }
  copy.fruiting.join.axon.upkeepGraceGene =
      std::max(0.0f, jitterScale(copy.fruiting.join.axon.upkeepGraceGene, r, rng));
  copy.fruiting.placenta.cord.upkeepGraceGene =
      std::max(0.0f, jitterScale(copy.fruiting.placenta.cord.upkeepGraceGene, r, rng));
  // Socket count (D92, D100): one chance per socket per cell at the structural rate, appended
  // after every other draw of the copy (the loci in genome order, then the placenta's cell), so
  // no other gene's draw moved when they were added. None at rate 0. No re-anchoring: the build
  // tree depends on lengths only, and a cell hanging off a moved socket follows it rigidly.
  applySocketCountErrors(copy, rates.structural, rng, report);
  // Cell grace genes (D134): positive, so multiplicative jitter, one draw per cell (the loci in
  // genome order, then the placenta's cell), appended after every other draw of the copy so no
  // other gene's draw moved. None at rate 0.
  if (r > 0.0f) {
    for (LocusGenes& locus : copy.loci) {
      locus.cellGraceGene = std::max(0.0f, jitterScale(locus.cellGraceGene, r, rng));
    }
    copy.fruiting.placenta.cell.cellGraceGene =
        std::max(0.0f, jitterScale(copy.fruiting.placenta.cell.cellGraceGene, r, rng));
  }
  // Self weights (D148): signed, so additive jitter, kept on [-1, 1] (as believeWeightGene); one
  // draw per cell (the loci in genome order, then the placenta's cell), appended after every other
  // draw of the copy so no other gene's draw moved. None at rate 0.
  if (r > 0.0f) {
    for (LocusGenes& locus : copy.loci) {
      locus.selfWeight = std::clamp(jitterSigned(locus.selfWeight, r, rng), -1.0f, 1.0f);
    }
    copy.fruiting.placenta.cell.selfWeight =
        std::clamp(jitterSigned(copy.fruiting.placenta.cell.selfWeight, r, rng), -1.0f, 1.0f);
  }
  // Sense thresholds (D165): levels, copied like a valve (jitterLevel at the rate: one draw per
  // threshold, five per cell since touch lost its (2026-12-02), the loci in genome order, then the placenta's cell), appended after
  // every other draw of the copy so no other gene's draw moved. None at rate 0.
  if (r > 0.0f) {
    const auto jitterThresholds = [&](LocusGenes& locus) {
      // An index loop (not range-for): GCC 14 at -O2 reports a false -Wstringop-overflow on the
      // inlined range-for over this 5-byte array; the draws and their order are the same.
      for (std::size_t i = 0; i < kSenseThresholdCount; ++i) {
        locus.senseThresholds[i] = jitterLevel(locus.senseThresholds[i], r, rng);
      }
    };
    for (LocusGenes& locus : copy.loci) {
      jitterThresholds(locus);
    }
    jitterThresholds(copy.fruiting.placenta.cell);
    // Then the expected and care levels of every template (D202; D165's bits before), the loci
    // in genome order, then the placenta's cell, on the stacks as the structural errors left them.
    for (LocusGenes& locus : copy.loci) {
      jitterTemplateLevels(locus.energyRegister, r, rng);
    }
    jitterTemplateLevels(copy.fruiting.placenta.cell.energyRegister, r, rng);
  }
  // The program (D173), appended last, on its own stream forked from the copy's (fork does not
  // advance it: no draw of the copy moved, and the copy's stream is left as it was).
  {
    Rng programRng = rng.fork(kSaltProgram);
    copyProgramWithEntropy(copy, rates, programRng, report);
  }
  // Store ceilings (D194): one draw per cell with a ceiling (the loci in genome order, then the
  // placenta's cell), on their own stream forked from the copy's (no draw of the copy or of the
  // program moved). None at rate 0.
  if (r > 0.0f) {
    Rng ceilingRng = rng.fork(kSaltStoreCeiling);
    for (LocusGenes& locus : copy.loci) {
      locus.storeCeiling = copyStoreCeiling(locus.storeCeiling, r, ceilingRng);
    }
    copy.fruiting.placenta.cell.storeCeiling =
        copyStoreCeiling(copy.fruiting.placenta.cell.storeCeiling, r, ceilingRng);
  }
  // Axon layouts (D202 step 4): every axon gene's widths (genome order, then the cord's, then the
  // placenta's feed axon), on their own stream forked from the copy's (no earlier draw moved);
  // then the growth shares (D207) on the same stream. None at rate 0.
  if (r > 0.0f) {
    Rng layoutRng = rng.fork(kSaltSignalLayout);
    for (AxonGenes& a : copy.axons) {
      copySignalLayout(a.layout, r, layoutRng);
    }
    copySignalLayout(copy.fruiting.join.axon.layout, r, layoutRng);
    copySignalLayout(copy.fruiting.placenta.cord.layout, r, layoutRng);
    // Growth shares (D207): levels, copied like a valve (jitterLevel at the rate, one draw per
    // axon gene: genome order, then the cord's, then the placenta's feed axon), on the layouts'
    // stream after every layout draw (no earlier draw moved).
    for (AxonGenes& a : copy.axons) {
      a.growthShare = jitterLevel(a.growthShare, r, layoutRng);
    }
    copy.fruiting.join.axon.growthShare =
        jitterLevel(copy.fruiting.join.axon.growthShare, r, layoutRng);
    copy.fruiting.placenta.cord.growthShare =
        jitterLevel(copy.fruiting.placenta.cord.growthShare, r, layoutRng);
  }
  // The read head's strand (Paul 2026-12-24): a size, so copied as the other size genes are, at every
  // copy by a factor in [1 - r, 1 + r] (jitterScale's rule), in whole bytes by stochastic rounding,
  // so a short strand moves too. No scale moves a 0: it stays 0. A genome with none stays without.
  if (r > 0.0f && copy.fruiting.placenta.headStrand >= 0) {
    Rng strandRng = rng.fork(kSaltHeadStrand);
    std::int32_t& strand = copy.fruiting.placenta.headStrand;
    const double scaled =
        static_cast<double>(strand) * static_cast<double>(jitterScale(1.0f, r, strandRng));
    const double whole = std::floor(scaled);
    const double bytes = whole + strandRng.roundStochastic(static_cast<float>(scaled - whole));
    strand = static_cast<std::int32_t>(std::min(  // the integer's own limit
        bytes, static_cast<double>(std::numeric_limits<std::int32_t>::max())));
  }
  holdGeneDecimals(copy);  // D121: the copy's real genes held to 6 decimals
  return copy;
}

bool duplicateGenomeLocus(Genome& genome, std::uint32_t sourceId, Rng& rng,
                          const PlacentaPlan& placenta) {
  const bool done = duplicateLocus(genome, sourceId, rng, placenta);
  holdGeneDecimals(genome);  // D121
  return done;
}

bool insertGenomeLocus(Genome& genome, std::uint32_t sourceId, Rng& rng,
                       const PlacentaPlan& placenta) {
  const bool done = insertLocus(genome, sourceId, rng, placenta);
  holdGeneDecimals(genome);  // D121
  return done;
}

// --- Build ----------------------------------------------------------------------------------

BuildAttachChoice chooseBuildAttach(const Genome& genome, std::uint32_t locusId,
                                    const std::function<bool(std::uint32_t)>& built,
                                    const std::vector<ProgramGrowth>* growths) {
  // D177: the program's tree, when the genome has a program that grows this locus off a built
  // cell (or off the placenta).
  std::uint32_t programParent = 0;
  bool fromProgram = false;
  if (!genome.program.empty()) {
    std::vector<ProgramGrowth> local;
    if (growths == nullptr) {
      local = programGrowths(genome);
      growths = &local;
    }
    for (const ProgramGrowth& g : *growths) {
      if (g.locusId == locusId) {
        if (g.parentId == 0) {
          return {};  // grown off the placenta: it hangs off the placenta
        }
        if (built(g.parentId)) {
          programParent = g.parentId;
          fromProgram = true;
        }
        break;
      }
    }
  }
  struct Edge {
    std::uint32_t other = 0;
    float refLength = 0.0f;
    float sumLength = 0.0f;
    int count = 0;
  };
  std::vector<Edge> edges;
  for (const AxonGenes& genes : genome.axons) {
    const bool out = genes.srcLocusId == locusId;
    const bool in = genes.dstLocusId == locusId;
    if (out == in) {
      continue;
    }
    const std::uint32_t other = out ? genes.dstLocusId : genes.srcLocusId;
    if (!built(other)) {
      continue;
    }
    auto it = std::find_if(edges.begin(), edges.end(),
                           [&](const Edge& e) { return e.other == other; });
    if (it == edges.end()) {
      edges.push_back({other, genes.boneRestLength, 0.0f, 0});
      it = edges.end() - 1;
    }
    it->sumLength += genes.boneRestLength - it->refLength;
    ++it->count;
  }
  BuildAttachChoice choice;
  if (fromProgram) {
    for (const Edge& e : edges) {
      if (e.other == programParent) {
        choice.found = true;
        choice.attachLocusId = e.other;
        choice.restLength = e.sumLength == 0.0f
                                ? e.refLength
                                : e.refLength + e.sumLength / static_cast<float>(e.count);
        return choice;
      }
    }
    // No plan bone between them (a program that grows a recipe where another is planned): the
    // guess below.
  }
  for (const Edge& e : edges) {
    const float length = e.sumLength == 0.0f
                             ? e.refLength
                             : e.refLength + e.sumLength / static_cast<float>(e.count);
    if (!choice.found || length < choice.restLength) {
      choice.found = true;
      choice.attachLocusId = e.other;
      choice.restLength = length;
    }
  }
  return choice;
}

BuildAttach planBuildAttach(const Genome& genome, std::uint32_t locusId,
                            const std::function<std::uint32_t(std::uint32_t)>& builtNode) {
  BuildAttach attach;
  const BuildAttachChoice choice = chooseBuildAttach(
      genome, locusId, [&](std::uint32_t other) { return builtNode(other) != 0; });
  if (!choice.found) {
    return attach;
  }
  attach.found = true;
  attach.attachLocusId = choice.attachLocusId;
  attach.attachNodeId = builtNode(choice.attachLocusId);
  attach.restLength = choice.restLength;
  // The edge's direction attach -> new (D185, Paul 2026-12-04: a cell grows radially out of the
  // socket of the cell it grows from, as GROW lays it): the attach cell's socket that holds the
  // pair (the attach end of the first axon on the pair seated there), read in its frame (D98; the
  // genome's frames, the first cell's socket 0 at turn 0). With no such end, along the attach
  // cell's socket 0. (Until D185: D52's mean of the pair's bone-angle genes.)
  const GenomeFrames frames = genomeFrames(genome);
  const SocketFrame attachFrame = locusSocketFrame(genome, frames, choice.attachLocusId);
  std::uint8_t socket = kNoSocket;
  for (const AxonGenes& genes : genome.axons) {
    const bool in = genes.srcLocusId == choice.attachLocusId && genes.dstLocusId == locusId;
    const bool out = genes.srcLocusId == locusId && genes.dstLocusId == choice.attachLocusId;
    const std::uint8_t end = in ? genes.srcSocket : out ? genes.dstSocket : kNoSocket;
    if (end < attachFrame.count) {
      socket = end;
      break;
    }
  }
  attach.turn = localToLinkTurn(attachFrame, radialBoneTurn(socket, attachFrame.count));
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
  node.socketHand = genome.organism.handedness;  // its frame's turn is set where it is placed
  if (const LocusGenes* genes = genomeLocusGenes(genome, locus.nodeId)) {
    node.activationBias = genes->activationBias;
    node.tasteRadiusFactor = genes->tasteRadiusFactor;
    node.senseConeDirection = genes->senseConeDirection;
    node.senseConeHalfAngle = genes->senseConeHalfAngle;
    node.senseConeRangeFactor = genes->senseConeRangeFactor;
    node.energyRegister = genes->energyRegister;
    node.socketTypes = genes->socketTypes;
    node.startingStoreGene = genes->startingStore;
    node.biteBytesGene = genes->biteBytes;
    node.cellGraceGene = genes->cellGraceGene;
    node.selfWeight = genes->selfWeight;  // D148
    node.senseThresholds = genes->senseThresholds;  // D165
    node.storeCeiling = genes->storeCeiling > 0.0f  // D194: whole bytes
                            ? static_cast<std::uint32_t>(std::lround(genes->storeCeiling))
                            : 0u;
  }
  return node;
}

NeuralAxon buildAxon(const AxonGenes& genes, std::uint32_t srcNodeId, std::uint32_t dstNodeId,
                     std::size_t srcSocketCount) {
  NeuralAxon axon = makeDevelopmentalAxon(srcNodeId, dstNodeId);
  axon.believeWeightGene = genes.believeWeightGene;
  axon.believeLearnRate = genes.believeLearnRate;
  axon.ruleA = genes.ruleA;
  axon.ruleB = genes.ruleB;
  axon.ruleC = genes.ruleC;
  axon.ruleD = genes.ruleD;
  axon.feedWeightGene = genes.feedWeightGene;
  axon.feedLearnRate = genes.feedLearnRate;
  axon.upkeepGraceGene = genes.upkeepGraceGene;
  axon.boneRestLength = genes.boneRestLength;
  axon.boneAngle = radialBoneTurn(genes.srcSocket, srcSocketCount);  // D185
  axon.boneMuscle = genes.boneMuscle;
  axon.srcSocket = genes.srcSocket;
  axon.dstSocket = genes.dstSocket;
  axon.layout = genes.layout;  // D202
  axon.growthShare = genes.growthShare;  // D207
  // Learned state starts at the genes.
  axon.believeWeight = genes.believeWeightGene;
  axon.feedWeight = genes.feedWeightGene;
  return axon;
}

namespace {

// A template sized for a cell with `count` sockets (D92): [own, s0 .. s(n-1)] and n drives.
RegisterTemplate sizedTemplate(std::size_t count) {
  RegisterTemplate t;
  t.expected.assign(1 + count, SenseLevels{});
  t.care.assign(1 + count, SenseLevels{});
  t.drive.assign(count, 0);
  return t;
}

// The input slots of a body's cell that are wired (D165): its own slot and each socket an inbound
// capped axon from a live cell sits in.
std::vector<bool> bodyWiredSlots(const Organism& organism, const SkeletonNode& node,
                                 std::size_t count) {
  std::vector<bool> wired(1 + count, false);
  wired[kRegisterOwnSlot] = true;
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.dstNodeId != node.id || axon.srcNodeId == node.id || axon.uncappedNodeId != 0 ||
        axon.dstSocket >= count) {
      continue;
    }
    const SkeletonNode* src = organism.findNode(axon.srcNodeId);
    if (src != nullptr && src->alive) {
      wired[1 + axon.dstSocket] = true;
    }
  }
  return wired;
}

// The gen-0 seed patterns (D165): the old numeric seeds (an own level and one level for every
// socket, on the old 0..7 scale, levelSeed) converted at the seed thresholds, care on the wired
// slots (setTemplateFromLevels).
void seedTemplateBits(RegisterTemplate& t, float ownOldLevel, float socketOldLevel,
                      const std::vector<bool>& wired) {
  std::vector<float> levels(wired.size(), levelSeed(socketOldLevel));
  levels[kRegisterOwnSlot] = levelSeed(ownOldLevel);
  setTemplateFromLevels(t, levels, wired, seedSenseThresholds());
}

RegisterTemplate anyPatternTemplate(std::uint8_t level, std::size_t count,
                                    const std::vector<bool>& wired) {
  RegisterTemplate t = sizedTemplate(count);
  seedTemplateBits(t, kPushAnyPatternExpectedSeed, kPushAnyPatternExpectedSeed, wired);
  t.drive.fill(level);
  return t;
}

// Spawn jitter of a gen-0 template: the pattern and care bits are not jittered at spawn (D165:
// the seed is the converted pattern, as the sense thresholds have no spawn jitter); the draws the
// retired numeric pattern took (one per input slot, one for the width) are still made and
// discarded, so no other spawn draw moved (D11); the valves as in a copy
// (D116: a valve is a level; at the world's dial, per valve, a mutation event moves it one level
// up or down, reflecting at 0 and 63; copyDrive), so a valve seeded at 0 (an empty socket) stays 0
// unless its event fires, and then it opens one level. One draw per valve, as before.
void jitterSeedTemplate(RegisterTemplate& t, float entropyRate, Rng& rng) {
  const float rate = chaosJitterRate(entropyRate);
  for (std::size_t k = 0; k < t.expected.size(); ++k) {
    (void)rng.range(-rate, rate);  // the retired expected level's draw
  }
  (void)jitterScale(1.0f, rate, rng);  // the retired width's draw
  for (std::uint8_t& d : t.drive) {
    d = copyDrive(d, rate, rng);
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
    return linkToLocalTurn(cellSocketFrame(node), 0.0f);  // forward
  }
  // The body's forward axis (link-frame turn 0); the result is written in the cell's own frame.
  const float forward = 0.0f;
  const float bond = nominalBoneLength(kWorldCellSize);
  const float placentaX = std::sin(forward) * bond;
  const float placentaZ = std::cos(forward) * bond;
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.srcNodeId != mouth->id || axon.dstNodeId != node.id || axon.uncappedNodeId != 0 ||
        axon.boneRestLength <= 0.0f) {
      continue;
    }
    const float bone = axonBoneLinkTurn(organism, axon, mouth->id);
    const float cellX = std::sin(bone) * axon.boneRestLength;
    const float cellZ = std::cos(bone) * axon.boneRestLength;
    return linkToLocalTurn(cellSocketFrame(node),
                           normalizeAngle(std::atan2(placentaX - cellX, placentaZ - cellZ)));
  }
  return linkToLocalTurn(cellSocketFrame(node), forward);
}

void seedGen0CellGenes(const Organism& organism, SkeletonNode& node, float entropyRate,
                       Rng& rng) {
  // Gen-0 seed only (authored starting values, D57); evolution moves every one of them from here.
  // The routing is written by socket: the seed reads which cell type each socket sends to.
  const std::size_t count = socketCount(node);
  const std::vector<bool> wired = bodyWiredSlots(organism, node, count);
  // The emission sockets' seed drives and pattern as the cell's factory built it (D74, D107: the
  // gen-0 kite's genome authors the actuator's flagellum and waste vents, gen0KiteGenome; a body
  // made without such a genome has none): every seed template drives a vent or flagellum socket
  // the routing below leaves empty (no outbound axon) at the authored drive.
  const RegisterTemplate* authored =
      node.energyRegister.templates.empty() ? nullptr : &node.energyRegister.templates.front();
  const RegisterTemplate authoredCopy = authored != nullptr ? *authored : RegisterTemplate{};
  std::vector<RegisterTemplate> seeds;
  const auto typedRouting = [&](auto driveForType) {
    RegisterTemplate t = anyPatternTemplate(valveLevel(kPushEmptySocketDriveSeed), count, wired);
    for (std::size_t s = 0; s < count; ++s) {
      // The drive seed rounded once to its level here, at the seeding site (D116).
      t.drive[s] =
          valveLevel(driveForType(outboundTypeAt(organism, node, static_cast<std::uint8_t>(s))));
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
      [[fallthrough]];
    case NeuronType::Actuator:
      seeds.push_back(typedRouting([](NeuronType type) {
        return type == NeuronType::Computer ? kPushPeripheralDriveToComputerSeed
                                            : kPushEmptySocketDriveSeed;
      }));
      break;
    case NeuronType::Computer: {
      RegisterTemplate hungry = sizedTemplate(count);
      RegisterTemplate full = sizedTemplate(count);
      seedTemplateBits(hungry, kPushComputerOwnExpectedSeed, kPushComputerHungryExpectedSeed,
                       wired);
      seedTemplateBits(full, kPushComputerOwnExpectedSeed, kPushComputerFullExpectedSeed, wired);
      for (std::size_t s = 0; s < count; ++s) {
        const bool wired = hasOutboundAt(organism, node, static_cast<std::uint8_t>(s));
        hungry.drive[s] =
            valveLevel(wired ? kPushComputerHungryDriveSeed : kPushEmptySocketDriveSeed);
        full.drive[s] = valveLevel(wired ? kPushComputerFullDriveSeed : kPushEmptySocketDriveSeed);
      }
      seeds.push_back(hungry);
      seeds.push_back(full);
      break;
    }
    default:
      break;
  }
  // Socket types (D71, gen-0 seed, no draws): a socket holding a bond (any axon end of the cell)
  // is a junction; the computer's bud site is its socket facing the body frame's socket
  // kComputerBudSiteSocketSeed (counted from the body's forward axis as the gen-0 plans are
  // authored, hubSocketAngleRad: east), unless a bond holds it; every other socket keeps the type
  // its factory built it with (since 2026-11-27 the gen-0 kite's genome, which already has that
  // bud site and gives the actuator its flagellum; all vents for a body made without a genome).
  if (node.neuron == NeuronType::Computer && kComputerBudSiteSocketSeed < kRegisterSocketCount) {
    const std::uint8_t budSite = nearestFreeSocket(
        linkToLocalTurn(cellSocketFrame(node), hubSocketAngleRad(0.0f, kComputerBudSiteSocketSeed)),
        count, nullptr);
    node.socketTypes[budSite] = SocketType::BudSite;
  }
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.srcNodeId == axon.dstNodeId) {
      continue;
    }
    if (axon.srcNodeId == node.id && axon.srcSocket < node.socketTypes.size()) {
      node.socketTypes[axon.srcSocket] = SocketType::Junction;
    }
    if (axon.dstNodeId == node.id && axon.dstSocket < node.socketTypes.size()) {
      node.socketTypes[axon.dstSocket] = SocketType::Junction;
    }
  }
  // D165: the retired fill weight's spawn draw, made and discarded so no other spawn draw moved.
  (void)chaosJitterMultiplier(entropyRate, rng);
  node.tasteRadiusFactor =
      std::max(0.0f, chaosJitterFloat(kStemTasteRadiusSeedFactor, entropyRate, rng));
  // Sense cone (D94): the seeds of LocusGenes (Genome.hpp), jittered as the copy jitters them;
  // the direction looks at where the cell's placenta is built (gen0SenseConeDirection).
  const float signedJitter = signedGeneJitter(entropyRate);
  node.senseConeDirection = normalizeAngle(gen0SenseConeDirection(organism, node) +
                                           rng.range(-signedJitter, signedJitter));
  node.senseConeHalfAngle =
      std::clamp(chaosJitterFloat(kPerceptorFocusHalfAngle, entropyRate, rng), 0.0f, 3.14159265f);
  node.senseConeRangeFactor = std::max(
      0.0f,
      chaosJitterFloat(senseConeRangeSeedFactor(kPerceptorFocusHalfAngle), entropyRate, rng));
  // The bite gene (Paul 2026-11-29): its seed jittered as a copy jitters it, on a stream forked
  // from the spawn stream by the cell's id (fork does not advance it: no other spawn draw moved).
  {
    Rng biteRng = rng.fork(kChaosSaltBiteBytes ^ node.id);
    node.biteBytesGene =
        copyBiteBytes(static_cast<float>(kChompFieldBytes), chaosJitterRate(entropyRate), biteRng);
  }
  // The cell grace gene (D134): its seed (LocusGenes) jittered, on a stream of its own forked from
  // the spawn stream by the cell's id (fork does not advance it: no other spawn draw moved).
  {
    Rng graceRng = rng.fork(kSaltCellGrace ^ node.id);
    node.cellGraceGene =
        std::max(0.0f, chaosJitterFloat(LocusGenes{}.cellGraceGene, entropyRate, graceRng));
  }
  if (authored != nullptr) {
    for (RegisterTemplate& t : seeds) {
      for (std::size_t s = 0; s < count && s < authoredCopy.drive.size(); ++s) {
        const SocketType type = node.socketTypes[s];
        if ((type == SocketType::Vent || type == SocketType::Flagellum) &&
            !hasOutboundAt(organism, node, static_cast<std::uint8_t>(s))) {
          t.drive[s] = authoredCopy.drive[s];
        }
      }
      t.emission = authoredCopy.emission;
    }
  }
  node.energyRegister.templates.clear();
  for (RegisterTemplate& t : seeds) {
    jitterSeedTemplate(t, entropyRate, rng);
    node.energyRegister.templates.push_back(t);
  }
}

float placentaTasteRadiusSeed() {
  return geneDecimal(kStemTasteRadiusSeedFactor * std::sqrt(kEntropyRate));
}

LocusGenes placentaCellGenesAtSeed() {
  // The computer's hungry / full pair (its gen-0 patterns and widths). Drives (Paul, Question 12,
  // 2026-11-27): the convention of every gen-0 cell, a socket with no outbound axon at seed time
  // seeds kPushEmptySocketDriveSeed (0). At seed time (when it is built) a placenta's only axon is
  // its cord, which runs into it (hub -> placenta), so every drive seeds 0; a drive on the cord's
  // socket would move nothing anyway (no outbound axon there, and the socket is not empty). Before,
  // the hungry template drove all 8 sockets at 1.0, so a placenta pushed its store into sacs on its
  // empty sockets and every placenta fruited (2026-11-27 (c)). Unjittered.
  // Two sockets (Paul 2026-12-24): the join and the cord, both junctions, opposite each other
  // (where 0 and 4 of 8 were). Default values only: the count and the types are heritable (D92,
  // D71), and a genome file's own are read as written.
  LocusGenes genes;
  genes.socketTypes.assign(kPlacentaSocketSeed, SocketType::Junction);
  genes.tasteRadiusFactor = placentaTasteRadiusSeed();  // dialled down (Paul 2026-12-24)
  RegisterTemplate hungry = sizedTemplate(kPlacentaSocketSeed);
  RegisterTemplate full = sizedTemplate(kPlacentaSocketSeed);
  // D165: every slot wired (its bud cells' return axons may land on any socket).
  const std::vector<bool> all(1 + kPlacentaSocketSeed, true);
  seedTemplateBits(hungry, kPushComputerOwnExpectedSeed, kPushComputerHungryExpectedSeed, all);
  seedTemplateBits(full, kPushComputerOwnExpectedSeed, kPushComputerFullExpectedSeed, all);
  hungry.drive.fill(valveLevel(kPushEmptySocketDriveSeed));
  full.drive.fill(valveLevel(kPushEmptySocketDriveSeed));
  genes.energyRegister.templates.push_back(hungry);
  genes.energyRegister.templates.push_back(full);
  return genes;
}

void normaliseAxonSockets(Genome& genome) {
  const GenomeFrames frames = genomeFrames(genome);
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    const std::uint32_t id = locus.nodeId;
    std::vector<std::pair<std::uint32_t, std::uint8_t>> held;  // neighbour -> socket
    const std::size_t count = locusSocketCount(genome, id);
    SocketMask taken(count, false);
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
        if (other == 0) {
          // An unended gene (D102): it has no neighbour to share a socket with; an unseated one
          // takes the first free socket along the count (D185: no bone direction to go by).
          if (socket >= count || taken[socket]) {
            socket = nearestFreeSocket(0.0f, count, &taken);
          }
          taken[socket] = true;
          continue;
        }
        const auto it = std::find_if(held.begin(), held.end(),
                                     [&](const auto& h) { return h.first == other; });
        if (it != held.end()) {
          socket = it->second;  // twins and reverse axons share the neighbour's socket
          continue;
        }
        if (socket >= count || taken[socket]) {
          // Facing the other end's socket (D185: a bone runs radially out of its socket), in
          // this cell's frame (D98); with that end unseated too, socket 0's direction.
          const std::uint8_t farSocket = src ? a.dstSocket : a.srcSocket;
          const SocketFrame otherFrame = locusSocketFrame(genome, frames, other);
          const float direction =
              farSocket < otherFrame.count
                  ? linkToLocalTurn(locusSocketFrame(genome, frames, id),
                                    normalizeAngle(socketLinkTurn(otherFrame, farSocket) + kHalfTurn))
                  : 0.0f;
          socket = nearestFreeSocket(direction, count, &taken);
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
  // D133 (Paul 2026-11-29): a made-up gen-0 seed (D68-style) that search and evolution move:
  // three ticks of the paying cell's upkeep (x length / 1.26).
  genes.upkeepGraceGene = 3.0f;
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
    if (node.alive && isBodyCellType(node.neuron)) {
      organism.fruiting.buildOrder.push_back(node.id);
    }
  }
  // Seeds every starting store, water-filled by the capacities the body has (D194: read as the
  // body holds its values, SetterRead::Body, so each cell's store ceiling is the one it lives on,
  // not its plan's gestation ceiling).
  const Genome genome = extractGenome(organism, {}, SetterRead::Body);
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
  // (no bud site; since 2026-12-24 the default placenta has no other socket). An empty junction moves nothing, so the feed socket carries nothing until the
  // first cell exists. A body with no bud site keeps
  // the unseeded placenta genes (every drive 0, every socket a vent).
  const SkeletonNode* hub = organism.findNode(organism.computerNodeId);
  if (hub == nullptr) {
    return;
  }
  int budSite = -1;
  const std::size_t hubCount = socketCount(*hub);
  for (std::size_t k = 0; k < hubCount && budSite < 0; ++k) {
    const std::size_t s = (organism.fruiting.join.exitSocket + k) % hubCount;
    if (hub->socketTypes[s] == SocketType::BudSite) {
      budSite = static_cast<int>(s);
    }
  }
  if (budSite < 0) {
    return;
  }
  // The placenta counts from its cord (D98), so its planned sockets do not depend on which bud
  // site the cord leaves: a moved bud site keeps the feed (QA M1, 2026-11-27). The feed socket is
  // a gene of the plan (D122), seeded here by today's geometry (placentaFeedSeedSocket).
  LocusGenes& placenta = organism.fruiting.placenta.cell;
  organism.fruiting.placenta.cord.srcSocket = placentaFeedSeedSocket(socketCount(placenta));
  const PlacentaSockets planned{0, organism.fruiting.placenta.cord.srcSocket};
  placenta.socketTypes.fill(SocketType::Vent);
  if (planned.join < placenta.socketTypes.size()) {
    placenta.socketTypes[planned.join] = SocketType::Junction;
  }
  for (RegisterTemplate& t : placenta.energyRegister.templates) {
    t.drive.fill(valveLevel(kPushEmptySocketDriveSeed));
  }
  // The placenta feeds only the child's first cell (D89): one feed junction, driven.
  if (planned.feed < placenta.socketTypes.size()) {
    placenta.socketTypes[planned.feed] = SocketType::Junction;
    if (!placenta.energyRegister.templates.empty() &&
        planned.feed < placenta.energyRegister.templates.front().drive.size()) {
      placenta.energyRegister.templates.front().drive[planned.feed] =
          valveLevel(kPushComputerHungryDriveSeed);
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
  const GenomeFrames frames = genomeFrames(genome);  // the genome's frame (D98)
  // Its cells carry the plan they were built from (D123), so a read of the body takes its program
  // and with it its build tree (D177; 2026-12-04: without it a read re-guessed the tree).
  const auto plan = std::make_shared<const Genome>(genome);
  for (const StemLocusSpec& locus : genome.morphology.loci) {
    body.nodes.push_back(buildCell(genome, locus, locus.nodeId));
    body.nodes.back().plan = plan;
    setCellSocketFrame(body.nodes.back(), locusSocketFrame(genome, frames, locus.nodeId));
    if (locus.type == NeuronType::Computer && body.computerNodeId == 0) {
      body.computerNodeId = locus.nodeId;
    }
  }
  for (const AxonGenes& genes : genome.axons) {
    NeuralAxon axon = buildAxon(genes, genes.srcLocusId, genes.dstLocusId,
                                locusSocketCount(genome, genes.srcLocusId));  // twins: one each
    if (genes.dstLocusId == 0) {
      // An unended gene (D102): an open axon of its reach, its tip at an id no cell has.
      axon.dstNodeId = body.freshNodeId();
      axon.uncappedNodeId = axon.dstNodeId;
      axon.dstSocket = kNoSocket;
    }
    body.addNeuralAxon(std::move(axon));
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


// --- The build program's data (D173; moved here from BuildProgram.hpp, 2026-12-04) -----------

namespace build {

bool opIsTest(Op op) {
  return op == Op::Bit || op == Op::Is || op == Op::Has || op == Op::Kind || op == Op::Ge ||
         op == Op::Rx;
}
bool opUsesA(Op op) {
  switch (op) {
    case Op::Ptr:
    case Op::Grow:
    case Op::Wire:
    case Op::Bit:
    case Op::Is:
    case Op::Has:
    case Op::Kind:
    case Op::Rx:
    case Op::Loop:
    case Op::Label:
    case Op::Jmp:
    case Op::JmpIf:
      return true;
    default:
      return false;
  }
}
bool opUsesB(Op op) { return op == Op::Grow; }
bool opUsesGene(Op op) { return op == Op::Ge || op == Op::Set || op == Op::Add; }
bool opIsLabelled(Op op) { return op == Op::Label || op == Op::Jmp || op == Op::JmpIf; }

Instruction canonicalInstruction(Instruction in) {
  Instruction out;
  out.op = in.op;
  out.line = in.line;
  if (opUsesA(in.op)) {
    out.a = opIsLabelled(in.op) ? (in.a & kLabelTemplateMask) : in.a;
  }
  if (opUsesB(in.op)) {
    out.b = in.b;
  }
  if (opUsesGene(in.op)) {
    out.gene = in.gene;
    if (in.gene.kind == GeneKind::Threshold || in.gene.kind == GeneKind::Ceiling) {
      out.gene.offset = 0;  // a threshold or a ceiling is the cell's own: no socket
    }
    if (in.gene.kind == GeneKind::Ceiling) {
      out.gene.index = 0;  // and no template or sense
    }
    if (in.gene.kind == GeneKind::Type || in.gene.kind == GeneKind::Length) {
      out.gene.index = 0;  // a socket's own gene: no template or sense
    }
    out.value = in.value;
  }
  if (opIsTest(in.op)) {
    out.mode = in.mode;
    out.invert = in.invert;
  }
  return out;
}

bool sameInstruction(const Instruction& x, const Instruction& y) {
  return x.op == y.op && x.a == y.a && x.b == y.b &&
         std::memcmp(&x.value, &y.value, sizeof(float)) == 0 && x.gene.kind == y.gene.kind &&
         x.gene.offset == y.gene.offset && x.gene.index == y.gene.index && x.mode == y.mode &&
         x.invert == y.invert && x.line == y.line;
}

bool sameProgram(const Program& x, const Program& y) {
  if (x.size() != y.size()) {
    return false;
  }
  for (std::size_t i = 0; i < x.size(); ++i) {
    if (!sameInstruction(x[i], y[i])) {
      return false;
    }
  }
  return true;
}

int findLabel(const Program& program, int from, int templ) {
  const int want = complementTemplate(templ);
  const int n = static_cast<int>(program.size());
  for (int d = 1; d < n; ++d) {
    const int fwd = from + d;
    if (fwd < n && program[fwd].op == Op::Label && (program[fwd].a & kLabelTemplateMask) == want) {
      return fwd;
    }
    const int bwd = from - d;
    if (bwd >= 0 && program[bwd].op == Op::Label &&
        (program[bwd].a & kLabelTemplateMask) == want) {
      return bwd;
    }
    if (fwd >= n && bwd < 0) {
      break;
    }
  }
  return -1;
}

}  // namespace build

// --- Recipes (D173) ---------------------------------------------------------------------------

namespace {

const char* recipeKindName(NeuronType kind) {
  switch (kind) {
    case NeuronType::Mouth:
      return "mouth";
    case NeuronType::Perceptor:
      return "perceptor";
    case NeuronType::Computer:
      return "computer";
    case NeuronType::Actuator:
      return "actuator";
    case NeuronType::Placenta:  // no locus has it (its recipe is named by cellRecipeName)
    case NeuronType::None:
      break;
  }
  return "cell";
}

}  // namespace

std::size_t cellRecipeCount(const Genome& genome) { return genome.loci.size() + 1; }
std::size_t axonRecipeCount(const Genome& genome) { return genome.axons.size() + 1; }
std::size_t placentaRecipeIndex(const Genome& genome) { return genome.loci.size(); }
std::size_t feedRecipeIndex(const Genome& genome) { return genome.axons.size(); }

std::string cellRecipeName(const Genome& genome, std::size_t recipe) {
  if (recipe == placentaRecipeIndex(genome)) {
    return "placenta";
  }
  if (recipe >= genome.loci.size() || recipe >= genome.morphology.loci.size()) {
    return "#" + std::to_string(recipe);
  }
  const NeuronType kind = genome.morphology.loci[recipe].type;
  int nth = 0;
  for (std::size_t i = 0; i <= recipe; ++i) {
    nth += genome.morphology.loci[i].type == kind ? 1 : 0;
  }
  std::string name = recipeKindName(kind);
  if (nth > 1) {
    name += "#" + std::to_string(nth);
  }
  return name;
}

std::string axonRecipeName(const Genome& genome, std::size_t recipe) {
  if (recipe == feedRecipeIndex(genome)) {
    return "feed";
  }
  if (recipe >= genome.axons.size()) {
    return "#" + std::to_string(recipe);
  }
  return recipe == 0 ? std::string("kite") : "axon#" + std::to_string(recipe + 1);
}

int cellRecipeByName(const Genome& genome, const std::string& name) {
  for (std::size_t i = 0; i < cellRecipeCount(genome); ++i) {
    if (cellRecipeName(genome, i) == name) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

int axonRecipeByName(const Genome& genome, const std::string& name) {
  for (std::size_t i = 0; i < axonRecipeCount(genome); ++i) {
    if (axonRecipeName(genome, i) == name) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

std::vector<float> recipePlannedLengths(const Genome& genome, std::size_t recipe) {
  std::vector<float> lengths;
  if (recipe == placentaRecipeIndex(genome)) {
    lengths.assign(socketCount(genome.fruiting.placenta.cell), -1.0f);
    PlacentaSockets sockets;
    if (plannedPlacentaSockets(genome, sockets) && sockets.feed < lengths.size()) {
      lengths[sockets.feed] = placentaFeedLength(genome);
    }
    return lengths;
  }
  if (recipe >= genome.loci.size()) {
    return lengths;
  }
  const LocusGenes& genes = genome.loci[recipe];
  lengths.assign(socketCount(genes), -1.0f);
  // Every outbound axon gene of the locus plans its bone at its source socket (the first gene on
  // a socket wins: twins share it).
  for (const AxonGenes& axon : genome.axons) {
    if (axon.srcLocusId == genes.locusId && axon.dstLocusId != 0 &&
        axon.dstLocusId != genes.locusId && axon.srcSocket < lengths.size() &&
        lengths[axon.srcSocket] < 0.0f) {
      lengths[axon.srcSocket] = axon.boneRestLength;
    }
  }
  return lengths;
}

AxonGenes axonRecipeGenes(const Genome& genome, std::size_t recipe) {
  AxonGenes genes = axonGenesAtSeed();
  if (recipe == feedRecipeIndex(genome)) {
    genes = genome.fruiting.placenta.cord;
    genes.boneRestLength = placentaFeedLength(genome);
    genes.boneMuscle = false;  // a feed bone is never a muscle (as tryBuildStep builds it)
  } else if (recipe < genome.axons.size()) {
    genes = genome.axons[recipe];
  }
  genes.srcLocusId = 0;
  genes.dstLocusId = 0;
  genes.srcSocket = kNoSocket;
  genes.dstSocket = kNoSocket;
  return genes;
}

// --- The program's build tree: the dry run (D177) ----------------------------------------------

namespace {

using build::GeneKind;
using build::GenePath;
using build::Instruction;
using build::Op;
using build::Program;
using build::TestMode;

constexpr std::size_t kNoCell = static_cast<std::size_t>(-1);

struct DryCell {
  std::size_t recipe = 0;
  std::uint32_t locusId = 0;  // 0: the placenta
  NeuronType kind = NeuronType::None;
  SocketTypes types;
  std::vector<float> lengths;
  std::vector<SocketLevels> drives;  // per template
  SenseThresholds thresholds{};
  std::uint32_t ceiling = 0;  // D194
};

struct DryBond {
  std::size_t a = kNoCell;
  std::uint8_t sa = kNoSocket;
  std::size_t b = kNoCell;  // kNoCell: a loose end at (a, sa)
  std::uint8_t sb = kNoSocket;
};

class DryRun {
 public:
  explicit DryRun(const Genome& genome) : g_(genome), program_(genome.program) {
    const int n = static_cast<int>(program_.size());
    loopEndOf_.assign(n, -1);
    loopStartOf_.assign(n, -1);
    std::vector<int> open;
    for (int i = 0; i < n; ++i) {
      if (program_[i].op == Op::Loop) {
        open.push_back(i);
      } else if (program_[i].op == Op::LoopEnd && !open.empty()) {
        loopEndOf_[open.back()] = i;
        loopStartOf_[i] = open.back();
        open.pop_back();
      }
    }
    cells_.push_back(makeCell(placentaRecipeIndex(g_)));
  }

  std::vector<ProgramGrowth> run() {
    std::set<std::vector<int>> seen;
    std::size_t lociLeft = g_.loci.size();
    while (pc_ >= 0 && pc_ < static_cast<int>(program_.size()) && lociLeft > 0) {
      if (!seen.insert(stateKey()).second) {
        break;  // the head and the body's discrete state repeat: nothing new will be grown
      }
      const std::size_t before = growths_.size();
      if (!step()) {
        break;  // BIRTH
      }
      lociLeft -= growths_.size() - before;
    }
    return growths_;
  }

  // Every instruction the head can reach executing, with the head as it stood before and after it
  // (Paul 2026-12-24, the two-socket placenta's converter): run() and runToBirth() follow one path;
  // this follows both answers of every signal test (BIT, RX), which a dry run cannot know. False
  // when more than `maxStates` distinct states are met.
  static bool everyPath(const Genome& genome, std::size_t maxStates,
                        std::vector<ProgramHeadStep>& out) {
    std::set<std::vector<int>> seen;
    std::set<std::vector<int>> noted;
    std::vector<DryRun> open;
    open.emplace_back(genome);
    while (!open.empty()) {
      DryRun run(open.back());
      open.pop_back();
      while (run.pc_ >= 0 && run.pc_ < static_cast<int>(run.program_.size())) {
        if (!seen.insert(run.stateKey()).second) {
          break;
        }
        if (seen.size() > maxStates) {
          return false;
        }
        const Op op = run.program_[run.pc_].op;
        if (run.signalAnswer_ < 0 && (op == Op::Bit || op == Op::Rx)) {
          DryRun yes(run);
          yes.signalAnswer_ = 1;
          yes.step();
          yes.signalAnswer_ = -1;
          open.push_back(yes);
          run.signalAnswer_ = 0;
          run.step();
          run.signalAnswer_ = -1;
          continue;
        }
        ProgramHeadStep s;
        s.pc = static_cast<std::size_t>(run.pc_);
        s.cursorLocus = run.cells_[run.cursor_].locusId;
        s.sockets = run.count(run.cursor_);
        s.pointerBefore = run.pointer_;
        const bool on = run.step();
        s.pointerAfter = run.pointer_;
        if (noted.insert({static_cast<int>(s.pc), static_cast<int>(s.cursorLocus),
                          s.pointerBefore, s.pointerAfter}).second) {
          out.push_back(s);
        }
        if (!on) {
          break;  // BIRTH
        }
      }
    }
    return true;
  }

  // D181: as if born, on to BIRTH (true), or false (off the end, or the state repeats).
  bool runToBirth() {
    asIfBorn_ = true;
    std::set<std::vector<int>> seen;
    while (pc_ >= 0 && pc_ < static_cast<int>(program_.size())) {
      if (!seen.insert(stateKey()).second) {
        return false;
      }
      if (!step()) {
        return true;  // BIRTH
      }
    }
    return false;
  }

  // Where the head stands (after runToBirth: on BIRTH).
  void headAt(std::size_t& pc, std::uint32_t& cursorLocus, std::uint8_t& pointer) const {
    pc = static_cast<std::size_t>(pc_);
    cursorLocus = cells_[cursor_].locusId;
    pointer = pointer_;
  }

  std::vector<ProgramCellValues> cellValues() const {
    std::vector<ProgramCellValues> out;
    for (const DryCell& c : cells_) {
      if (c.locusId == 0) continue;  // the placenta
      ProgramCellValues v;
      v.locusId = c.locusId;
      v.types = c.types;
      v.drives = c.drives;
      v.thresholds = c.thresholds;
      v.ceiling = c.ceiling;
      out.push_back(std::move(v));
    }
    return out;
  }

 private:
  DryCell makeCell(std::size_t recipe) const {
    DryCell c;
    c.recipe = recipe;
    const LocusGenes* genes = nullptr;
    if (recipe == placentaRecipeIndex(g_)) {
      genes = &g_.fruiting.placenta.cell;
      c.kind = NeuronType::Placenta;  // KIND placenta (Paul 2026-12-24)
    } else {
      genes = &g_.loci[recipe];
      c.locusId = genes->locusId;
      c.kind = g_.morphology.loci[recipe].type;
    }
    c.types = genes->socketTypes;
    c.lengths = recipePlannedLengths(g_, recipe);
    for (const RegisterTemplate& t : genes->energyRegister.templates) {
      c.drives.push_back(t.drive);
    }
    c.thresholds = genes->senseThresholds;
    c.ceiling = genes->storeCeiling > 0.0f
                    ? static_cast<std::uint32_t>(std::lround(genes->storeCeiling))
                    : 0u;
    return c;
  }

  std::size_t count(std::size_t cell) const {
    return std::max<std::size_t>(1, cells_[cell].types.size());
  }
  std::uint8_t wrap(int socket, std::size_t cell) const {
    const int n = static_cast<int>(count(cell));
    return static_cast<std::uint8_t>(((socket % n) + n) % n);
  }
  std::size_t cellOfLocus(std::uint32_t locusId) const {
    for (std::size_t i = 1; i < cells_.size(); ++i) {
      if (cells_[i].locusId == locusId) {
        return i;
      }
    }
    return kNoCell;
  }
  bool socketHeld(std::size_t cell, std::uint8_t s) const {
    for (const DryBond& b : bonds_) {
      if ((b.a == cell && b.sa == s) || (b.b == cell && b.sb == s)) {
        return true;
      }
    }
    return false;
  }
  // The plan's neighbour that way: the first axon gene with an end at (cell, s) whose other end
  // is a grown cell, and that end's socket.
  bool planNeighbour(std::size_t cell, std::uint8_t s, std::size_t& other,
                     std::uint8_t& otherSocket) const {
    const std::uint32_t id = cells_[cell].locusId;
    if (id == 0) {
      return false;
    }
    for (const AxonGenes& a : g_.axons) {
      std::uint32_t o = 0;
      std::uint8_t os = kNoSocket;
      if (a.srcLocusId == id && a.srcSocket == s && a.dstLocusId != 0 && a.dstLocusId != id) {
        o = a.dstLocusId;
        os = a.dstSocket;
      } else if (a.dstLocusId == id && a.dstSocket == s && a.srcLocusId != id) {
        o = a.srcLocusId;
        os = a.srcSocket;
      } else {
        continue;
      }
      const std::size_t c = cellOfLocus(o);
      if (c != kNoCell && os < count(c)) {
        other = c;
        otherSocket = os;
        return true;
      }
    }
    return false;
  }
  void addBond(const DryBond& n) {
    for (const DryBond& b : bonds_) {
      if (b.a == n.a && b.sa == n.sa && b.b == n.b && b.sb == n.sb) {
        return;  // no new information (a twin, or a second loose end there)
      }
    }
    bonds_.push_back(n);
  }
  bool move(std::uint8_t socket) {
    for (const DryBond& b : bonds_) {
      if (b.b == kNoCell) {
        continue;
      }
      if (b.a == cursor_ && b.sa == socket) {
        cursor_ = b.b;
        pointer_ = b.sb;
        return true;
      }
      if (b.b == cursor_ && b.sb == socket) {
        cursor_ = b.a;
        pointer_ = b.sa;
        return true;
      }
    }
    return false;
  }

  bool readGene(const GenePath& p, float& v) const {
    const DryCell& c = cells_[cursor_];
    const std::uint8_t s = wrap(static_cast<int>(pointer_) + p.offset, cursor_);
    switch (p.kind) {
      case GeneKind::Type:
        if (s >= c.types.size()) return false;
        v = static_cast<float>(c.types[s]);
        return true;
      case GeneKind::Length:
        if (s >= c.lengths.size() || c.lengths[s] < 0.0f) return false;
        v = c.lengths[s];
        return true;
      case GeneKind::Drive:
        if (p.index < 0 || p.index >= static_cast<int>(c.drives.size()) ||
            s >= c.drives[p.index].size()) {
          return false;
        }
        v = static_cast<float>(c.drives[p.index][s]);
        return true;
      case GeneKind::Threshold:
        if (p.index < 0 || p.index >= static_cast<int>(kSignalBits) ||
            p.index == static_cast<int>(SenseBit::Touch)) {
          return false;
        }
        v = static_cast<float>(c.thresholds[senseThresholdSlot(static_cast<std::size_t>(p.index))]);
        return true;
      case GeneKind::Ceiling:
        v = static_cast<float>(c.ceiling);
        return true;
    }
    return false;
  }
  // SET and ADD as the machine writes them: folded into the gene's bounds by reflection (D64),
  // integer genes rounded (BuildProgram's settableGenes table, the same bounds).
  void writeGene(const GenePath& p, float v) {
    DryCell& c = cells_[cursor_];
    const std::uint8_t s = wrap(static_cast<int>(pointer_) + p.offset, cursor_);
    const auto fold = [](float x, float lo, float hi) {
      const float span = hi - lo;
      float t = std::fmod(x - lo, 2.0f * span);
      if (t < 0.0f) t += 2.0f * span;
      return std::round(lo + (t <= span ? t : 2.0f * span - t));
    };
    switch (p.kind) {
      case GeneKind::Type:
        c.types[s] = static_cast<SocketType>(
            static_cast<int>(fold(v, 0.0f, static_cast<float>(kSocketTypeCount - 1))));
        return;
      case GeneKind::Length:
        c.lengths[s] = v < 0.0f ? -v : v;
        return;
      case GeneKind::Drive:
        c.drives[p.index][s] = static_cast<std::uint8_t>(fold(v, 0.0f, kSignalLevelMax));
        return;
      case GeneKind::Threshold:
        c.thresholds[senseThresholdSlot(static_cast<std::size_t>(p.index))] =
            static_cast<std::uint8_t>(fold(v, 0.0f, kSignalLevelMax));
        return;
      case GeneKind::Ceiling:
        // One bound (D194: at least 1 byte, no top): reflected at it, rounded.
        c.ceiling = static_cast<std::uint32_t>(std::round(v < 1.0f ? 2.0f - v : v));
        return;
    }
  }

  bool test(const Instruction& in) const {
    const DryCell& c = cells_[cursor_];
    switch (in.op) {
      case Op::Is:
        return pointer_ < c.types.size() && static_cast<int>(c.types[pointer_]) == in.a;
      case Op::Kind:
        return static_cast<int>(c.kind) == in.a;
      case Op::Has: {
        std::size_t o = kNoCell;
        std::uint8_t os = kNoSocket;
        return in.a >= 0 && in.a < static_cast<int>(axonRecipeCount(g_)) &&
               planNeighbour(cursor_, pointer_, o, os);
      }
      case Op::Ge: {
        float v = 0.0f;
        return readGene(in.gene, v) && v >= in.value;
      }
      case Op::Bit:
      case Op::Rx:
        if (signalAnswer_ >= 0) return signalAnswer_ != 0;  // everyPath: this answer
        // No signals in a dry run; as if born (D187) the fill tests read true.
        return asIfBorn_ && in.a == static_cast<int>(SenseBit::Fill);
      default:
        return false;
    }
  }

  // One instruction; false at BIRTH.
  bool step() {
    const int pc = pc_;
    const Instruction& in = program_[pc];
    int next = pc + 1;
    switch (in.op) {
      case Op::Bit:
      case Op::Is:
      case Op::Has:
      case Op::Kind:
      case Op::Ge:
      case Op::Rx: {
        const bool t = test(in) != in.invert;
        flag_ = in.mode == TestMode::If ? t : in.mode == TestMode::And ? (flag_ && t) : (flag_ || t);
        break;
      }
      case Op::Do:
        if (!flag_) next = pc + 2;
        break;
      case Op::Jmp:
      case Op::JmpIf:
        if (in.op == Op::Jmp || flag_) {
          const int target = build::findLabel(program_, pc, in.a);
          if (target >= 0) next = target + 1;
        }
        break;
      case Op::Loop: {
        const int end = loopEndOf_[pc];
        if (in.a <= 0) {
          loopMarks_.erase(pc);
          next = end >= 0 ? end + 1 : static_cast<int>(program_.size());
        } else {
          loopMarks_[pc] = in.a;
        }
        break;
      }
      case Op::LoopEnd: {
        const int start = loopStartOf_[pc];
        const auto mark = start >= 0 ? loopMarks_.find(start) : loopMarks_.end();
        if (mark != loopMarks_.end()) {
          if (--mark->second > 0) {
            next = start + 1;
          } else {
            loopMarks_.erase(mark);
          }
        }
        break;
      }
      case Op::Label:
      case Op::Sep:  // D238
        break;
      case Op::Birth:
        return false;
      case Op::Ptr:
        pointer_ = wrap(static_cast<int>(pointer_) + in.a, cursor_);
        break;
      case Op::To:
        move(pointer_);
        break;
      case Op::Back:
        move(0);
        break;
      case Op::Grow:
        grow(in);
        break;
      case Op::Wire: {
        if (in.a < 0 || in.a >= static_cast<int>(axonRecipeCount(g_)) ||
            pointer_ >= count(cursor_)) {
          break;
        }
        std::size_t o = kNoCell;
        std::uint8_t os = kNoSocket;
        if (planNeighbour(cursor_, pointer_, o, os)) {
          addBond({cursor_, pointer_, o, os});
        } else {
          addBond({cursor_, pointer_, kNoCell, kNoSocket});
        }
        break;
      }
      case Op::Set:
      case Op::Add: {
        float v = 0.0f;
        if (readGene(in.gene, v)) {
          writeGene(in.gene, in.op == Op::Set ? in.value : v + in.value);
        }
        break;
      }
    }
    pc_ = next;
    return true;
  }

  void grow(const Instruction& in) {
    if (in.a < 0 || in.a >= static_cast<int>(g_.loci.size()) || in.b < 0 ||
        in.b >= static_cast<int>(axonRecipeCount(g_))) {
      return;  // no such recipe, or the placenta's
    }
    const std::size_t recipe = static_cast<std::size_t>(in.a);
    const std::uint32_t locusId = g_.loci[recipe].locusId;
    if (cellOfLocus(locusId) != kNoCell) {
      return;  // one cell per locus
    }
    const DryCell& c = cells_[cursor_];
    const std::uint8_t at = pointer_;
    if (at >= count(cursor_) || socketHeld(cursor_, at) || at >= c.lengths.size() ||
        c.lengths[at] < 0.0f) {
      return;
    }
    cells_.push_back(makeCell(recipe));
    addBond({cursor_, at, cells_.size() - 1, 0});
    growths_.push_back({locusId, cells_[cursor_].locusId, at});
  }

  std::vector<int> stateKey() const {
    std::vector<int> k = {pc_, static_cast<int>(cursor_), pointer_, flag_ ? 1 : 0,
                          static_cast<int>(cells_.size()), static_cast<int>(bonds_.size())};
    for (const auto& [loop, left] : loopMarks_) {
      k.push_back(loop);
      k.push_back(left);
    }
    k.push_back(-1);
    for (const DryCell& c : cells_) {
      for (SocketType t : c.types) k.push_back(static_cast<int>(t));
      for (const SocketLevels& d : c.drives) {
        for (std::uint8_t v : d) k.push_back(v);
      }
      for (std::uint8_t v : c.thresholds) k.push_back(v);
      k.push_back(static_cast<int>(c.ceiling));
    }
    return k;
  }

  const Genome& g_;
  const Program& program_;
  std::vector<int> loopEndOf_;
  std::vector<int> loopStartOf_;
  std::vector<DryCell> cells_;
  std::vector<DryBond> bonds_;
  std::vector<ProgramGrowth> growths_;
  std::map<int, int> loopMarks_;
  std::size_t cursor_ = 0;
  std::uint8_t pointer_ = 0;
  bool flag_ = false;
  bool asIfBorn_ = false;
  int signalAnswer_ = -1;  // everyPath: the answer the next signal test reads (-1: the dry run's)
  int pc_ = 0;
};

}  // namespace

std::vector<ProgramGrowth> programGrowths(const Genome& genome) {
  if (genome.program.empty() || genome.loci.size() != genome.morphology.loci.size()) {
    return {};
  }
  return DryRun(genome).run();
}

std::vector<ProgramCellValues> programBirthValues(const Genome& genome) {
  if (genome.program.empty() || genome.loci.size() != genome.morphology.loci.size()) {
    return {};
  }
  DryRun run(genome);
  if (!run.runToBirth()) {
    return {};
  }
  return run.cellValues();
}

bool programHeadSteps(const Genome& genome, std::size_t maxStates,
                      std::vector<ProgramHeadStep>& out) {
  out.clear();
  if (genome.program.empty() || genome.loci.size() != genome.morphology.loci.size()) {
    return false;
  }
  return DryRun::everyPath(genome, maxStates, out);
}

ProgramBirthHead programBirthHead(const Genome& genome) {
  ProgramBirthHead head;
  if (genome.program.empty() || genome.loci.size() != genome.morphology.loci.size()) {
    return head;
  }
  DryRun run(genome);
  if (!run.runToBirth()) {
    return head;
  }
  head.reached = true;
  run.headAt(head.pc, head.cursorLocus, head.pointer);
  return head;
}

// --- The program's copy errors (D173) ---------------------------------------------------------

namespace {

// One step up or down with equal odds, reflecting at [lo, hi] (hi < lo: no upper bound).
int stepInt(int v, int lo, int hi, Rng& rng) {
  const int d = rng.chance(0.5f) ? 1 : -1;
  int x = v + d;
  if (x < lo) {
    x = 2 * lo - x;
  }
  if (hi >= lo && x > hi) {
    x = 2 * hi - x;
  }
  if (hi >= lo && (x < lo || x > hi)) {
    x = lo;  // a one-value domain (lo == hi)
  }
  return x;
}

// One step up or down, unbounded (a turn or an offset: it wraps when run).
int stepFree(int v, Rng& rng) { return v + (rng.chance(0.5f) ? 1 : -1); }

// The integer bounds of `a` for an operation (lo, hi; hi < lo: no upper bound; unbounded both
// ways: the caller steps freely).
bool argBounds(const Genome& g, Op op, int& lo, int& hi) {
  switch (op) {
    case Op::Grow:
      lo = 0;
      hi = static_cast<int>(cellRecipeCount(g)) - 1;
      return true;
    case Op::Wire:
    case Op::Has:
      lo = 0;
      hi = static_cast<int>(axonRecipeCount(g)) - 1;
      return true;
    case Op::Bit:
    case Op::Rx:
      lo = 0;
      hi = static_cast<int>(kSignalBits) - 1;
      return true;
    case Op::Is:
      lo = 0;
      hi = static_cast<int>(kSocketTypeCount) - 1;
      return true;
    case Op::Kind:
      lo = 0;
      hi = static_cast<int>(NeuronType::Placenta);  // six kinds since 2026-12-24 (five before)
      return true;
    case Op::Loop:
      lo = 0;
      hi = -1;
      return true;
    default:
      return false;  // PTR: unbounded
  }
}

bool geneIsInteger(GeneKind k) { return k != GeneKind::Length; }
float geneHi(GeneKind k) {
  return k == GeneKind::Type ? static_cast<float>(kSocketTypeCount - 1)
                             : static_cast<float>(kSignalLevelMax);
}

// A real value's copy error, as genes are copied: an integer gene's level one step (SET, GE:
// reflecting at the gene's bounds, as a valve; ADD's step: unbounded), a length multiplicatively
// (SET, GE: a bone length) or additively (ADD's step, signed).
float jitterValue(const Instruction& in, float rate, Rng& rng) {
  if (in.gene.kind == GeneKind::Ceiling && in.op != Op::Add) {
    // D194: a ceiling (bytes) as the recipe's is copied: multiplicative, whole bytes, at least 1.
    return std::max(1.0f, std::round(jitterScale(in.value, rate, rng)));
  }
  if (geneIsInteger(in.gene.kind)) {
    const int v = static_cast<int>(std::lround(in.value));
    if (in.op == Op::Add) {
      return static_cast<float>(stepFree(v, rng));
    }
    return static_cast<float>(stepInt(v, 0, static_cast<int>(geneHi(in.gene.kind)), rng));
  }
  return in.op == Op::Add ? jitterSigned(in.value, rate, rng)
                          : std::max(0.0f, jitterScale(in.value, rate, rng));
}

Op otherOp(Op op, Rng& rng) {
  int k = rng.range(0, build::kOpCount - 2);
  if (k >= static_cast<int>(op)) {
    ++k;
  }
  return static_cast<Op>(k);
}

// One point mutation of one instruction (rule in Genome.hpp).
void pointMutate(const Genome& g, Instruction& in, float jitter, Rng& rng) {
  enum class Site { Opcode, Mode, Invert, A, B, GeneKindSite, Offset, Index, Value };
  std::vector<Site> sites = {Site::Opcode};
  if (build::opIsTest(in.op)) {
    sites.push_back(Site::Mode);
    sites.push_back(Site::Invert);
  }
  if (build::opUsesA(in.op)) sites.push_back(Site::A);
  if (build::opUsesB(in.op)) sites.push_back(Site::B);
  if (build::opUsesGene(in.op)) {
    sites.push_back(Site::GeneKindSite);
    if (in.gene.kind != GeneKind::Threshold && in.gene.kind != GeneKind::Ceiling) {
      sites.push_back(Site::Offset);
    }
    if (in.gene.kind == GeneKind::Drive || in.gene.kind == GeneKind::Threshold) {
      sites.push_back(Site::Index);
    }
    sites.push_back(Site::Value);
  }
  const Site site = sites[static_cast<std::size_t>(rng.range(0, static_cast<int>(sites.size()) - 1))];
  switch (site) {
    case Site::Opcode:
      in.op = otherOp(in.op, rng);
      if (build::opIsTest(in.op) == false) {
        in.mode = TestMode::If;
        in.invert = false;
      }
      break;
    case Site::Mode: {
      int m = rng.range(0, build::kTestModeCount - 2);
      if (m >= static_cast<int>(in.mode)) ++m;
      in.mode = static_cast<TestMode>(m);
      break;
    }
    case Site::Invert:
      in.invert = !in.invert;
      break;
    case Site::A: {
      if (build::opIsLabelled(in.op)) {
        in.a = (in.a ^ (1 << rng.range(0, build::kLabelTemplateBits - 1))) & build::kLabelTemplateMask;
        break;
      }
      int lo = 0;
      int hi = 0;
      in.a = argBounds(g, in.op, lo, hi) ? stepInt(in.a, lo, hi, rng) : stepFree(in.a, rng);
      break;
    }
    case Site::B:
      in.b = stepInt(in.b, 0, static_cast<int>(axonRecipeCount(g)) - 1, rng);
      break;
    case Site::GeneKindSite: {
      int k = rng.range(0, build::kGeneKindCount - 2);
      if (k >= static_cast<int>(in.gene.kind)) ++k;
      in.gene.kind = static_cast<GeneKind>(k);
      break;
    }
    case Site::Offset:
      in.gene.offset = stepFree(in.gene.offset, rng);
      break;
    case Site::Index:
      in.gene.index = in.gene.kind == GeneKind::Threshold
                          ? stepInt(in.gene.index, 0, static_cast<int>(kSignalBits) - 1, rng)
                          : stepInt(in.gene.index, 0, -1, rng);
      break;
    case Site::Value:
      in.value = jitterValue(in, jitter, rng);
      break;
  }
  in = build::canonicalInstruction(in);
  in.value = geneDecimal(in.value);  // D121
}

// The run an instruction heads, inside the segment that ends before `segmentEnd`: a LOOP with
// its body through its matching `}`, else itself. A LOOP whose `}` lies past the segment (or has
// none) is the LOOP alone: no copy error crosses a segment boundary (D184, D238).
std::size_t runEnd(const Program& p, std::size_t i, std::size_t segmentEnd) {
  if (p[i].op != Op::Loop) {
    return i;
  }
  int depth = 0;
  for (std::size_t j = i; j < segmentEnd; ++j) {
    if (p[j].op == Op::Loop) {
      ++depth;
    } else if (p[j].op == Op::LoopEnd && --depth == 0) {
      return j;
    }
  }
  return i;  // unmatched inside the segment: the LOOP alone
}

}  // namespace

std::vector<std::size_t> programSegmentStarts(const build::Program& program) {
  std::vector<std::size_t> starts;
  for (std::size_t i = 0; i < program.size(); ++i) {
    if (i == 0 || program[i].op == Op::Sep) {
      starts.push_back(i);
    }
  }
  return starts;
}

void copyProgramWithEntropy(Genome& genome, const GenomeCopyRates& rates, Rng& rng,
                            GenomeCopyReport* report) {
  const float s = rates.structural;
  if (s <= 0.0f || genome.program.empty()) {
    return;
  }
  // D184 (Paul 2026-12-04, "like telomeres: a shield that holds until it frays"), its bins since
  // D238 (Paul 2026-12-11) the program's segments (programSegmentStarts: each SEP opens one; the
  // instructions before the first SEP are the first; no SEP, one segment) in place of D184's
  // fixed 64-instruction blocks. Each segment has one trial at the rate; untripped, it copies
  // exactly. Tripped (a breach), each of its instructions (its opening SEP included) has one
  // chance at the rate; when it fires, a point mutation or a structural error with equal odds
  // (today's two per-instruction passes ran at the same rate), the structural op drawn with the
  // locus and axon mix. Every error stays in its segment.
  const Program& source = genome.program;
  const std::vector<std::size_t> starts = programSegmentStarts(source);
  Program out;
  out.reserve(source.size() + source.size() / 8 + 1);
  for (std::size_t k = 0; k < starts.size(); ++k) {
    const std::size_t segStart = starts[k];
    const std::size_t segEnd = k + 1 < starts.size() ? starts[k + 1] : source.size();
    const auto first = source.begin() + static_cast<std::ptrdiff_t>(segStart);
    const auto last = source.begin() + static_cast<std::ptrdiff_t>(segEnd);
    if (!rng.chance(s)) {
      out.insert(out.end(), first, last);
      continue;
    }
    if (report != nullptr) ++report->programSegmentsBreached;
    for (std::size_t i = segStart; i < segEnd;) {
      if (!rng.chance(s)) {
        out.push_back(source[i]);
        ++i;
        continue;
      }
      if (rng.chance(0.5f)) {
        Instruction in = source[i];
        pointMutate(genome, in, rates.jitter, rng);
        if (report != nullptr) ++report->programPointMutations;
        out.push_back(in);
        ++i;
        continue;
      }
      const std::size_t end = runEnd(source, i, segEnd);
      const StructuralOp op = drawStructuralOp(rng);
      switch (op) {
        case StructuralOp::Deletion:
          if (report != nullptr) ++report->programDeletions;
          i = end + 1;
          break;
        case StructuralOp::Duplication:
          if (report != nullptr) ++report->programDuplications;
          for (int twice = 0; twice < 2; ++twice) {
            out.insert(out.end(), source.begin() + static_cast<std::ptrdiff_t>(i),
                       source.begin() + static_cast<std::ptrdiff_t>(end + 1));
          }
          i = end + 1;
          break;
        case StructuralOp::Insertion: {
          if (report != nullptr) ++report->programInsertions;
          Instruction novel = source[i];
          novel.op = otherOp(novel.op, rng);
          if (!build::opIsTest(novel.op)) {
            novel.mode = TestMode::If;
            novel.invert = false;
          }
          out.push_back(build::canonicalInstruction(novel));
          out.push_back(source[i]);
          ++i;
          break;
        }
      }
    }
  }
  genome.program = std::move(out);
}

}  // namespace evolab
