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

// Food rot's share of the entropy dial (food-economy-v1 step 1; Paul, 2026-12-12): a half-life of
// kFoodHalfLifeDays at the default entropy rate, scaled by the world's dial. About 0.0128, so the
// food rate is about 0.000385 a tick at 0.03.
inline constexpr float kFoodRotShare =
    0.69314718f / (kFoodHalfLifeDays * static_cast<float>(kTicksPerDay) * kEntropyRate);
// Food's per-unit rot chance a tick at a world's entropy rate.
inline constexpr float foodRotRate(float entropyRate) { return entropyRate * kFoodRotShare; }

// The value rules' rot of one free, grounded blob (not the default: D242 deletes bytes, in the
// field's EnergonField::deleteBytes); `entropyRate` is the world's dial. It changes byte values and
// the blob's summed value; a byte that reaches 0 no longer exists (D108): the field removes it, a
// hole (EnergonField::removeDeadBytes). The cornucopia does not rot. Returns the value lost.
// - FoodFirstOrder (EVOLAB_ROT_RULE=value; food-economy-v1 step 1, Paul 2026-12-12): pure
//   first-order decay, no floor of one: energonRotBlobPerUnit at foodRotRate(entropyRate), so each
//   byte of value v loses Binomial(v, foodRotRate) a tick (half-life kFoodHalfLifeDays at the
//   default dial).
// - FloorOfOne (the old rule, D139 as amended 2026-11-30; EVOLAB_ROT_RULE=floor): every byte
//   loses max(1, entropyRate x its value): at or below 1 / rate exactly 1 (no draw), above it the
//   share stochastically rounded (Rng::roundStochastic, one draw per such byte, from byte 0 on).
// - PerUnitChance (REVIEW PROTOTYPE rot2, EVOLAB_ROT_RULE=unit): energonRotBlobPerUnit at
//   entropyRate itself.
// - Delete (the default, D242, Paul 2026-12-13: "rot is byte deletion, not value erosion"; unset,
//   EVOLAB_ROT_RULE=delete or anything else): changes nothing here. Every grounded blob (not
//   falling, not the cornucopia) loses whole bytes: each byte is deleted with a per-byte chance a
//   tick, foodRotRate(entropyRate) when wet, entropyRate x energonDryRotShare() when dry. Surviving
//   bytes keep their full value; a deletion leaves a hole; a blob with no bytes left is removed.
// (The string rule, EVOLAB_ROT_RULE=string, one break per string a tick, was retired with strings
// on 2026-12-14: one energon model.)
std::uint64_t energonRotBlob(EnergonBlob& blob, float entropyRate, Rng& rng);

enum class EnergonRotRule : std::uint8_t {
  FloorOfOne = 0,
  PerUnitChance = 1,
  FoodFirstOrder = 3,
  Delete = 4
};
EnergonRotRule energonRotRule();
void setEnergonRotRule(EnergonRotRule rule);

// The per-unit-chance rot of one blob (whatever the switch says). Exact inverse-CDF sampling of
// Binomial(v, rate) per byte from a table built once per rate (per thread): one 32-bit uniform
// per living byte (two bytes per 64-bit draw), from byte 0 on, then a walk of about 1 + rate x v
// integer compares. Thresholds are the CDF in units of 2^-32 (the only approximation: a tail
// below 2^-32 is folded into the last entry). Returns the value lost; a byte stops at 0.
std::uint64_t energonRotBlobPerUnit(EnergonBlob& blob, float rate, Rng& rng);

// PROBE (dry rot, agent dryrot 2026-12-13; the sampler is the photodecay probe's): each unit of
// every byte of the blob goes independently with chance p (a per-blob rate, so no per-rate
// table): exact Bernoulli thinning of the blob's units by geometric skips,
// G = floor(ln U / ln(1 - p)) units kept between losses (U uniform in (0, 1], 53 bits from one
// 64-bit draw), so about 1 + p x (the blob's value) draws. Each byte's loss is Binomial(v, p)
// exactly (up to the double rounding of the two logs). p <= 0 draws nothing. Returns the value
// lost; a byte stops at 0.
std::uint64_t energonThinBlob(EnergonBlob& blob, double p, Rng& rng);

}  // namespace evolab
