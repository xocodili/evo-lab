#pragma once

#include "sim/CellConstants.hpp"
#include "sim/NeuralAxon.hpp"

#include <cstdint>

namespace evolab {

// Signal levels (D60/D69, 2026-11-28): every cell secretes its own state as one of 64 levels,
// 6 bits of a byte (0..63), below the 0xA0 tag space, on the same alphabet for every cell. (The
// 8-level scale before it, 0..kNeuronConfidenceMax = 7, survives only as the scale the gen-0
// register seeds in StemPhysicsConstants.hpp are written on; Genome.cpp carries them over.)
inline constexpr unsigned kSignalLevelBits = 6u;
inline constexpr std::uint8_t kSignalLevelMax = static_cast<std::uint8_t>((1u << kSignalLevelBits) - 1u);
static_assert(kSignalLevelMax < kSignalTagReservedMin, "signal levels sit below the tag space");

// D202: the old "below 0xA0" tag check on a delivered byte (isNeuronConfidenceByte) is retired:
// a delivery's validity is its own flag (SignalPacket::valid), and every 32-bit word is a signal
// read by its axon's layout. (kSignalTagReservedMin stays the tag space of the 6-bit level scale.)

inline float confidenceToUnit(std::uint8_t confidence) {
  return static_cast<float>(confidence) / static_cast<float>(kSignalLevelMax);
}

// Bits a level change flips: popcount(old XOR new) over the 6 bits (D62/D69, the price of change).
int signalBitsFlipped(std::uint8_t before, std::uint8_t after);

// Signal entropy (D165 follow-up, Paul 2026-12-02; replaces D60's +-1 level loss on arrival):
// when a cell's signal changes from `before` to `intended`, each bit that flips has its own
// independent chance at the world's entropy rate of a fault, and a faulted bit fails to flip
// (keeps its old value). Bits that do not change never fault. One draw per flipping bit, in bit
// order. The cell still pays the flip's price (D69) for every bit it tried to flip.
std::uint8_t flipWithFaults(std::uint8_t before, std::uint8_t intended, float entropyRate,
                            Rng& rng);
// A level's +-1 jitter at a given event rate (D60's old signal loss, now only a valve's copy,
// D116): with probability `rate` the level moves one level, down or up with equal chance; a step
// past 0 or 63 reflects. One draw.
std::uint8_t jitterLevel(std::uint8_t level, float rate, Rng& rng);

// Photoreceptor ambient light: 0 = night, kSignalLevelMax = full sun.
std::uint8_t diurnalLightConfidence(float sunIntensity);

// --- Graded signals on a 32-bit axon (D202, Paul 2026-12-06) ----------------------------------
// The levels of a field of width w: 0..fieldLevelMax(w) = 2^w - 1 (w 0..32; 0 at width 0).
std::uint32_t fieldLevelMax(unsigned width);
// Gray code (Paul, D202): a field's binary level is Gray-coded before packing and decoded on read,
// so a step of one level flips exactly one bit.
inline std::uint32_t grayEncode(std::uint32_t level) { return level ^ (level >> 1); }
std::uint32_t grayDecode(std::uint32_t code);
// The bit offset of sense s's field in a word of this layout (fields packed in sense order).
unsigned fieldOffset(const SignalLayout& layout, std::size_t sense);
// Sense s's Gray-coded field in a word of this layout (0 at width 0).
std::uint32_t fieldCode(SignalWord word, const SignalLayout& layout, std::size_t sense);
// Sense s's binary level in a word of this layout (decoded).
std::uint32_t fieldLevel(SignalWord word, const SignalLayout& layout, std::size_t sense);
// The level as a fraction of its width, level / (2^w - 1) (0 at width 0). At width 1, 0 or 1.
float levelFraction(std::uint32_t level, unsigned width);

// Encoding one sense (D202): reading63 is the reading on the 0..63 level scale (clamp01(reading)
// x 63, not rounded); `on` is D165's rule (lround(reading63) above 0 and at least the cell's
// threshold for the sense; touch: above 0). Below it, level 0. At or above it the reading spreads
// over levels 1..2^w - 1: linearly between the threshold level (at least 1) and 63 for fill,
// acting and solid; logarithmically (geometric level boundaries between the threshold level and
// 63) for taste and light; touch stays yes or no (level 0 or the top level). At width 1 this is
// D165's bit exactly (level 1 when on).
std::uint32_t senseLevel(float reading63, bool on, std::uint8_t threshold, std::size_t sense,
                         unsigned width);
// A level at width `from` re-expressed at width `to`: 0 stays 0; level L >= 1 becomes the level at
// `to` whose share of the span holds the bottom of L's share (the encoding's equal shares):
// 1 + floor((L - 1)(2^to - 1) / (2^from - 1)). The identity when the widths agree; narrowing,
// the top level stays the top level. How an axon narrower than the cell's own signal
// carries it, and how the cell's last signal is read when its widths change.
std::uint32_t requantiseLevel(std::uint32_t level, unsigned from, unsigned to);

// The cell's own signal (D202, Paul's ruling 4: the cell hears what it sends): per sense, the
// Gray-coded level it emitted, at that sense's emission width, the finest width the sense has on
// any of the cell's outbound connected axons (stem::emissionWidths; 0: carried on none, neither
// heard nor emitted, Paul's strict ruling 4; all 0 in a cell with no outbound axon, one not yet
// switched on, or a dead one). It is what the cell
// pays the price of change on and what its signal faults act on (per flipping bit, sense order,
// low bit first: at width 1 per sense D165's bit order), and every outbound axon's field is
// derived from it (requantiseLevel to the axon's width; Gray-coded into its word).
struct OwnSignal {
  SignalLayout width{};
  std::array<std::uint32_t, kSignalBits> code{};  // Gray-coded level per sense
  // A width-1 signal of every sense from D165's 6-bit pattern (tests and conversions).
  static OwnSignal fromBits(std::uint8_t bits);
  std::uint32_t level(std::size_t sense) const { return grayDecode(code[sense]); }
  bool heard(std::size_t sense) const { return width[sense] > 0; }
  // The sense's level as a fraction of its width (0 when not heard).
  float fraction(std::size_t sense) const { return levelFraction(level(sense), width[sense]); }
  // Bit s: sense s is above its threshold (level > 0). At width 1 per sense, D165's 6-bit signal.
  std::uint8_t onBits() const;
  bool operator==(const OwnSignal&) const = default;
};
// Bits flipped from one own signal to another of the same widths (popcount of the Gray codes'
// XOR over every field): the price of change (D69).
int signalBitsFlipped(const OwnSignal& before, const OwnSignal& after);
// The fault law (D165 amendment) on the own signal: each bit that flips faults at the entropy
// rate and keeps its old value; one draw per flipping bit, senses in order, low bit first.
// `before` and `intended` have the same widths.
OwnSignal flipWithFaults(const OwnSignal& before, const OwnSignal& intended, float entropyRate,
                         Rng& rng);
// `signal` re-expressed at `widths` (each sense's level requantised; a sense newly heard starts at
// level 0).
OwnSignal reexpressSignal(const OwnSignal& signal, const SignalLayout& widths);
// The word an axon of this layout carries of the cell's own signal: each carried sense's level
// requantised from the signal's width to the axon's, Gray-coded, packed in sense order.
SignalWord packForAxon(const OwnSignal& signal, const SignalLayout& layout);

// Send one word along an axon: it is delivered exactly (lastReceived.word == the word sent; the
// signal faults of D165 act on the cell's own signal, before this). The light going out of a
// dead cell (D66) and tests write through it.
void writeAxonSignal(NeuralAxon& axon, SignalWord word, std::uint64_t simTick);

}  // namespace evolab
