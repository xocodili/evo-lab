#include "sim/NeuronSignal.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

namespace evolab {

int signalBitsFlipped(std::uint8_t before, std::uint8_t after) {
  return std::popcount(static_cast<unsigned>((before ^ after) & kSignalLevelMax));
}

std::uint8_t flipWithFaults(std::uint8_t before, std::uint8_t intended, float entropyRate,
                            Rng& rng) {
  std::uint8_t out = before;
  const unsigned flips = static_cast<unsigned>((before ^ intended) & kSignalLevelMax);
  for (unsigned b = 0; b < kSignalLevelBits; ++b) {
    if (((flips >> b) & 1u) != 0 && rng.unit() >= entropyRate) {
      out = static_cast<std::uint8_t>(out ^ (1u << b));  // flipped; a fault keeps the old value
    }
  }
  return out;
}

std::uint8_t jitterLevel(std::uint8_t level, float rate, Rng& rng) {
  // One draw: the event fires when u < rate, and given that, u < rate / 2 is a fair coin for the
  // direction.
  const float u = rng.unit();
  if (u >= rate) {
    return level;
  }
  const bool down = u < 0.5f * rate;
  if (down) {
    return level == 0 ? 1 : static_cast<std::uint8_t>(level - 1);
  }
  return level >= kSignalLevelMax ? static_cast<std::uint8_t>(kSignalLevelMax - 1)
                                  : static_cast<std::uint8_t>(level + 1);
}

std::uint8_t diurnalLightConfidence(float sunIntensity) {
  const float sun = std::clamp(sunIntensity, 0.0f, 1.0f);
  return static_cast<std::uint8_t>(std::lround(sun * static_cast<float>(kSignalLevelMax)));
}

std::uint32_t fieldLevelMax(unsigned width) {
  return width == 0 ? 0u
                    : static_cast<std::uint32_t>((std::uint64_t{1} << std::min(width, 32u)) - 1u);
}

std::uint32_t grayDecode(std::uint32_t code) {
  std::uint32_t level = code;
  for (unsigned shift = 1; shift < 32u; shift <<= 1) {
    level ^= level >> shift;
  }
  return level;
}

unsigned fieldOffset(const SignalLayout& layout, std::size_t sense) {
  unsigned offset = 0;
  for (std::size_t s = 0; s < sense && s < kSignalBits; ++s) {
    offset += layout[s];
  }
  return offset;
}

std::uint32_t fieldCode(SignalWord word, const SignalLayout& layout, std::size_t sense) {
  const unsigned width = layout[sense];
  const unsigned offset = fieldOffset(layout, sense);
  if (width == 0 || offset >= kSignalWordBits) {
    return 0;
  }
  return static_cast<std::uint32_t>((static_cast<std::uint64_t>(word) >> offset) &
                                    fieldLevelMax(width));
}

std::uint32_t fieldLevel(SignalWord word, const SignalLayout& layout, std::size_t sense) {
  return grayDecode(fieldCode(word, layout, sense));
}

float levelFraction(std::uint32_t level, unsigned width) {
  if (width == 0) {
    return 0.0f;
  }
  if (width == 1) {
    return static_cast<float>(level & 1u);  // 0 or 1 exactly (D165's bit)
  }
  return static_cast<float>(static_cast<double>(level) / static_cast<double>(fieldLevelMax(width)));
}

std::uint32_t senseLevel(float reading63, bool on, std::uint8_t threshold, std::size_t sense,
                         unsigned width) {
  if (width == 0 || !on) {
    return 0;
  }
  const std::uint32_t top = fieldLevelMax(width);
  if (width == 1 || sense == static_cast<std::size_t>(SenseBit::Touch)) {
    return top;  // D165's bit; touch is yes or no at every width
  }
  // The span on the 0..63 reading scale: from the threshold level (a level above 0: D165 sets
  // nothing at level 0) to the scale's top.
  const double lo = std::max(1.0, static_cast<double>(threshold));
  const double hi = static_cast<double>(kSignalLevelMax);
  const double r = static_cast<double>(reading63);
  double u = 1.0;
  if (lo < hi) {
    const bool logarithmic = sense == static_cast<std::size_t>(SenseBit::Taste) ||
                             sense == static_cast<std::size_t>(SenseBit::Light);
    u = logarithmic ? std::log(std::max(r, lo) / lo) / std::log(hi / lo) : (r - lo) / (hi - lo);
  }
  u = std::clamp(u, 0.0, 1.0);
  // Levels 1..top, each an equal share of u (the top level holds u = 1).
  const auto step = static_cast<std::uint64_t>(std::floor(u * static_cast<double>(top)));
  return static_cast<std::uint32_t>(1u + std::min<std::uint64_t>(step, top - 1u));
}

std::uint32_t requantiseLevel(std::uint32_t level, unsigned from, unsigned to) {
  if (level == 0 || to == 0 || from == 0) {
    return 0;
  }
  if (from == to) {
    return level;
  }
  const std::uint64_t fromTop = fieldLevelMax(from);
  const std::uint64_t toTop = fieldLevelMax(to);
  const std::uint64_t l = std::min<std::uint64_t>(level, fromTop);
  // The level at `to` whose share of the span holds the bottom of level l's share at `from`
  // (the encoding's bins: level 1 + floor(u x top)): 1 + floor((l - 1) toTop / fromTop).
  const unsigned __int128 num = static_cast<unsigned __int128>(l - 1u) * toTop;
  return static_cast<std::uint32_t>(1u + static_cast<std::uint64_t>(num / fromTop));
}

OwnSignal OwnSignal::fromBits(std::uint8_t bits) {
  OwnSignal s;
  for (std::size_t b = 0; b < kSignalBits; ++b) {
    s.width[b] = 1;
    s.code[b] = (bits >> b) & 1u;
  }
  return s;
}

std::uint8_t OwnSignal::onBits() const {
  std::uint8_t bits = 0;
  for (std::size_t b = 0; b < kSignalBits; ++b) {
    if (width[b] > 0 && code[b] != 0) {
      bits = static_cast<std::uint8_t>(bits | (1u << b));
    }
  }
  return bits;
}

int signalBitsFlipped(const OwnSignal& before, const OwnSignal& after) {
  int flipped = 0;
  for (std::size_t s = 0; s < kSignalBits; ++s) {
    const std::uint32_t mask = fieldLevelMax(std::max(before.width[s], after.width[s]));
    flipped += std::popcount((before.code[s] ^ after.code[s]) & mask);
  }
  return flipped;
}

OwnSignal flipWithFaults(const OwnSignal& before, const OwnSignal& intended, float entropyRate,
                         Rng& rng) {
  OwnSignal out = intended;
  for (std::size_t s = 0; s < kSignalBits; ++s) {
    const unsigned width = intended.width[s];
    const std::uint32_t flips = (before.code[s] ^ intended.code[s]) & fieldLevelMax(width);
    std::uint32_t code = before.code[s] & fieldLevelMax(width);
    for (unsigned b = 0; b < width; ++b) {
      if (((flips >> b) & 1u) != 0 && rng.unit() >= entropyRate) {
        code ^= 1u << b;  // flipped; a fault keeps the old value
      }
    }
    out.code[s] = code;
  }
  return out;
}

OwnSignal reexpressSignal(const OwnSignal& signal, const SignalLayout& widths) {
  OwnSignal out;
  out.width = widths;
  for (std::size_t s = 0; s < kSignalBits; ++s) {
    out.code[s] = signal.width[s] == widths[s]
                      ? signal.code[s]
                      : grayEncode(requantiseLevel(signal.level(s), signal.width[s], widths[s]));
  }
  return out;
}

SignalWord packForAxon(const OwnSignal& signal, const SignalLayout& layout) {
  std::uint64_t word = 0;
  unsigned offset = 0;
  for (std::size_t s = 0; s < kSignalBits; ++s) {
    const unsigned width = layout[s];
    if (width == 0) {
      continue;
    }
    const std::uint32_t code =
        width == signal.width[s]
            ? signal.code[s]
            : grayEncode(requantiseLevel(signal.level(s), signal.width[s], width));
    if (offset < kSignalWordBits) {
      word |= (static_cast<std::uint64_t>(code) & fieldLevelMax(width)) << offset;
    }
    offset += width;
  }
  return static_cast<SignalWord>(word);
}

void writeAxonSignal(NeuralAxon& axon, SignalWord word, std::uint64_t simTick) {
  axon.lastSentWord = word;
  axon.lastReceived.valid = true;
  axon.lastReceived.word = word;  // delivered exactly (signal faults are upstream, D165)
  axon.lastReceived.tick = simTick;
}

}  // namespace evolab
