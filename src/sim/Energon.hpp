#pragma once



#include "sim/CellConstants.hpp"
#include "sim/WorldConstants.hpp"

#include "engine/core/random/Random.hpp"

#include <cstdint>

#include <functional>

#include <memory>

#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>



namespace evolab {



class BarrenWorld;
class EnergonSpatialIndex;
class Organism;




// Where a string came from. Vent: extruded by a sea vent (EnergonField's vents, the world's only
// food source; not a cell's emission socket, whose pellets are Fragment). Feed: laid by a harness
// (the feed bag, a food patch, the cornucopia), food placed from outside the world's physics.
enum class EnergonOrigin : std::uint8_t {
  Vent = 0,
  Signal = 1,
  Fragment = 2,
  Waste = 3,
  Cloaca = 4,
  Feed = 5
};



struct EnergonBlob {

  std::uint32_t id = 0;

  std::uint8_t bytes[kEnergonMaxBytesPerBlob]{};

  std::uint16_t remaining = 0;

  std::uint8_t initialBytes = 0;

  EnergonOrigin origin = EnergonOrigin::Vent;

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

  // Sea vents (food-economy-v2 stage 2a): 0 = a free string;
  // k > 0 = the string still growing at vent k - 1 (it stays at the vent: no drift, wake, mouth
  // drag or ligation, and the byte cap does not evict it; it rots and can be bitten like any
  // other).
  std::uint16_t ventSite = 0;

  // Poem objects (Paul 2026-12-14, "vents plume poetry"; the default payload). longBytes: the
  // object's bytes live in the field's long store (EnergonField::bytesOf), sized to the bytes
  // held, not in `bytes` (which stays zero); `remaining` is their count and may exceed
  // kEnergonMaxBytesPerBlob. diskRadius > 0: the object lies coiled in a disk about (x, z)
  // (head = tail = centre) of area remaining x pitch^2 (pitch = cellSize x
  // kEnergonSegmentUnitFactor); distances to it are to its rim. Both false / 0 for every string
  // of 64 bytes or fewer.
  bool longBytes = false;
  float diskRadius = 0.0f;

};

// The vents' payload (Paul 2026-12-14): Poems (the default: each open vent ejects one whole
// public-domain poem as one object) or Extrusion (EVOLAB_VENT_PAYLOAD=strings, kept selectable for
// now: each open vent grows a string to kEnergonMaxBytesPerBlob, then releases it). Poems turn on
// the free-energon rules below (no splits, bites from the head) for every string.
enum class EnergonVentPayload : std::uint8_t { Extrusion = 0, Poems = 1 };
EnergonVentPayload energonVentPayload();
void setEnergonVentPayload(EnergonVentPayload payload);
// Paul's free-energon rules of 2026-12-14 for every free string, whatever made
// it. (1) No splits: a deletion (rot) leaves a hole, the object one byte shorter; a bite never
// snips; a dead-byte or a string-rule break is a hole too. (2) Bites from the head: a bite takes up
// to its size from byte 0 (the reading start: the first byte in; the code calls byte 0 the "tail"
// end). On with poems (the default); with EVOLAB_VENT_PAYLOAD=strings, on only with
// EVOLAB_ENERGON_NOSPLIT=1 (the old extrusion with the new rules).
bool energonNoSplit();
void setEnergonNoSplit(bool on);
// The poem corpus: every *.txt of EVOLAB_POEM_DIR if set, else of the first data/corpus/poems found
// in the working directory or its parents, then beside the executable or its parents; sorted by
// file name, loaded once (the first time a world's vents have flux). None found: a runtime_error
// naming the paths tried.
struct EnergonPoemCorpus {
  std::vector<std::string> names;
  std::vector<std::vector<std::uint8_t>> bytes;
  std::vector<std::uint64_t> value;
};
const EnergonPoemCorpus& energonPoemCorpus();

// PROBE (agent poem): one poem object's life, for the probes only (no sim code reads it).
struct EnergonPoemRecord {
  std::uint32_t id = 0;
  std::uint16_t poem = 0;      // index in the corpus
  std::uint16_t vent = 0;      // index in vents()
  std::uint32_t ejectTick = 0;
  std::uint32_t length = 0;    // bytes at ejection
  std::uint64_t value = 0;     // value at ejection
  std::uint32_t eaten = 0;     // bytes bitten from it
  std::uint32_t rottedWet = 0; // bytes deleted by the rot while wet
  std::uint32_t rottedDry = 0;
  std::uint32_t evicted = 0;   // bytes it held when the cap evicted it
  std::uint32_t ligated = 0;   // bytes it held when it ligated (a <= 64 byte remnant; record ends)
  std::uint32_t bites = 0;
  std::uint32_t endTick = 0;
  char end = 'a';              // a alive, e eaten (last byte bitten), r rotted away, x evicted, l ligated
};
struct EnergonPoemBite {
  std::uint32_t blobId = 0;
  std::uint32_t record = 0;  // index in poemRecords()
  float mouthX = 0.0f;
  float mouthZ = 0.0f;
  std::uint8_t count = 0;
  std::uint8_t bytes[kEnergonMaxBytesPerBlob]{};
};

// Vent plumes (food-economy-v2, Paul 2026-12-12, option A): each open vent pushes water outward as
// a 2D point source in potential flow, v(r) = Q / (2 pi r), Q its own share of the flux (see
// EnergonField::preparePlume). On by default; EVOLAB_VENT_PLUME=0 turns it off (for comparison).
bool energonVentPlume();
void setEnergonVentPlume(bool on);
// PROBE ONLY (a labelled sensitivity sweep, not physics): multiplies every vent's Q. 1 = the
// derived value. Never set by the sim; only probes call it.
float energonVentPlumeProbeScale();
void setEnergonVentPlumeProbeScale(float scale);

// PROBE (agent dryrot, 2026-12-13; Paul's ruling of 2026-12-13, the half-life a probe sweep): dry
// rot. Energon rots at one rate when wet (the D241 food rot, unchanged) and a faster rate when
// dry, constant day and night (no sun term). "Dry" = a grounded string whose onWet is false (the
// field's own wet test, sampled at the string's centre at the top of updateBlob); falling strings
// and the cornucopia do not rot, as now; growing vent strings follow their own wet test. On the
// entropy dial like D241: the dry per-unit rate a tick = world.entropyRate() x dryRotShare,
// dryRotShare = ln 2 / (EVOLAB_DRY_HALFLIFE_TICKS x kEntropyRate), so at the default dial the
// dry half-life is the swept ticks (the D241 convention: the rate is the per-unit chance). This
// is the TOTAL dry rate (the D241 rot included). Unset, 0 or not a positive number: off (no
// draws; the run is today's). Only under the default rot rule (FoodFirstOrder).
float energonDryHalfLifeTicks();  // 0 = off
void setEnergonDryHalfLifeTicks(float ticks);
// The dry rot's share of the entropy dial for the switch (0 when off).
double energonDryRotShare();

// A vent: a strict local minimum of the heightmap (lower than every neighbour it has, 8 inside the
// grid), at the centre of its heightmap cell (the world's worldToCell region of that sample).
struct EnergonVent {
  int cellX = 0;
  int cellZ = 0;
  float x = 0.0f;
  float z = 0.0f;
  bool onEdge = false;
  bool open = false;      // this tick: water covers it (BarrenWorld::depthAt > 0)
  float heading = 0.0f;   // the layout heading of the string growing there now
};

struct EnergonVentTelemetry {
  int vents = 0;
  int edgeVents = 0;
  int openLast = 0;               // open vents this tick
  int bytesLast = 0;              // bytes extruded this tick (all vents)
  std::uint64_t valueLast = 0;    // their value
  std::uint64_t bytesOut = 0;     // cumulative
  std::uint64_t valueOut = 0;
  std::uint64_t stringsStarted = 0;
  std::uint64_t stringsReleased = 0;  // broke off at kEnergonMaxBytesPerBlob
  std::uint64_t ticks = 0;
  std::uint64_t openSum = 0;          // sum of open vents over ticks (mean = openSum / ticks)
  std::uint64_t ticksNoneOpen = 0;
  double fluxLost = 0.0;              // value units of flux with no open vent (lost)
  // Vent plumes (EVOLAB_VENT_PLUME): this tick's Q per open vent (world units^2 a tick), the
  // core radius, and the wet free strings the plume moved this tick and their summed step.
  float plumeQ = 0.0f;
  float plumeCore = 0.0f;
  int plumeMovedLast = 0;
  double plumeStepLast = 0.0;
};

// PROBE (dry rot, agent dryrot 2026-12-13): what left the field this tick, for the probes only
// (no sim code reads it; not in the world-state hash). Reset at the start of every tick().
// "Dry" = grounded and onWet false at the time of the event.
struct EnergonRotTelemetry {
  int emptiedDry = 0;    // strings whose every byte was dead (splitAtDeadBytes), dry
  int emptiedWet = 0;    // the same, wet (or falling)
  int splitsDry = 0;     // dead-byte splits (a new head piece) of a dry string
  int splitsWet = 0;
  int evictedDry = 0;    // strings evicted at the cap, dry
  int evictedWet = 0;
  int bytesDeletedDry = 0;  // delete rule: bytes deleted this tick, dry / wet strings
  int bytesDeletedWet = 0;
  std::vector<std::uint32_t> emptiedIds;                            // this tick
  std::vector<std::pair<std::uint32_t, std::uint32_t>> splitIds;    // (string, its new head piece)
  std::vector<std::uint32_t> evictedIds;
};



// The byte cap of a field of `strings` full strings (D245): strings x kEnergonMaxBytesPerBlob.
inline constexpr int energonByteCap(int strings) { return strings * kEnergonMaxBytesPerBlob; }

struct EnergonConfig {

  // The world's supply (D141): the sea vents' total flux, field value units a tick
  // (kSupplySeed, WorldConstants.hpp), constant day and night, shared equally among the open
  // vents, whatever lives in the world or lies in the field. 0: no food (the clean room, D19).
  float supply = kSupplySeed;

  // The field's byte cap (D245, Paul 2026-12-13): an engineering ceiling on the bytes the field
  // holds, not physics. Over it, the field evicts whole strings, least value first, until it is
  // back under (EnergonField::trimToCap), booked as decay. Derived, not tuned: the bytes of a
  // field of full strings (energonByteCap), so the same memory ceiling as the old count of
  // strings. The default: 4,000 full strings.
  int maxBytes = 4000 * kEnergonMaxBytesPerBlob;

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

  // PROBE poem objects: for a disk, the centre's offset from the mouth when pinned, at most the
  // disk's radius (the disk's nearest point to the mouth stays at the mouth, as a string's does).
  float offsetX = 0.0f;
  float offsetZ = 0.0f;

};



class EnergonField {

public:

  explicit EnergonField(std::uint64_t seed, EnergonConfig config = {});

  ~EnergonField();



  EnergonField(const EnergonField&) = delete;

  EnergonField& operator=(const EnergonField&) = delete;



  void setSeed(std::uint64_t seed);

  void clear();

  // One tick of the field: strings move and rot, ligate, and the open vents extrude the supply.
  // What lives in the world does not enter (the vents are indifferent to it).
  void tick(const BarrenWorld& world, float cellSize, float heightScale);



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
  // energy), over every string but the cornucopia: the vents are the only input from outside, decay
  // the only sink (the rot: every byte of every free string decays first-order at the food rate,
  // food-economy-v1 step 1; and an eviction at the byte cap); what bodies put in (injectBlob) and bite out (biteAt)
  // is the exchange with the living. So freeValue() == freeValue at the last clear() + ventIn +
  // injectedIn - bittenOut - decayedOut at every point. evictedOut is the part of decayedOut lost
  // to the cap.
  struct ValueLedger {
    std::uint64_t ventIn = 0;
    std::uint64_t injectedIn = 0;
    std::uint64_t bittenOut = 0;
    std::uint64_t decayedOut = 0;
    std::uint64_t evictedOut = 0;
    std::uint64_t dryRotOut = 0;  // PROBE (dry rot): the part of decayedOut beyond D241 on dry strings
    std::uint64_t deletedDryOut = 0;  // PROBE (delete rule): the value of bytes deleted from dry strings
  };
  const ValueLedger& valueLedger() const { return valueLedger_; }
  // The summed byte value of every string but the cornucopia (free energon in the tank).
  std::uint64_t freeValue() const;
  // The most strings the field has held at the end of a tick since the last clear().
  int peakBlobCount() const { return peakBlobs_; }
  // Strings evicted at the byte cap since the last clear().
  std::uint64_t cumulativeEvictions() const { return cumulativeEvictions_; }

  // The wake parcel (D103): every free string (grounded, not mouth-anchored, not the cornucopia)
  // whose centre lies within `radius` of (x, z) and behind it, along the unit direction
  // (dirX, dirZ) (a non-negative component), moves `distance` along that direction. Returns the
  // number of strings moved. Bytes are unchanged.
  int carryFreeEnergonBehind(float x, float z, float dirX, float dirZ, float radius,
                             float distance);

  // Sea vents: the vents found on the first tick and their telemetry.
  const std::vector<EnergonVent>& vents() const { return vents_; }
  const EnergonVentTelemetry& ventTelemetry() const { return ventTelemetry_; }
  const EnergonRotTelemetry& rotTelemetry() const { return rotTelemetry_; }  // PROBE (dry rot)
  // Vent plumes: the summed velocity (world units a tick) of this tick's open vents' fields at
  // (x, z), as the field applies it to a wet free string. False (and zero) when no plume is set
  // this tick. For probes (maps, timing).
  bool ventPlumeVelocityAt(float x, float z, float& vx, float& vz) const;

  // PROBE poem objects (agent poem). An object's bytes, wherever they live (the long store or the
  // string's own array), and its summed byte value.
  const std::uint8_t* bytesOf(const EnergonBlob& blob) const;
  std::uint64_t objectValue(const EnergonBlob& blob) const;
  // Telemetry for the probes (no sim code reads it): every poem object's record, this tick's
  // bites on poem objects (cleared at the start of tick(); bites happen between ticks), the
  // vents' poem credit (value units not yet ejected) and the summed share credited.
  const std::vector<EnergonPoemRecord>& poemRecords() const { return poemRecords_; }
  const std::vector<EnergonPoemBite>& poemBites() const { return poemBites_; }
  double poemCreditHeld() const;
  double poemCreditIn() const { return poemCreditIn_; }
  std::uint64_t poemsEjected() const { return poemsEjected_; }



private:

  // Sea vents (food-economy-v2 stage 2a): find the vents (once per terrain), then each open vent
  // extrudes its share of the flux onto the string growing there.
  void findVents(const BarrenWorld& world, float cellSize);
  void spawnVents(const BarrenWorld& world, float cellSize, float heightScale);
  // Vent plumes: at the start of a tick, this tick's open vents (the same test spawnVents uses)
  // and each one's source strength, for updateBlob.
  void preparePlume(const BarrenWorld& world, float cellSize);

  void updateBlob(EnergonBlob& blob, const BarrenWorld& world, float cellSize, float heightScale);

  // The byte cap (D245; an engineering ceiling, not physics): when the field holds more than
  // config_.maxBytes bytes, whole strings leave the world, least value first (on equal value
  // the older), until it holds no more than the cap or only exempt strings are left (the
  // cornucopia, strings still growing at a vent); booked as decay. Called once, at the end of
  // tick() (after the rot's splits, ligation and the vents): within a tick, and between ticks (a
  // body's emission, a bite's snip), the field may hold more.
  void trimToCap();



  EnergonConfig config_;

  std::uint64_t seed_ = 0;

  std::uint32_t nextId_ = 1;

  std::vector<EnergonBlob> blobs_;

  std::vector<EnergonMouthAnchor> mouthAnchors_;

  std::unique_ptr<EnergonSpatialIndex> spatialIndex_;

  std::vector<EnergonVent> vents_;
  bool ventsFound_ = false;
  std::uint64_t ventsSeed_ = 0;
  int ventsResolution_ = 0;
  float ventsCellSize_ = 0.0f;
  EnergonVentTelemetry ventTelemetry_{};
  EnergonRotTelemetry rotTelemetry_{};  // PROBE (dry rot)
  // Vent plumes, this tick: each open vent's place and Q / (2 pi); the core radius squared.
  struct PlumeSource {
    float x = 0.0f;
    float z = 0.0f;
    float k = 0.0f;
  };
  std::vector<PlumeSource> plume_;
  float plumeCoreSq_ = 0.0f;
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
  // PROBE (dryrot): the deletion rule (EnergonRotRule::Delete), called from tick() where the rot
  // acts. See the enum.
  void deleteBytes(const BarrenWorld& world, float cellSize);



  // PROBE poem objects (agent poem).
  struct LongBytes {
    std::vector<std::uint8_t> bytes;
    std::uint64_t value = 0;
  };
  std::unordered_map<std::uint32_t, LongBytes> longStore_;
  // The vents' poem state, by vent: credit (value units), the next poem (-1: not drawn yet), and
  // each vent's own stream (keyed by its index).
  std::vector<double> ventCredit_;
  std::vector<int> ventNextPoem_;
  std::vector<engine::core::random::Rng> ventPoemRng_;
  double poemCreditIn_ = 0.0;
  std::uint64_t poemsEjected_ = 0;
  float lastCellSize_ = 0.0f;
  std::uint32_t lastTick_ = 0;
  std::vector<EnergonPoemRecord> poemRecords_;
  std::unordered_map<std::uint32_t, std::uint32_t> poemRecordOf_;  // live poem object id -> record
  std::vector<EnergonPoemBite> poemBites_;
  void ejectPoems(const BarrenWorld& world, float cellSize, float heightScale);
  float diskRadiusFor(int bytes) const;
  // A long object whose bytes changed: its value, radius (and record) follow.
  void forgetLong(const EnergonBlob& blob);
  // Long objects bitten or rotted down to kEnergonMaxBytesPerBlob or fewer become ordinary strings
  // (laid out about their centre at a heading on their own stream), so ligation sees them as now.
  void settleLongObjects(const BarrenWorld& world, float cellSize);
  // No splits: remove the bytes at the given ascending indices from an object (a hole each); the
  // object stays one object. Returns the value removed.
  std::uint64_t removeBytesNoSplit(EnergonBlob& blob, const int* indices, int count);
  void closePoemRecord(std::uint32_t blobId, char end);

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


