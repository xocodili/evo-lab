#pragma once

#include "sim/Energon.hpp"
#include "sim/Chaos.hpp"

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

std::uint8_t energonRandomSunfallByte(Rng& rng);

void energonSetByteAt(EnergonBlob& blob, int index, std::uint8_t value);
// The rot (D139, 2026-11-30, amended the same day): every byte of the string loses
// max(1, rate x its value): at or below 1 / rate exactly 1 (no draw), above it the share
// stochastically rounded (Rng::roundStochastic, one draw per such byte, tail to head). A byte
// stops at 0. Returns the value lost. A byte that reaches 0 no longer exists (D108): the string is not compacted here;
// the field splits it there (EnergonField::splitAtDeadBytes). The cornucopia does not rot.
// (Review prototype: with energonRotRule() == PerUnitChance it calls energonRotBlobPerUnit.)
std::uint64_t energonRotBlob(EnergonBlob& blob, float rate, Rng& rng);

// REVIEW PROTOTYPE (agent rot2, 2026-12-06; not a ruling): the rot as a per-unit chance. Each unit
// of a byte has a `rate` chance of being taken each tick, so a byte of value v loses
// Binomial(v, rate): the same mean as today on a rich byte, the exponential law at every value
// (a worth-1 byte lasts 1 / rate ticks on average), no floor of one. A process-wide runtime switch
// (default FloorOfOne = the rule above, D139 as amended) so both rules run in one build; the
// environment variable EVOLAB_ROT_RULE=unit sets PerUnitChance at the first read.
// REVIEW PROTOTYPE (agent rot3, 2026-12-06; not a ruling): StringBreak, EVOLAB_ROT_RULE=string.
// Decay acts on bonds, not values: byte values never cool (energonRotBlob changes nothing); each
// rotting string (the same strings today's rule rots) has a `rate` chance a tick of losing one
// whole byte at a uniform index (energonStringBreakDraw), its value booked as decay. The field
// removes it (EnergonField::breakStrings): an end byte shortens the string, an interior byte
// splits it into two strings whose facing ends are at least two byte pitches apart (the removed
// byte's place stays empty, so they do not touch), a one-byte string is gone.
enum class EnergonRotRule : std::uint8_t { FloorOfOne = 0, PerUnitChance = 1, StringBreak = 2 };
EnergonRotRule energonRotRule();
void setEnergonRotRule(EnergonRotRule rule);

// The per-unit-chance rot of one string (whatever the switch says). Exact inverse-CDF sampling of
// Binomial(v, rate) per byte from a table built once per rate (per thread): one 32-bit uniform
// per living byte (two bytes per 64-bit draw), tail to head, then a walk of about 1 + rate x v
// integer compares. Thresholds are the CDF in units of 2^-32 (the only approximation: a tail
// below 2^-32 is folded into the last entry). Returns the value lost; a byte stops at 0.
std::uint64_t energonRotBlobPerUnit(EnergonBlob& blob, float rate, Rng& rng);

// The string rule's draw for one string this tick (whatever the switch says): with probability
// `rate` (one Rng::chance) the index of the byte that breaks out, uniform over the string
// (Rng::range), else -1. -1 for an empty string, the cornucopia or rate <= 0.
int energonStringBreakDraw(const EnergonBlob& blob, float rate, Rng& rng);

}  // namespace evolab
