#pragma once



#include "sim/EnergonRain.hpp"

#include <cstdint>

#include <functional>

#include <memory>

#include <span>
#include <vector>



namespace evolab {



class BarrenWorld;
class EnergonSpatialIndex;
class Organism;




enum class EnergonOrigin : std::uint8_t {
  Sunfall = 0,
  Signal = 1,
  Fragment = 2,
  Waste = 3,
  Cloaca = 4
};



struct EnergonBlob {

  std::uint32_t id = 0;

  std::uint8_t bytes[kEnergonMaxBytesPerBlob]{};

  std::uint16_t remaining = 0;

  std::uint8_t initialBytes = 0;

  EnergonOrigin origin = EnergonOrigin::Sunfall;

  float x = 0.0f;

  float y = 0.0f;

  float z = 0.0f;

  float headX = 0.0f;

  float headZ = 0.0f;

  float tailX = 0.0f;

  float tailZ = 0.0f;

  float vy = 0.0f;

  bool grounded = false;

  bool onWet = false;

  // Benchmark / oracle food: infinite bytes, does not rot (see test_cornucopia_chemotaxis).
  bool cornucopia = false;

};



struct EnergonConfig {

  float skyY = 58.0f;

  float fallSpeed = 42.0f;

  // The world's supply (D141): mean energon value delivered by sunfall per tick at full sun
  // (field value units/tick; EnergonRain.hpp). The sun is indifferent (D8): a tick at sun s
  // delivers supply x s in expectation, whatever lives in the world or lies in the field.
  // 0: no sunfall (the clean room, D19).
  float supply = kSunfallSupplySeed;

  // An engineering ceiling on the number of strings, not physics: at the cap the field evicts
  // (see EnergonField::trimToCap), booked as decay.
  int maxBlobs = 4000;

  float worldHalfExtent = 0.0f;

};



struct EnergonBiteResult {

  bool tookByte = false;

  bool snipped = false;

  std::uint8_t byteCount = 0;

  std::uint8_t bytes[kEnergonMaxBytesPerBlob]{};

  // First field byte of the chomp (legacy single-byte callers).
  std::uint8_t byte = 0;

};



struct EnergonMouthAnchor {

  std::uint32_t blobId = 0;

  std::uint32_t organismId = 0;

  std::uint32_t mouthNodeId = 0;

  // Parametric position tail→head where the string is pinned to the mouth.

  float anchorT = 0.0f;

};



class EnergonField {

public:

  explicit EnergonField(std::uint64_t seed, EnergonConfig config = {});

  ~EnergonField();



  EnergonField(const EnergonField&) = delete;

  EnergonField& operator=(const EnergonField&) = delete;



  void setSeed(std::uint64_t seed);

  void clear();

  // One tick of the field. The sun is indifferent (D8): sunfall depends on the supply and the
  // sun only, not on what lives in the world.
  void tick(const BarrenWorld& world, float sunIntensity, float cellSize, float heightScale);



  const std::vector<EnergonBlob>& blobs() const { return blobs_; }

  const EnergonConfig& config() const { return config_; }

  int activeCount() const { return static_cast<int>(blobs_.size()); }



  void injectBlob(EnergonBlob blob);

  std::uint32_t injectBlobReturnId(EnergonBlob blob);



  // Bite up to maxBytes (a mouth passes its bite gene, capacity::biteBytes; the default is the old
  // fixed kChompFieldBytes) at the mouth projection along the string (may snip into two blobs).

  EnergonBiteResult biteAt(std::uint32_t blobId, float mouthX, float mouthZ,
                           int maxBytes = kChompFieldBytes);
  // The bytes biteAt(blobId, mouthX, mouthZ, maxBytes) would take, without taking them (copied
  // to out, which holds kEnergonMaxBytesPerBlob). Returns the count (0 if it cannot be bitten).
  int peekBite(std::uint32_t blobId, float mouthX, float mouthZ, int maxBytes,
               std::uint8_t* out) const;



  // Pin a grounded string to a mouth at the nearest point (consumption/contact).

  void setMouthAnchor(std::uint32_t blobId, std::uint32_t organismId, std::uint32_t mouthNodeId,

                      float mouthX, float mouthZ);



  // Move mouth-anchored strings after organism advection; skips tide drift while anchored.

  void syncMouthAttachments(const std::vector<Organism>& organisms, const BarrenWorld& world,

                            float cellSize, float heightScale);



  // Anchor grounded wet food strings; reach scales with M taste homing (cellSize).

  void applyMouthStickiness(std::span<const Organism> organisms, float cellSize);



  void pruneMouthAnchors(const std::vector<Organism>& organisms, float cellSize);



  bool blobHasMouthAnchor(std::uint32_t blobId) const;



  const std::vector<EnergonMouthAnchor>& mouthAnchors() const { return mouthAnchors_; }



  // Legacy helper: bites from the tail contact point.

  EnergonBiteResult biteOneByte(std::uint32_t blobId);



  void purgeDepletedBlobs();



  // Rebuild the spatial index before feed/perceive queries for the current tick.

  void prepareSpatialQueries(float gridCellSize, float worldHalfExtent,
                             const BarrenWorld& world);



  void forEachBlobNear(float x, float z, float radius,

                       const std::function<void(const EnergonBlob&)>& fn) const;


  // Nursery / oracle: keep the eternal cornucopia blob glued to a world anchor (e.g. mouth).
  void anchorCornucopiaBlob(float x, float z, float y);

  // Ligation (D75, 2026-11-27): free strings clump by end-to-end contact. Passive physics (D12):
  // no cost, bytes are only re-joined, so the field's byte value is unchanged. A string's head
  // (last byte) joins another's tail (byte 0) when the two ends lie within one byte pitch
  // (cellSize * kEnergonSegmentUnitFactor, the string's own geometry), giving one string of the
  // first's bytes then the second's, tail at the first's tail, head at the second's head.
  // Head to tail only: head-head and tail-tail contacts never join. Only grounded wet strings
  // take part; mouth-anchored, falling, dry and cornucopia strings do not, nor pairs whose
  // joined length would exceed kEnergonMaxBytesPerBlob. Origin does not matter (D75a, energon is
  // energon): mixed strings join, and the joined string takes the origin (so its mouth
  // stickiness; no decay rate follows origin, D108) of the part with more bytes, the lower id's
  // on a tie.
  // Strings are resolved in ascending id order, each joins at most once per call, and the
  // survivor keeps the lower id. Called once per tick() after decay; returns the number of joins.
  int ligateTouchingStrings(float cellSize);
  int lastLigationCount() const { return lastLigations_; }
  std::uint64_t cumulativeLigations() const { return cumulativeLigations_; }

  // The field's own ledger (D107, D108, 2026-11-29), in byte value (a byte's value is its
  // energy), over every string but the cornucopia: sunfall is the only input from outside, decay
  // the only sink (the rot, D139: every byte of every free string loses max(1, kEntropyRate x its
  // value) a tick; and an eviction at the blob cap); what bodies put in (injectBlob) and bite out (biteAt)
  // is the exchange with the living. So freeValue() == freeValue at the last clear() + sunfallIn +
  // injectedIn - bittenOut - decayedOut at every point. evictedOut is the part of decayedOut lost
  // to the cap.
  struct ValueLedger {
    std::uint64_t sunfallIn = 0;
    std::uint64_t injectedIn = 0;
    std::uint64_t bittenOut = 0;
    std::uint64_t decayedOut = 0;
    std::uint64_t evictedOut = 0;
  };
  const ValueLedger& valueLedger() const { return valueLedger_; }
  // The summed byte value of every string but the cornucopia (free energon in the tank).
  std::uint64_t freeValue() const;
  // The most strings the field has held at the end of a tick since the last clear().
  int peakBlobCount() const { return peakBlobs_; }
  // Strings evicted at the blob cap since the last clear().
  std::uint64_t cumulativeEvictions() const { return cumulativeEvictions_; }

  // The wake parcel (D103): every free string (grounded, not mouth-anchored, not the cornucopia)
  // whose centre lies within `radius` of (x, z) and behind it, along the unit direction
  // (dirX, dirZ) (a non-negative component), moves `distance` along that direction. Returns the
  // number of strings moved. Bytes are unchanged.
  int carryFreeEnergonBehind(float x, float z, float dirX, float dirZ, float radius,
                             float distance);

  const EnergonSunfallTickStats& lastSunfallTickStats() const { return lastSunfallStats_; }
  std::uint64_t cumulativeSunfallSpawns() const { return cumulativeSunfallSpawns_; }
  void resetSunfallTelemetry();



private:

  void spawnSunfall(const BarrenWorld& world, float sunIntensity, float cellSize);

  void updateBlob(EnergonBlob& blob, const BarrenWorld& world, float cellSize, float heightScale);

  // The blob cap (an engineering ceiling, not physics): when the field holds more than
  // config_.maxBlobs strings, the excess leaves the world, as decay. Called once, at the end of
  // tick() (after the rot's splits, ligation and sunfall): within a tick, and between ticks (a
  // body's emission, a bite's snip), the field may hold more.
  void trimToCap();



  EnergonConfig config_;

  std::uint64_t seed_ = 0;

  std::uint32_t nextId_ = 1;

  std::vector<EnergonBlob> blobs_;

  std::vector<EnergonMouthAnchor> mouthAnchors_;

  std::unique_ptr<EnergonSpatialIndex> spatialIndex_;

  EnergonSunfallTickStats lastSunfallStats_{};
  std::uint64_t cumulativeSunfallSpawns_ = 0;
  int lastLigations_ = 0;
  std::uint64_t cumulativeLigations_ = 0;
  ValueLedger valueLedger_{};
  int peakBlobs_ = 0;
  std::uint64_t cumulativeEvictions_ = 0;
  // A string's place in the field without booking it in the ledger (a snipped head: its bytes
  // were already in the field). Returns its id. (The cap is applied by trimToCap.)
  std::uint32_t insertBlob(EnergonBlob blob);
  // D108: a byte that has rotted to 0 no longer exists; every string holding one is split there
  // (no compaction): the bytes on either side become strings of their own, in place (dead bytes
  // at an end only shorten the string). Ligation may rejoin pieces whose ends touch.
  void splitAtDeadBytes();
  // REVIEW PROTOTYPE (rot3): the string rule (EnergonRotRule::StringBreak), called from tick()
  // where the rot acts: each string today's rule rots has a `rate` chance of losing one byte at
  // a uniform index (energonStringBreakDraw), its value booked as decay; an interior loss splits
  // it, the pieces' facing ends at least two byte pitches apart.
  void breakStrings(const BarrenWorld& world, float cellSize);



  void releaseAnchorsForBlob(std::uint32_t blobId);

  void releaseMouthAnchorsExcept(std::uint32_t organismId, std::uint32_t mouthNodeId,
                                 std::uint32_t blobId);

  void remapAnchorsOnSnip(std::uint32_t tailBlobId, std::uint32_t headBlobId, float splitT);

  void splitSegmentAt(EnergonBlob& blob, int index, std::uint8_t eatenByte, float splitT);
  // Returns the head part's id (0: none).
  std::uint32_t splitChompRange(EnergonBlob& blob, int startIndex, int chompCount,
                                float splitTailT, float splitHeadT);

  EnergonBlob* findBlob(std::uint32_t blobId);

  const EnergonBlob* findBlob(std::uint32_t blobId) const;

};



}  // namespace evolab


