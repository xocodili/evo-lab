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
// Every socket index and cone direction is in its cell's local frame (D98), exactly as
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
//                  "assembly":  { srcSocket, dstSocket, boneRestLength, boneMuscle },
//                  (D185, 2026-12-04: no "boneAngle"; a file that carries one, of any format, is
//                  read with it checked as a number and ignored: a bone runs along its socket)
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
#include "sim/LocalFrames.hpp"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace evolab {

inline constexpr const char* kGenomeFormat = "evolab.genome/4";
// The format before the program (D173): read and converted (see below), never written.
inline constexpr const char* kGenomeFormat3 = "evolab.genome/3";
// The format before the bit fields (D165): read and converted (see above), never written.
inline constexpr const char* kGenomeFormatLegacy = "evolab.genome/2";

// --- The build program (D173, D177; format evolab.genome/4, 2026-12-04, agent "geno") ---------
// A /4 file holds the plan as a parts library and a program (Genome.hpp, "The build program"):
//   {
//     "format": "evolab.genome/4",
//     "note": "...",
//     "recipes": {
//       "cells": [ { "name", "id", "type", "assembly", "component" } ],   one per locus, in
//                 order (the /3 locus, with its recipe name first; the placenta's cell recipe is
//                 fruiting.placenta.cell, its name "placenta")
//       "axons": [ { "name", "src", "dst", "assembly", "component" } ]    one per axon gene, in
//                 order (the /3 axon, its recipe name first; the feed recipe is
//                 fruiting.placenta.feedAxon, its name "feed")
//     },
//     "program": [ "PTR 4 ; 1", "GROW mouth feed ; 2", ... ],   one instruction per string
//     "organism", "fruiting", "assemblyRecords", "lineage"       as in /3
//   }
// Recipe names are derived from the records (cellRecipeName, axonRecipeName); the reader refuses a
// name that is not the derived one. A planned length is not written: it is the recipe's first
// outbound axon gene's rest length on that socket (recipePlannedLengths).
//
// An instruction is written as words: the operation, then its arguments, then " ; <line>" when
// its report line is not 0. Operations: PTR k | TO | BACK | GROW <cell> <axon> | WIRE <axon> |
// LOOP n | } | LABEL tttt | JMP tttt | JMP? tttt | DO | BIRTH | SET <gene> <real> |
// ADD <gene> <real>; a test is <IF|AND|OR> [NOT] then BIT <sense> | RX <sense> | IS <socket> |
// HAS <axon> | KIND <kind> | GE <gene> <real>. <cell> and <axon> are recipe names; a sense is fill,
// taste, touch, acting, solid or light; a socket junction, vent, budsite or flagellum; a kind none,
// mouth, perceptor, computer or actuator; any of these out of range is written #n (n an integer).
// tttt is a 4-bit label template in binary. A gene is type[@+k], length[@+k], drive[t,@+k] or
// threshold[<sense>] (@ alone for k = 0, @-k for a negative offset). Reals have exactly 6 decimals
// (D121), integers are plain. The text is a function of the instruction's bits, so a written
// program reads back bit for bit.
//
// A file of /3 (or /2, converted first as D165 says) is converted on load (convertToProgramGenome):
// recipes from its loci and axons, and a program written by ONE general rule that knows no body
// (D183, Paul 2026-12-04: "Please remove the hard coding." "The founder's program becomes data,
// not code."; the kite programs that were written in C++ are deleted). The conversion is a
// migration for legacy files only: a /4 file is run exactly as it is. The rule
// (generalBuildProgram):
//   0. the tree (growthTree): each locus, in build order, grew from the first cell built before it
//      that has an axon gene to it (the first that can grow it). A /3 file wrote no tree: its
//      frames follow the old builder's guess (the shortest planned edge, chooseBuildAttach), which
//      a jittered side flips (D177: P or C off A on a kite that grew them off M; a GROW off the
//      guessed parent then lays the cell along that parent's socket lattice, off by up to 0.04
//      on the gen-0 spawn of seed 42). The cells are re-expressed in the growth tree's frames
//      (reanchorGenome: every socket and bone kept where it physically is);
//   1. on the placenta: PTR to its feed socket, GROW the first cell with the feed recipe, TO;
//   2. each other locus in build order grown off the locus it grew from (BACK up and PTR/TO down
//      the tree to it, PTR to its socket of its first axon gene to the locus, GROW the locus with
//      that gene's own recipe);
//   3. every other axon gene, in genome order, one WIRE from its source cell and socket naming its
//      own recipe (unrolled, D179: every axon gene expressed);
//   4. the launch loop (Paul: the birth trigger was too hard to leave to evolution), generated
//      from the body: back on the first cell (the one the placenta's feed axon enters), its
//      pointer on the first of its sockets that hold an inbound axon (the plan's axon genes from
//      the body's other cells into it, by their destination socket; the placenta's feed is not the
//      body's), then
//        LABEL wait / IF BIT fill / for each such socket: [PTR] AND RX fill / [PTR back to the
//        first] / JMP? born / JMP wait / LABEL born / [the setters, step 5] / BIRTH
//      (with no such socket: LABEL wait / IF BIT fill / JMP? born / JMP wait / LABEL born /
//      BIRTH). The launch is a SEED (a made-up starting value, D68-style; launchSeedNote): its
//      templates (wait 0001, born 0010) and its tests are the converter's, evolution changes them;
//   5. the adult values laid in (D181, Paul 2026-12-04; also a SEED): after LABEL born and before
//      BIRTH, each cell in build order (the head walked there with BACK, PTR and TO as for wiring),
//      one SET drive[t, @+k] per valve whose adult level (the file's value) differs from its
//      gestation level (k the shortest offset from where the pointer arrived). The recipes are then
//      given the gestation values (gestationValues: D155's seed, every junction driven at full in
//      every template, every other value the adult's), so a child is built on them and the SETs
//      switch it to the adult values, each paying the per-bit price (D69/D116). Nothing else
//      switches (emission and thresholds stay the adult's).
// PTR k is emitted only where the pointer moves (the shortest turn). Lines are numbered 1, 2, ...
// in program order; the first three are the placenta's (gen-0, as if born, runs from the fourth).
// A genome the rule cannot express keeps no program (the old builder alone builds it).

// What a conversion did.
struct ProgramConversion {
  bool converted = false;   // a program was written (or the genome already had one)
  bool reanchored = false;  // some cell was re-expressed in the growth tree's frames
  std::string why;          // why not (converted false)
};
// Give a genome with no program its program (rule above). A genome with a program is left as it
// is (converted true). No draws.
ProgramConversion convertToProgramGenome(Genome& genome);
// A genome whose program is the general rule's and whose cells hold the values a body lives on
// (its adult values; gen-0's plan read off its seeded body, finalizeSpawn, D181): its program
// written again by the rule on its own build tree (the program's, genomeBuildTree; its frames are
// that tree's), so its setters lay in those adult values, and its recipes given the gestation
// values. A genome with no program is converted (convertToProgramGenome). No draws.
ProgramConversion rewriteGeneralProgram(Genome& genome);
// D155's seed for a cell's gestation values (D181): the cell with every template's drive on each of
// its junction sockets at full (kSignalLevelMax); every other value as given (the adult's).
LocusGenes gestationValues(const LocusGenes& adult);
// The general rule's program for a genome (above). Empty (and `why`) when the tree cannot be grown
// so: a locus with no plan bone to a cell built before it, no axon gene from its parent to it, a
// parent socket that plans another bone, or an axon gene with no source socket.
build::Program generalBuildProgram(const Genome& genome, std::string* why = nullptr);
// Step 0's tree (the build order of genomeBuildTree, each locus's parent the first cell before it
// with an axon gene to it; a locus with none keeps the guess's parent). No draws.
BuildTree growthTree(const Genome& genome);
// The sentence a converted genome's file note carries (D183): the program is the general rule's;
// its launch loop and its adult-value setters are seeds (D181).
const char* launchSeedNote();

// The JSON text of a genome. Throws std::invalid_argument on a genome that cannot be written (a
// non-finite value; loci and morphology loci that disagree).
std::string genomeToJson(const Genome& genome, std::string_view note = {});

// Parse a genome. False (and `error`, if given, names the path and the problem) on any deviation
// from the format; `out` is then unchanged.
// A file of a format before the program (/3, /2) is converted to a program genome
// (convertToProgramGenome) unless `convertToProgram` is false (tests and tools: the genome as the
// file wrote it, for today's builder).
bool genomeFromJson(std::string_view text, Genome& out, std::string* error = nullptr,
                    bool convertToProgram = true);

// File helpers: write / read the whole file. D173: saveGenomeFile writes a genome with no program
// converted to its program form (convertToProgramGenome), so every file is a program genome.
bool saveGenomeFile(const std::string& path, const Genome& genome, std::string_view note = {},
                    std::string* error = nullptr);
bool loadGenomeFile(const std::string& path, Genome& out, std::string* error = nullptr,
                    bool convertToProgram = true);
// The migration tool for a legacy (/2 or /3) file (D183; `evo-lab --convert-genome IN OUT`): reads
// IN as it was written (no program), gives it the general rule's program (convertToProgramGenome)
// and writes OUT as /4, its note the old note plus where it came from and launchSeedNote. Refuses
// a /4 file (it runs as it is) and a genome the rule cannot convert. No draws.
bool convertGenomeFile(const std::string& inPath, const std::string& outPath,
                       std::string* error = nullptr);

// The shortest decimal that reads back to the same float (exposed for tests).
std::string geneFloatText(float value);

}  // namespace evolab
