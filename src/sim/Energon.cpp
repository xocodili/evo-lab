#include "sim/Energon.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/EnergonInformation.hpp"
#include "sim/EnergonSpatialIndex.hpp"
#include "sim/EnergonBlob.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/TideAdvection.hpp"
#include "sim/WaterColumn.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
// Declared here rather than through <windows.h> (its macros clash with the sim's names).
extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameW(void* module, wchar_t* name,
                                                                           unsigned long size);
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace evolab {

// The supply seed's pi is the simulation's own (WorldConstants.hpp).
static_assert(kSupplySeed == 408000.0f / (0.5f * kTwoPi),
              "kSupplySeed is 408,000 / pi in the simulation's float pi");

namespace {

bool isMouthStickyFoodBlob(const EnergonBlob& blob) {
  if (!blob.grounded || !blob.onWet || blob.empty()) {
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

// The byte cap's order (origin blind and place blind, D108; built 2026-11-30; D245): the blob of
// least value leaves first, so the cap takes as little energy as it can; on equal value the older
// (lower id).
bool evictsBefore(const EnergonBlob& a, const EnergonBlob& b) {
  if (a.value != b.value) {
    return a.value < b.value;
  }
  return a.id < b.id;
}

// The vent plume switch: -1 unread, else 0 / 1. On unless EVOLAB_VENT_PLUME is exactly "0".
std::atomic<int> gVentPlume{-1};
// PROBE ONLY: the sensitivity sweep's multiplier on Q (1 = the derived value).
std::atomic<float> gVentPlumeProbeScale{1.0f};

// PROBE (dry rot): the half-life switch; -1 unread, else the dry half-life in ticks (0 = off).
std::atomic<float> gDryHalfLife{-1.0f};

// The dry rot's stream key: a child of the blob's rot stream (fork does not advance it, so the
// D241 rot's own draws are today's).
constexpr std::uint64_t kDryRotStreamKey = 0x647279726f74ULL;  // "dryrot"

// RNG domain separator (not a parameter): the vents' poem streams.
constexpr std::uint64_t kPoemStreamSalt = 0x706F656D73ULL;   // "poems"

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

namespace {

// This executable's path, for the corpus search (empty if the platform will not say).
std::filesystem::path executablePath() {
#if defined(_WIN32)
  std::wstring buf(32768, L'\0');
  const unsigned long n = GetModuleFileNameW(nullptr, buf.data(), static_cast<unsigned long>(buf.size()));
  if (n == 0 || n >= buf.size()) {
    return {};
  }
  buf.resize(n);
  return std::filesystem::path(buf);
#elif defined(__APPLE__)
  std::uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string buf(size, '\0');
  if (_NSGetExecutablePath(buf.data(), &size) != 0) {
    return {};
  }
  std::error_code ec;
  const std::filesystem::path p = std::filesystem::weakly_canonical(buf.c_str(), ec);
  return ec ? std::filesystem::path(buf.c_str()) : p;
#else
  std::error_code ec;
  const std::filesystem::path p = std::filesystem::read_symlink("/proc/self/exe", ec);
  return ec ? std::filesystem::path() : p;
#endif
}

bool holdsPoems(const std::filesystem::path& dir) {
  std::error_code ec;
  if (!std::filesystem::is_directory(dir, ec)) {
    return false;
  }
  for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (entry.path().extension() == ".txt") {
      return true;
    }
  }
  return false;
}

// The corpus directory: EVOLAB_POEM_DIR if set; else data/corpus/poems in the working directory
// or any of its parents, then beside the executable or any of its parents (a run from a build
// subfolder such as build/Release finds the repository's corpus). None found: an error naming
// every path tried (never a world without food).
std::filesystem::path findPoemDir() {
  const char* env = std::getenv("EVOLAB_POEM_DIR");
  if (env != nullptr && *env != '\0') {
    if (!holdsPoems(env)) {
      throw std::runtime_error(std::string("poem corpus: EVOLAB_POEM_DIR=") + env +
                               " holds no *.txt poems");
    }
    return env;
  }
  const std::filesystem::path rel = std::filesystem::path("data") / "corpus" / "poems";
  std::vector<std::filesystem::path> tried;
  const auto search = [&](std::filesystem::path dir) -> std::filesystem::path {
    while (!dir.empty()) {
      const std::filesystem::path cand = dir / rel;
      tried.push_back(cand);
      if (holdsPoems(cand)) {
        return cand;
      }
      const std::filesystem::path parent = dir.parent_path();
      if (parent == dir) {
        break;
      }
      dir = parent;
    }
    return {};
  };
  std::error_code ec;
  std::filesystem::path cwd = std::filesystem::current_path(ec);
  if (!ec) {
    const std::filesystem::path found = search(std::filesystem::absolute(cwd, ec));
    if (!found.empty()) {
      return found;
    }
  }
  const std::filesystem::path exe = executablePath();
  if (!exe.empty()) {
    const std::filesystem::path found = search(exe.parent_path());
    if (!found.empty()) {
      return found;
    }
  }
  std::string msg = "poem corpus not found (set EVOLAB_POEM_DIR); tried:";
  for (const auto& t : tried) {
    msg += " " + t.string() + ";";
  }
  throw std::runtime_error(msg);
}

EnergonPoemCorpus loadPoemCorpus() {
  EnergonPoemCorpus c;
  const std::filesystem::path dir = findPoemDir();
  std::vector<std::filesystem::path> files;
  std::error_code ec;
  for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (entry.is_regular_file() && entry.path().extension() == ".txt") {
      files.push_back(entry.path());
    }
  }
  // Sorted by file name, so the order does not depend on the file system.
  std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
    return a.filename().string() < b.filename().string();
  });
  for (const auto& f : files) {
    std::ifstream in(f, std::ios::binary);
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)),
                                    std::istreambuf_iterator<char>());
    if (bytes.empty()) {
      continue;
    }
    std::uint64_t v = 0;
    for (const std::uint8_t b : bytes) {
      v += b;
    }
    c.names.push_back(f.filename().string());
    c.bytes.push_back(std::move(bytes));
    c.value.push_back(v);
  }
  if (c.bytes.empty()) {
    throw std::runtime_error("poem corpus: no readable poems in " + dir.string());
  }
  return c;
}

}  // namespace

const EnergonPoemCorpus& energonPoemCorpus() {
  // Loaded once per process, the first time a world's vents need it (a function-local static:
  // thread-safe; a failed load throws, and the next call tries again). Each object's bytes are
  // the whole file, title, author and year lines included.
  static const EnergonPoemCorpus corpus = loadPoemCorpus();
  return corpus;
}

float energonBallRadius(int bytes, float cellSize) {
  // n bytes packed in a ball of volume n byte pitches cubed (Paul, 2026-12-14; the pitch is the
  // spacing of adjacent bytes, cellSize x kEnergonSegmentUnitFactor): r = pitch x cbrt(3n / 4 pi).
  // Drawn and touched as the disk of that radius on the water.
  const float pitch = cellSize * kEnergonSegmentUnitFactor;
  return pitch * std::cbrt(3.0f * static_cast<float>(std::max(0, bytes)) / (4.0f * 3.14159265f));
}

double EnergonField::poemCreditHeld() const {
  double c = 0.0;
  for (const double v : ventCredit_) {
    c += v;
  }
  return c;
}

void EnergonField::reshape(EnergonBlob& blob) const {
  blob.radius = energonBallRadius(blob.size(), cellSize_);
}

void EnergonField::closePoemRecord(std::uint32_t blobId, char end) {
  const auto it = poemRecordOf_.find(blobId);
  if (it == poemRecordOf_.end()) {
    return;
  }
  EnergonPoemRecord& r = poemRecords_[it->second];
  r.end = end;
  r.endTick = lastTick_;
  poemRecordOf_.erase(it);
}

std::uint64_t EnergonField::removeBytes(EnergonBlob& blob, const int* indices, int count) {
  // No splits (Paul 2026-12-14): every byte at `indices` (ascending, distinct, < size) goes; the
  // rest close up in order; the blob stays one blob.
  if (count <= 0 || blob.empty()) {
    return 0;
  }
  std::vector<std::uint8_t>& b = blob.bytes;
  std::uint64_t removed = 0;
  std::size_t write = 0;
  int k = 0;
  for (std::size_t i = 0; i < b.size(); ++i) {
    if (k < count && static_cast<std::size_t>(indices[k]) == i) {
      removed += b[i];
      ++k;
      continue;
    }
    b[write++] = b[i];
  }
  b.resize(write);
  blob.value -= removed;
  reshape(blob);
  return removed;
}

std::uint64_t EnergonField::freeValue() const {
  std::uint64_t v = 0;
  for (const EnergonBlob& blob : blobs_) {
    if (!blob.cornucopia) {
      v += blob.value;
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
    if (blob.cornucopia || !blob.grounded || blob.empty() || blobHasMouthAnchor(blob.id)) {
      continue;
    }
    const float dx = blob.x - x;
    const float dz = blob.z - z;
    if (dx * dx + dz * dz > r2 || dx * dirX + dz * dirZ < 0.0f) {
      continue;
    }
    blob.x += dirX * distance;
    blob.z += dirZ * distance;
    ++moved;
  }
  return moved;
}

void EnergonField::trimToCap() {
  std::int64_t bytes = 0;
  for (const EnergonBlob& blob : blobs_) {
    bytes += blob.size();
  }
  if (bytes <= static_cast<std::int64_t>(config_.maxBytes)) {
    return;
  }
  purgeDepletedBlobs();  // blobs with nothing left are not blobs
  std::vector<std::size_t> order;
  order.reserve(blobs_.size());
  for (std::size_t i = 0; i < blobs_.size(); ++i) {
    if (!blobs_[i].cornucopia) {
      order.push_back(i);
    }
  }
  if (order.empty()) {
    return;
  }
  std::sort(order.begin(), order.end(),
            [&](std::size_t a, std::size_t b) { return evictsBefore(blobs_[a], blobs_[b]); });
  std::vector<std::uint8_t> evict(blobs_.size(), 0);
  std::uint64_t evicted = 0;
  // Whole blobs, least value first, until the field is back under its byte cap.
  for (const std::size_t i : order) {
    if (bytes <= static_cast<std::int64_t>(config_.maxBytes)) {
      break;
    }
    const EnergonBlob& blob = blobs_[i];
    evict[i] = 1;
    bytes -= blob.size();
    ++evicted;
    {  // PROBE (dry rot): telemetry only
      const bool dryNow = blob.grounded && !blob.onWet;
      ++(dryNow ? rotTelemetry_.evictedDry : rotTelemetry_.evictedWet);
      rotTelemetry_.evictedIds.push_back(blob.id);
    }
    releaseAnchorsForBlob(blob.id);
    if (blob.attached()) {
      noteAttachedGone(blob, true);  // PROBE (poop): its strand goes with it
    }
    if (!poemRecordOf_.empty()) {  // PROBE (poem): telemetry only
      const auto r = poemRecordOf_.find(blob.id);
      if (r != poemRecordOf_.end()) {
        poemRecords_[r->second].evicted += static_cast<std::uint32_t>(blob.size());
        closePoemRecord(blob.id, 'x');
      }
    }
    // Eviction at the cap is decay (the blob leaves the world).
    valueLedger_.decayedOut += blob.value;
    valueLedger_.evictedOut += blob.value;
  }
  cumulativeEvictions_ += evicted;
  std::size_t write = 0;
  for (std::size_t i = 0; i < blobs_.size(); ++i) {
    if (evict[i] != 0) {
      continue;
    }
    if (write != i) {
      blobs_[write] = std::move(blobs_[i]);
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
  valueLedger_ = {};
  peakBlobs_ = 0;
  cumulativeEvictions_ = 0;
  vents_.clear();
  ventsFound_ = false;
  ventTelemetry_ = {};
  rotTelemetry_ = {};
  strandTelemetry_ = {};
  plume_.clear();
  ventCredit_.clear();
  ventNextPoem_.clear();
  ventPoemRng_.clear();
  poemCreditIn_ = 0.0;
  poemRecords_.clear();
  poemRecordOf_.clear();
  poemBites_.clear();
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
  if (blob == nullptr || !blob->grounded || blob->empty()) {
    return;
  }

  // A blob is held by its point nearest the mouth: the centre's offset from the mouth, at most the
  // radius.
  float offsetX = blob->x - mouthX;
  float offsetZ = blob->z - mouthZ;
  const float d = std::sqrt(offsetX * offsetX + offsetZ * offsetZ);
  if (d > blob->radius) {
    const float s = d > 0.0f ? blob->radius / d : 0.0f;
    offsetX *= s;
    offsetZ *= s;
  }

  releaseMouthAnchorsExcept(organismId, mouthNodeId, blobId);

  for (EnergonMouthAnchor& anchor : mouthAnchors_) {
    if (anchor.blobId == blobId && anchor.organismId == organismId &&
        anchor.mouthNodeId == mouthNodeId) {
      anchor.offsetX = offsetX;
      anchor.offsetZ = offsetZ;
      return;
    }
  }

  EnergonMouthAnchor anchor;
  anchor.blobId = blobId;
  anchor.organismId = organismId;
  anchor.mouthNodeId = mouthNodeId;
  anchor.offsetX = offsetX;
  anchor.offsetZ = offsetZ;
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
      // A gestating child's mouth is anchored to the placenta, its feed source (Paul,
      // 2026-12-17): free food never sticks to it until birth.
      if (!organism.buds.empty() && nodeInBud(organism, node.id)) {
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

                        const float distSq =
                            energonRimDistanceSq(node.worldX, node.worldZ, blob);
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
    if (!blob.grounded || blob.empty()) {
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
      const float distSq = energonRimDistanceSq(mouth->worldX, mouth->worldZ, blob);
      if (distSq > coAdvectRadiusSq) {
        continue;
      }

      // The centre keeps its offset from the mouth, at most the radius now (a blob that has
      // shrunk since it was taken is still held at its nearest point).
      float ox = anchor.offsetX;
      float oz = anchor.offsetZ;
      const float d = std::sqrt(ox * ox + oz * oz);
      if (d > blob.radius) {
        const float s = d > 0.0f ? blob.radius / d : 0.0f;
        ox *= s;
        oz *= s;
      }
      dxSum += mouth->worldX + ox - blob.x;
      dzSum += mouth->worldZ + oz - blob.z;
      ++pinCount;
    }

    if (pinCount <= 0) {
      continue;
    }

    blob.x += dxSum / static_cast<float>(pinCount);
    blob.z += dzSum / static_cast<float>(pinCount);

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
                       if (blob == nullptr || blob->empty() || !blob->grounded) {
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

                       return energonRimDistanceSq(mouth->worldX, mouth->worldZ, *blob) > radiusSq;
                     }),
      mouthAnchors_.end());
}

void EnergonField::noteAttachedGone(const EnergonBlob& blob, bool evicted) {
  ++(evicted ? strandTelemetry_.goneEvicted : strandTelemetry_.goneEmptied);
}

EnergonBlob* EnergonField::blobById(std::uint32_t blobId, std::size_t hint) {
  if (hint < blobs_.size() && blobs_[hint].id == blobId) {
    return &blobs_[hint];
  }
  return findBlob(blobId);
}

EnergonBlob* EnergonField::appendBytes(std::uint32_t blobId, std::size_t hint,
                                       const std::vector<std::uint8_t>& bytes) {
  EnergonBlob* blob = blobById(blobId, hint);
  if (blob == nullptr || bytes.empty()) {
    return blob;
  }
  // Poop growth (Paul 2026-12-14): the socket's bytes go on at the end, in order (byte 0 stays the
  // first emitted, where bites take from). Booked as a body's injection, as a new blob would be.
  std::uint64_t value = 0;
  for (const std::uint8_t b : bytes) {
    value += b;
  }
  blob->bytes.insert(blob->bytes.end(), bytes.begin(), bytes.end());
  blob->value += value;
  reshape(*blob);
  if (!blob->cornucopia) {
    valueLedger_.injectedIn += value;
  }
  ++strandTelemetry_.appends;
  return blob;
}

void EnergonField::collectStrands(
    std::unordered_map<std::uint32_t, std::vector<std::size_t>>& out) const {
  out.clear();
  for (std::size_t i = 0; i < blobs_.size(); ++i) {
    if (blobs_[i].attached() && !blobs_[i].empty()) {
      out[blobs_[i].strandOrganism].push_back(i);
    }
  }
}

void EnergonField::reassignOrganism(std::uint32_t fromOrganism, std::uint32_t toOrganism,
                                   std::uint32_t cellIdShift, std::uint32_t axonIdShift,
                                   std::uint8_t bleedKind) {
  if (fromOrganism == 0) {
    return;
  }
  for (EnergonBlob& blob : blobs_) {
    if (blob.strandOrganism != fromOrganism) {
      continue;
    }
    blob.strandOrganism = toOrganism;
    blob.strandNode += blob.strandKind == bleedKind ? axonIdShift : cellIdShift;
  }
  for (EnergonMouthAnchor& anchor : mouthAnchors_) {
    if (anchor.organismId == fromOrganism) {
      anchor.organismId = toOrganism;
      anchor.mouthNodeId += cellIdShift;
    }
  }
}

void EnergonField::releaseStrand(EnergonBlob& blob, StrandEnd end, std::uint64_t tick) {
  if (!blob.attached()) {
    return;
  }
  EnergonStrandTelemetry& t = strandTelemetry_;
  switch (end) {
    case StrandEnd::ShearFloor:
      ++t.shearFloor;
      break;
    case StrandEnd::ShearStrain:
      ++t.shearStrain;
      break;
    case StrandEnd::AnchorLost:
      ++t.anchorLost;
      break;
  }
  ++t.released;
  t.releasedBytes += blob.bytes.size();
  t.releasedTicks += tick >= blob.strandSince ? tick - blob.strandSince : 0;
  blob.strandOrganism = 0;
  blob.strandNode = 0;
  blob.strandSocket = 0xFFu;
  blob.strandKind = 0;
  blob.strandSince = 0;
  blob.strandX = 0.0f;
  blob.strandZ = 0.0f;
}

void EnergonField::injectBlob(EnergonBlob blob) {
  (void)injectBlobReturnId(std::move(blob));
}

std::uint32_t EnergonField::injectBlobReturnId(EnergonBlob blob) {
  if (blob.empty()) {
    return 0;  // an empty blob is no blob
  }
  if (blob.id == 0) {
    blob.id = nextId_++;
  }
  std::uint64_t value = 0;
  for (const std::uint8_t b : blob.bytes) {
    value += b;
  }
  blob.value = value;
  reshape(blob);
  if (!blob.cornucopia) {
    valueLedger_.injectedIn += value;
  }
  const std::uint32_t id = blob.id;
  blobs_.push_back(std::move(blob));
  return id;
}

int EnergonField::peekBite(std::uint32_t blobId, int maxBytes, std::uint8_t* out) const {
  const EnergonBlob* blob = findBlob(blobId);
  if (blob == nullptr || blob->empty() || !blob->onWet || !blob->grounded) {
    return 0;
  }
  // Bites from the start (Paul 2026-12-14): up to the bite from byte 0, the reading start.
  const int count = std::min({kEnergonMaxBytesPerBlob, blob->size(), std::max(0, maxBytes)});
  if (count > 0) {
    std::memcpy(out, blob->bytes.data(), static_cast<std::size_t>(count));
  }
  return std::max(0, count);
}

EnergonBiteResult EnergonField::biteAt(std::uint32_t blobId, int maxBytes) {
  EnergonBiteResult result;
  EnergonBlob* found = findBlob(blobId);
  if (found == nullptr || found->empty() || !found->onWet || !found->grounded) {
    return result;
  }
  EnergonBlob& blob = *found;
  // Bites from the start, never a split (Paul 2026-12-14): up to the bite from byte 0 (the
  // reading start); the blob stays one blob, shorter.
  const int count = std::min({kEnergonMaxBytesPerBlob, blob.size(), std::max(0, maxBytes)});
  if (count <= 0) {
    return result;
  }
  std::memcpy(result.bytes, blob.bytes.data(), static_cast<std::size_t>(count));
  result.byteCount = static_cast<std::uint8_t>(count);
  result.byte = result.bytes[0];
  result.tookByte = true;
  if (blob.cornucopia) {
    return result;  // infinite bytes
  }
  std::uint64_t taken = 0;
  for (int i = 0; i < count; ++i) {
    taken += result.bytes[i];
  }
  valueLedger_.bittenOut += taken;
  blob.bytes.erase(blob.bytes.begin(), blob.bytes.begin() + count);
  blob.value -= taken;
  reshape(blob);
  if (!poemRecordOf_.empty()) {  // PROBE (poem): telemetry only
    const auto r = poemRecordOf_.find(blob.id);
    if (r != poemRecordOf_.end()) {
      EnergonPoemRecord& rec = poemRecords_[r->second];
      rec.eaten += static_cast<std::uint32_t>(count);
      ++rec.bites;
      EnergonPoemBite bite;
      bite.blobId = blob.id;
      bite.record = r->second;
      bite.count = static_cast<std::uint8_t>(count);
      std::memcpy(bite.bytes, result.bytes, static_cast<std::size_t>(count));
      poemBites_.push_back(bite);
      if (blob.empty()) {
        closePoemRecord(blob.id, 'e');
      }
    }
  }
  return result;
}

void EnergonField::purgeDepletedBlobs() {
  blobs_.erase(std::remove_if(blobs_.begin(), blobs_.end(),
                              [&](const EnergonBlob& blob) {
                                if (!blob.empty()) {
                                  return false;
                                }
                                releaseAnchorsForBlob(blob.id);
                                if (blob.attached()) {
                                  noteAttachedGone(blob, false);
                                }
                                return true;
                              }),
               blobs_.end());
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
  ventCredit_.clear();  // the vents' poem state is per terrain (sized on use)
  ventNextPoem_.clear();
  ventPoemRng_.clear();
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

void EnergonField::spawnVents(const BarrenWorld& world, float cellSize, float heightScale) {
  // The vents (food-economy-v2 stage 2a, Paul 2026-12-12; D243, D244; poems, Paul 2026-12-14): a
  // notional magma reservoir with a fixed flux, the supply dial in value units a tick
  // (kSupplySeed), constant, with no day or night. A vent emits only while water covers it (the
  // world's own test, depthAt > 0, which knows basins that hold water); the flux is shared equally
  // among the open vents and accrues to each as credit in value units. When a vent's credit
  // reaches the value of its next poem (the sum of the poem's byte values), it ejects that poem
  // whole at the vent as one blob and the value leaves its credit (what is left carries over); the
  // ledger books ventIn then. The next poem is drawn uniformly from the corpus on the vent's own
  // stream (keyed by the vent's index). A closed vent keeps its credit. With no vent open, the
  // flux is lost.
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
  if (ventCredit_.size() != vents_.size()) {
    ventCredit_.assign(vents_.size(), 0.0);
    ventNextPoem_.assign(vents_.size(), -1);
    ventPoemRng_.clear();
    const std::uint64_t key = engine::core::random::derive(world.seed(), kPoemStreamSalt);
    for (std::size_t v = 0; v < vents_.size(); ++v) {
      ventPoemRng_.emplace_back(engine::core::random::derive(key, static_cast<std::uint64_t>(v)));
    }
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
    // The corpus is read the first time a world's vents have flux (a clean room at supply 0
    // never needs it); not found, the run stops with the paths tried.
    const EnergonPoemCorpus& corpus = energonPoemCorpus();
    const double share = static_cast<double>(flux) / static_cast<double>(open);
    const int poems = static_cast<int>(corpus.bytes.size());
    for (std::size_t v = 0; v < vents_.size(); ++v) {
      const EnergonVent& vent = vents_[v];
      if (!vent.open) {
        continue;
      }
      ventCredit_[v] += share;
      poemCreditIn_ += share;
      for (;;) {
        if (ventNextPoem_[v] < 0) {
          ventNextPoem_[v] = ventPoemRng_[v].range(0, poems - 1);
        }
        const int k = ventNextPoem_[v];
        const std::uint64_t value = corpus.value[static_cast<std::size_t>(k)];
        if (ventCredit_[v] < static_cast<double>(value)) {
          break;
        }
        ventCredit_[v] -= static_cast<double>(value);
        ventNextPoem_[v] = -1;
        EnergonBlob blob;
        blob.id = nextId_++;
        blob.origin = EnergonOrigin::Vent;
        blob.bytes = corpus.bytes[static_cast<std::size_t>(k)];
        blob.value = value;
        reshape(blob);
        blob.x = vent.x;
        blob.z = vent.z;
        const WaterColumn column = sampleWaterColumn(world, blob.x, blob.z, cellSize, heightScale);
        blob.grounded = true;
        blob.vy = 0.0f;
        blob.onWet = column.wet;
        blob.y = column.wet ? column.surfaceY + kEnergonSurfaceClearance
                            : placementY(column, CamperHabitat::Benthic);
        const int n = blob.size();
        valueLedger_.ventIn += value;
        tel.valueLast += value;
        tel.bytesLast += n;
        ++tel.ejected;
        EnergonPoemRecord rec;  // PROBE (poem): telemetry only
        rec.id = blob.id;
        rec.poem = static_cast<std::uint16_t>(k);
        rec.vent = static_cast<std::uint16_t>(v);
        rec.ejectTick = lastTick_;
        rec.length = static_cast<std::uint32_t>(n);
        rec.value = value;
        poemRecordOf_[blob.id] = static_cast<std::uint32_t>(poemRecords_.size());
        poemRecords_.push_back(rec);
        blobs_.push_back(std::move(blob));
      }
    }
  }
  tel.bytesOut += static_cast<std::uint64_t>(tel.bytesLast);
  tel.valueOut += tel.valueLast;
}

void EnergonField::preparePlume(const BarrenWorld& world, float cellSize) {
  // Vent plumes (food-economy-v2, Paul 2026-12-12, option A). Each open vent pushes water outward
  // as a 2D point source in potential flow: radial speed v(r) = Q / (2 pi r) (mass conservation:
  // the flux Q crosses every circle round the vent). Q is the vent's own share of the flux, as
  // water area a tick: its bytes a tick (supply / open vents / the mean byte value) x the water
  // area one byte occupies, a byte pitch square (the pitch, cellSize x kEnergonSegmentUnitFactor,
  // the bytes' spacing, the side of a byte's cube in a blob's ball). So fewer open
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
    }
  } else {
    blob.onWet = column.wet;
    blob.y = landingY;
    if (!blobHasMouthAnchor(blob.id)) {
      AdvectionVelocity velocity =
          shoreAdvection(world, blob.x, blob.z, cellSize, halfExtent);
      // Vent plumes: a wet free blob also moves with the open vents' summed field, at the same
      // point, added to the tide's step (impounded basins too: it is the vents' own flow, not the
      // tide). Positions only. A blob pushed onto land is dry next tick and stops (beaches).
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
    }
  }
  // The value rules (EVOLAB_ROT_RULE=value, unit or floor; not the default): every tick every
  // byte of every grounded blob, in water or on land, whatever made it, loses value (energonRotBlob),
  // with the field's own stream for this blob this tick (order independent); a dry blob also its
  // dry share. A byte that reaches 0 is gone (removeDeadBytes). Blobs not yet grounded and the
  // cornucopia do not rot. (The default, D242, deletes whole bytes instead: deleteBytes.)
  if (blob.grounded && !blob.cornucopia && energonRotRule() != EnergonRotRule::Delete) {
    Rng rng(engine::core::random::derive(engine::core::random::derive(seed_, world.tickCount()),
                                         blob.id));
    // The dry rate (energonDryHalfLifeTicks): its own child stream, taken before the rot draws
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

void EnergonField::anchorCornucopiaBlob(float x, float z, float y) {
  for (EnergonBlob& blob : blobs_) {
    if (!blob.cornucopia || blob.empty()) {
      continue;
    }
    blob.x = x;
    blob.z = z;
    blob.y = y;
    return;
  }
}

void EnergonField::tick(const BarrenWorld& world, float cellSize, float heightScale) {
  // PROBE (dry rot): this tick's removals (telemetry only).
  rotTelemetry_.emptiedDry = rotTelemetry_.emptiedWet = 0;
  rotTelemetry_.evictedDry = rotTelemetry_.evictedWet = 0;
  rotTelemetry_.bytesDeletedDry = rotTelemetry_.bytesDeletedWet = 0;
  rotTelemetry_.emptiedIds.clear();
  rotTelemetry_.evictedIds.clear();
  // PROBE (poem): this tick, and the bites since the last tick are cleared here (the probes read
  // them after the bodies' tick).
  lastTick_ = static_cast<std::uint32_t>(world.tickCount());
  poemBites_.clear();
  if (cellSize > 0.0f && cellSize != cellSize_) {
    cellSize_ = cellSize;  // blob radii follow the world's cell size
    for (EnergonBlob& blob : blobs_) {
      reshape(blob);
    }
  }
  // Vent plumes: this tick's open vents and their sources, before any blob moves.
  if (energonVentPlume()) {
    preparePlume(world, cellSize);
  } else {
    plume_.clear();
  }
  blobs_.erase(std::remove_if(blobs_.begin(), blobs_.end(),
                              [&](EnergonBlob& blob) {
                                updateBlob(blob, world, cellSize, heightScale);
                                if (blob.empty() && blob.attached()) {
                                  noteAttachedGone(blob, false);
                                }
                                return blob.empty();
                              }),
               blobs_.end());
  if (energonRotRule() == EnergonRotRule::Delete) {
    deleteBytes(world);
  } else {
    // D108: under the value rules a byte that has rotted to 0 no longer exists. (Under deletion a
    // byte never loses value, so a value-0 byte is a byte, not a rot product: D242, QA8 M2.)
    removeDeadBytes();
  }

  spawnVents(world, cellSize, heightScale);
  trimToCap();
  peakBlobs_ = std::max(peakBlobs_, static_cast<int>(blobs_.size()));
}

void EnergonField::deleteBytes(const BarrenWorld& world) {
  // D242 (Paul 2026-12-13): rot is byte deletion. Every grounded blob (not falling, not the
  // cornucopia) loses whole bytes: each byte is deleted with a per-byte chance a tick,
  // foodRotRate(entropyRate) when wet (the byte count halves in kFoodHalfLifeDays at the default
  // dial), entropyRate x energonDryRotShare() when dry. Surviving bytes keep their full value. A
  // deleted byte leaves a hole (the rest close up; no split); a blob with no bytes left is removed.
  const double wetChance = static_cast<double>(foodRotRate(world.entropyRate()));
  const double dryShare = energonDryRotShare();
  const double dryChance =
      dryShare > 0.0 ? static_cast<double>(world.entropyRate()) * dryShare : wetChance;
  const std::uint64_t tickSeed = engine::core::random::derive(seed_, world.tickCount());
  bool emptied = false;
  std::vector<int> doomed;
  for (EnergonBlob& blob : blobs_) {
    if (!blob.grounded || blob.cornucopia || blob.empty()) {
      continue;
    }
    // onWet: the field's wet test this tick (updateBlob, at the blob's centre).
    const bool dry = !blob.onWet;
    const double p = std::min(1.0, dry ? dryChance : wetChance);
    if (!(p > 0.0)) {
      continue;
    }
    // The field's stream for this blob this tick (order independent). Each byte is deleted
    // independently with chance p: geometric skips, G = floor(ln U / ln(1 - p)) bytes kept between
    // deletions (U in (0, 1], 53 bits of one draw), from byte 0 on; one draw per deletion plus one
    // per blob.
    Rng rng(engine::core::random::derive(tickSeed, blob.id));
    const int n0 = blob.size();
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
    const int count = static_cast<int>(doomed.size());
    const std::uint64_t lost = removeBytes(blob, doomed.data(), count);
    valueLedger_.decayedOut += lost;
    if (dry) {
      valueLedger_.deletedDryOut += lost;
      rotTelemetry_.bytesDeletedDry += count;
    } else {
      rotTelemetry_.bytesDeletedWet += count;
    }
    if (!poemRecordOf_.empty()) {  // PROBE (poem): telemetry only
      const auto r = poemRecordOf_.find(blob.id);
      if (r != poemRecordOf_.end()) {
        EnergonPoemRecord& rec = poemRecords_[r->second];
        (dry ? rec.rottedDry : rec.rottedWet) += static_cast<std::uint32_t>(count);
        if (blob.empty()) {
          closePoemRecord(blob.id, 'r');
        }
      }
    }
    if (blob.empty()) {
      ++(dry ? rotTelemetry_.emptiedDry : rotTelemetry_.emptiedWet);  // PROBE telemetry
      rotTelemetry_.emptiedIds.push_back(blob.id);
      emptied = true;
    }
  }
  if (emptied) {
    purgeDepletedBlobs();
  }
}

void EnergonField::removeDeadBytes() {
  bool emptied = false;
  std::vector<int> dead;
  for (EnergonBlob& blob : blobs_) {
    if (blob.cornucopia || blob.empty()) {
      continue;
    }
    dead.clear();
    for (int i = 0; i < blob.size(); ++i) {
      if (blob.bytes[static_cast<std::size_t>(i)] == 0) {
        dead.push_back(i);
      }
    }
    if (dead.empty()) {
      continue;
    }
    removeBytes(blob, dead.data(), static_cast<int>(dead.size()));  // value 0: nothing booked
    if (blob.empty()) {
      const bool dryNow = blob.grounded && !blob.onWet;  // PROBE (dry rot): telemetry only
      ++(dryNow ? rotTelemetry_.emptiedDry : rotTelemetry_.emptiedWet);
      rotTelemetry_.emptiedIds.push_back(blob.id);
      if (!poemRecordOf_.empty()) {
        closePoemRecord(blob.id, 'r');
      }
      emptied = true;
    }
  }
  if (emptied) {
    purgeDepletedBlobs();
  }
}

}  // namespace evolab
