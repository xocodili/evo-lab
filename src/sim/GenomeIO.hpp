#pragma once

// Genome save and load (D59, 2026-11-28): "plans can be saved at the end of a run and reloaded to
// start the next."
//
// Format "evolab.genome/2": human-readable JSON, written by a small hand-written writer and read
// by a strict reader (no third-party library). Every value of a Genome is written, and a load
// gives back the same Genome bit for bit:
//   - real genes are held to 6 decimals (D121, holdGeneDecimals) and written with exactly 6
//     decimals (geneDecimalText, e.g. 0.330000), which read back to the same float; -0 stays -0;
//     a non-finite value, or one not held to 6 decimals, is refused; the reader holds what it
//     reads to 6 decimals (a file the writer wrote is unchanged by it);
//   - valves (a template's "drive", D116) are levels, integers 0..63 (format 2; format 1 wrote
//     them as drives in [0, 1] and is refused, as any other format is);
//   - ids and sockets are integers; id 0 ("no cell": an unended axon's target, D102) and an
//     unseated socket (kNoSocket) are written as null;
//   - enums are words (cell types, the hand) or letters (socket types: J junction, V vent,
//     B bud site, F flagellum; one letter per socket, so the string's length is the cell's socket
//     count, D92).
// Every socket index, bone angle and cone direction is in its cell's local frame (D98), exactly as
// the Genome holds it: there is nothing to convert.
//
// Layout (sections loci / axons / organism / fruiting; each locus and axon split into its
// assembly, how the part is put together, and its component, what the part is):
//   {
//     "format": "evolab.genome/3",
//     "note": "...",                          optional free text, ignored by the reader
//     "loci": [ { "id", "type",
//                 "assembly":  { "sockets" },
//                 "component": { activationBias .. selfWeight, "senseThresholds": [6 levels],
//                                "energyRegister": [ { "pattern": [own, s0..], "care": [own, s0..],
//                                "drive": [s0..], "emission": [3] } ] } } ],
//     "axons": [ { "src", "dst",
//                  "assembly":  { srcSocket, dstSocket, boneRestLength, boneAngle, boneMuscle },
//                  "component": { believeWeightGene .. upkeepGraceGene } } ],
//     "organism": { peripheralStoreCapFactor .. forgetTicks, "handedness" },
//     "fruiting": { "buildOrder": [..], "cord": { restLength, exitSocket, "axon" },
//                   "placenta": { storeCapacity, "cell", "feedAxon" } },
//     "assemblyRecords": { "binds": [..], "chains": [..] }   (the legacy plan records; a Genome
//                                                              from a body holds none)
//   }
// Field names are the C++ field names. The loci array is morphology.loci and loci together
// (same order, same ids); a Genome where they disagree is refused by the writer.
//
// The reader is strict: every key must be present, no unknown key, no duplicate key, every value
// of its type and range; anything else is an error naming the path. One exception (D148,
// 2026-11-30): a locus component (or the placenta's cell) may leave out "selfWeight", which then
// loads as its seed 0, so files written before the gene existed load and behave as before (no
// format bump: the writer always writes it, and a written file round-trips bit for bit). The same
// for the four attention weights (D162), and see D165 below.
//
// D165 (2026-12-02, format bump to evolab.genome/3): templates hold "pattern" and "care" (6-bit
// levels per input slot; "width" and "expected" are retired) and every cell "senseThresholds"
// (six levels; "stemStateFuelWeight" and the attention weights are retired). A file of
// evolab.genome/2 still loads: its retired keys are read and dropped, every cell takes the seed
// thresholds, and each template's pattern is derived from its old expected levels at those
// thresholds with care 0x3F on every wired slot (setTemplateFromLevels, genomeWiredSlots in
// Genome.hpp). Such a genome is written back as evolab.genome/3.
//
// Law 3 (the genome census) covers this file: the writer and the reader unpack every Genome struct
// with a structured binding of its exact field count, so a field added to the Genome does not
// compile here until it is written and read; `law 3d` (tests/unit/test_laws.cpp) round-trips
// genomes with every field scrambled.

#include "sim/Genome.hpp"

#include <string>
#include <string_view>

namespace evolab {

inline constexpr const char* kGenomeFormat = "evolab.genome/3";
// The format before the bit fields (D165): read and converted (see above), never written.
inline constexpr const char* kGenomeFormatLegacy = "evolab.genome/2";

// The JSON text of a genome. Throws std::invalid_argument on a genome that cannot be written (a
// non-finite value; loci and morphology loci that disagree).
std::string genomeToJson(const Genome& genome, std::string_view note = {});

// Parse a genome. False (and `error`, if given, names the path and the problem) on any deviation
// from the format; `out` is then unchanged.
bool genomeFromJson(std::string_view text, Genome& out, std::string* error = nullptr);

// File helpers: write / read the whole file.
bool saveGenomeFile(const std::string& path, const Genome& genome, std::string_view note = {},
                    std::string* error = nullptr);
bool loadGenomeFile(const std::string& path, Genome& out, std::string* error = nullptr);

// The shortest decimal that reads back to the same float (exposed for tests).
std::string geneFloatText(float value);

}  // namespace evolab
