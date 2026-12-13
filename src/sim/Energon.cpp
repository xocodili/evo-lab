#include "sim/Energon.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/EnergonInformation.hpp"
#include "sim/EnergonSpatialIndex.hpp"
#include "sim/EnergonString.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/TideAdvection.hpp"
#include "sim/WaterColumn.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>

namespace evolab {

// The supply seed's pi is the simulation's own (WorldConstants.hpp).
static_assert(kSupplySeed == 408000.0f / (0.5f * kTwoPi),
              "kSupplySeed is 408,000 / pi in the simulation's float pi");

namespace {

// Field streams that are not per-tick (e.g. one blob's lifetime) derive from the field seed.
std::uint64_t mixSeed(std::uint64_t seed, std::uint64_t salt) {
  return engine::core::random::derive(seed, salt);
}

bool isMouthStickyFoodBlob(const EnergonBlob& blob) {
  if (!blob.grounded || !blob.onWet || blob.remaining == 0) {
    return false;
  }
  switch (blob.origin) {
    case EnergonOrigin::Waste:
    case EnergonOrigin::Cloaca:
    case EnergonOrigin::Signal:
      return false;
    case EnergonOrigin::Vent:
    case EnergonOrigin::Feed:
    case EnergonOrigin::Fragment:
      return true;
  }
  return false;
}

float mouthStickyRadiusForNode(float cellSize, const SkeletonNode& /*mouth*/) {
  return cellSize * kMouthStickyRadiusFactor;
}

float mouthStickyPruneRadius(float cellSize) {
  return cellSize * kMouthStickyRadiusFactor;
}

float mouthCoAdvectRadiusFactor(const Organism& organism) {
  if (organism.lastMouthHadFoodContact) {
    return kMouthStickyRadiusFactor;
  }
  return kMouthContactRadiusFactor;
}

}  // namespace

namespace {

// A string's summed byte value (its energy in field value).
std::uint64_t blobValue(const EnergonBlob& blob) {
  std::uint64_t v = 0;
  for (int i = 0; i < blob.remaining && i < kEnergonMaxBytesPerBlob; ++i) {
    v += blob.bytes[i];
  }
  return v;
}

// The byte cap's order (origin blind and place blind, D108; built 2026-11-30; D245): the string
// of least value leaves first, so the cap takes as little energy as it can; on equal value the
// older (lower id).
bool evictsBefore(const EnergonBlob& a, const EnergonBlob& b, std::uint64_t va,
                  std::uint64_t vb) {
  if (va != vb) {
    return va < vb;
  }
  return a.id < b.id;
}

// The vent plume switch: -1 unread, else 0 / 1. On unless EVOLAB_VENT_PLUME is exactly "0".
std::atomic<int> gVentPlume{-1};
// PROBE ONLY: the sensitivity sweep's multiplier on Q (1 = the derived value).
std::atomic<float> gVentPlumeProbeScale{1.0f};

// PROBE (dry rot): the half-life switch; -1 unread, else the dry half-life in ticks (0 = off).
std::atomic<float> gDryHalfLife{-1.0f};

// The dry rot's stream key: a child of the string's rot stream (fork does not advance it, so the
// D241 rot's own draws are today's).
constexpr std::uint64_t kDryRotStreamKey = 0x647279726f74ULL;  // "dryrot"

}  // namespace

float energonDryHalfLifeTicks() {
  float h = gDryHalfLife.load(std::memory_order_relaxed);
  if (h < 0.0f) {
    const char* v = std::getenv("EVOLAB_DRY_HALFLIFE_TICKS");
    // D242 (Paul 2026-12-13): dry energon's half-life is kFoodDryHalfLifeHours by default;
    // EVOLAB_DRY_HALFLIFE_TICKS overrides it (0 or not a positive number: no dry rate).
    float parsed = kFoodDryHalfLifeHours * static_cast<float>(kTicksPerDay) / 24.0f;
    if (v != nullptr && *v != '\0') {
      parsed = 0.0f;
      char* end = nullptr;
      const double d = std::strtod(v, &end);
      if (end != v && *end == '\0' && std::isfinite(d) && d > 0.0) {
        parsed = static_cast<float>(d);
      }
    }
    float expected = -1.0f;
    gDryHalfLife.compare_exchange_strong(expected, parsed, std::memory_order_relaxed);
    h = gDryHalfLife.load(std::memory_order_relaxed);
  }
  return h;
}

void setEnergonDryHalfLifeTicks(float ticks) {
  gDryHalfLife.store(std::isfinite(ticks) && ticks > 0.0f ? ticks : 0.0f,
                     std::memory_order_relaxed);
}

double energonDryRotShare() {
  const float h = energonDryHalfLifeTicks();
  return h > 0.0f ? 0.6931471805599453 / (static_cast<double>(h) * static_cast<double>(kEntropyRate))
                  : 0.0;
}

bool energonVentPlume() {
  int r = gVentPlume.load(std::memory_order_relaxed);
  if (r < 0) {
    const char* v = std::getenv("EVOLAB_VENT_PLUME");
    r = (v != nullptr && std::strcmp(v, "0") == 0) ? 0 : 1;
    int expected = -1;
    gVentPlume.compare_exchange_strong(expected, r, std::memory_order_relaxed);
    r = gVentPlume.load(std::memory_order_relaxed);
  }
  return r != 0;
}

void setEnergonVentPlume(bool on) { gVentPlume.store(on ? 1 : 0, std::memory_order_relaxed); }

float energonVentPlumeProbeScale() { return gVentPlumeProbeScale.load(std::memory_order_relaxed); }

void setEnergonVentPlumeProbeScale(float scale) {
  gVentPlumeProbeScale.store(scale, std::memory_order_relaxed);
}

std::uint64_t EnergonField::freeValue() const {
  std::uint64_t v = 0;
  for (const EnergonBlob& blob : blobs_) {
    if (!blob.cornucopia) {
      v += blobValue(blob);
    }
  }
  return v;
}

int EnergonField::carryFreeEnergonBehind(float x, float z, float dirX, float dirZ, float radius,
                                         float distance) {
  int moved = 0;
  if (distance == 0.0f) {
    return 0;
  }
  const float r2 = radius * radius;
  for (EnergonBlob& blob : blobs_) {
    if (blob.cornucopia || !blob.grounded || blob.remaining == 0 || blob.ventSite != 0 ||
        blobHasMouthAnchor(blob.id)) {
      continue;  // a string growing at a vent stays there
    }
    const float dx = blob.x - x;
    const float dz = blob.z - z;
    if (dx * dx + dz * dz > r2 || dx * dirX + dz * dirZ < 0.0f) {
      continue;
    }
    energonTranslateBlob(blob, dirX * distance, dirZ * distance);
    ++moved;
  }
  return moved;
}

void EnergonField::trimToCap() {
  std::int64_t bytes = 0;
  for (const EnergonBlob& blob : blobs_) {
    bytes += blob.remaining;
  }
  if (bytes <= static_cast<std::int64_t>(config_.maxBytes)) {
    return;
  }
  purgeDepletedBlobs();  // strings with nothing left are not strings
  std::vector<std::size_t> order;
  order.reserve(blobs_.size());
  for (std::size_t i = 0; i < blobs_.size(); ++i) {
    // Strings growing at a vent are the source's own, not yet released: the cap leaves them.
    if (!blobs_[i].cornucopia && blobs_[i].ventSite == 0) {
      order.push_back(i);
    }
  }
  if (order.empty()) {
    return;
  }
  std::vector<std::uint64_t> value(blobs_.size(), 0);
  for (const std::size_t i : order) {
    value[i] = blobValue(blobs_[i]);
  }
  const auto before = [&](std::size_t a, std::size_t b) {
    return evictsBefore(blobs_[a], blobs_[b], value[a], value[b]);
  };
  std::sort(order.begin(), order.end(), before);
  std::vector<std::uint8_t> evict(blobs_.size(), 0);
  std::uint64_t evicted = 0;
  // Whole strings, least value first, until the field is back under its byte cap.
  for (const std::size_t i : order) {
    if (bytes <= static_cast<std::int64_t>(config_.maxBytes)) {
      break;
    }
    evict[i] = 1;
    bytes -= blobs_[i].remaining;
    ++evicted;
    {  // PROBE (dry rot): telemetry only
      const bool dryNow = blobs_[i].grounded && !blobs_[i].onWet;
      ++(dryNow ? rotTelemetry_.evictedDry : rotTelemetry_.evictedWet);
      rotTelemetry_.evictedIds.push_back(blobs_[i].id);
    }
    releaseAnchorsForBlob(blobs_[i].id);
    // Eviction at the cap is decay (the string leaves the world).
    valueLedger_.decayedOut += value[i];
    valueLedger_.evictedOut += value[i];
  }
  cumulativeEvictions_ += evicted;
  std::size_t write = 0;
  for (std::size_t i = 0; i < blobs_.size(); ++i) {
    if (evict[i] != 0) {
      continue;
    }
    if (write != i) {
      blobs_[write] = blobs_[i];
    }
    ++write;
  }
  blobs_.resize(write);
}

EnergonField::EnergonField(std::uint64_t seed, EnergonConfig config)
    : config_(config), seed_(seed), spatialIndex_(std::make_unique<EnergonSpatialIndex>()) {}

EnergonField::~EnergonField() = default;

void EnergonField::setSeed(std::uint64_t seed) {
  seed_ = seed;
  clear();
}

void EnergonField::clear() {
  blobs_.clear();
  mouthAnchors_.clear();
  nextId_ = 1;
  lastLigations_ = 0;
  cumulativeLigations_ = 0;
  valueLedger_ = {};
  peakBlobs_ = 0;
  cumulativeEvictions_ = 0;
  vents_.clear();
  ventsFound_ = false;
  ventTelemetry_ = {};
  rotTelemetry_ = {};
  plume_.clear();
}

EnergonBlob* EnergonField::findBlob(std::uint32_t blobId) {
  for (EnergonBlob& blob : blobs_) {
    if (blob.id == blobId) {
      return &blob;
    }
  }
  return nullptr;
}

const EnergonBlob* EnergonField::findBlob(std::uint32_t blobId) const {
  for (const EnergonBlob& blob : blobs_) {
    if (blob.id == blobId) {
      return &blob;
    }
  }
  return nullptr;
}

void EnergonField::releaseAnchorsForBlob(std::uint32_t blobId) {
  mouthAnchors_.erase(std::remove_if(mouthAnchors_.begin(), mouthAnchors_.end(),
                                     [blobId](const EnergonMouthAnchor& anchor) {
                                       return anchor.blobId == blobId;
                                     }),
                      mouthAnchors_.end());
}

void EnergonField::releaseMouthAnchorsExcept(std::uint32_t organismId, std::uint32_t mouthNodeId,
                                             std::uint32_t blobId) {
  mouthAnchors_.erase(
      std::remove_if(mouthAnchors_.begin(), mouthAnchors_.end(),
                     [&](const EnergonMouthAnchor& anchor) {
                       return anchor.organismId == organismId && anchor.mouthNodeId == mouthNodeId &&
                              anchor.blobId != blobId;
                     }),
      mouthAnchors_.end());
}

void EnergonField::remapAnchorsOnSnip(std::uint32_t tailBlobId, std::uint32_t headBlobId,
                                      float splitT) {
  const float clampedSplit = std::clamp(splitT, 1.0e-4f, 1.0f - 1.0e-4f);
  for (EnergonMouthAnchor& anchor : mouthAnchors_) {
    if (anchor.blobId != tailBlobId) {
      continue;
    }
    if (anchor.anchorT <= clampedSplit) {
      anchor.anchorT = anchor.anchorT / clampedSplit;
    } else {
      anchor.blobId = headBlobId;
      anchor.anchorT = (anchor.anchorT - clampedSplit) / (1.0f - clampedSplit);
    }
  }
}

bool EnergonField::blobHasMouthAnchor(std::uint32_t blobId) const {
  for (const EnergonMouthAnchor& anchor : mouthAnchors_) {
    if (anchor.blobId == blobId) {
      return true;
    }
  }
  return false;
}

void EnergonField::setMouthAnchor(std::uint32_t blobId, std::uint32_t organismId,
                                  std::uint32_t mouthNodeId, float mouthX, float mouthZ) {
  const EnergonBlob* blob = findBlob(blobId);
  if (blob == nullptr || !blob->grounded || blob->remaining == 0) {
    return;
  }

  float anchorT = 0.0f;
  energonPointSegmentDistanceSq(mouthX, mouthZ, *blob, anchorT);

  releaseMouthAnchorsExcept(organismId, mouthNodeId, blobId);

  for (EnergonMouthAnchor& anchor : mouthAnchors_) {
    if (anchor.blobId == blobId && anchor.organismId == organismId &&
        anchor.mouthNodeId == mouthNodeId) {
      anchor.anchorT = anchorT;
      return;
    }
  }

  EnergonMouthAnchor anchor;
  anchor.blobId = blobId;
  anchor.organismId = organismId;
  anchor.mouthNodeId = mouthNodeId;
  anchor.anchorT = anchorT;
  mouthAnchors_.push_back(anchor);
}

void EnergonField::applyMouthStickiness(std::span<const Organism> organisms, float cellSize) {
  if (cellSize <= 0.0f) {
    return;
  }

  for (const Organism& organism : organisms) {
    if (!organism.alive) {
      continue;
    }

    for (const SkeletonNode& node : organism.nodes) {
      if (!node.alive || node.neuron != NeuronType::Mouth) {
        continue;
      }

      const float stickyRadius = mouthStickyRadiusForNode(cellSize, node);
      const float stickyRadiusSq = stickyRadius * stickyRadius;
      std::uint32_t closestBlobId = 0;
      float closestDistSq = stickyRadiusSq;

      forEachBlobNear(node.worldX, node.worldZ, stickyRadius,
                      [&](const EnergonBlob& blob) {
                        if (!isMouthStickyFoodBlob(blob)) {
                          return;
                        }

                        float t = 0.0f;
                        const float distSq =
                            energonPointSegmentDistanceSq(node.worldX, node.worldZ, blob, t);
                        if (distSq > closestDistSq) {
                          return;
                        }

                        closestDistSq = distSq;
                        closestBlobId = blob.id;
                      });

      if (closestBlobId != 0) {
        setMouthAnchor(closestBlobId, organism.id, node.id, node.worldX, node.worldZ);
      }
    }
  }
}

void EnergonField::syncMouthAttachments(const std::vector<Organism>& organisms,
                                        const BarrenWorld& world, float cellSize,
                                        float heightScale) {
  if (mouthAnchors_.empty()) {
    return;
  }

  for (EnergonBlob& blob : blobs_) {
    if (!blob.grounded || blob.remaining == 0 || blob.ventSite != 0) {
      continue;  // a string growing at a vent stays there (a mouth may still hold and bite it)
    }

    float dxSum = 0.0f;
    float dzSum = 0.0f;
    int pinCount = 0;

    for (const EnergonMouthAnchor& anchor : mouthAnchors_) {
      if (anchor.blobId != blob.id) {
        continue;
      }

      const Organism* organism = nullptr;
      for (const Organism& candidate : organisms) {
        if (candidate.id == anchor.organismId && candidate.alive) {
          organism = &candidate;
          break;
        }
      }
      if (organism == nullptr) {
        continue;
      }

      const SkeletonNode* mouth = organism->findNode(anchor.mouthNodeId);
      if (mouth == nullptr || !mouth->alive || mouth->neuron != NeuronType::Mouth) {
        continue;
      }

      const float coAdvectRadius = cellSize * mouthCoAdvectRadiusFactor(*organism);
      const float coAdvectRadiusSq = coAdvectRadius * coAdvectRadius;
      float nearestT = 0.0f;
      const float distSq = energonPointSegmentDistanceSq(mouth->worldX, mouth->worldZ, blob,
                                                         nearestT);
      if (distSq > coAdvectRadiusSq) {
        continue;
      }

      const float anchorX = energonAnchorWorldX(blob, anchor.anchorT);
      const float anchorZ = energonAnchorWorldZ(blob, anchor.anchorT);
      dxSum += mouth->worldX - anchorX;
      dzSum += mouth->worldZ - anchorZ;
      ++pinCount;
    }

    if (pinCount <= 0) {
      continue;
    }

    energonTranslateBlob(blob, dxSum / static_cast<float>(pinCount),
                         dzSum / static_cast<float>(pinCount));

    const WaterColumn column = sampleWaterColumn(world, blob.x, blob.z, cellSize, heightScale);
    blob.onWet = column.wet;
    blob.y = column.wet ? column.surfaceY + kEnergonSurfaceClearance
                        : placementY(column, CamperHabitat::Benthic);
  }
}

void EnergonField::pruneMouthAnchors(const std::vector<Organism>& organisms, float cellSize) {
  const float contactRadius = mouthStickyPruneRadius(cellSize);
  const float radiusSq = contactRadius * contactRadius;
  mouthAnchors_.erase(
      std::remove_if(mouthAnchors_.begin(), mouthAnchors_.end(),
                     [&](const EnergonMouthAnchor& anchor) {
                       const EnergonBlob* blob = findBlob(anchor.blobId);
                       if (blob == nullptr || blob->remaining == 0 || !blob->grounded) {
                         return true;
                       }

                       const Organism* organism = nullptr;
                       for (const Organism& candidate : organisms) {
                         if (candidate.id == anchor.organismId && candidate.alive) {
                           organism = &candidate;
                           break;
                         }
                       }
                       if (organism == nullptr) {
                         return true;
                       }

                       const SkeletonNode* mouth = organism->findNode(anchor.mouthNodeId);
                       if (mouth == nullptr || !mouth->alive || mouth->neuron != NeuronType::Mouth) {
                         return true;
                       }

                       float t = 0.0f;
                       const float distSq =
                           energonPointSegmentDistanceSq(mouth->worldX, mouth->worldZ, *blob, t);
                       return distSq > radiusSq;
                     }),
      mouthAnchors_.end());
}

void EnergonField::injectBlob(EnergonBlob blob) {
  (void)injectBlobReturnId(std::move(blob));
}

std::uint32_t EnergonField::injectBlobReturnId(EnergonBlob blob) {
  const bool counted = !blob.cornucopia;
  const std::uint64_t value = blobValue(blob);
  const std::uint32_t id = insertBlob(std::move(blob));
  if (id != 0 && counted) {
    valueLedger_.injectedIn += value;
  }
  return id;
}

std::uint32_t EnergonField::insertBlob(EnergonBlob blob) {
  if (blob.id == 0) {
    blob.id = nextId_++;
  }
  if (blob.headX == 0.0f && blob.headZ == 0.0f && blob.tailX == 0.0f && blob.tailZ == 0.0f) {
    energonBlobInitPoint(blob);
  }
  const std::uint32_t id = blob.id;
  blobs_.push_back(blob);
  return id;
}

void EnergonField::splitSegmentAt(EnergonBlob& blob, int index, std::uint8_t eatenByte, float splitT) {
  (void)eatenByte;
  (void)splitT;
  const float last = static_cast<float>(std::max(1, static_cast<int>(blob.remaining) - 1));
  const float splitTailT = static_cast<float>(index) / last;
  const float splitHeadT = static_cast<float>(index + 1) / last;
  splitChompRange(blob, index, 1, splitTailT, splitHeadT);
}

std::uint32_t EnergonField::splitChompRange(EnergonBlob& blob, int startIndex, int chompCount,
                                            float splitTailT, float splitHeadT) {
  const int tailCount = startIndex;
  const int headCount = static_cast<int>(blob.remaining) - startIndex - chompCount;

  const float splitTailX = blob.tailX + (blob.headX - blob.tailX) * splitTailT;
  const float splitTailZ = blob.tailZ + (blob.headZ - blob.tailZ) * splitTailT;
  const float splitHeadX = blob.tailX + (blob.headX - blob.tailX) * splitHeadT;
  const float splitHeadZ = blob.tailZ + (blob.headZ - blob.tailZ) * splitHeadT;

  EnergonBlob headPart;
  if (headCount > 0) {
    energonCopyBytesFromBlob(blob, startIndex + chompCount, headPart.bytes, headCount);
    headPart.remaining = static_cast<std::uint16_t>(headCount);
    headPart.initialBytes = static_cast<std::uint8_t>(headCount);
    headPart.origin = EnergonOrigin::Fragment;
    headPart.x = (splitHeadX + blob.headX) * 0.5f;
    headPart.z = (splitHeadZ + blob.headZ) * 0.5f;
    headPart.y = blob.y;
    headPart.grounded = blob.grounded;
    headPart.onWet = blob.onWet;
    headPart.headX = blob.headX;
    headPart.headZ = blob.headZ;
    headPart.tailX = splitHeadX;
    headPart.tailZ = splitHeadZ;
    // A string growing at a vent: the piece holding the growing end (the head, where the vent
    // adds bytes) keeps growing; the tail piece is freed where it lies.
    headPart.ventSite = blob.ventSite;
    blob.ventSite = 0;
  }

  const std::uint32_t tailBlobId = blob.id;
  if (tailCount > 0) {
    std::uint8_t tailBytes[kEnergonMaxBytesPerBlob]{};
    energonCopyBytesFromBlob(blob, 0, tailBytes, tailCount);
    energonBlobAssignBytes(blob, tailBytes, tailCount);
    blob.headX = splitTailX;
    blob.headZ = splitTailZ;
    energonBlobSyncCenter(blob);
  } else {
    blob.remaining = 0;
  }

  std::uint32_t headBlobId = 0;
  if (headCount > 0) {
    headBlobId = insertBlob(headPart);  // its bytes were already in the field
    remapAnchorsOnSnip(tailBlobId, headBlobId, splitHeadT);
  }
  return headBlobId;
}

namespace {

// Where a chomp of up to maxBytes starts on the string, and how many bytes it takes.
void chompSpan(const EnergonBlob& blob, float mouthX, float mouthZ, int maxBytes,
               int& startIndex, int& chompCount) {
  float t = 0.0f;
  energonPointSegmentDistanceSq(mouthX, mouthZ, blob, t);
  const int remaining = static_cast<int>(blob.remaining);
  const int index = energonByteIndexAtProjection(blob, t);
  // The caller's bite (a mouth's bite gene, capacity::biteBytes), at most the string cap.
  chompCount = std::min({kEnergonMaxBytesPerBlob, remaining, std::max(0, maxBytes)});
  startIndex = index;
  if (startIndex + chompCount > remaining) {
    startIndex = remaining - chompCount;
  }
  startIndex = std::max(0, startIndex);
}

}  // namespace

int EnergonField::peekBite(std::uint32_t blobId, float mouthX, float mouthZ, int maxBytes,
                           std::uint8_t* out) const {
  for (const EnergonBlob& blob : blobs_) {
    if (blob.id != blobId) {
      continue;
    }
    if (blob.remaining == 0 || !blob.onWet || !blob.grounded) {
      return 0;
    }
    int startIndex = 0;
    int chompCount = 0;
    chompSpan(blob, mouthX, mouthZ, maxBytes, startIndex, chompCount);
    energonCopyBytesFromBlob(blob, startIndex, out, chompCount);
    return chompCount;
  }
  return 0;
}

EnergonBiteResult EnergonField::biteAt(std::uint32_t blobId, float mouthX, float mouthZ,
                                      int maxBytes) {
  EnergonBiteResult result;
  for (EnergonBlob& blob : blobs_) {
    if (blob.id != blobId) {
      continue;
    }
    if (blob.remaining == 0 || !blob.onWet || !blob.grounded) {
      return result;
    }

    const int remaining = static_cast<int>(blob.remaining);
    int startIndex = 0;
    int chompCount = 0;
    chompSpan(blob, mouthX, mouthZ, maxBytes, startIndex, chompCount);

    energonCopyBytesFromBlob(blob, startIndex, result.bytes, chompCount);
    result.byteCount = static_cast<std::uint8_t>(chompCount);
    result.byte = chompCount > 0 ? result.bytes[0] : 0;
    result.tookByte = chompCount > 0;

    if (blob.cornucopia) {
      return result;
    }
    for (int i = 0; i < chompCount; ++i) {
      valueLedger_.bittenOut += result.bytes[i];
    }

    const int tailCount = startIndex;
    const int headCount = remaining - startIndex - chompCount;
    const float last = static_cast<float>(std::max(1, remaining - 1));
    const float splitTailT = tailCount > 0 ? static_cast<float>(startIndex) / last : 0.0f;
    const float splitHeadT =
        headCount > 0 ? static_cast<float>(startIndex + chompCount) / last : 1.0f;

    if (tailCount == 0 && headCount == 0) {
      blob.remaining = 0;
      return result;
    }

    if (tailCount == 0) {
      std::memmove(blob.bytes, blob.bytes + chompCount,
                   static_cast<std::size_t>(headCount));
      blob.remaining = static_cast<std::uint16_t>(headCount);
      for (int i = 0; i < chompCount; ++i) {
        energonShrinkTailGeometry(blob);
      }
      return result;
    }

    if (headCount == 0) {
      blob.remaining = static_cast<std::uint16_t>(tailCount);
      for (int i = 0; i < chompCount; ++i) {
        energonShrinkHeadGeometry(blob);
      }
      return result;
    }

    result.snipped = true;
    splitChompRange(blob, startIndex, chompCount, splitTailT, splitHeadT);
    return result;
  }
  return result;
}

EnergonBiteResult EnergonField::biteOneByte(std::uint32_t blobId) {
  for (const EnergonBlob& blob : blobs_) {
    if (blob.id == blobId) {
      return biteAt(blobId, blob.tailX, blob.tailZ);
    }
  }
  return {};
}

void EnergonField::purgeDepletedBlobs() {
  for (auto it = blobs_.begin(); it != blobs_.end();) {
    if (it->remaining == 0) {
      releaseAnchorsForBlob(it->id);
      it = blobs_.erase(it);
    } else {
      ++it;
    }
  }
}

void EnergonField::prepareSpatialQueries(float gridCellSize, float worldHalfExtent,
                                         const BarrenWorld& /*world*/) {
  if (!spatialIndex_) {
    spatialIndex_ = std::make_unique<EnergonSpatialIndex>();
  }
  spatialIndex_->rebuild(blobs_, gridCellSize, worldHalfExtent);
}

void EnergonField::forEachBlobNear(float x, float z, float radius,
                                   const std::function<void(const EnergonBlob&)>& fn) const {
  if (!spatialIndex_ || !fn) {
    return;
  }
  spatialIndex_->forEachNear(x, z, radius, blobs_, fn);
}

void EnergonField::findVents(const BarrenWorld& world, float cellSize) {
  // Vents (food-economy-v2, Paul 2026-12-12): every strict local minimum of the heightmap, at the
  // heightmap's resolution: lower than every neighbour it has (8 inside the grid; a cell on the
  // grid's edge is compared with the neighbours it has, as the census counted them). Shallow
  // dimples count. Found once per terrain: the heightmap does not change.
  const Heightmap& map = world.heightmap();
  const int res = map.resolution;
  vents_.clear();
  ventTelemetry_.vents = 0;
  ventTelemetry_.edgeVents = 0;
  ventsFound_ = true;
  ventsSeed_ = world.seed();
  ventsResolution_ = res;
  ventsCellSize_ = cellSize;
  for (EnergonBlob& blob : blobs_) {
    blob.ventSite = 0;  // a new terrain: no string is growing at a vent of it
  }
  if (res < 2 || cellSize <= 0.0f) {
    return;
  }
  const float half = static_cast<float>(res - 1) * cellSize * 0.5f;
  // A vent's place: the centre of the world's own cell for that height sample
  // (BarrenWorld::worldToCell takes floor((world + half) / cellSize)), kept inside the world by the
  // margin the shore advection keeps (applyShoreAdvection, cellSize x 0.25).
  const float margin = cellSize * 0.25f;
  for (int z = 0; z < res; ++z) {
    for (int x = 0; x < res; ++x) {
      const float h = world.heightAt(x, z);
      bool minimum = true;
      int neighbours = 0;
      for (int dz = -1; dz <= 1 && minimum; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
          if (dx == 0 && dz == 0) {
            continue;
          }
          const int nx = x + dx;
          const int nz = z + dz;
          if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
            continue;
          }
          ++neighbours;
          if (world.heightAt(nx, nz) <= h) {
            minimum = false;
            break;
          }
        }
      }
      if (!minimum) {
        continue;
      }
      EnergonVent vent;
      vent.cellX = x;
      vent.cellZ = z;
      vent.x = std::clamp((static_cast<float>(x) + 0.5f) * cellSize - half, -half + margin,
                          half - margin);
      vent.z = std::clamp((static_cast<float>(z) + 0.5f) * cellSize - half, -half + margin,
                          half - margin);
      vent.onEdge = neighbours < 8;
      vents_.push_back(vent);
      ++ventTelemetry_.vents;
      ventTelemetry_.edgeVents += vent.onEdge ? 1 : 0;
    }
  }
}

namespace {

// A string growing at a vent lies centred on the vent, along its heading, at today's string
// geometry (energonBlobLayoutSegment: one byte pitch a byte); the world's water column at its
// centre (the vent's own cell) decides whether it is wet, as for every string.
void layoutGrowingString(EnergonBlob& blob, const EnergonVent& vent, const BarrenWorld& world,
                         float cellSize, float heightScale) {
  blob.x = vent.x;
  blob.z = vent.z;
  energonBlobLayoutSegment(blob, cellSize, vent.heading);
  const WaterColumn column = sampleWaterColumn(world, blob.x, blob.z, cellSize, heightScale);
  blob.grounded = true;
  blob.vy = 0.0f;
  blob.onWet = column.wet;
  blob.y = column.wet ? column.surfaceY + kEnergonSurfaceClearance
                      : placementY(column, CamperHabitat::Benthic);
}

}  // namespace

void EnergonField::spawnVents(const BarrenWorld& world, float cellSize, float heightScale) {
  // Stage 2a (food-economy-v2, Paul 2026-12-12; D243, D244): a notional magma reservoir with a
  // fixed flux, the supply dial in value units a tick (kSupplySeed), constant, with no day or
  // night. A vent emits only while water covers it (the world's own test, depthAt > 0, which knows
  // basins that hold water); the flux is shared equally among the open vents. Each open vent adds
  // its share, in bytes uniform on 0..255 (energonRandomByte, mean kMeanFieldByteValue), to the
  // one string growing at its site, the fraction of a byte by stochastic rounding, on this tick's
  // vent stream. At kEnergonMaxBytesPerBlob the string breaks off as an ordinary free string and
  // the next one starts. With no vent open, the flux is lost.
  const int res = world.heightmap().resolution;
  if (!ventsFound_ || ventsSeed_ != world.seed() || ventsResolution_ != res ||
      ventsCellSize_ != cellSize) {
    findVents(world, cellSize);
  }
  EnergonVentTelemetry& tel = ventTelemetry_;
  tel.openLast = 0;
  tel.bytesLast = 0;
  tel.valueLast = 0;
  ++tel.ticks;
  if (vents_.empty()) {
    return;
  }

  // The string growing at each vent now (slot in blobs_, or none).
  constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();
  std::vector<std::size_t> growing(vents_.size(), kNone);
  for (std::size_t i = 0; i < blobs_.size(); ++i) {
    EnergonBlob& blob = blobs_[i];
    if (blob.ventSite == 0) {
      continue;
    }
    const std::size_t v = static_cast<std::size_t>(blob.ventSite - 1);
    if (blob.remaining == 0 || v >= vents_.size() || growing[v] != kNone) {
      blob.ventSite = 0;  // nothing left, or not this terrain's: free
      continue;
    }
    growing[v] = i;
  }

  int open = 0;
  for (EnergonVent& vent : vents_) {
    vent.open = world.depthAt(vent.cellX, vent.cellZ) > 0.0f;
    open += vent.open ? 1 : 0;
  }
  tel.openLast = open;
  tel.openSum += static_cast<std::uint64_t>(open);

  const float flux = config_.supply > 0.0f ? config_.supply : 0.0f;
  if (open == 0 && flux > 0.0f) {
    ++tel.ticksNoneOpen;
    tel.fluxLost += flux;
  }
  if (open > 0 && flux > 0.0f) {
    const float bytesPerVent = flux / static_cast<float>(open) / kMeanFieldByteValue;
    const int whole = static_cast<int>(bytesPerVent);
    std::bernoulli_distribution frac(bytesPerVent - static_cast<float>(whole));
    std::uniform_real_distribution<float> headingDist(0.0f, kTwoPi);
    Rng rng = world.random().stream(kChaosSaltEnergonVent);
    for (std::size_t v = 0; v < vents_.size(); ++v) {
      EnergonVent& vent = vents_[v];
      if (!vent.open) {
        continue;
      }
      int n = whole + (frac(rng) ? 1 : 0);
      while (n > 0) {
        if (growing[v] == kNone) {
          EnergonBlob blob;
          blob.id = nextId_++;
          blob.origin = EnergonOrigin::Vent;
          blob.ventSite = static_cast<std::uint16_t>(v + 1);
          vent.heading = headingDist(rng);
          blobs_.push_back(blob);
          growing[v] = blobs_.size() - 1;
          ++tel.stringsStarted;
        }
        EnergonBlob& blob = blobs_[growing[v]];
        const int room = kEnergonMaxBytesPerBlob - static_cast<int>(blob.remaining);
        const int add = std::min(n, room);
        for (int k = 0; k < add; ++k) {
          const std::uint8_t byte = energonRandomByte(rng);
          blob.bytes[blob.remaining] = byte;
          ++blob.remaining;
          valueLedger_.ventIn += byte;
          tel.valueLast += byte;
        }
        blob.initialBytes = static_cast<std::uint8_t>(blob.remaining);
        tel.bytesLast += add;
        n -= add;
        if (static_cast<int>(blob.remaining) >= kEnergonMaxBytesPerBlob) {
          layoutGrowingString(blob, vent, world, cellSize, heightScale);
          blob.ventSite = 0;  // breaks off: an ordinary free string from now on
          growing[v] = kNone;
          ++tel.stringsReleased;
        }
      }
    }
  }
  tel.bytesOut += static_cast<std::uint64_t>(tel.bytesLast);
  tel.valueOut += tel.valueLast;

  // Every string still growing lies at its vent (open or not: a closed vent holds its string).
  for (std::size_t v = 0; v < vents_.size(); ++v) {
    if (growing[v] != kNone) {
      layoutGrowingString(blobs_[growing[v]], vents_[v], world, cellSize, heightScale);
    }
  }
}

void EnergonField::preparePlume(const BarrenWorld& world, float cellSize) {
  // Vent plumes (food-economy-v2, Paul 2026-12-12, option A). Each open vent pushes water outward
  // as a 2D point source in potential flow: radial speed v(r) = Q / (2 pi r) (mass conservation:
  // the flux Q crosses every circle round the vent). Q is the vent's own share of the flux, as
  // water area a tick: its bytes a tick (supply / open vents / the mean byte value, the share
  // spawnVents extrudes) x the water area one byte occupies, a byte pitch square (the pitch,
  // cellSize x kEnergonSegmentUnitFactor, is the spacing of adjacent bytes along a string and the
  // contact distance across strings in ligation: a string has no other width). So fewer open
  // vents push harder and further; the open vents' summed Q is the whole flux's area, whatever
  // their number.
  // The singularity at r -> 0: the flux leaves through the vent's own heightmap cell, so the
  // source is spread evenly over a disc of half a cell (the core radius, cellSize / 2): inside
  // it the flux through a circle of radius r is Q r^2 / rc^2, v(r) = Q r / (2 pi rc^2), equal to
  // Q / (2 pi rc) at its rim and 0 at the vent.
  plume_.clear();
  ventTelemetry_.plumeQ = 0.0f;
  ventTelemetry_.plumeCore = 0.0f;
  ventTelemetry_.plumeMovedLast = 0;
  ventTelemetry_.plumeStepLast = 0.0;
  if (config_.supply <= 0.0f || cellSize <= 0.0f) {
    return;
  }
  const int res = world.heightmap().resolution;
  if (!ventsFound_ || ventsSeed_ != world.seed() || ventsResolution_ != res ||
      ventsCellSize_ != cellSize) {
    findVents(world, cellSize);
  }
  int open = 0;
  for (EnergonVent& vent : vents_) {
    vent.open = world.depthAt(vent.cellX, vent.cellZ) > 0.0f;  // spawnVents' test, this tick
    open += vent.open ? 1 : 0;
  }
  if (open == 0) {
    return;
  }
  const float bytesPerVent = config_.supply / static_cast<float>(open) / kMeanFieldByteValue;
  const float pitch = cellSize * kEnergonSegmentUnitFactor;
  const float q = bytesPerVent * pitch * pitch * energonVentPlumeProbeScale();
  const float core = 0.5f * cellSize;
  plumeCoreSq_ = core * core;
  ventTelemetry_.plumeQ = q;
  ventTelemetry_.plumeCore = core;
  const float k = q / kTwoPi;
  plume_.reserve(static_cast<std::size_t>(open));
  for (const EnergonVent& vent : vents_) {
    if (vent.open) {
      plume_.push_back({vent.x, vent.z, k});
    }
  }
}

bool EnergonField::ventPlumeVelocityAt(float x, float z, float& vx, float& vz) const {
  // The sum, in vent order, of every open vent's field: (Q / 2 pi) (d / |d|^2) outside the core,
  // (Q / 2 pi) (d / rc^2) inside it (d = the point less the vent).
  double sx = 0.0;
  double sz = 0.0;
  for (const PlumeSource& s : plume_) {
    const float dx = x - s.x;
    const float dz = z - s.z;
    const float r2 = dx * dx + dz * dz;
    const float f = s.k / std::max(r2, plumeCoreSq_);
    sx += static_cast<double>(f * dx);
    sz += static_cast<double>(f * dz);
  }
  vx = static_cast<float>(sx);
  vz = static_cast<float>(sz);
  return !plume_.empty();
}

void EnergonField::updateBlob(EnergonBlob& blob, const BarrenWorld& world, float cellSize,
                               float heightScale) {
  const int res = world.heightmap().resolution;
  const float halfExtent =
      res > 1 ? static_cast<float>(res - 1) * cellSize * 0.5f : 0.0f;

  const WaterColumn column =
      sampleWaterColumn(world, blob.x, blob.z, cellSize, heightScale);
  const float landingY = column.wet ? column.surfaceY + kEnergonSurfaceClearance
                                    : placementY(column, CamperHabitat::Benthic);

  if (!blob.grounded) {
    blob.y += blob.vy * (1.0f / 60.0f);
    if (blob.y <= landingY) {
      blob.y = landingY;
      blob.vy = 0.0f;
      blob.grounded = true;
      blob.onWet = column.wet;
      Rng rng(mixSeed(seed_, blob.id * 2654435761ULL));
      std::uniform_real_distribution<float> headingDist(0.0f, kTwoPi);
      energonBlobLayoutSegment(blob, cellSize,
                               chaosJitterHeading(headingDist(rng), world.entropyRate(), rng));
    }
  } else {
    blob.onWet = column.wet;
    blob.y = landingY;
    if (blob.ventSite == 0 && !blobHasMouthAnchor(blob.id)) {  // a growing string stays at its vent
      const float oldX = blob.x;
      const float oldZ = blob.z;
      AdvectionVelocity velocity =
          shoreAdvection(world, blob.x, blob.z, cellSize, halfExtent);
      // Vent plumes: a wet free string also moves with the open vents' summed field, at the same
      // point, added to the tide's step (impounded basins too: it is the vents' own flow, not the
      // tide). Positions only. A string pushed onto land is dry next tick and stops (beaches).
      float px = 0.0f;
      float pz = 0.0f;
      if (column.wet && !blob.cornucopia && !plume_.empty() &&
          ventPlumeVelocityAt(blob.x, blob.z, px, pz)) {
        velocity.vx += px;
        velocity.vz += pz;
        velocity.active = true;
        ++ventTelemetry_.plumeMovedLast;
        ventTelemetry_.plumeStepLast += std::sqrt(static_cast<double>(px * px + pz * pz));
      }
      applyShoreAdvection(blob.x, blob.z, velocity, halfExtent, cellSize * 0.25f);
      const float dx = blob.x - oldX;
      const float dz = blob.z - oldZ;
      blob.headX += dx;
      blob.headZ += dz;
      blob.tailX += dx;
      blob.tailZ += dz;
    }
  }
  // The rot: every tick every byte of every free string, in water or on land, whatever made it,
  // decays first-order at the food rate (food-economy-v1 step 1, Paul 2026-12-12: each byte of
  // value v loses Binomial(v, entropyRate x kFoodRotShare), a half-life of kFoodHalfLifeDays at
  // the default dial; EVOLAB_ROT_RULE=floor gives the old D139 rule), with the field's own stream
  // for this string this tick (order independent). A byte that reaches 0 is gone:
  // splitAtDeadBytes splits the string there. Strings not yet grounded and the cornucopia do not
  // rot.
  // (Review prototype, rot3: under the string rule values never cool; breakStrings acts instead.)
  // (Delete rule, probe: values never cool either; deleteBytes acts instead.)
  if (blob.grounded && !blob.cornucopia && energonRotRule() != EnergonRotRule::StringBreak &&
      energonRotRule() != EnergonRotRule::Delete) {
    Rng rng(engine::core::random::derive(engine::core::random::derive(seed_, world.tickCount()),
                                         blob.id));
    // PROBE (dry rot, see energonDryHalfLifeTicks): a dry string (grounded, onWet false: the wet
    // test above), under the default rule only. Its own child stream, taken before the rot draws
    // (fork does not advance the rot's stream); off, or wet, nothing is forked or drawn.
    const double dryShare = energonDryRotShare();
    const bool dry = dryShare > 0.0 && !blob.onWet &&
                     energonRotRule() == EnergonRotRule::FoodFirstOrder;
    Rng dryRng = dry ? rng.fork(kDryRotStreamKey) : rng;  // a plain copy (unused) when off or wet
    valueLedger_.decayedOut += energonRotBlob(blob, world.entropyRate(), rng);
    // The dry rate is the total per-unit rate pDry a tick (D241 included). The rot above took
    // Binomial(v, pRot); each surviving unit then goes with (pDry - pRot) / (1 - pRot), so a unit
    // survives the tick with (1 - pRot)(1 - (pDry - pRot) / (1 - pRot)) = 1 - pDry exactly.
    if (dry) {
      const double pDry = static_cast<double>(world.entropyRate()) * dryShare;
      const double pRot = static_cast<double>(foodRotRate(world.entropyRate()));
      const double pExtra = pRot < 1.0 ? (pDry - pRot) / (1.0 - pRot) : 0.0;
      if (pExtra > 0.0) {
        const std::uint64_t lost = energonThinBlob(blob, std::min(1.0, pExtra), dryRng);
        valueLedger_.decayedOut += lost;
        valueLedger_.dryRotOut += lost;
      }
    }
  }
}

namespace {

// A free string that may ligate this tick (mouth anchors are checked by the caller).
bool isLigationCandidate(const EnergonBlob& blob) {
  return blob.grounded && blob.onWet && !blob.cornucopia && blob.remaining > 0 &&
         blob.ventSite == 0 &&  // a string growing at a vent is not free yet
         static_cast<int>(blob.remaining) < kEnergonMaxBytesPerBlob;
}

float endDistanceSq(float ax, float az, float bx, float bz) {
  const float dx = ax - bx;
  const float dz = az - bz;
  return dx * dx + dz * dz;
}

// Ligation broad phase: string ends hashed on a grid whose cell is the contact distance, so
// every end within contact of a point lies in the 3 x 3 cells around it. Sorted by (cell,
// candidate) for deterministic lookups.
struct LigationEnd {
  std::int64_t cell = 0;
  std::size_t candidate = 0;
};

// Offset so the key is monotone in each coordinate: the three cells of one row are adjacent.
std::int64_t ligationCellKey(std::int64_t ix, std::int64_t iz) {
  constexpr std::int64_t kOffset = std::int64_t{1} << 31;
  return ((ix + kOffset) << 32) | ((iz + kOffset) & 0xFFFFFFFFll);
}

std::int64_t ligationCellCoord(float v, float cell) {
  return static_cast<std::int64_t>(std::floor(v / cell));
}

template <typename Fn>
void forEachLigationEndNear(const std::vector<LigationEnd>& ends, float x, float z, float cell,
                            Fn&& fn) {
  const std::int64_t cx = ligationCellCoord(x, cell);
  const std::int64_t cz = ligationCellCoord(z, cell);
  for (std::int64_t dx = -1; dx <= 1; ++dx) {
    const std::int64_t first = ligationCellKey(cx + dx, cz - 1);
    const std::int64_t last = ligationCellKey(cx + dx, cz + 1);
    auto it = std::lower_bound(ends.begin(), ends.end(), first,
                               [](const LigationEnd& e, std::int64_t k) { return e.cell < k; });
    for (; it != ends.end() && it->cell <= last; ++it) {
      fn(it->candidate);
    }
  }
}

}  // namespace

int EnergonField::ligateTouchingStrings(float cellSize) {
  lastLigations_ = 0;
  if (cellSize <= 0.0f || blobs_.size() < 2) {
    return 0;
  }

  // Touching = ends within one byte pitch, the spacing of adjacent bytes inside one string.
  const float contact = cellSize * kEnergonSegmentUnitFactor;
  const float contactSq = contact * contact;

  std::vector<std::uint32_t> anchored;
  anchored.reserve(mouthAnchors_.size());
  for (const EnergonMouthAnchor& anchor : mouthAnchors_) {
    anchored.push_back(anchor.blobId);
  }
  std::sort(anchored.begin(), anchored.end());

  // Candidates in id order, so the outcome does not depend on where strings sit in blobs_.
  std::vector<std::size_t> slot;  // candidate -> index in blobs_
  for (std::size_t i = 0; i < blobs_.size(); ++i) {
    const EnergonBlob& blob = blobs_[i];
    if (isLigationCandidate(blob) &&
        !std::binary_search(anchored.begin(), anchored.end(), blob.id)) {
      slot.push_back(i);
    }
  }
  if (slot.size() < 2) {
    return 0;
  }
  std::sort(slot.begin(), slot.end(),
            [&](std::size_t a, std::size_t b) { return blobs_[a].id < blobs_[b].id; });
  std::vector<EnergonBlob> candidates;
  candidates.reserve(slot.size());
  int shortest = kEnergonMaxBytesPerBlob;
  for (const std::size_t i : slot) {
    candidates.push_back(blobs_[i]);
    shortest = std::min(shortest, static_cast<int>(blobs_[i].remaining));
  }

  // Broad phase over string ends (see LigationEnd). The field's shared spatial index is not
  // used here: it registers each string over its padded bounding box, and rebuilding it for this
  // pass cost about 10 us per string (5 to 15 ms a tick in the seed-42 world, 2026-11-27); it is
  // left untouched.
  std::vector<LigationEnd> tails;
  std::vector<LigationEnd> heads;
  tails.reserve(candidates.size());
  heads.reserve(candidates.size());
  for (std::size_t c = 0; c < candidates.size(); ++c) {
    const EnergonBlob& blob = candidates[c];
    tails.push_back({ligationCellKey(ligationCellCoord(blob.tailX, contact),
                                     ligationCellCoord(blob.tailZ, contact)),
                     c});
    heads.push_back({ligationCellKey(ligationCellCoord(blob.headX, contact),
                                     ligationCellCoord(blob.headZ, contact)),
                     c});
  }
  const auto byCell = [](const LigationEnd& l, const LigationEnd& r) {
    return l.cell != r.cell ? l.cell < r.cell : l.candidate < r.candidate;
  };
  std::sort(tails.begin(), tails.end(), byCell);
  std::sort(heads.begin(), heads.end(), byCell);

  // 1 = free to join, 2 = joined (survivor) this call, 3 = absorbed.
  std::vector<std::uint8_t> state(candidates.size(), 1);
  std::vector<std::uint8_t> absorbedSlot(blobs_.size(), 0);
  int joins = 0;
  for (std::size_t a = 0; a < candidates.size(); ++a) {
    if (state[a] != 1 ||
        static_cast<int>(candidates[a].remaining) + shortest > kEnergonMaxBytesPerBlob) {
      continue;  // no partner could fit
    }
    const EnergonBlob& blobA = candidates[a];

    // Nearest compatible end pair wins; ties go to the lower partner id (order independent).
    // Polarity: a head (last byte) joins a tail (byte 0), so byte order needs no reversal.
    std::size_t bestB = candidates.size();
    float bestDistSq = 0.0f;
    bool bestAFirst = false;
    const auto consider = [&](std::size_t b, bool aFirst) {
      if (b == a || state[b] != 1) {
        return;
      }
      const EnergonBlob& candidate = candidates[b];
      // Origin does not matter (D75a): energon is energon, mixed strings join.
      if (static_cast<int>(blobA.remaining) + static_cast<int>(candidate.remaining) >
          kEnergonMaxBytesPerBlob) {
        return;
      }
      const float distSq =
          aFirst ? endDistanceSq(blobA.headX, blobA.headZ, candidate.tailX, candidate.tailZ)
                 : endDistanceSq(candidate.headX, candidate.headZ, blobA.tailX, blobA.tailZ);
      if (distSq > contactSq) {
        return;
      }
      // Candidates are in id order, so a lower index is a lower id; A-first wins a full tie.
      if (bestB == candidates.size() || distSq < bestDistSq ||
          (distSq == bestDistSq && (b < bestB || (b == bestB && aFirst)))) {
        bestB = b;
        bestDistSq = distSq;
        bestAFirst = aFirst;
      }
    };
    // A's head against other tails (A then B); A's tail against other heads (B then A).
    forEachLigationEndNear(tails, blobA.headX, blobA.headZ, contact,
                           [&](std::size_t b) { consider(b, true); });
    forEachLigationEndNear(heads, blobA.tailX, blobA.tailZ, contact,
                           [&](std::size_t b) { consider(b, false); });
    if (bestB == candidates.size()) {
      continue;
    }

    const EnergonBlob& first = bestAFirst ? candidates[a] : candidates[bestB];
    const EnergonBlob& second = bestAFirst ? candidates[bestB] : candidates[a];
    const std::size_t survivor = std::min(a, bestB);  // the lower id
    const std::size_t absorbed = std::max(a, bestB);

    std::uint8_t bytes[kEnergonMaxBytesPerBlob]{};
    const int firstCount = static_cast<int>(first.remaining);
    const int secondCount = static_cast<int>(second.remaining);
    energonCopyBytesFromBlob(first, 0, bytes, firstCount);
    energonCopyBytesFromBlob(second, 0, bytes + firstCount, secondCount);

    EnergonBlob& joined = blobs_[slot[survivor]];
    energonBlobAssignBytes(joined, bytes, firstCount + secondCount);
    joined.initialBytes = static_cast<std::uint8_t>(joined.remaining);
    joined.tailX = first.tailX;
    joined.tailZ = first.tailZ;
    joined.headX = second.headX;
    joined.headZ = second.headZ;
    energonBlobSyncCenter(joined);
    // D75a: stickiness follows origin (no decay rate does, D108), so the joined string takes the
    // origin of the part with more bytes; on a tie, that of the lower id (the survivor).
    const EnergonBlob& lower = candidates[survivor];
    const EnergonBlob& higher = candidates[absorbed];
    const EnergonBlob& larger = higher.remaining > lower.remaining ? higher : lower;
    joined.origin = larger.origin;

    state[survivor] = 2;
    state[absorbed] = 3;
    absorbedSlot[slot[absorbed]] = 1;
    ++joins;
  }

  if (joins > 0) {
    std::size_t write = 0;
    for (std::size_t i = 0; i < blobs_.size(); ++i) {
      if (absorbedSlot[i] != 0) {
        continue;
      }
      if (write != i) {
        blobs_[write] = blobs_[i];
      }
      ++write;
    }
    blobs_.resize(write);
  }

  lastLigations_ = joins;
  cumulativeLigations_ += static_cast<std::uint64_t>(joins);
  return joins;
}

void EnergonField::anchorCornucopiaBlob(float x, float z, float y) {
  for (EnergonBlob& blob : blobs_) {
    if (!blob.cornucopia || blob.remaining == 0) {
      continue;
    }
    blob.x = x;
    blob.z = z;
    blob.y = y;
    blob.headX = x;
    blob.headZ = z;
    blob.tailX = x;
    blob.tailZ = z;
    return;
  }
}

void EnergonField::tick(const BarrenWorld& world, float cellSize, float heightScale) {
  // PROBE (dry rot): this tick's removals and splits (telemetry only).
  rotTelemetry_.emptiedDry = rotTelemetry_.emptiedWet = 0;
  rotTelemetry_.splitsDry = rotTelemetry_.splitsWet = 0;
  rotTelemetry_.evictedDry = rotTelemetry_.evictedWet = 0;
  rotTelemetry_.bytesDeletedDry = rotTelemetry_.bytesDeletedWet = 0;
  rotTelemetry_.emptiedIds.clear();
  rotTelemetry_.splitIds.clear();
  rotTelemetry_.evictedIds.clear();
  // Vent plumes: this tick's open vents and their sources, before any string moves.
  if (energonVentPlume()) {
    preparePlume(world, cellSize);
  } else {
    plume_.clear();
  }
  blobs_.erase(std::remove_if(blobs_.begin(), blobs_.end(),
                              [&](EnergonBlob& blob) {
                                updateBlob(blob, world, cellSize, heightScale);
                                return blob.remaining == 0;
                              }),
               blobs_.end());
  if (energonRotRule() == EnergonRotRule::StringBreak) {
    breakStrings(world, cellSize);
  }
  if (energonRotRule() == EnergonRotRule::Delete) {
    deleteBytes(world, cellSize);
  }
  splitAtDeadBytes();

  ligateTouchingStrings(cellSize);

  spawnVents(world, cellSize, heightScale);
  trimToCap();
  peakBlobs_ = std::max(peakBlobs_, static_cast<int>(blobs_.size()));
}

void EnergonField::breakStrings(const BarrenWorld& world, float cellSize) {
  const float rate = world.entropyRate();
  if (rate <= 0.0f) {
    return;
  }
  // The removed byte's place stays empty: the facing ends of the two pieces end up at least two
  // byte pitches apart (adjacent bytes sit one pitch apart; ligation needs ends within one).
  const float pitch = cellSize * kEnergonSegmentUnitFactor;
  const float minEndGap = 2.0f * pitch;
  const std::uint64_t tickSeed = engine::core::random::derive(seed_, world.tickCount());
  bool emptied = false;
  // The strings alive now, by slot (a split appends its head piece, which first rolls next tick).
  const std::size_t count = blobs_.size();
  for (std::size_t s = 0; s < count; ++s) {
    EnergonBlob& blob = blobs_[s];
    if (!blob.grounded || blob.cornucopia || blob.remaining == 0) {
      continue;  // the strings today's rule rots, no others
    }
    // The same stream today's rot uses for this string this tick (order independent).
    Rng rng(engine::core::random::derive(tickSeed, blob.id));
    const int index = energonStringBreakDraw(blob, rate, rng);
    if (index < 0) {
      continue;
    }
    const int n = static_cast<int>(blob.remaining);
    valueLedger_.decayedOut += blob.bytes[index];
    if (n == 1) {
      blob.remaining = 0;  // a one-byte string that breaks is gone
      emptied = true;
      continue;
    }
    if (index == 0) {
      std::memmove(blob.bytes, blob.bytes + 1, static_cast<std::size_t>(n - 1));
      blob.remaining = static_cast<std::uint16_t>(n - 1);
      energonShrinkTailGeometry(blob);
      continue;
    }
    if (index == n - 1) {
      blob.remaining = static_cast<std::uint16_t>(n - 1);
      energonShrinkHeadGeometry(blob);
      continue;
    }
    // Interior: each piece keeps its own bytes where they lie (the tail piece ends at byte
    // index - 1, the head piece starts at byte index + 1), then both move apart along the string,
    // half the shortfall each, until their facing ends are minEndGap apart.
    float dirX = blob.headX - blob.tailX;
    float dirZ = blob.headZ - blob.tailZ;
    const float length = std::sqrt(dirX * dirX + dirZ * dirZ);
    if (length > 0.0f) {
      dirX /= length;
      dirZ /= length;
    } else {
      const float heading = rng.range(0.0f, kTwoPi);  // a point string: the axis from its stream
      dirX = std::cos(heading);
      dirZ = std::sin(heading);
    }
    const float last = static_cast<float>(n - 1);
    const EnergonOrigin origin = blob.origin;
    const std::uint32_t headId =
        splitChompRange(blob, index, 1, static_cast<float>(index - 1) / last,
                        static_cast<float>(index + 1) / last);
    EnergonBlob& tailPiece = blobs_[s];  // insertBlob may have moved the vector
    if (headId == 0) {
      continue;
    }
    EnergonBlob& headPiece = blobs_.back();
    headPiece.origin = origin;
    const float gapX = headPiece.tailX - tailPiece.headX;
    const float gapZ = headPiece.tailZ - tailPiece.headZ;
    const float gap = std::sqrt(gapX * gapX + gapZ * gapZ);
    if (gap < minEndGap) {
      const float half = 0.5f * (minEndGap - gap);
      energonTranslateBlob(tailPiece, -half * dirX, -half * dirZ);
      energonTranslateBlob(headPiece, half * dirX, half * dirZ);
    } else {
      energonBlobSyncCenter(headPiece);
    }
  }
  if (emptied) {
    purgeDepletedBlobs();
  }
}

void EnergonField::deleteBytes(const BarrenWorld& world, float cellSize) {
  const double wetChance = static_cast<double>(foodRotRate(world.entropyRate()));
  const double dryShare = energonDryRotShare();
  const double dryChance =
      dryShare > 0.0 ? static_cast<double>(world.entropyRate()) * dryShare : wetChance;
  // As breakStrings: the deleted byte's place stays empty and the facing ends of the two pieces
  // end up at least two byte pitches apart (ligation needs ends within one).
  const float pitch = cellSize * kEnergonSegmentUnitFactor;
  const float minEndGap = 2.0f * pitch;
  const std::uint64_t tickSeed = engine::core::random::derive(seed_, world.tickCount());
  bool emptied = false;
  std::vector<int> doomed;
  // The strings alive now, by slot (a split appends its head piece, which first rolls next tick).
  const std::size_t count = blobs_.size();
  for (std::size_t s = 0; s < count; ++s) {
    if (!blobs_[s].grounded || blobs_[s].cornucopia || blobs_[s].remaining == 0) {
      continue;  // the strings today's rule rots, no others
    }
    // onWet: the field's wet test this tick (updateBlob, at the string's centre).
    const bool dry = !blobs_[s].onWet;
    const double p = std::min(1.0, dry ? dryChance : wetChance);
    if (!(p > 0.0)) {
      continue;
    }
    // The same stream today's rot uses for this string this tick (order independent). Each byte is
    // deleted independently with chance p: geometric skips, G = floor(ln U / ln(1 - p)) bytes kept
    // between deletions (U in (0, 1], 53 bits of one draw), tail to head; one draw per deletion
    // plus one per string.
    Rng rng(engine::core::random::derive(tickSeed, blobs_[s].id));
    const int n0 = static_cast<int>(blobs_[s].remaining);
    doomed.clear();
    {
      const bool all = p >= 1.0;
      const double invLogKeep = all ? 0.0 : 1.0 / std::log1p(-p);
      auto skip = [&]() -> double {
        if (all) {
          return 0.0;
        }
        const double u = static_cast<double>((rng() >> 11) + 1) * (1.0 / 9007199254740992.0);
        return std::floor(std::log(u) * invLogKeep);
      };
      double next = skip();
      while (next < static_cast<double>(n0)) {
        doomed.push_back(static_cast<int>(next));
        next += 1.0 + skip();
      }
    }
    if (doomed.empty()) {
      continue;
    }
    // Head to tail: every later index lies in the tail piece, which keeps the string's slot and its
    // byte indices (a split appends the head piece).
    for (auto it = doomed.rbegin(); it != doomed.rend(); ++it) {
      const int index = *it;
      EnergonBlob& blob = blobs_[s];
      const int n = static_cast<int>(blob.remaining);
      valueLedger_.decayedOut += blob.bytes[index];
      if (dry) {
        valueLedger_.deletedDryOut += blob.bytes[index];
        ++rotTelemetry_.bytesDeletedDry;
      } else {
        ++rotTelemetry_.bytesDeletedWet;
      }
      if (n == 1) {
        ++(dry ? rotTelemetry_.emptiedDry : rotTelemetry_.emptiedWet);  // PROBE telemetry
        rotTelemetry_.emptiedIds.push_back(blob.id);
        blob.remaining = 0;  // a string with no bytes left is gone
        emptied = true;
        break;
      }
      if (index == 0) {
        std::memmove(blob.bytes, blob.bytes + 1, static_cast<std::size_t>(n - 1));
        blob.remaining = static_cast<std::uint16_t>(n - 1);
        energonShrinkTailGeometry(blob);
        continue;
      }
      if (index == n - 1) {
        blob.remaining = static_cast<std::uint16_t>(n - 1);
        energonShrinkHeadGeometry(blob);
        continue;
      }
      // Interior (as breakStrings): each piece keeps its own bytes where they lie, then both move
      // apart along the string, half the shortfall each, until their facing ends are minEndGap
      // apart.
      float dirX = blob.headX - blob.tailX;
      float dirZ = blob.headZ - blob.tailZ;
      const float length = std::sqrt(dirX * dirX + dirZ * dirZ);
      if (length > 0.0f) {
        dirX /= length;
        dirZ /= length;
      } else {
        const float heading = rng.range(0.0f, kTwoPi);  // a point string: the axis from its stream
        dirX = std::cos(heading);
        dirZ = std::sin(heading);
      }
      const float last = static_cast<float>(n - 1);
      const EnergonOrigin origin = blob.origin;
      const std::uint32_t parentId = blob.id;
      const std::uint32_t headId =
          splitChompRange(blob, index, 1, static_cast<float>(index - 1) / last,
                          static_cast<float>(index + 1) / last);
      EnergonBlob& tailPiece = blobs_[s];  // insertBlob may have moved the vector
      if (headId == 0) {
        continue;
      }
      ++(dry ? rotTelemetry_.splitsDry : rotTelemetry_.splitsWet);  // PROBE telemetry
      rotTelemetry_.splitIds.emplace_back(parentId, headId);
      EnergonBlob& headPiece = blobs_.back();
      headPiece.origin = origin;
      const float gapX = headPiece.tailX - tailPiece.headX;
      const float gapZ = headPiece.tailZ - tailPiece.headZ;
      const float gap = std::sqrt(gapX * gapX + gapZ * gapZ);
      if (gap < minEndGap) {
        const float half = 0.5f * (minEndGap - gap);
        energonTranslateBlob(tailPiece, -half * dirX, -half * dirZ);
        energonTranslateBlob(headPiece, half * dirX, half * dirZ);
      } else {
        energonBlobSyncCenter(headPiece);
      }
    }
  }
  if (emptied) {
    purgeDepletedBlobs();
  }
}

void EnergonField::splitAtDeadBytes() {
  std::vector<std::size_t> slots;
  for (std::size_t s = 0; s < blobs_.size(); ++s) {
    const EnergonBlob& blob = blobs_[s];
    if (blob.cornucopia || blob.remaining == 0) {
      continue;
    }
    for (int i = 0; i < blob.remaining; ++i) {
      if (blob.bytes[i] == 0) {
        slots.push_back(s);
        break;
      }
    }
  }
  bool emptied = false;
  constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();
  for (std::size_t slot : slots) {
    // Each piece in turn (a split leaves no dead byte on the tail side; the head side is the next
    // piece). By slot: an insert appends (nothing is evicted here, trimToCap runs later), so a
    // string's slot holds while the vector grows; a pointer would not.
    while (slot != kNone) {
      EnergonBlob* blob = &blobs_[slot];
      if (blob->remaining == 0) {
        break;
      }
      const int n = static_cast<int>(blob->remaining);
      int lead = 0;
      while (lead < n && blob->bytes[lead] == 0) {
        ++lead;
      }
      if (lead == n) {
        {  // PROBE (dry rot): telemetry only
          const bool dryNow = blob->grounded && !blob->onWet;
          ++(dryNow ? rotTelemetry_.emptiedDry : rotTelemetry_.emptiedWet);
          rotTelemetry_.emptiedIds.push_back(blob->id);
        }
        blob->remaining = 0;  // nothing left that exists
        emptied = true;
        break;
      }
      if (lead > 0) {
        std::memmove(blob->bytes, blob->bytes + lead, static_cast<std::size_t>(n - lead));
        blob->remaining = static_cast<std::uint16_t>(n - lead);
        for (int i = 0; i < lead; ++i) {
          energonShrinkTailGeometry(*blob);
        }
        continue;
      }
      int trail = 0;
      while (blob->bytes[n - 1 - trail] == 0) {
        ++trail;
      }
      if (trail > 0) {
        blob->remaining = static_cast<std::uint16_t>(n - trail);
        for (int i = 0; i < trail; ++i) {
          energonShrinkHeadGeometry(*blob);
        }
        continue;
      }
      int first = 0;
      while (first < n && blob->bytes[first] != 0) {
        ++first;
      }
      if (first == n) {
        break;  // no dead byte left
      }
      int run = 0;
      while (first + run < n && blob->bytes[first + run] == 0) {
        ++run;
      }
      // The live bytes either side of the dead run become strings of their own, where they lie
      // (a bite's snip, splitChompRange); the head keeps the string's origin.
      const EnergonOrigin origin = blob->origin;
      const std::uint32_t parentId = blob->id;                     // PROBE (dry rot)
      const bool parentDry = blob->grounded && !blob->onWet;       // PROBE (dry rot)
      const float last = static_cast<float>(std::max(1, n - 1));
      const std::uint32_t head =
          splitChompRange(*blob, first, run, static_cast<float>(first) / last,
                          static_cast<float>(first + run) / last);
      slot = kNone;
      if (head != 0) {
        slot = blobs_.size() - 1;  // insertBlob appended it
        blobs_[slot].origin = origin;
        ++(parentDry ? rotTelemetry_.splitsDry : rotTelemetry_.splitsWet);  // PROBE (dry rot)
        rotTelemetry_.splitIds.emplace_back(parentId, head);
      }
    }
  }
  if (emptied) {
    purgeDepletedBlobs();
  }
}

}  // namespace evolab
