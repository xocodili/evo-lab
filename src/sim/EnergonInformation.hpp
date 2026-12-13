#pragma once

#include "sim/Energon.hpp"
#include "sim/Chaos.hpp"
#include "sim/WorldConstants.hpp"

#include <cstdint>
#include <random>

namespace evolab {

// 256-slot palette: cool (low ordinal) → warm (high ordinal) = low → high information value.
inline constexpr int kEnergonEntropyDecayStep = 1;
// Max palette steps cooled per axon hop when eta → 0 (thermal dissipation along the wire).
inline constexpr int kEnergonHopCoolSpan = 32;

// Information-as-energy mass for one palette byte in [0, 1].
float energonInformationValue(std::uint8_t byte);

// Cool→warm rainbow RGB in [0, 1] (violet/blue at 0, red/orange at 255).
void energonPaletteRgb(std::uint8_t byte, float& r, float& g, float& b);

// Entropy: step byte down the palette (toward cool / disorder).
std::uint8_t energonDecayByte(std::uint8_t byte, int steps = kEnergonEntropyDecayStep);

// Axon hop basal cost: transmitted bytes cool by (1 − η) of kEnergonHopCoolSpan.
std::uint8_t energonHopCoolByte(std::uint8_t byte, float eta);

// The cornucopia's default byte (makeCornucopiaBlob). (The legacy cloaca's Distress and Baseline
// tiers were removed with the origin-based decay rates, D108, 2026-11-29.)
inline constexpr std::uint8_t kEnergonPaletteMate = 240u;

// A fresh field byte, as the vents extrude it: uniform on 0..255.
std::uint8_t energonRandomByte(Rng& rng);

void energonSetByteAt(EnergonBlob& blob, int index, std::uint8_t value);

// Food rot's share of the entropy dial (food-economy-v1 step 1; Paul, 2026-12-12): a half-life of
// kFoodHalfLifeDays at the default entropy rate, scaled by the world's dial. About 0.0128, so the
// food rate is about 0.000385 a tick at 0.03.
inline constexpr float kFoodRotShare =
    0.69314718f / (kFoodHalfLifeDays * static_cast<float>(kTicksPerDay) * kEntropyRate);
// Food's per-unit rot chance a tick at a world's entropy rate.
inline constexpr float foodRotRate(float entropyRate) { return entropyRate * kFoodRotShare; }

// The rot of one free, grounded string; `entropyRate` is the world's dial. A byte that reaches 0
// no longer exists (D108): the string is not compacted here; the field splits it there
// (EnergonField::splitAtDeadBytes). The cornucopia does not rot. Returns the value lost.
// - FoodFirstOrder (the default; food-economy-v1 step 1, Paul 2026-12-12): pure first-order decay,
//   no floor of one: energonRotBlobPerUnit at foodRotRate(entropyRate), so each byte of value v
//   loses Binomial(v, foodRotRate) a tick (half-life kFoodHalfLifeDays at the default dial).
// - FloorOfOne (the old rule, D139 as amended 2026-11-30; EVOLAB_ROT_RULE=floor): every byte
//   loses max(1, entropyRate x its value): at or below 1 / rate exactly 1 (no draw), above it the
//   share stochastically rounded (Rng::roundStochastic, one draw per such byte, tail to head).
// - PerUnitChance (EVOLAB_ROT_RULE=unit): energonRotBlobPerUnit at entropyRate itself.
// - StringBreak (EVOLAB_ROT_RULE=string): changes nothing here (see below).
std::uint64_t energonRotBlob(EnergonBlob& blob, float entropyRate, Rng& rng);

// REVIEW PROTOTYPE (agent rot2, 2026-12-06; not a ruling): the rot as a per-unit chance. Each unit
// of a byte has a `rate` chance of being taken each tick, so a byte of value v loses
// Binomial(v, rate): the same mean as today on a rich byte, the exponential law at every value
// (a worth-1 byte lasts 1 / rate ticks on average), no floor of one. A process-wide runtime switch
// so every rule runs in one build; the environment variable EVOLAB_ROT_RULE=unit sets
// PerUnitChance (at the entropy rate) at the first read, =floor sets FloorOfOne, unset or anything
// else gives the default FoodFirstOrder (the same sampler at the food rate).
// REVIEW PROTOTYPE (agent rot3, 2026-12-06; not a ruling): StringBreak, EVOLAB_ROT_RULE=string.
// Decay acts on bonds, not values: byte values never cool (energonRotBlob changes nothing); each
// rotting string (the same strings today's rule rots) has a `rate` chance a tick of losing one
// whole byte at a uniform index (energonStringBreakDraw), its value booked as decay. The field
// removes it (EnergonField::breakStrings): an end byte shortens the string, an interior byte
// splits it into two strings whose facing ends are at least two byte pitches apart (the removed
// byte's place stays empty, so they do not touch), a one-byte string is gone.
// (StringBreak keeps using the entropy rate, as before food-economy-v1.)
enum class EnergonRotRule : std::uint8_t {
  FloorOfOne = 0,
  PerUnitChance = 1,
  StringBreak = 2,
  FoodFirstOrder = 3,
  // PROBE (agent dryrot; Paul's ruling 2026-12-13, "rot is byte deletion, not value erosion"):
  // EVOLAB_ROT_RULE=delete. Every grounded string (not falling, not the cornucopia) loses whole
  // bytes: each byte is deleted with a per-byte chance a tick, foodRotRate(entropyRate) when wet
  // (the byte count halves in kFoodHalfLifeDays at the default dial), entropyRate x
  // energonDryRotShare() when dry and EVOLAB_DRY_HALFLIFE_TICKS is set (else the wet chance).
  // Surviving bytes keep their full value. A deletion at an end shortens the string; in the middle
  // it splits it in two (the pieces' facing ends at least two byte pitches apart, as StringBreak);
  // a string with no bytes left is removed. energonRotBlob changes nothing; the field deletes
  // (EnergonField::deleteBytes).
  Delete = 4
};
EnergonRotRule energonRotRule();
void setEnergonRotRule(EnergonRotRule rule);

// The per-unit-chance rot of one string (whatever the switch says). Exact inverse-CDF sampling of
// Binomial(v, rate) per byte from a table built once per rate (per thread): one 32-bit uniform
// per living byte (two bytes per 64-bit draw), tail to head, then a walk of about 1 + rate x v
// integer compares. Thresholds are the CDF in units of 2^-32 (the only approximation: a tail
// below 2^-32 is folded into the last entry). Returns the value lost; a byte stops at 0.
std::uint64_t energonRotBlobPerUnit(EnergonBlob& blob, float rate, Rng& rng);

// PROBE (dry rot, agent dryrot 2026-12-13; the sampler is the photodecay probe's): each unit of
// every byte of the string goes independently with chance p (a per-string rate, so no per-rate
// table): exact Bernoulli thinning of the string's units by geometric skips,
// G = floor(ln U / ln(1 - p)) units kept between losses (U uniform in (0, 1], 53 bits from one
// 64-bit draw), so about 1 + p x (the string's value) draws. Each byte's loss is Binomial(v, p)
// exactly (up to the double rounding of the two logs). p <= 0 draws nothing. Returns the value
// lost; a byte stops at 0.
std::uint64_t energonThinBlob(EnergonBlob& blob, double p, Rng& rng);

// The string rule's draw for one string this tick (whatever the switch says): with probability
// `rate` (one Rng::chance) the index of the byte that breaks out, uniform over the string
// (Rng::range), else -1. -1 for an empty string, the cornucopia or rate <= 0.
int energonStringBreakDraw(const EnergonBlob& blob, float rate, Rng& rng);

}  // namespace evolab
