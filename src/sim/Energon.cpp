#include "sim/Energon.hpp"
#include "sim/CellConstants.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/EnergonInformation.hpp"
#include "sim/EnergonRain.hpp"
#include "sim/EnergonSpatialIndex.hpp"
#include "sim/EnergonString.hpp"
#include "sim/Organism.hpp"
#include "sim/TideAdvection.hpp"
#include "sim/WaterColumn.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <random>

namespace evolab {

namespace {

// Field streams that are not per-tick (e.g. one blob's lifetime) derive from the field seed.
std::uint64_t mixSeed(std::uint64_t seed, std::uint64_t salt) {
  return engine::core::random::derive(seed, salt);
}

std::uint8_t sunfallBlobByteCount() {
  return static_cast<std::uint8_t>(kChompFieldBytes);
}

void assignRandomSunfallBytes(EnergonBlob& blob, Rng& rng, std::uint8_t byteCount) {
  std::uint8_t bytes[kEnergonMaxBytesPerBlob]{};
  for (int i = 0; i < byteCount; ++i) {
    bytes[i] = energonRandomSunfallByte(rng);
  }
  energonBlobAssignBytes(blob, bytes, byteCount);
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
    case EnergonOrigin::Sunfall:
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

// The blob cap's order (origin blind and place blind, D108; built 2026-11-30): the string of
// least value leaves first, so the cap takes as little energy as it can; on equal value the older
// (lower id).
bool evictsBefore(const EnergonBlob& a, const EnergonBlob& b, std::uint64_t va,
                  std::uint64_t vb) {
  if (va != vb) {
    return va < vb;
  }
  return a.id < b.id;
}

}  // namespace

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
    if (blob.cornucopia || !blob.grounded || blob.remaining == 0 || blobHasMouthAnchor(blob.id)) {
      continue;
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
  if (static_cast<int>(blobs_.size()) <= config_.maxBlobs) {
    return;
  }
  purgeDepletedBlobs();  // strings with nothing left are not strings
  std::vector<std::size_t> order;
  order.reserve(blobs_.size());
  for (std::size_t i = 0; i < blobs_.size(); ++i) {
    if (!blobs_[i].cornucopia) {
      order.push_back(i);
    }
  }
  const std::size_t excess = std::min(
      order.size(), static_cast<std::size_t>(std::max(
                        0, static_cast<int>(blobs_.size()) - config_.maxBlobs)));
  if (excess == 0) {
    return;
  }
  std::vector<std::uint64_t> value(blobs_.size(), 0);
  for (const std::size_t i : order) {
    value[i] = blobValue(blobs_[i]);
  }
  const auto before = [&](std::size_t a, std::size_t b) {
    return evictsBefore(blobs_[a], blobs_[b], value[a], value[b]);
  };
  std::nth_element(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(excess - 1),
                   order.end(), before);
  std::vector<std::uint8_t> evict(blobs_.size(), 0);
  for (std::size_t k = 0; k < excess; ++k) {
    const std::size_t i = order[k];
    evict[i] = 1;
    releaseAnchorsForBlob(blobs_[i].id);
    // Eviction at the cap is decay (the string leaves the world).
    valueLedger_.decayedOut += value[i];
    valueLedger_.evictedOut += value[i];
  }
  cumulativeEvictions_ += excess;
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
  resetSunfallTelemetry();
}

void EnergonField::resetSunfallTelemetry() {
  lastSunfallStats_ = {};
  cumulativeSunfallSpawns_ = 0;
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
    if (!blob.grounded || blob.remaining == 0) {
      continue;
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

void EnergonField::spawnSunfall(const BarrenWorld& world, float sunIntensity, float cellSize) {
  // D141: the world's supply (field value units a tick at full sun) and the indifferent sun (D8)
  // alone decide the sunfall: supply x sun in expectation, as strings of today's generator.
  lastSunfallStats_ = {};

  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * cellSize * 0.5f;
  if (half <= 0.0f) {
    return;
  }
  if (sunIntensity <= 0.0f || config_.supply <= 0.0f) {
    return;
  }
  // Sunfall draws: this tick's world stream for the sun.
  Rng rng = world.random().stream(kChaosSaltEnergonSunfall);
  const float expected = expectedSunfallBlobsPerTick(config_.supply, sunIntensity);
  lastSunfallStats_.expectedBlobs = expected;
  int spawnCount = static_cast<int>(expected);
  std::bernoulli_distribution frac(expected - static_cast<float>(spawnCount));
  if (frac(rng)) {
    ++spawnCount;
  }

  if (spawnCount <= 0) {
    return;
  }
  std::uniform_real_distribution<float> posDist(-half, half);
  for (int i = 0; i < spawnCount; ++i) {
    const std::uint8_t bytes = sunfallBlobByteCount();
    EnergonBlob blob;
    blob.id = nextId_++;
    assignRandomSunfallBytes(blob, rng, bytes);
    blob.initialBytes = bytes;
    blob.origin = EnergonOrigin::Sunfall;
    blob.x = posDist(rng);
    blob.z = posDist(rng);
    // A falling string is a point at its place until it lands (updateBlob lays its segment out
    // then): its head and tail there too, so a split in the air (splitAtDeadBytes, through
    // splitChompRange, which places the pieces from head and tail) keeps both pieces where the
    // string was. Fix 2026-12-11: they were left at (0, 0), and every string split while
    // falling landed at the world's centre.
    energonBlobInitPoint(blob);
    std::uniform_real_distribution<float> skySpread(0.0f, 12.0f);
    blob.y = chaosJitterFloat(config_.skyY + skySpread(rng), world.entropyRate(), rng);
    blob.vy = -chaosJitterFloat(config_.fallSpeed, world.entropyRate(), rng);
    blob.grounded = false;
    blob.onWet = false;
    valueLedger_.sunfallIn += blobValue(blob);
    blobs_.push_back(blob);
  }
  lastSunfallStats_.spawnedBlobs = spawnCount;
  cumulativeSunfallSpawns_ += static_cast<std::uint64_t>(spawnCount);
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
    if (!blobHasMouthAnchor(blob.id)) {
      const float oldX = blob.x;
      const float oldZ = blob.z;
      const AdvectionVelocity velocity =
          shoreAdvection(world, blob.x, blob.z, cellSize, halfExtent);
      applyShoreAdvection(blob.x, blob.z, velocity, halfExtent, cellSize * 0.25f);
      const float dx = blob.x - oldX;
      const float dz = blob.z - oldZ;
      blob.headX += dx;
      blob.headZ += dz;
      blob.tailX += dx;
      blob.tailZ += dz;
    }
  }
  // The rot (D139, 2026-11-30): every tick every byte of every free string, in water or on land,
  // whatever made it, loses max(1, kEntropyRate x its value): one unit at or below 1 / rate, the
  // share stochastically rounded above it, with the field's own stream for this string this tick
  // (order independent). A byte that reaches 0 is gone:
  // splitAtDeadBytes splits the string there. Falling strings (sunfall in the air) and the
  // cornucopia do not rot.
  // (Review prototype, rot3: under the string rule values never cool; breakStrings acts instead.)
  if (blob.grounded && !blob.cornucopia && energonRotRule() != EnergonRotRule::StringBreak) {
    Rng rng(engine::core::random::derive(engine::core::random::derive(seed_, world.tickCount()),
                                         blob.id));
    valueLedger_.decayedOut += energonRotBlob(blob, world.entropyRate(), rng);
  }
}

namespace {

// A free string that may ligate this tick (mouth anchors are checked by the caller).
bool isLigationCandidate(const EnergonBlob& blob) {
  return blob.grounded && blob.onWet && !blob.cornucopia && blob.remaining > 0 &&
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

void EnergonField::tick(const BarrenWorld& world, float sunIntensity, float cellSize,
                         float heightScale) {
  blobs_.erase(std::remove_if(blobs_.begin(), blobs_.end(),
                              [&](EnergonBlob& blob) {
                                updateBlob(blob, world, cellSize, heightScale);
                                return blob.remaining == 0;
                              }),
               blobs_.end());
  if (energonRotRule() == EnergonRotRule::StringBreak) {
    breakStrings(world, cellSize);
  }
  splitAtDeadBytes();

  ligateTouchingStrings(cellSize);

  spawnSunfall(world, sunIntensity, cellSize);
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
      const float last = static_cast<float>(std::max(1, n - 1));
      const std::uint32_t head =
          splitChompRange(*blob, first, run, static_cast<float>(first) / last,
                          static_cast<float>(first + run) / last);
      slot = kNone;
      if (head != 0) {
        slot = blobs_.size() - 1;  // insertBlob appended it
        blobs_[slot].origin = origin;
      }
    }
  }
  if (emptied) {
    purgeDepletedBlobs();
  }
}

}  // namespace evolab
