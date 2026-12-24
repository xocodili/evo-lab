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
//     "fruiting": { "buildOrder": [..], "cord": { restLength, exitSocket, "axon" },  (/9: no
//                   restLength; "cord" holds the placenta's join, "cordAxon" the cord, 2026-12-19)
//                   "placenta": { storeCapacity, "cell", "cordAxon" } },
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

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace evolab {

inline constexpr const char* kGenomeFormat = "evolab.genome/10";
// The format before the fruiting keys were renamed (2026-12-20): a /9 file is a /10 file whose
// placenta's join is under "cord" and whose cord (placenta -> the child's mouth) is the
// placenta's "feedAxon". Read with those names; never written.
inline constexpr const char* kGenomeFormat9 = "evolab.genome/9";
// The format before the placenta sat on the mother (2026-12-19): a /9 file is a /8 file whose
// fruiting "cord" (now the placenta's join to the mother, fixed at one cell width) has no
// "restLength". A /8 file (or older) is read with its cord's restLength checked as a number and
// dropped; its cord's axon genes are the join's and its placenta's "cordAxon" the cord's (the
// spec's load mapping, the same fields). Never written.
inline constexpr const char* kGenomeFormat8 = "evolab.genome/8";
// The format before SEP (D238): read as it is (the same keys as /8), never written; a SEP in it is
// refused, naming the version.
inline constexpr const char* kGenomeFormat7 = "evolab.genome/7";
// The format before the axon layouts (D202): read (every axon at the seed layout, width 1 per
// sense, and templates converted by the rule), never written.
inline constexpr const char* kGenomeFormat6 = "evolab.genome/6";
// The format before the mouth's store ceiling and the D195 valve seed: read, upgraded
// (upgradeProgramGenome), never written.
inline constexpr const char* kGenomeFormat5 = "evolab.genome/5";
// The format before the store ceilings (D194): read, upgraded (upgradeProgramGenome), never written.
inline constexpr const char* kGenomeFormat4 = "evolab.genome/4";
// The format before the program (D173): read and converted (see below), never written.
inline constexpr const char* kGenomeFormat3 = "evolab.genome/3";
// The format before the bit fields (D165): read and converted (see above), never written.
inline constexpr const char* kGenomeFormatLegacy = "evolab.genome/2";

// --- SEP, the segment delimiter (D238; format evolab.genome/8, Paul 2026-12-11) ----------------
// A /8 file is a /7 file whose program may hold the word SEP (no new key: SEP takes no argument).
// A /7 file (or older) still loads as before; one whose program holds a SEP is refused with "SEP
// needs genome format /8; this file is /7", so an older build meets a version, not an unknown
// word. Writing is /8 only.
// --- Graded signals on a 32-bit axon (D202, Paul 2026-12-06; format evolab.genome/7) -----------
// A /7 file is a /6 file whose every axon component (recipes, the cord's and the placenta's feed
// axon) also carries "layout": six widths in bits (SenseBit order: fill, taste, touch, acting,
// solid, light), each 0..32, total at most 32; and every template holds, per input slot, six
// expected levels and six care levels ("expected": [[6 levels] per slot], "care": [[6 levels] per
// slot], each 0..63; the care levels PROVISIONAL, graded) in place of the 6-bit "pattern" and
// "care" masks. A /6 file (and older) is read with every axon at the seed layout (width 1 per
// sense: D165 exactly) and every mask bit b as level 63 b (Paul's conversion rule). Writing was /7
// only (until D238's /8).
// D207 (2026-12-07, no format bump): every axon's "assembly" also carries "growthShare", a level
// 0..63 (AxonGenes::growthShare). Written always; a file without it (any format) loads with the
// seed, kGrowthShareSeed (32).
// --- The store ceilings (D194, Paul 2026-12-05; format evolab.genome/5, agent "ceil") ----------
// A /5 file is a /4 file whose every cell recipe component (the loci's and the placenta's cell)
// also carries "storeCeiling" (bytes, a whole number written with 6 decimals, 0: none): the
// GESTATION store ceiling of a computer, actuator or perceptor (LocusGenes::storeCeiling; 0 on the
// mouth and the placenta's cell). Its program's adult SETs flip it with SET ceiling <bytes>.
// --- The mouth's ceiling; only the mouth pushes (D195, Paul 2026-12-05; format /6, agent
// "mouthc") ---
// A /6 file is written as a /5 file; what changed is what it holds: the mouth recipe carries a
// gestation store ceiling too (the mouth's symmorphosis rule is gone; its adult value is laid in by
// a SET ceiling), and its recipes hold the D195 valve seed (gestationJunctionDrive: the mouth's
// junctions 63, the actuator's, perceptor's and computer's 8). A /4 or /5 file is read and
// upgraded (upgradeProgramGenome: its program and every adult value it leaves at BIRTH kept); a /3
// or /2 file gets everything from the general rule (step 5 below). Writing is /6 only.
//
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
//                 fruiting.placenta.cord, its name "feed")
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
//      gestation level (k the shortest offset from where the pointer arrived), then (D191) one
//      SET threshold[fill] when its adult fill threshold differs from its gestation one, then (D194)
//      one SET ceiling when its adult store ceiling (adultStoreCeiling: today's capacity) differs
//      from its gestation one (gestationStoreCeiling: its starting store, at least 1; the
//      mouth's at least one axon channel, D195). The recipes are then given the gestation values
//      (gestationValues: D195's valve seed, only the mouth pushes, its junctions driven at full
//      in every template, the actuator's, perceptor's and computer's at an eighth of full, 8;
//      D191's seed, the fill threshold lenient, a quarter of the
//      scale; every other value the adult's), so a child is built on them, its launch loop reads
//      full on its gestation fill thresholds (it runs before the SETs), and the SETs switch it to
//      the adult values, each paying the per-bit price (D69/D116). Nothing else switches
//      (emission and the other thresholds stay the adult's).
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
// its sockets at gestationSocketDrive(kind, type) (`kind` its cell kind, the recipe's morphology
// type: D195's junction seed, D196's 0 on bud sites, vents and flagella), (D191, Paul
// 2026-12-05) its fill threshold at gestationFillThreshold, and
// (D194, D195) its store ceiling at gestationStoreCeiling (0 for a kind without one); every other
// value as given (the adult's).
LocusGenes gestationValues(const LocusGenes& adult, NeuronType kind);
// The gestation seed's junction drive for a cell of `kind` (D195, Paul 2026-12-05: only the mouth
// pushes out during gestation; replaces D192's computer third, 21): the mouth's full
// (kSignalLevelMax, D155); the actuator's, perceptor's and computer's "near zero", an eighth of
// full (lround(63 / 8) = 8, derived as D192's lround(63 / 3) was, not a new constant), so they
// keep what arrives and fill their tanks; any other kind full. A seed both searches change
// (recipe D167, SET D190).
std::uint8_t gestationJunctionDrive(NeuronType kind);
// The gestation seed's drive on a socket of type `type` of a cell of `kind` (D196, Paul 2026-12-05:
// no budding, venting or swimming in the womb): a junction's gestationJunctionDrive(kind); a bud
// site's, vent's and flagellum's 0, whatever the kind, so a gestating child neither fills a bud sac
// nor leaks through its vents and flagellum; the adult SETs restore the adult values at the launch.
// Known by the socket's type, never its position. A seed both searches change (recipe D167, SET
// D190).
std::uint8_t gestationSocketDrive(NeuronType kind, SocketType type);
// D191's seed: a gestating cell's fill threshold, a quarter of the level scale (kSignalLevelMax / 4,
// 15.75, rounded once: 16; Paul: "just to be kind"), so a store a placenta can afford reads full.
// Derived, not a new constant; a seed (D68-style) both searches change (recipe D167, SET D190).
std::uint8_t gestationFillThreshold();
// D194's seed of a recipe's GESTATION store ceiling (`kind` the recipe's cell kind): its starting
// store (D33: what GROW moves into the cell), rounded, at least 1, so a child cell is born holding
// exactly its ceiling (born full); D195: the mouth's at least one axon channel,
// max(starting store, kAxonChannelCapacity), so one full channel from the placenta can land in a
// tick. Derived, no new constant.
std::uint32_t gestationStoreCeiling(const LocusGenes& cell, NeuronType kind);
// The ADULT store ceiling of a recipe of a genome whose cells hold their adult values (a legacy
// file, or a genome read off a body): the cell's own ceiling if it has one (> 0), else today's
// capacity: the computer's, actuator's and perceptor's by the legacy rule of the genome's cap
// factors (capacity::legacyStoreCeiling); the mouth's (D195) its legacy symmorphosis on the fully
// built body at the axon genes' feed weights (genomeMouthCeiling); 0 for a cell without a ceiling
// of its own (capacity::hasOwnStoreCeiling).
std::uint32_t adultStoreCeiling(const Genome& genome, std::size_t recipe);
// D195: the legacy mouth rule (capacity::legacyMouthCeiling) read off a genome for the mouth recipe
// `recipe`: the sum over its outbound axon genes into a cell of the plan of
// max(1, floor(feedWeightGene x kAxonChannelCapacity)), at least the legacy peripheral rule of
// the genome's cap factors. Equal to the capacity the old rule gave a body built from the genome at
// its build (every feed weight at its gene). No draws.
std::uint32_t genomeMouthCeiling(const Genome& genome, std::size_t recipe);
// D194, D195, D196: upgrade a /4, /5 or /6 program genome to the /6 seeds, keeping its program and every
// adult value it leaves at BIRTH (the dry run as if born, programBirthValues): each computer,
// actuator, perceptor and mouth recipe with no store ceiling is given its gestation ceiling
// (gestationStoreCeiling), and every drive of every template the valve seed (gestationSocketDrive:
// D195 on junctions, D196's 0 on bud sites, vents and flagella); then, just before the BIRTH the
// program reaches (programBirthHead),
// one SET drive[t, @+k] per valve and one SET ceiling per cell whose value at BIRTH would otherwise
// change (a cell that had no ceiling: its adult ceiling adultStoreCeiling, read before the recipes
// change), the cell the head stands on first, then the program's build order, the head walked
// there from where it stands at BIRTH by BACK, PTR and TO along the program's tree
// (programGrowths), as the general rule walks. Every later instruction's report line renumbered.
// Fill thresholds and every other recipe value are untouched. A genome with no program is
// converted (convertToProgramGenome). Fails (why) when the program never reaches BIRTH, or when
// the upgraded program would leave any other value at BIRTH (checked). No draws.
ProgramConversion upgradeProgramGenome(Genome& genome);
// The sentence an upgraded /4, /5 or /6 file carries in its note (D194, D195, D196: the seeds).
const char* upgradeSeedNote();
// D195 (Paul 2026-12-05): the mouth's adult ceiling is a heritable, searchable SET value SEEDED with
// what the old moving ceiling held on the fed adult. The seed rule: the rounded mean of the mouth's
// legacy capacity (capacity::legacyMouthCeiling) over the ticks it is alive in a fed life-1 run
// (stage 1, room 42, entropy rate 0.03, 5400 ticks) of the body built as if born. A conversion
// cannot run a life, so the value is measured in a one-off step and passed in: this sets the value
// of the SET ceiling that lays in each mouth's ceiling at BIRTH (found by the dry run) to `bytes`.
// False (and `why`) when there is no mouth, no such SET, or `bytes` is 0. No draws.
bool setAdultMouthCeiling(Genome& genome, std::uint32_t bytes, std::string* why = nullptr);
// The sentence a genome seeded so carries in its note.
std::string mouthSeedNote(std::uint32_t bytes);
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

// D203 (Paul 2026-12-06: "build each cell, then wire it"): a stored program's build section
// rewritten in the general rule's order. The build section is every instruction before the first
// LABEL; it must hold only PTR, TO, BACK, GROW and WIRE, every GROW must build and every WIRE
// must bond to a cell already grown (a dry walk of the section, as the program's dry run walks
// it: TO and BACK along the first bond in the socket, a WIRE's far end the plan's neighbour
// there). Rebuilt: each GROW in its old order (same cell and axon recipes) off the cell and socket
// it grew from, then at once every WIRE of the section between that cell and the cells grown
// before it, the ones out of it first, then the ones into it, each in axon-recipe order (ties in
// their old order); the head walked between them by BACK, PTR (shortest turn) and TO along the
// tree the GROWs made, as the general rule walks; then back to the root, the pointer where the old
// section left it. Everything from the first LABEL on is kept verbatim (report lines renumbered).
// Refuses (why) a section that does not fit, or a result whose dry run differs (the tree, the
// values at BIRTH, the head at BIRTH, the WIREs). No draws.
struct BuildReorder {
  bool reordered = false;          // the program was rewritten (it may come out the same)
  std::string why;                 // why not
  std::size_t oldLength = 0;       // instructions before / after
  std::size_t newLength = 0;
  std::size_t oldBuildLength = 0;  // the build section's (before the first LABEL)
  std::size_t newBuildLength = 0;
  std::vector<int> newIndexOf;     // per old instruction: its new index (-1: a cursor move of
                                   // the old build section, which has no counterpart)
};
BuildReorder reorderBuildSection(Genome& genome);
// The file tool (`evo-lab --reorder-build IN OUT`): IN read as it was written (no conversion),
// its build section reordered (reorderBuildSection), OUT written with the old note plus a D203
// sentence. A file with no program is refused (its program is written by the general rule on
// load, already in D203 order). `report`, if given, gets the reorder.
bool reorderGenomeFile(const std::string& inPath, const std::string& outPath,
                       std::string* error = nullptr, BuildReorder* report = nullptr);

// D238 (Paul 2026-12-11; design claude/design/recombination-v1.md): the SEP conversion rule, a
// general rule (no hand placement, like D183's): a SEP before each GROW and before the first
// LABEL. Where the instruction is guarded by a DO (or a run of DOs: DO skips exactly the next
// instruction), the SEP goes before the run, so every DO still guards what it guarded. No SEP is
// added where the instruction before that place is already a SEP (applied twice, the rule adds
// nothing). The SEPs carry no report line (line 0); every other instruction is kept verbatim, its
// line too. Refuses (why) an empty program, or a result in which a jump would land on a different
// instruction than before (labels are found by distance, findLabel). A SEP pays the instruction
// price and does nothing else, so the program builds the same body (as if born, nothing is paid);
// on a bud each SEP costs a tick and the price. No draws.
struct SepConversion {
  bool converted = false;
  std::string why;
  std::size_t oldLength = 0;
  std::size_t newLength = 0;
  std::size_t added = 0;        // SEPs added
  std::size_t segments = 0;     // the result's segments (programSegmentStarts)
  std::vector<int> newIndexOf;  // per old instruction: its new index
};
SepConversion addSeps(Genome& genome);
// The file tool (`evo-lab --add-seps IN OUT`): IN read as it was written (no conversion), the SEP
// rule applied (addSeps), OUT written with the old note plus a D238 sentence. A file with no
// program is refused. `report`, if given, gets the conversion.
bool addSepsGenomeFile(const std::string& inPath, const std::string& outPath,
                       std::string* error = nullptr, SepConversion* report = nullptr);

// Paul 2026-12-24: the two-socket placenta's converter. New genomes are seeded with a placenta of
// two sockets (kPlacentaSocketSeed: 0 the join, 1 the cord); a genome file is read as written, so an
// evolved genome keeps the placenta it carries until this is asked for. The placenta's join (socket 0)
// and its cord socket (the cord gene's srcSocket) are kept, as sockets 0 and 1, with their types,
// drives, expected and care levels as they are; every other socket goes with its own. (The
// emission pattern is a template's, not a socket's: kept.) Then every PTR the program can execute
// with its cursor on the placenta (programHeadSteps: the dry run, both answers of every signal
// test) is re-aimed to land on the same socket as before, by the shortest turn; where the same
// instruction also runs on another cell, by the shortest turn that lands right on both. Nothing
// else is touched. Refuses (why; the genome unchanged) when: there is no cord socket; the program
// does not grow the child off it; a PTR lands on, or a gene instruction reads or writes, a socket
// that goes; a gene instruction's own offset would reach the other socket; no one turn fits every
// cell a PTR runs on; the paths are too many to follow; or the result's dry run differs in
// anything but the renumbering (the build tree, the values at BIRTH, the head at BIRTH).
// Not seen by a dry run (as programGrowths): a WIRE that bonds to another cell than the plan's.
// No draws.
struct PlacentaConversion {
  struct Dropped {
    std::size_t socket = 0;
    SocketType type = SocketType::Vent;
    std::vector<std::uint8_t> drives;  // per template
  };
  struct Reaimed {
    std::size_t pc = 0;
    int from = 0;
    int to = 0;
  };
  bool converted = false;
  std::string why;
  std::size_t oldSockets = 0;
  std::size_t oldCordSocket = 0;
  std::vector<Dropped> dropped;
  std::vector<Reaimed> reaimed;  // PTRs whose argument changed
};
PlacentaConversion twoSocketPlacenta(Genome& genome);
// The file tool (`evo-lab-two-socket migrate`, tools/longrun): IN read as the simulator reads it
// (loadGenomeFile), converted, OUT written with IN's note verbatim. An empty `outPath`: judged and
// reported, nothing written.
bool twoSocketGenomeFile(const std::string& inPath, const std::string& outPath,
                         std::string* error = nullptr, PlacentaConversion* report = nullptr,
                         std::optional<std::int32_t> strand = std::nullopt);
// The default plan's read head for an evolved genome (Paul 2026-12-24), which `strand` above asks
// for too: a genome with no strand gene is given one of `strand` bytes (kNoHeadStrand: left
// without), and its placenta's taste radius comes down to the seed's (placentaTasteRadiusSeed; a
// smaller one is kept).
void giveReadHeadDefaults(Genome& genome, std::int32_t strand);

// The JSON text of a genome. Throws std::invalid_argument on a genome that cannot be written (a
// non-finite value; loci and morphology loci that disagree).
std::string genomeToJson(const Genome& genome, std::string_view note = {});

// Parse a genome. False (and `error`, if given, names the path and the problem) on any deviation
// from the format; `out` is then unchanged.
// A file of a format before the program (/3, /2) is converted to a program genome
// (convertToProgramGenome), and a /4 or /5 file upgraded (upgradeProgramGenome, D194, D195), unless
// `convertToProgram` is false (tests and tools: the genome as the file wrote it).
bool genomeFromJson(std::string_view text, Genome& out, std::string* error = nullptr,
                    bool convertToProgram = true);

// File helpers: write / read the whole file. D173: saveGenomeFile writes a genome with no program
// converted to its program form (convertToProgramGenome), so every file is a program genome.
bool saveGenomeFile(const std::string& path, const Genome& genome, std::string_view note = {},
                    std::string* error = nullptr);
bool loadGenomeFile(const std::string& path, Genome& out, std::string* error = nullptr,
                    bool convertToProgram = true);
// The migration tool for a legacy (/2, /3, /4 or /5) file, or a /6 file from before D196 (D183; `evo-lab --convert-genome IN OUT`):
// reads IN as it was written; a /2 or /3 file (no program) is given the general rule's program
// (convertToProgramGenome), its note the old note plus where it came from and launchSeedNote; a /4
// or /5 file keeps its program and is upgraded (upgradeProgramGenome, D194, D195), its note the
// old note plus upgradeSeedNote. D196 (no format bump: the layout is unchanged): a /6 file is
// upgraded the same way (a file written before D196 gains the bud-site, vent and flagellum seed and
// its restoring SETs; one already on the seeds keeps its program). OUT is written as /6. Refuses
// a genome the rule cannot convert. No draws.
// D195 (Paul 2026-12-05): `mouthAdultCeiling` > 0 seeds the converted genome's mouth adult SET
// ceiling with that measured value (setAdultMouthCeiling; the note gains mouthSeedNote); 0 keeps
// the conversion's own seed (adultStoreCeiling: the legacy rule at the axon genes' feed weights).
bool convertGenomeFile(const std::string& inPath, const std::string& outPath,
                       std::string* error = nullptr, std::uint32_t mouthAdultCeiling = 0);

// The shortest decimal that reads back to the same float (exposed for tests).
std::string geneFloatText(float value);

}  // namespace evolab
