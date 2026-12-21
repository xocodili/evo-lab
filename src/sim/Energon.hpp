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
struct MemoryAuditAccess;
class Organism;




// Where a blob came from. Vent: ejected by a sea vent (EnergonField's vents, the world's only
// food source; not a cell's emission socket, whose blobs are Fragment). Feed: laid by a harness
// (the feed bag, a food patch, the cornucopia), food placed from outside the world's physics.
enum class EnergonOrigin : std::uint8_t {
  Vent = 0,
  Signal = 1,
  Fragment = 2,
  Waste = 3,
  Cloaca = 4,
  Feed = 5
};

// A blob of energon (one energon model, Paul 2026-12-14): variable-length bytes in order, byte 0
// the reading start (where bites take from). It is a ball of the bytes, one byte pitch cubed a
// byte (energonBallRadius), drawn and touched as the disk of that radius about its centre (x, z):
// distances to it are to its rim. Bites take from byte 0; rot deletes bytes and the rest close up
// (a hole); nothing ever splits a blob or joins two; a blob with no bytes is removed.
struct EnergonBlob {

  std::uint32_t id = 0;

  std::vector<std::uint8_t> bytes;

  // The bytes' summed value (a byte's value is its energy). The field keeps it with the bytes
  // (injectBlob sets it from them).
  std::uint64_t value = 0;

  EnergonOrigin origin = EnergonOrigin::Vent;

  float x = 0.0f;

  float y = 0.0f;

  float z = 0.0f;

  // The ball's radius (energonBallRadius of the bytes held), kept by the field.
  float radius = 0.0f;

  float vy = 0.0f;

  bool grounded = false;

  bool onWet = false;

  // Benchmark / oracle food: infinite bytes, does not rot (see test_cornucopia_chemotaxis).
  bool cornucopia = false;

  // The strand (poop, Paul 2026-12-14): while a socket emits, its bytes grow one blob that hangs
  // from the socket point on a flexible strand (stem::tendStrands). strandOrganism is the
  // emitting organism's id while attached, 0 when free. The socket: strandKind (EmissionKind),
  // strandNode (the cell for a vent tape or a sac leak, the axon for a bleed) and strandSocket
  // (the cell's socket; 0xFF for a bleed). strandSince: the tick it was made (telemetry).
  std::uint32_t strandOrganism = 0;
  std::uint32_t strandNode = 0;
  std::uint8_t strandSocket = 0xFFu;
  std::uint8_t strandKind = 0;
  std::uint32_t strandSince = 0;
  // The socket point at the last strand pass or emission (display only: the viewer's strand
  // line; no sim code reads it, not hashed).
  float strandX = 0.0f;
  float strandZ = 0.0f;

  bool attached() const { return strandOrganism != 0; }

  int size() const { return static_cast<int>(bytes.size()); }
  bool empty() const { return bytes.empty(); }

};

// The radius of a ball of `bytes` bytes, each one byte pitch cubed (Paul, 2026-12-14; the pitch,
// cellSize x kEnergonSegmentUnitFactor, the bytes' spacing): r = pitch x cbrt(3n / 4 pi).
float energonBallRadius(int bytes, float cellSize);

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

// PROBE (agent poem): one poem blob's life, for the probes only (no sim code reads it).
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
  std::uint32_t bites = 0;
  std::uint32_t endTick = 0;
  char end = 'a';              // a alive, e eaten (last byte bitten), r rotted away, x evicted
};
struct EnergonPoemBite {
  std::uint32_t blobId = 0;
  std::uint32_t record = 0;  // index in poemRecords()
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

// Dry rot (D242, Paul 2026-12-13): energon rots at one rate when wet (kFoodHalfLifeDays) and a
// faster rate when dry (kFoodDryHalfLifeHours), constant day and night. "Dry" = a grounded blob
// whose onWet is false (the field's own wet test at the blob's centre, at the top of updateBlob);
// falling blobs and the cornucopia do not rot. On the entropy dial like D241: the dry per-unit
// (per-byte under deletion) chance a tick = world.entropyRate() x dryRotShare, dryRotShare =
// ln 2 / (half-life ticks x kEntropyRate). EVOLAB_DRY_HALFLIFE_TICKS overrides the half-life (0 or
// not a positive number: no dry rate, the wet chance everywhere).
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
};

struct EnergonVentTelemetry {
  int vents = 0;
  int edgeVents = 0;
  int openLast = 0;               // open vents this tick
  int bytesLast = 0;              // bytes ejected this tick (all vents)
  std::uint64_t valueLast = 0;    // their value
  std::uint64_t bytesOut = 0;     // cumulative
  std::uint64_t valueOut = 0;
  std::uint64_t ejected = 0;      // blobs (poems) ejected, cumulative
  std::uint64_t ticks = 0;
  std::uint64_t openSum = 0;          // sum of open vents over ticks (mean = openSum / ticks)
  std::uint64_t ticksNoneOpen = 0;
  double fluxLost = 0.0;              // value units of flux with no open vent (lost)
  // Vent plumes (EVOLAB_VENT_PLUME): this tick's Q per open vent (world units^2 a tick), the
  // core radius, and the wet free blobs the plume moved this tick and their summed step.
  float plumeQ = 0.0f;
  float plumeCore = 0.0f;
  int plumeMovedLast = 0;
  double plumeStepLast = 0.0;
};

// PROBE (dry rot, agent dryrot 2026-12-13): what left the field this tick, for the probes only
// (no sim code reads it; not in the world-state hash). Reset at the start of every tick().
// "Dry" = grounded and onWet false at the time of the event.
struct EnergonRotTelemetry {
  int emptiedDry = 0;    // blobs whose last byte the rot took, dry
  int emptiedWet = 0;    // the same, wet (or falling)
  int evictedDry = 0;    // blobs evicted at the cap, dry
  int evictedWet = 0;
  int bytesDeletedDry = 0;  // bytes the rot removed this tick, dry / wet blobs
  int bytesDeletedWet = 0;
  std::vector<std::uint32_t> emptiedIds;                            // this tick
  std::vector<std::uint32_t> evictedIds;
};



// PROBE (poop): the strands' telemetry since the last clear(), for the probes only (no sim code
// reads it; not in the world-state hash).
struct EnergonStrandTelemetry {
  std::uint64_t made = 0;            // poops started
  std::uint64_t appends = 0;         // emissions appended to an attached poop
  std::uint64_t shearFloor = 0;      // strands broken by the floor draw (u < rate)
  std::uint64_t shearStrain = 0;     // broken by the strain share (rate <= u < rate (1 + strain))
  std::uint64_t anchorLost = 0;      // released because the socket is gone (cell, axon, organism)
  std::uint64_t goneEmptied = 0;     // eaten or rotted to nothing while attached
  std::uint64_t goneEvicted = 0;     // evicted at the cap while attached
  std::uint64_t releasedBytes = 0;   // bytes at release (shear or anchor lost)
  std::uint64_t releasedTicks = 0;   // ticks attached at release
  std::uint64_t released = 0;        // shear + anchor lost
  double strainSum = 0.0;            // summed strain over every strand draw
  std::uint64_t draws = 0;           // strand draws (attached poop-ticks with a socket)
  double tetherForceSum = 0.0;       // summed strand pull (the poop's tether move x its drag)
};

// The byte cap (D245): `n` x kEnergonMaxBytesPerBlob, its derivation (the bytes of the old field
// of n full 64-byte strings; the value is unchanged).
inline constexpr int energonByteCap(int n) { return n * kEnergonMaxBytesPerBlob; }

struct EnergonConfig {

  // The world's supply (D141): the sea vents' total flux, field value units a tick
  // (kSupplySeed, WorldConstants.hpp), constant day and night, shared equally among the open
  // vents, whatever lives in the world or lies in the field. 0: no food (the clean room, D19).
  float supply = kSupplySeed;

  // The field's byte cap (D245, Paul 2026-12-13): an engineering ceiling on the bytes the field
  // holds, not physics. Over it, the field evicts whole blobs, least value first, until it is
  // back under (EnergonField::trimToCap), booked as decay. The default: energonByteCap(4000).
  int maxBytes = energonByteCap(4000);

  float worldHalfExtent = 0.0f;

};



struct EnergonBiteResult {

  bool tookByte = false;

  std::uint8_t byteCount = 0;

  // The bytes taken, from byte 0 on (a bite is at most kEnergonMaxBytesPerBlob, the bite gene's
  // ceiling).
  std::uint8_t bytes[kEnergonMaxBytesPerBlob]{};

  // The first byte taken.
  std::uint8_t byte = 0;

};



// A blob held at a mouth: the centre keeps its offset from the mouth, at most the blob's radius
// (the blob's nearest point stays at the mouth).
struct EnergonMouthAnchor {

  std::uint32_t blobId = 0;

  std::uint32_t organismId = 0;

  std::uint32_t mouthNodeId = 0;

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

  // One tick of the field: blobs move and rot, and the open vents eject the supply. What lives in
  // the world does not enter (the vents are indifferent to it).
  void tick(const BarrenWorld& world, float cellSize, float heightScale);



  const std::vector<EnergonBlob>& blobs() const { return blobs_; }

  const EnergonConfig& config() const { return config_; }

  int activeCount() const { return static_cast<int>(blobs_.size()); }



  // A producer's blob into the field (booked as injectedIn unless it is the cornucopia): its
  // value and radius are set from its bytes here.
  void injectBlob(EnergonBlob blob);

  std::uint32_t injectBlobReturnId(EnergonBlob blob);

  // Poop growth (Paul 2026-12-14): `bytes` appended at the end of the blob with id `blobId`
  // (at `hint` in blobs() if it is there, else found), booked as injectedIn; its value and radius
  // follow. Returns the blob, or nullptr if it is gone.
  EnergonBlob* appendBytes(std::uint32_t blobId, std::size_t hint,
                           const std::vector<std::uint8_t>& bytes);
  // The blob with id `blobId` (at `hint` in blobs() if it is there, else found); nullptr if gone.
  EnergonBlob* blobById(std::uint32_t blobId, std::size_t hint);
  // Every attached blob's index in blobs(), by its organism's id, in blobs() order.
  void collectStrands(std::unordered_map<std::uint32_t, std::vector<std::size_t>>& out) const;
  // The strand of an attached blob ends (shear, or its socket gone): it is a free blob.
  enum class StrandEnd : std::uint8_t { ShearFloor, ShearStrain, AnchorLost };
  void releaseStrand(EnergonBlob& blob, StrandEnd end, std::uint64_t tick);
  // A fusion (HGT, D259): the body `fromOrganism` goes on inside `toOrganism`, its cell ids moved
  // up by `cellIdShift` and its axon ids by `axonIdShift`. Its attached poops stay on their
  // sockets (strandOrganism and strandNode follow: a bleed's strand is keyed by its axon, every
  // other by its cell; `bleedKind` is EmissionKind::Bleed's value), and its mouths keep the blobs
  // they hold. Moves nothing.
  void reassignOrganism(std::uint32_t fromOrganism, std::uint32_t toOrganism,
                        std::uint32_t cellIdShift, std::uint32_t axonIdShift,
                        std::uint8_t bleedKind);
  // PROBE (poop): the strands' telemetry. Sim code only adds to it.
  const EnergonStrandTelemetry& strandTelemetry() const { return strandTelemetry_; }
  EnergonStrandTelemetry& strandTelemetryMut() { return strandTelemetry_; }



  // Bite up to maxBytes (a mouth passes its bite gene, capacity::biteBytes; the default is the old
  // fixed kChompFieldBytes; at most kEnergonMaxBytesPerBlob) from byte 0 of a grounded wet blob.
  EnergonBiteResult biteAt(std::uint32_t blobId, int maxBytes = kChompFieldBytes);
  // The bytes biteAt(blobId, maxBytes) would take, without taking them (copied to out, which
  // holds kEnergonMaxBytesPerBlob). Returns the count (0 if it cannot be bitten).
  int peekBite(std::uint32_t blobId, int maxBytes, std::uint8_t* out) const;



  // Hold a grounded blob at a mouth (consumption/contact).

  void setMouthAnchor(std::uint32_t blobId, std::uint32_t organismId, std::uint32_t mouthNodeId,

                      float mouthX, float mouthZ);



  // Move mouth-held blobs after organism advection; skips tide drift while held.

  void syncMouthAttachments(const std::vector<Organism>& organisms, const BarrenWorld& world,

                            float cellSize, float heightScale);



  // Hold grounded wet food blobs; reach scales with M taste homing (cellSize).

  void applyMouthStickiness(std::span<const Organism> organisms, float cellSize);



  void pruneMouthAnchors(const std::vector<Organism>& organisms, float cellSize);



  bool blobHasMouthAnchor(std::uint32_t blobId) const;



  const std::vector<EnergonMouthAnchor>& mouthAnchors() const { return mouthAnchors_; }



  void purgeDepletedBlobs();



  // Rebuild the spatial index before feed/perceive queries for the current tick.

  void prepareSpatialQueries(float gridCellSize, float worldHalfExtent,
                             const BarrenWorld& world);



  void forEachBlobNear(float x, float z, float radius,

                       const std::function<void(const EnergonBlob&)>& fn) const;


  // Nursery / oracle: keep the eternal cornucopia blob glued to a world anchor (e.g. mouth).
  void anchorCornucopiaBlob(float x, float z, float y);

  // The field's own ledger (D107, D108, 2026-11-29), in byte value (a byte's value is its
  // energy), over every blob but the cornucopia: the vents are the only input from outside, decay
  // the only sink (the rot, and an eviction at the byte cap); what bodies put in (injectBlob) and
  // bite out (biteAt) is the exchange with the living. So freeValue() == freeValue at the last
  // clear() + ventIn + injectedIn - bittenOut - decayedOut at every point. evictedOut is the part
  // of decayedOut lost to the cap.
  struct ValueLedger {
    std::uint64_t ventIn = 0;
    std::uint64_t injectedIn = 0;
    std::uint64_t bittenOut = 0;
    std::uint64_t decayedOut = 0;
    std::uint64_t evictedOut = 0;
    std::uint64_t dryRotOut = 0;  // PROBE (dry rot): the part of decayedOut beyond D241 on dry blobs
    std::uint64_t deletedDryOut = 0;  // PROBE (delete rule): the value of bytes deleted from dry blobs
  };
  const ValueLedger& valueLedger() const { return valueLedger_; }
  // The summed byte value of every blob but the cornucopia (free energon in the tank).
  std::uint64_t freeValue() const;
  // The most blobs the field has held at the end of a tick since the last clear().
  int peakBlobCount() const { return peakBlobs_; }
  // Blobs evicted at the byte cap since the last clear().
  std::uint64_t cumulativeEvictions() const { return cumulativeEvictions_; }

  // The wake parcel (D103): every free blob (grounded, not mouth-held, not the cornucopia) whose
  // centre lies within `radius` of (x, z) and behind it, along the unit direction (dirX, dirZ) (a
  // non-negative component), moves `distance` along that direction. Returns the number of blobs
  // moved. Bytes are unchanged.
  int carryFreeEnergonBehind(float x, float z, float dirX, float dirZ, float radius,
                             float distance);

  // Sea vents: the vents found on the first tick and their telemetry.
  const std::vector<EnergonVent>& vents() const { return vents_; }
  const EnergonVentTelemetry& ventTelemetry() const { return ventTelemetry_; }
  const EnergonRotTelemetry& rotTelemetry() const { return rotTelemetry_; }  // PROBE (dry rot)
  // Vent plumes: the summed velocity (world units a tick) of this tick's open vents' fields at
  // (x, z), as the field applies it to a wet free blob. False (and zero) when no plume is set
  // this tick. For probes (maps, timing).
  bool ventPlumeVelocityAt(float x, float z, float& vx, float& vz) const;

  // PROBE (agent poem): telemetry for the probes (no sim code reads it): every poem blob's record,
  // this tick's bites on poem blobs (cleared at the start of tick(); bites happen between ticks),
  // the vents' credit (value units not yet ejected) and the summed share credited.
  const std::vector<EnergonPoemRecord>& poemRecords() const { return poemRecords_; }
  const std::vector<EnergonPoemBite>& poemBites() const { return poemBites_; }
  double poemCreditHeld() const;
  double poemCreditIn() const { return poemCreditIn_; }
  std::uint64_t poemsEjected() const { return ventTelemetry_.ejected; }



private:
  friend struct MemoryAuditAccess;  // MemoryAudit.cpp: measurement only

  // Sea vents (food-economy-v2 stage 2a; Paul 2026-12-14, poems): find the vents (once per
  // terrain), then each open vent accrues its share of the flux and ejects whole poems.
  void findVents(const BarrenWorld& world, float cellSize);
  void spawnVents(const BarrenWorld& world, float cellSize, float heightScale);
  // Vent plumes: at the start of a tick, this tick's open vents (the same test spawnVents uses)
  // and each one's source strength, for updateBlob.
  void preparePlume(const BarrenWorld& world, float cellSize);

  void updateBlob(EnergonBlob& blob, const BarrenWorld& world, float cellSize, float heightScale);

  // The byte cap (D245; an engineering ceiling, not physics): when the field holds more than
  // config_.maxBytes bytes, whole blobs leave the world, least value first (on equal value the
  // older), until it holds no more than the cap or only the cornucopia is left; booked as decay.
  // Called once, at the end of tick() (after the rot and the vents): within a tick, and between
  // ticks (a body's emission), the field may hold more.
  void trimToCap();



  EnergonConfig config_;

  std::uint64_t seed_ = 0;

  std::uint32_t nextId_ = 1;

  // The cell size of the last tick (blob radii; kWorldCellSize before the first).
  float cellSize_ = kWorldCellSize;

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
  EnergonStrandTelemetry strandTelemetry_{};  // PROBE (poop)
  // An attached blob leaves the field (eaten or rotted to nothing, or evicted): telemetry only.
  void noteAttachedGone(const EnergonBlob& blob, bool evicted);
  // Vent plumes, this tick: each open vent's place and Q / (2 pi); the core radius squared.
  struct PlumeSource {
    float x = 0.0f;
    float z = 0.0f;
    float k = 0.0f;
  };
  std::vector<PlumeSource> plume_;
  float plumeCoreSq_ = 0.0f;
  ValueLedger valueLedger_{};
  int peakBlobs_ = 0;
  std::uint64_t cumulativeEvictions_ = 0;
  // The value rules (EnergonRotRule FloorOfOne, PerUnitChance, FoodFirstOrder): a byte that has
  // rotted to 0 no longer exists (D108): it is removed, a hole (removeBytes).
  void removeDeadBytes();
  // The deletion rule (D242, the default): each byte of every grounded blob is deleted with the
  // wet or dry chance a tick, a hole each.
  void deleteBytes(const BarrenWorld& world);
  // Remove the bytes at the given ascending, distinct indices from a blob (a hole each; the rest
  // close up in order); its value and radius follow. Returns the value removed.
  std::uint64_t removeBytes(EnergonBlob& blob, const int* indices, int count);
  // A blob whose bytes changed: its radius follows.
  void reshape(EnergonBlob& blob) const;

  // The vents' poem state, by vent: credit (value units), the next poem (-1: not drawn yet), and
  // each vent's own stream (keyed by its index).
  std::vector<double> ventCredit_;
  std::vector<int> ventNextPoem_;
  std::vector<engine::core::random::Rng> ventPoemRng_;
  double poemCreditIn_ = 0.0;
  // PROBE (agent poem): telemetry only.
  std::uint32_t lastTick_ = 0;
  std::vector<EnergonPoemRecord> poemRecords_;
  std::unordered_map<std::uint32_t, std::uint32_t> poemRecordOf_;  // live poem blob id -> record
  std::vector<EnergonPoemBite> poemBites_;
  void closePoemRecord(std::uint32_t blobId, char end);

  void releaseAnchorsForBlob(std::uint32_t blobId);

  void releaseMouthAnchorsExcept(std::uint32_t organismId, std::uint32_t mouthNodeId,
                                 std::uint32_t blobId);

  EnergonBlob* findBlob(std::uint32_t blobId);

  const EnergonBlob* findBlob(std::uint32_t blobId) const;

};



}  // namespace evolab
