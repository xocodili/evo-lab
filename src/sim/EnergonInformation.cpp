#include "sim/EnergonInformation.hpp"
#include "sim/Chaos.hpp"

#include "sim/EnergonString.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

namespace evolab {

float energonInformationValue(std::uint8_t byte) {
  return static_cast<float>(byte) / 255.0f;
}

void energonPaletteRgb(std::uint8_t byte, float& r, float& g, float& b) {
  // Hue 240° (cool blue-violet) → 0° (warm red); fixed saturation/value for legibility.
  const float t = static_cast<float>(byte) / 255.0f;
  const float hue = (1.0f - t) * 240.0f;
  const float s = 0.82f;
  const float v = 0.55f + 0.40f * t;
  const float c = v * s;
  const float hPrime = hue / 60.0f;
  const float x = c * (1.0f - std::abs(std::fmod(hPrime, 2.0f) - 1.0f));
  const float m = v - c;

  float rp = 0.0f;
  float gp = 0.0f;
  float bp = 0.0f;
  if (hue < 60.0f) {
    rp = c;
    gp = x;
  } else if (hue < 120.0f) {
    rp = x;
    gp = c;
  } else if (hue < 180.0f) {
    gp = c;
    bp = x;
  } else if (hue < 240.0f) {
    gp = x;
    bp = c;
  } else if (hue < 300.0f) {
    rp = x;
    bp = c;
  } else {
    rp = c;
    bp = x;
  }
  r = rp + m;
  g = gp + m;
  b = bp + m;
}

std::uint8_t energonDecayByte(std::uint8_t byte, int steps) {
  if (steps <= 0) {
    return byte;
  }
  const int cooled = static_cast<int>(byte) - steps;
  return static_cast<std::uint8_t>(std::max(0, cooled));
}

std::uint8_t energonHopCoolByte(std::uint8_t byte, float eta) {
  if (byte == 0 || eta >= 1.0f - 1.0e-5f) {
    return byte;
  }
  const int steps = std::max(
      1, static_cast<int>(std::lround((1.0f - eta) * static_cast<float>(kEnergonHopCoolSpan))));
  return energonDecayByte(byte, steps);
}

std::uint8_t energonRandomByte(Rng& rng) {
  std::uniform_int_distribution<int> dist(0, 255);
  return static_cast<std::uint8_t>(dist(rng));
}

void energonSetByteAt(EnergonBlob& blob, int index, std::uint8_t value) {
  if (index < 0 || index >= blob.remaining) {
    return;
  }
  blob.bytes[index] = value;
}

namespace {

// The switch (review prototypes rot2/rot3; default food-economy-v1): -1 unread, else an
// EnergonRotRule.
std::atomic<int> gRotRule{-1};

EnergonRotRule rotRuleFromEnvironment() {
  const char* v = std::getenv("EVOLAB_ROT_RULE");
  if (v != nullptr && (std::strcmp(v, "unit") == 0 || std::strcmp(v, "1") == 0)) {
    return EnergonRotRule::PerUnitChance;
  }
  if (v != nullptr && (std::strcmp(v, "string") == 0 || std::strcmp(v, "2") == 0)) {
    return EnergonRotRule::StringBreak;
  }
  if (v != nullptr && std::strcmp(v, "delete") == 0) {
    return EnergonRotRule::Delete;  // PROBE (dryrot): byte deletion
  }
  if (v != nullptr && (std::strcmp(v, "floor") == 0 || std::strcmp(v, "0") == 0)) {
    return EnergonRotRule::FloorOfOne;  // the rule before food-economy-v1 (D139 as amended)
  }
  if (v != nullptr && std::strcmp(v, "value") == 0) {
    return EnergonRotRule::FoodFirstOrder;  // D241's value erosion (food-economy-v1 step 1)
  }
  // The default (D242, Paul 2026-12-13): rot is byte deletion, not value erosion.
  return EnergonRotRule::Delete;
}

// Binomial(v, rate) for v = 1..255 as inverse-CDF thresholds: entry k of value v is
// floor(P(loss <= k) x 2^32); a uniform u in [0, 2^32) loses the number of entries <= u. A value's
// list stops at the first k whose threshold reaches 2^32 (loss <= k always) or at k = v.
struct BinomialRotTable {
  std::uint32_t rateBits = 0;
  bool built = false;
  std::array<std::uint16_t, 256> offset{};
  std::array<std::uint8_t, 256> count{};
  std::vector<std::uint32_t> thresholds;
  // Indexed search (Chen & Asau 1974): guide[v][b] = the number of value v's thresholds at or
  // below b x 2^27, so a uniform in bucket b (its top 5 bits) starts its walk there.
  static constexpr int kGuideBits = 5;
  std::array<std::array<std::uint8_t, 1u << kGuideBits>, 256> guide{};

  void build(float rate, std::uint32_t bits) {
    rateBits = bits;
    built = true;
    thresholds.clear();
    const double p = static_cast<double>(rate);
    const double q = 1.0 - p;
    constexpr double kScale = 4294967296.0;  // 2^32
    for (int v = 1; v <= 255; ++v) {
      offset[static_cast<std::size_t>(v)] = static_cast<std::uint16_t>(thresholds.size());
      double pmf = std::pow(q, v);
      double cdf = 0.0;
      int n = 0;
      for (int k = 0; k < v; ++k) {
        cdf += pmf;
        const double t = std::floor(cdf * kScale);
        if (t >= kScale) {
          break;
        }
        thresholds.push_back(static_cast<std::uint32_t>(t));
        ++n;
        pmf *= (static_cast<double>(v - k) / static_cast<double>(k + 1)) * (p / q);
      }
      count[static_cast<std::size_t>(v)] = static_cast<std::uint8_t>(n);
      const std::uint32_t* t = thresholds.data() + offset[static_cast<std::size_t>(v)];
      for (std::uint32_t b = 0; b < (1u << kGuideBits); ++b) {
        const std::uint32_t floorU = b << (32 - kGuideBits);
        std::uint8_t g = 0;
        while (g < n && t[g] <= floorU) {
          ++g;
        }
        guide[static_cast<std::size_t>(v)][b] = g;
      }
    }
  }

  std::uint32_t sample(std::uint8_t v, std::uint32_t u) const {
    const std::uint32_t* t = thresholds.data() + offset[v];
    const std::uint32_t n = count[v];
    std::uint32_t k = guide[v][u >> (32 - kGuideBits)];
    while (k < n && u >= t[k]) {
      ++k;
    }
    return k;
  }
};

const BinomialRotTable& binomialRotTable(float rate) {
  // A few rates per thread (a search thread runs its rooms at the world's rate and twice it).
  thread_local std::array<BinomialRotTable, 4> cache;
  thread_local std::size_t next = 0;
  std::uint32_t bits = 0;
  std::memcpy(&bits, &rate, sizeof bits);
  for (const BinomialRotTable& t : cache) {
    if (t.built && t.rateBits == bits) {
      return t;
    }
  }
  BinomialRotTable& slot = cache[next];
  next = (next + 1) % cache.size();
  slot.build(rate, bits);
  return slot;
}

}  // namespace

EnergonRotRule energonRotRule() {
  int r = gRotRule.load(std::memory_order_relaxed);
  if (r < 0) {
    r = static_cast<int>(rotRuleFromEnvironment());
    int expected = -1;
    gRotRule.compare_exchange_strong(expected, r, std::memory_order_relaxed);
    r = gRotRule.load(std::memory_order_relaxed);
  }
  return static_cast<EnergonRotRule>(r);
}

void setEnergonRotRule(EnergonRotRule rule) {
  gRotRule.store(static_cast<int>(rule), std::memory_order_relaxed);
}

std::uint64_t energonRotBlobPerUnit(EnergonBlob& blob, float rate, Rng& rng) {
  if (rate <= 0.0f || blob.remaining == 0 || blob.cornucopia) {
    return 0;
  }
  const BinomialRotTable& table = binomialRotTable(std::min(rate, 1.0f));
  std::uint64_t lost = 0;
  std::uint64_t draw = 0;
  bool half = false;  // the low 32 bits of `draw` are still unused
  for (int i = 0; i < blob.remaining; ++i) {
    const std::uint8_t v = blob.bytes[i];
    if (v == 0) {
      continue;
    }
    std::uint32_t u = 0;
    if (half) {
      u = static_cast<std::uint32_t>(draw);
      half = false;
    } else {
      draw = rng();
      u = static_cast<std::uint32_t>(draw >> 32);
      half = true;
    }
    const std::uint32_t loss = table.sample(v, u);
    blob.bytes[i] = static_cast<std::uint8_t>(v - loss);
    lost += loss;
  }
  return lost;
}

std::uint64_t energonThinBlob(EnergonBlob& blob, double p, Rng& rng) {
  if (!(p > 0.0) || blob.remaining == 0 || blob.cornucopia) {
    return 0;
  }
  std::uint64_t total = 0;
  for (int i = 0; i < blob.remaining; ++i) {
    total += blob.bytes[i];
  }
  if (total == 0) {
    return 0;
  }
  // The index (in units, tail to head, before this call) of the next unit lost.
  const bool all = p >= 1.0;
  const double invLogKeep = all ? 0.0 : 1.0 / std::log1p(-p);  // < 0
  auto skip = [&]() -> double {
    if (all) {
      return 0.0;
    }
    const double u = static_cast<double>((rng() >> 11) + 1) * (1.0 / 9007199254740992.0);
    return std::floor(std::log(u) * invLogKeep);  // units kept before the next loss
  };
  double next = skip();
  if (next >= static_cast<double>(total)) {
    return 0;
  }
  std::uint64_t lost = 0;
  std::uint64_t start = 0;  // the first unit of byte i
  for (int i = 0; i < blob.remaining && next < static_cast<double>(total); ++i) {
    const std::uint8_t v = blob.bytes[i];
    const std::uint64_t end = start + v;
    std::uint32_t loss = 0;
    while (next < static_cast<double>(end)) {
      ++loss;
      next += 1.0 + skip();
    }
    blob.bytes[i] = static_cast<std::uint8_t>(v - loss);
    lost += loss;
    start = end;
  }
  return lost;
}

int energonStringBreakDraw(const EnergonBlob& blob, float rate, Rng& rng) {
  if (rate <= 0.0f || blob.remaining == 0 || blob.cornucopia) {
    return -1;
  }
  if (!rng.chance(rate)) {
    return -1;
  }
  return rng.range(0, static_cast<int>(blob.remaining) - 1);
}

std::uint64_t energonRotBlob(EnergonBlob& blob, float rate, Rng& rng) {
  const EnergonRotRule rule = energonRotRule();
  if (rule == EnergonRotRule::FoodFirstOrder) {
    // Food's own first-order decay on the entropy dial (food-economy-v1 step 1, Paul 2026-12-12).
    return energonRotBlobPerUnit(blob, foodRotRate(rate), rng);
  }
  if (rule == EnergonRotRule::PerUnitChance) {
    return energonRotBlobPerUnit(blob, rate, rng);
  }
  if (rule == EnergonRotRule::StringBreak) {
    return 0;  // values never cool; the field breaks strings (EnergonField::breakStrings)
  }
  if (rule == EnergonRotRule::Delete) {
    return 0;  // values never cool; the field deletes bytes (EnergonField::deleteBytes)
  }
  if (rate <= 0.0f || blob.remaining == 0 || blob.cornucopia) {
    return 0;
  }
  std::uint64_t lost = 0;
  for (int i = 0; i < blob.remaining; ++i) {
    const std::uint8_t v = energonByteAt(blob, i);
    if (v == 0) {
      continue;
    }
    // Entropy takes at least one quantum (D139 as amended, 2026-11-30): at or below 1 / rate
    // the share is at most one unit and the byte loses exactly 1, with no draw; above it the
    // share is stochastically rounded.
    const float share = rate * static_cast<float>(v);
    const std::uint32_t loss =
        std::min<std::uint32_t>(v, share <= 1.0f ? 1u : rng.roundStochastic(share));
    energonSetByteAt(blob, i, static_cast<std::uint8_t>(v - loss));
    lost += loss;
  }
  return lost;
}

}  // namespace evolab
