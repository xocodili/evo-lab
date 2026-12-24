#pragma once

// Camper checkpoint (Paul 2026-12-16, BRIEF-checkpoint): save the population and restore it
// "pretty much perfectly", so a long open-world run survives a server restart or a job cap.
//
// Format "evolab.campers/6" (2026-12-24, the placenta: SkeletonNode::readHead, BudState::headStrand,
// the genome's headStrand, the cell type Placenta = 5 and the end of the withdrawal). /5 is still
// read: the placentas it holds take their type, with no read head and no strand; a build from before
// /6 refuses a /6 file by its format. Format /5 (2026-12-21, pedigree, D263: SkeletonNode::lineageOrganismId and
// Organism::pedigreeParentOrganismId; /4 refused). Format /4 (2026-12-20: the fruiting genes' keys renamed, "cord" -> "join" and
// the placenta's "feedAxon" -> "cord"; /3 refused). Format /3 (2026-12-19, HGT is fusion, D259: Organism::fusionParentOrganismId
// and the origin Fusion; a /2 checkpoint is refused). /2 (2026-12-19, placenta on the mother:
// BudState's joinAxonId, the axon's placentaJoin flag and the join
// genes without a length). Before: "evolab.campers/1". One JSON object per file (a hand-written writer and a strict reader,
// no third-party library, as GenomeIO):
//   {
//     "format": "evolab.campers/6",
//     "tick": <the world clock>, "worldSeed", "entropyRate",
//     "population": { nextId_, identity_, rootCellOf_, retired_ },   the population's own state
//     "genomes": [ <genome objects, GenomeIO's writer, each distinct text once> ],
//     "plans":   [ <genome index per distinct shared plan pointer> ],  (cells sharing a plan share
//                                                                      it again after a load)
//     "organisms": [ { every member of Organism, by its C++ name; "nodes": [..], "neuralAxons":
//                     [..], "buds": [..] with their genome, plan, builder head and library } ],
//     "cleanup": { what the save dropped: the attached poops and the free field },
//     "extra": { the caller's own state (a tool's counters), opaque here }
//   }
// Every byte a body holds is written as bytes (base64: each cell's store, each sac's store, each
// emission parcel's tape), with tank, debt and every ledger. Floats are written as the shortest
// decimal that reads back to the same float (std::to_chars), a non-finite one as its bit pattern
// ("f32:7fc00000"); integers exactly. A load gives back every saved member bit for bit; the
// reader refuses a missing, unknown or out-of-order key (it names the path).
//
// Not saved (by Paul's scope): the free energon of the field (the poems in the water), the
// attached poops and their strands (a restore starts every socket clean), and the mouths' anchors
// on field blobs (they are field state). The save books what it drops as "cleanup" (the poops'
// count, bytes and value; the free field's value): the population ledger does not hold them (a
// poop's units were booked released-to-field when it was laid), so its drift is unchanged.
// Derived caches (the bone graph cache) are not saved and rebuild as they would; per-tick scratch
// (collision contacts, the steric and strand scratch) is not saved. docs: the field coverage
// table, notes-archive/AGENT-NOTES-checkpoint.md.

#include <cstdint>
#include <string>
#include <string_view>

namespace evolab {

class BarrenWorld;
class CellPopulation;
class EnergonField;

inline constexpr const char* kCamperCheckpointFormat = "evolab.campers/6";
inline constexpr const char* kCamperCheckpointFormat5 = "evolab.campers/5";  // read, never written

// What a save dropped (Paul: "clean the fish tank every now and again"): the attached poops
// (count, bytes, value) and the free field's value, all poops included (freeValue).
struct CheckpointCleanup {
  std::uint64_t poopsDropped = 0;
  std::uint64_t poopBytesDropped = 0;
  std::uint64_t poopValueDropped = 0;
  std::uint64_t fieldFreeValueDropped = 0;
  std::uint64_t fieldBlobsDropped = 0;
};

struct CheckpointInfo {
  std::uint64_t tick = 0;
  std::uint64_t worldSeed = 0;
  float entropyRate = 0.0f;
  CheckpointCleanup cleanup;
  std::string extraJson;  // the caller's "extra" object, as written ("{}" when none)
  std::size_t organisms = 0;
  std::size_t genomes = 0;
  std::size_t plans = 0;
};

// The checkpoint text of `population` at `world`'s tick. `field` (optional) is read for the
// cleanup line only. `extraJson`: a JSON object the caller wants back on load (empty: {}).
// Throws std::invalid_argument on a state that cannot be written (a plan GenomeIO refuses).
std::string campersToJson(const CellPopulation& population, const BarrenWorld& world,
                          const EnergonField* field, std::string_view extraJson = {},
                          CheckpointCleanup* cleanupOut = nullptr);

// Restore `population` from a checkpoint text: every organism and the population's own state
// replace what it held (its pass options are kept: they are the caller's). False (and `error`)
// on any deviation from the format; `population` is then unchanged.
bool campersFromJson(std::string_view text, CellPopulation& population, CheckpointInfo* info,
                     std::string* error = nullptr);

// File helpers. saveCampers writes PATH.tmp and renames it over PATH (a killed save leaves the
// last good file).
bool saveCampers(const std::string& path, const CellPopulation& population,
                 const BarrenWorld& world, const EnergonField* field,
                 std::string_view extraJson = {}, std::string* error = nullptr,
                 CheckpointCleanup* cleanupOut = nullptr);
bool loadCampers(const std::string& path, CellPopulation& population, CheckpointInfo* info,
                 std::string* error = nullptr);

}  // namespace evolab
