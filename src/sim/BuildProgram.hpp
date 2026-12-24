#pragma once

// The developmental genome's builder head and its instruction set (D173, Paul 2026-12-04;
// design: claude/design/developmental-genome-v1.md, v2 text, sections 2-4 and Appendix A).
// The machine, the program and the recipes (no authored programs, D183); on the placenta path BIRTH
// releases the bud by the existing release path (Gestation). Genomes hold the program and files
// store it (Genome.hpp, GenomeIO.hpp: evolab.genome/4, 2026-12-04).
// Wired into the world 2026-12-04 (D177: the program replaces the old builder; agent "wirein"):
//   - budding: each tick the reproduction pass runs one instruction of every bud's program on its
//     placenta's head, paid from the placenta (stepBud); birth only by BIRTH;
//   - the gen-0 factory and every spawn from a genome: as if born by exactly the child's path (D187):
//     a stand-in placenta runs the whole program, all at once, and BIRTH releases the child without
//     a parent (buildAsIfBorn; StemBinding.cpp). Its setters lay in the adult values before BIRTH
//     (D181), as on a bud.
//     (Until D187: from a "gen-0 entry" to a "launch" stop rule.)
// The seed search never touches the program (D178; GeneCatalog's architecture guard compares it).
//
// No program is written in C++ in the simulator (D183, Paul 2026-12-04: "Please remove the hard
// coding." "The founder's program becomes data, not code."). A genome carries its program; a
// legacy /2 or /3 file is given one by the general conversion rule (generalBuildProgram,
// GenomeIO.hpp), which knows no body. Only tests author programs.
//
// The build plan is two parts:
//   - a parts library (PartsLibrary): cell recipes (today's locus genes, plus the bone length
//     each cell plans at each of its sockets) and axon recipes (today's axon genes: "kite" and the
//     placenta's "feed");
//   - a program (Program): a sequence of instructions with integer and real arguments.
//
// The machine is world physics, not genome. A builder head (BuildHead) carries only:
//   cursor   the cell it stands on;
//   pointer  one of the cursor cell's sockets, in that cell's own count (D98: from its socket 0,
//            in its hand, D67);
//   flag     one bit, the result of the last test;
//   loop marks  each LOOP's own counter (turns left), keyed by the LOOP instruction; the program
//            cannot read or write them.
// No variables, no return stack, no CALL/RET (Paul: no functions). Control moves only by JMP, JMP?
// and LOOP.
//
// Pace: one executed instruction per step() (Paul: one instruction a tick).
//
// Costs (D173 ruling 1, D175, D176; built 2026-12-04, BuildMachine::payFrom). Every executed
// instruction (LABEL, SEP and a LOOP's closing brace included: they are instructions of the program)
// pays the instruction price (instructionPrice: the entropy rate x a stem cell's basal cost, 0.03
// at the world's dial, derived, no new number) as entropy, plus what its action costs, all from
// one paying cell's store (the placenta on the bud path):
//   GROW  what a placenta's build step pays for that cell today (tryBuildStep): the flat step cost
//         (kParthenogenesisStepBasalCost, D143) and its specialties (D125, D126, D128:
//         capacity::specialtyBuildCost on the register its plan wires) held by the cell; NOT its
//         joining axon (D206, axons grow over ticks: the new cell is placed touching the cursor
//         cell, its joining bone that short and growing to the planned length, paid as it grows by
//         its sender out of its push, AxonGrowth.hpp; built with growth complete, as if born, the
//         cell sits at the planned length and the axon's length price and its bone's,
//         stem::lengthBuildCost, the build step's bone carrier, are held by the axon, as before
//         D206); the new cell's starting store (its recipe's D33
//         gene) moved into it as today's birth transfer moves it (one hop: the joining wire's
//         length when the payer is the cell it grows from, the nominal bone otherwise, as
//         tryBuildStep; the hop loss is entropy); the tank that holds what arrived (D157) held by
//         the cell. Nothing is born empty (D176).
//   WIRE  nothing beyond the instruction price (D206): it starts a growth cone, a loose axon of
//         length 0, whose growth its cell pays in the push (AxonGrowth.hpp). Built with growth
//         complete (as if born): the axon's length price on the length it is placed with (D143; a
//         bond its reach, a loose axon the length it grew), held by the axon (its bone, D56).
//   SET, ADD  the price of change (D69, D116): the entropy rate per bit the gene's value flips
//         (popcount(old XOR new), plain binary) on the integer genes (type, drive, threshold,
//         ceiling: D194);
//         length is a real gene with no bits: only the instruction price (what a changed length
//         costs is paid when GROW builds it).
//   BIRTH the valve bits of the stack switch (D155) when it is built: a named hook, price 0 now.
// Every other instruction pays the instruction price only, and so does a fizzle. Fractions are
// whole units by stochastic rounding on a stream forked per executed instruction from the
// payer's cost stream (no other draw moves).
// Waiting costs (Paul 2026-12-24; free until then): every step the head waits, for whichever
// reason below, pays the instruction price from the same cell, rounded and booked the same way
// (BuildMachine::payWait); a payer that does not hold it pays nothing and owes nothing, and the
// head waits on. A halted head (off the program's end) takes no step and pays nothing.
// An instruction is executed only when its ceiling
// (every fraction rounded up, the whole starting store and its whole tank) is in the payer's
// store, so whether it runs never depends on a draw; one it cannot afford WAITS: not executed,
// only the wait paid, the head stays on it and retries next step (the tissue's rent runs elsewhere,
// D146). A GROW whose cell has no room (newCellClear) waits the same way (D208, a room wait,
// counted apart; in a build with growth complete, as if born, it fizzles, D186). A WIRE holds
// the head until the axon it started is fully grown (D213, Paul 2026-12-08): after it executes
// (its cone laid, the instruction price paid) the head stays on it, and each later step re-checks
// the axon: until it is bonded to a live cell (its source alive too), at its reach and fully paid
// (NeuralAxon::growing cleared), the step WAITS (a growth wait, counted apart); the
// first step that finds it complete moves the head on and executes the next instruction. An axon
// that can never complete (pruned, broken, a cell dead, its reach run out loose) keeps the head
// waiting: entropy halts it (D173), as a GROW with no room. No timeout. Every WIRE; a GROW's
// joining axon holds nothing. A build with growth complete (as if born, endowed) lays every axon
// complete, so no WIRE holds there. No instruction
// creates or destroys energon (D175): every unit that leaves the payer is
// structure, store in the new cell or entropy, booked in the existing ledgers.
// With no payer (CostMode::Free, the default) nothing is paid or booked. The gen-0 path (as if
// born, D117; BuildMachine::endowAsIfBorn) books what a build holds as structure (the start cell,
// each grown cell, each axon and bone) as endowment, paying nothing, as
// Organism::endowGen0Structure books it (cumulative rounding, no draws).
//
// Labels (Tierra templates, Ray 1991): LABEL t carries a 4-bit template t. JMP t and JMP? t go
// to the nearest LABEL whose template is the bitwise complement of t (~t & 0xF), searching outward
// from the jump in both directions; at equal distance the forward one wins ("forward first, then
// backward; nearest wins"). Execution continues at the instruction after the LABEL (the template
// is not executed again). No such LABEL: the jump fizzles (the head goes on to the next
// instruction). A LABEL reached by falling through executes as a no-op.
//
// SEP (D238, Paul 2026-12-11; design claude/design/recombination-v1.md): the segment delimiter.
// No arguments. Executed (by falling through: no jump targets it, it is not a LABEL) it pays the
// instruction price and does nothing else; the head moves on. Its work is in the copy: the
// program's segments, the runs between SEPs, are the copy bins (copyProgramWithEntropy, D238
// replacing D184's fixed 64-instruction blocks), and later the units two build plans align by.
//
// WIRE's bond rule (D174, Paul 2026-12-04): a socket may host a reciprocal pair, like an
// electrical synapse (gap junction) carrying signals both ways through one junction. A facing
// junction held only by axons between the same two cells has room (WireRoom::SharePair, the
// default; the seating rule of AxonBones.hpp: twins and reverse axons share a socket); every axon
// is still one channel, one direction. WireRoom::Strict is the D99 ray cast as first built (bond
// only into an EMPTY facing junction), kept for comparison.

#include "sim/Chaos.hpp"
#include "sim/Genome.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/WorldBinding.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace evolab {

class BarrenWorld;
class EnergonField;
class Organism;
struct SkeletonNode;

namespace build {

// --- Recipes (the parts library) ------------------------------------------------------------

// A cell recipe: the locus whose genes it builds (in the library's genome; 0 for the placenta,
// which the program never grows: it is built by its parent, D146) and the bone length it plans
// at each of its sockets (its own count; < 0: none planned there).
struct CellRecipe {
  std::string name;
  std::uint32_t locusId = 0;
  NeuronType kind = NeuronType::None;
  std::vector<float> plannedLengths;
};

// An axon recipe: today's axon genes (ends unset). Its bone rest length is its reach (D99): how
// far a WIRE's cone grows and HAS looks; a cone that bonds takes the distance it spans (D205) and
// grows on to its reach (D206). GROW's joining axon reaches the cursor's planned length instead.
struct AxonRecipe {
  std::string name;
  AxonGenes genes;
};

struct PartsLibrary {
  std::shared_ptr<const Genome> genome;  // the plan the cell recipes read their genes from
  std::vector<CellRecipe> cells;
  std::vector<AxonRecipe> axons;
  int cellRecipe(const std::string& name) const;  // index, or -1
  int axonRecipe(const std::string& name) const;  // index, or -1
};

// The parts library of a genome, as the Genome indexes it (Genome.hpp, "The build program"): one
// cell recipe per locus, named by its kind ("mouth", "actuator", "perceptor", "computer"; a second
// locus of a kind gets "#2", ...), its planned lengths its own outbound axon genes' bone rest
// lengths, each at its source socket (recipePlannedLengths: the first gene on a socket; a local
// read of the cell's genes, no build tree); then a "placenta" recipe (locus 0) planning the feed
// bone (placentaFeedLength) at the plan's feed socket (plannedPlacentaSockets). Axon recipes: one
// per axon gene of the genome, in genome order ("kite" the first, then "axon#2" ..; each its ends
// and bone direction cleared, its rest length the reach), then "feed" (the placenta's feed-axon
// gene, its reach the feed length). (Until 2026-12-04 only "kite", the first gene, and "feed".)
PartsLibrary partsLibraryFromGenome(const Genome& genome);

// --- The program ----------------------------------------------------------------------------
// RX b (Paul, 2026-12-04): true when bit b of the signal ARRIVING at the pointer socket is set:
// the last delivered byte (NeuralAxon::lastReceived, as delivered: D165's faults are made where
// the sender emits) of the inbound axon bonded there (dst the cursor cell, its end in that
// socket, capped, its source a cell of the body; twins: the first in body order). False if no
// inbound axon is bonded there, or it has delivered nothing yet. On the kite, M's inbound axons
// from C, A and P bond under WireRoom::SharePair (D174).

// The program's data types (Op, TestMode, GeneKind, GenePath, Instruction, Program), the label
// templates and findLabel live in Genome.hpp (namespace evolab::build) since 2026-12-04: the
// Genome holds the program (D173; agent "geno").

// Instruction makers (for the converter and for tests; the simulator authors no program, D183).
Instruction ptr(int k);
Instruction to();
Instruction back();
Instruction grow(int cellRecipe, int axonRecipe);
Instruction wire(int axonRecipe);
Instruction bit(TestMode mode, SenseBit b, bool invert = false);
Instruction is(TestMode mode, SocketType t, bool invert = false);
Instruction has(TestMode mode, int axonRecipe = 0, bool invert = false);
Instruction kind(TestMode mode, NeuronType k, bool invert = false);
Instruction ge(TestMode mode, GenePath g, float v, bool invert = false);
Instruction doNext();
Instruction jmp(int templ);
Instruction jmpIf(int templ);
Instruction set(GenePath g, float v);
Instruction add(GenePath g, float d);
Instruction loop(int n);
Instruction loopEnd();
Instruction birth();
Instruction label(int templ);
Instruction sep();  // D238
Instruction rx(TestMode mode, SenseBit b, bool invert = false);

// --- Settable genes (D173 open question: which genes are settable) --------------------------
// The five built: type[@] (socket type, 0..3), length[@] (planned bone length, >= 0), drive[t, @]
// (valve level 0..63), threshold[sense] (level 0..63; touch has none), ceiling (D194, Paul
// 2026-12-05: the cursor cell's store ceiling in bytes, >= 1, a whole-cell gene: no socket, no
// template; SET priced per bit flipped like the other integer genes, D69/D116; GE ceiling reads
// it). Each is one row of this table; adding a gene is adding a row (geneSpec).
struct GeneSpec {
  GeneKind kind;
  const char* name;
  float lo;
  float hi;      // < lo: no upper bound (reflect at lo only)
  bool integer;  // integer genes take the nearest integer after the reflection
};
const std::vector<GeneSpec>& settableGenes();
const GeneSpec* geneSpec(GeneKind kind);
// Fold a value into a gene's bounds by reflection (D64: no clamp, no creep), then round integers.
float reflectGene(const GeneSpec& spec, float value);

// --- The machine ----------------------------------------------------------------------------

enum class WireRoom : std::uint8_t { Strict, SharePair };

// The bud a head builds during gestation (the placenta path; the world's pass binds it through
// stepBud). The library must be read from the bud's own genome
// (partsLibraryFromGenome(bud.genome)): each GROW of a locus records its cell in the bud
// (BudState::builtNodeIds, nextStep) and gives it the bud's plan, as tryBuildStep does, so the
// existing release path sees a built plan. BIRTH then calls releaseBud with the rest of this
// context: the child detaches, and the placenta dies like any cell, its cord and its join with it,
// into the water (Paul 2026-12-24).
struct Gestation {
  std::size_t budIndex = 0;
  std::vector<Organism>* newborns = nullptr;
  EnergonField* field = nullptr;
  const BarrenWorld* world = nullptr;
  float heightScale = 0.0f;
  std::uint64_t simTick = 0;
  std::uint32_t* nextOrganismId = nullptr;
  Rng* rng = nullptr;
  Rng* tissueRng = nullptr;  // optional (releaseBud's)
};

// D155's switch at birth (every child cell to its adult stack). NOT BUILT: a named hook only,
// called by BIRTH on the cells about to be born, before the release. Does nothing.
void switchToAdultStacksAtBirth(Organism& body, const std::vector<std::uint32_t>& childCells);

// BuildHead and MachineState (what a bud keeps between ticks) are in Organism.hpp.

enum class StepOutcome : std::uint8_t {
  Executed,  // done (its effect, or a fizzle)
  Waited,    // not executed (no money, no room, an axon still growing): the head stays put and
             // pays the instruction price (Paul 2026-12-24)
  Halted,    // the head has stopped (BIRTH reached, or ran off the program's end)
};

// Who pays (see the cost rules at the top of this file).
enum class CostMode : std::uint8_t {
  Free,   // nothing paid, nothing booked
  Pay,    // every executed instruction paid from one cell's store
  Endow,  // gen-0 as if born (D117): structure booked as endowment, nothing paid
};

// What one step booked, in whole units. Pay: paid = entropy + structure + moved, exactly (the
// payer's store fell by paid). Endow: endowed is what was booked as endowment and as structure.
struct InstructionBill {
  Op op = Op::Label;
  bool waited = false;
  std::uint64_t ceiling = 0;    // the most it could cost: what had to be in the payer's store
  std::uint64_t paid = 0;       // left the payer's store
  std::uint64_t entropy = 0;    // instruction price, price of change, the moved store's hop loss
  std::uint64_t hopLoss = 0;    // of entropy: the starting store's hop loss (GROW)
  std::uint64_t structure = 0;  // cell, specialties, tank, axon and bone
  std::uint64_t moved = 0;      // starting store delivered into the new cell (GROW, D176)
  std::uint64_t endowed = 0;    // Endow: structure booked as endowment
  int bitsChanged = 0;          // SET, ADD: bits the gene's value flipped
};

struct BuildTotals {
  std::uint64_t paid = 0;
  std::uint64_t entropy = 0;
  std::uint64_t hopLoss = 0;
  std::uint64_t structure = 0;
  std::uint64_t moved = 0;
  std::uint64_t endowed = 0;
  // Waits (the head stayed; each paid the instruction price, in `paid` and `entropy`, 2026-12-24):
  int waits = 0;      // the payer could not pay
  int roomWaits = 0;  // D208: a GROW had no room for its cell
  int growthWaits = 0;  // D213: a WIRE's axon not yet fully grown
};

class BuildMachine {
 public:
  // The instruction price (D173): the entropy rate's share of a cell's basal cost a tick.
  static float instructionPrice(float entropyRate);
  // BIRTH's price beyond the instruction price: the valve bits the stack switch flips (D155,
  // the per-bit price, D69/D116) once D155 is built. The switch is not built
  // (switchToAdultStacksAtBirth does nothing), so nothing flips: 0.
  static float birthValvePrice(const Organism& body, const std::vector<std::uint32_t>& cells,
                               float entropyRate);

  // The head on `body`, starting on `startCell` (pointer on its socket `startPointer`), which is
  // built from the library's cell recipe `startRecipe` (its planned lengths become that cell's).
  BuildMachine(Organism& body, const PartsLibrary& library, Program program,
               std::uint32_t startCell, int startRecipe, std::uint8_t startPointer = 0,
               float cellSize = kWorldCellSize);

  // Pay every executed instruction from `payerCell`'s store (the placenta on the bud path), at
  // `entropyRate` (the world's, D138); fractions drawn on streams forked from `costRng` by the
  // executed instruction's serial number.
  void payFrom(std::uint32_t payerCell, float entropyRate, const Rng& costRng);
  // The gen-0 path, as if born (D117): book the start cell (if it is built from a locus recipe:
  // its step cost and specialties) now, and every later GROW's cell and axon and every WIRE's
  // axon, as endowment (Organism::ledgerEndowment) and as each item's structure. Nothing is paid;
  // no starting store moves and no tank is built (a gen-0 body's store is its factory's), as
  // Organism::endowGen0Structure books a spawned body.
  void endowAsIfBorn(float entropyRate);
  CostMode costMode() const { return mode_; }
  std::uint32_t payer() const { return payer_; }
  // The last step's bill (a wait included) and the totals over every step (waits included).
  const InstructionBill& lastBill() const { return bill_; }
  const BuildTotals& totals() const { return totals_; }

  void setWireRoom(WireRoom room) { wireRoom_ = room; }
  // Build a bud (see Gestation). Without it BIRTH only records that birth was reached and stops.
  void bindGestation(const Gestation& gestation);

  StepOutcome step();
  // Steps until halted or `maxSteps` steps (waits included). Returns the steps taken.
  int run(int maxSteps);

  // A run kept between ticks (a bud's: BudState::builder, D173 ruling 2): resume it (the head, the
  // built cells' planned lengths, the counts; the start cell's lengths stay as the constructor set
  // them unless the state holds its own), or read it back to keep. The cost totals and the last
  // bill are per machine (not kept).
  void resume(const MachineState& state);
  MachineState state() const;

  // For a head run on a body with no bud (tests; until D187 the gen-0 factory): every grown cell
  // takes the id of the locus its recipe builds, and a recipe whose locus already has a
  // cell on the body is not grown again (the GROW fizzles: one cell per locus, as the program's
  // dry run, programGrowths, reads it). On a bud (bindGestation) the same one-cell-per-locus rule
  // holds on the bud's own cells (BudState::builtNodeIds), whatever this switch says.
  void setCellIdsFromLoci(bool on) { idsFromLoci_ = on; }

  // The most the next instruction can cost (what must be in the payer's store for it to run,
  // InstructionBill::ceiling) as step() would price it now; 0 when halted or not paying.
  std::uint64_t nextCeiling() const;

  // The launch: true when the next instruction is BIRTH, or a LABEL that a jump later in the
  // program lands on (the head of a go-to loop), or a jump that would be taken backward; or the head
  // has halted. A reading aid for tests and reports only (budAtLaunch): no build stops on it (D187,
  // Paul 2026-12-04: gen-0 and file spawns run the whole program, as a placenta does).
  bool atLaunch() const;

  // As if born (D187, Paul 2026-12-04): the stand-in placenta's run (buildAsIfBorn). With it on,
  // BIT fill and RX fill read true (the launch loop's tests: every cell full, as at a real birth);
  // every other signal test reads as it does (a stand-in body has emitted and delivered nothing:
  // false). The program is not edited.
  void setAsIfBorn(bool on) { asIfBorn_ = on; }
  bool asIfBorn() const { return asIfBorn_; }
  // Step until the head halts (BIRTH or off the end), all at once (nothing is paid: Free or Endow
  // only). A program that cannot end is stopped, halted without birth, as its bud would starve
  // (D146: entropy is the halting condition): (1) when the head's state and the body's discrete
  // state (cells, the distinct axon ends in their sockets: a twin or a second loose axon from one
  // socket is nothing the program can read; every settable integer gene; not the planned lengths, as the dry run
  // programGrowths reads it: a loop that only lengthens bones is a loop) repeat at a backward move
  // (a jump or a LOOP going back): the machine then loops forever; (2) after `maxSteps` steps (the
  // caller's bound: what the stand-in placenta's full store could pay for).
  // Returns the steps taken.
  int runAsIfBorn(std::uint64_t maxSteps);

  // The last step was a GROW with no room for its cell (newCellClear): it waited (D208), or it
  // fizzled in a build with growth complete (D186).
  bool lastGrowNoRoom() const { return lastGrowNoRoom_; }
  // D213: the last step was a growth wait (the head held on a WIRE whose axon is not yet fully
  // grown), and the axon holding it now (0: none).
  bool lastGrowthWait() const { return lastGrowthWait_; }
  std::uint32_t wireHoldAxon() const { return wireHold_; }
  // D213: the axon `axonId` is fully grown: in the body, bonded (not loose) between two live
  // cells, at (or past) its reach, and no longer growing (paid for the length it is).
  bool wireAxonComplete(std::uint32_t axonId) const;
  // D206: builds as if born (setAsIfBorn) or endowed as if born (D117) are built with growth
  // complete (every new cell at its planned length, its joining axon at it and paid by GROW; every
  // WIRE grown by the ray cast at once to its reach and paid by WIRE, as before D206); every other
  // run places each new cell touching its parent and each WIRE as a growth cone, grown in the push.
  bool growthComplete() const;
  // Tests only (a head stepped on a body that never ticks has no time to grow): build with growth
  // complete, as a build as if born does, without its other as-if-born readings.
  void setGrowthComplete(bool on) { growthCompleteForced_ = on; }

  const BuildHead& head() const { return head_; }
  BuildHead& head() { return head_; }
  const Program& program() const { return program_; }
  bool halted() const { return halted_; }
  bool birthReached() const { return birth_; }
  // What the release at BIRTH did (gestation only; default: nothing released).
  const BudReleaseResult& release() const { return release_; }
  int executed() const { return executed_; }
  int fizzled() const { return fizzled_; }
  // For reports (D211, MachineState::lastPc, lastTestRead): the last executed instruction's index
  // (-1: none) and, if it was a test, its own reading with its NOT applied, before IF / AND / OR.
  int lastPc() const { return lastPc_; }
  bool lastTestRead() const { return lastTestRead_; }
  // And what it built: a GROW's cell and joining axon, a WIRE's axon (0: none; MachineState).
  std::uint32_t lastCell() const { return lastCell_; }
  std::uint32_t lastAxon() const { return lastAxon_; }
  // The design line of the instruction the head will execute next (0 if none).
  int nextLine() const;
  // A cell's planned bone lengths as built (its phenotype: setters change these, never the plan).
  const std::vector<float>* plannedLengths(std::uint32_t cellId) const;

 private:
  struct GrowPlan;    // a GROW as it will be built (BuildProgram.cpp)
  struct WirePlan;    // a WIRE's axon as it will be placed
  struct GeneChange;  // a SET's or ADD's change

  void payWait();  // the instruction price of a step on which the head waits (Paul 2026-12-24)
  bool test(const Instruction& in) const;
  bool exec(const Instruction& in);  // PTR, TO, BACK; false: fizzled
  bool prepareGrow(const Instruction& in, GrowPlan& plan) const;
  void commitGrow(GrowPlan& plan, Rng* draw, InstructionBill& bill);
  bool prepareWire(const Instruction& in, WirePlan& plan) const;
  void commitWire(WirePlan& plan, Rng* draw, InstructionBill& bill);
  bool prepareGeneChange(const Instruction& in, GeneChange& change) const;
  bool execMove(std::uint8_t socket);
  void execBirth();
  // What an executed instruction will cost: the ceiling (whole units) and the entropy part's
  // exact price (instruction price, price of change, BIRTH's valve bits).
  std::uint64_t ceilingOf(const Instruction& in, bool acts, const GrowPlan& grow,
                          const WirePlan& wire, const GeneChange& change,
                          double& entropyPrice) const;
  bool readGene(const GenePath& g, float& value) const;
  bool writeGene(const GenePath& g, float value);
  // Endow: `price` booked by cumulative rounding (Organism::endowGen0Structure's rule); returns
  // the units, already added to the body's endowment (the caller books them as structure).
  std::uint32_t endowUnits(double price);

  Organism& body_;
  const PartsLibrary& library_;
  Program program_;
  std::vector<int> loopEndOf_;    // LOOP index -> its LoopEnd index (-1: unmatched)
  std::vector<int> loopStartOf_;  // LoopEnd index -> its LOOP index (-1: unmatched)
  std::vector<bool> loopHead_;    // LABEL index a jump after it lands on (atLaunch)
  bool idsFromLoci_ = false;
  bool asIfBorn_ = false;
  std::map<std::uint32_t, std::vector<float>> lengths_;  // cell -> planned lengths (phenotype)
  BuildHead head_;
  std::uint32_t startCell_ = 0;
  int startRecipe_ = -1;
  CostMode mode_ = CostMode::Free;
  std::uint32_t payer_ = 0;
  Rng costRng_{0};
  float rate_ = 0.0f;   // the entropy rate the costs are at
  float price_ = 0.0f;  // the instruction price at that rate
  double endowExact_ = 0.0;
  std::uint64_t endowBooked_ = 0;
  InstructionBill bill_;
  BuildTotals totals_;
  float cellSize_ = kWorldCellSize;
  WireRoom wireRoom_ = WireRoom::SharePair;
  bool gestating_ = false;
  Gestation gestation_;
  BudReleaseResult release_;
  bool halted_ = false;
  bool birth_ = false;
  bool lastGrowNoRoom_ = false;
  bool lastGrowthWait_ = false;
  std::uint32_t wireHold_ = 0;  // D213: the axon holding the head on its WIRE (0: none)
  bool growthCompleteForced_ = false;
  int executed_ = 0;
  int fizzled_ = 0;
  int lastPc_ = -1;
  bool lastTestRead_ = false;
  std::uint32_t lastCell_ = 0;
  std::uint32_t lastAxon_ = 0;
};

// --- The world's paths (D177, Paul 2026-12-04: the program replaces the old builder) ---------

// What one tick of a bud's head did.
struct BudStep {
  StepOutcome outcome = StepOutcome::Halted;
  Op op = Op::Label;  // the instruction executed or waited on (D213: on the step that ends a
                      // WIRE's hold, the instruction after it, which that step executes)
  bool fizzled = false;
  // A GROW that found no room for its cell: it waited (D208; outcome Waited, a room wait), or, in
  // a build with growth complete, it fizzled (D186).
  bool noRoom = false;
  // D213: the head waited on a WIRE whose axon is not yet fully grown (outcome Waited, a growth
  // wait).
  bool growthWait = false;
  // A command done (Paul 2026-12-24, what restores the read head's strand): an instruction executed
  // and not fizzled; a WIRE only on the step that finds its axon complete.
  bool succeeded = false;
  std::uint64_t waitPaid = 0;  // outcome Waited: what the wait paid (units of entropy, 2026-12-24)
  bool birth = false;        // BIRTH executed: the bud is gone (born, a colony, or died unviable)
  BudReleaseResult release;  // what BIRTH's release did
};

// One instruction of bud `budIndex`'s program (D173 ruling 2: one instruction a tick), run by its
// placenta's builder head and paid from the placenta's store (payFrom: the instruction price at
// `entropyRate`, the world's, plus what the action costs; the fractions drawn on `costRng` forked
// by the executed instruction's serial, so the draws do not depend on the tick). The first tick
// the head starts on the placenta, pointer on its cord (socket 0), in the bud's own program
// (BudState::genome.program) and parts library (BudState::library, made from the bud's genome if
// it has none); its state is kept in the bud between ticks (BudState::builder). An instruction the
// placenta cannot pay waits (the wait's own price paid, 2026-12-24; the head stays). BIRTH releases the bud through
// `gestation` (releaseBud: a clean cut, a colony on the failed cut, or an unviable bud's death; its
// budIndex is set here); with none it only stops the head. A halted head (off the program's end,
// or BIRTH without a release) does nothing: its placenta keeps paying its rent until it runs dry
// and is resorbed (D146): entropy is the halting condition.
// `growthComplete` (tests only: a bud stepped without ticks): BuildMachine::setGrowthComplete.
BudStep stepBud(Organism& organism, std::size_t budIndex, float entropyRate, const Rng& costRng,
                const Gestation* gestation = nullptr, bool growthComplete = false);
// The read head's decay molecule (Paul 2026-12-24): a strand of N bytes (PlacentaGenes::headStrand),
// built with the placenta and held in its structure, a unit a byte; BudState::headStrand is what is
// left. Both do nothing for a bud with none (kNoHeadStrand).
// decayHeadStrand, once a tick before the head's step: each byte is lost with free energon's rot
// chance (foodRotRate at `entropyRate`, D242): its unit leaves the placenta's structure as entropy.
// Its draws are a stream forked from `costRng`, so no other moves. A halted head's strand decays
// like any other's.
// restoreHeadStrand, after a command done (BudStep::succeeded): the lost bytes made again from the
// placenta's store, structure bought unit for unit as every build is (stem::tryBuildFromCell); a
// store that holds less makes what it can. The pass ends the bud when nothing is left
// (BudEndReason::TimedOut).
void decayHeadStrand(Organism& organism, std::size_t budIndex, float entropyRate,
                     const Rng& costRng);
void restoreHeadStrand(Organism& organism, std::size_t budIndex);
// True when the bud's head stands at its launch (BuildMachine::atLaunch: the program's building is
// done and it waits at the launch loop, or BIRTH is next, or the head has halted). For tests and
// reports.
bool budAtLaunch(const Organism& organism, std::size_t budIndex);
// D212 (Paul 2026-12-07): the cells a bud's head may stand on, its own bud: the bud's placenta
// (BudState::placentaNodeId) and every cell this bud's program built (a non-zero entry of
// BudState::builtNodeIds, recorded by its GROWs). Decided by id, alive or not: a cell of the
// parent, of another bud or of another body is never the bud's. A head bound to a bud
// (BuildMachine::bindGestation) has every cursor move (TO, BACK) that would land on another cell
// fizzle, the cursor staying where it was; a head on a body with no bud (tests, a hand-built
// body) is not confined. Where an axon's ray may bond is not touched (D189).
bool budOwnsCell(const BudState& bud, std::uint32_t cellId);
// What the bud's next instruction needs in its placenta's store (BuildMachine::nextCeiling); 0
// when its head has halted or it has no program. For reports (LifeObjectives).
std::uint64_t budNextNeed(const Organism& organism, std::size_t budIndex, float entropyRate);

// Born as if (D187, Paul 2026-12-04): gen-0 and every genome-file spawn are built by exactly the
// child's path. A stand-in placenta (the placenta its factory genes build, placentaCellOf) is placed
// at the spawn point (x, z, y) for `body` (no cells yet; its heading, link frame and hand set by the
// caller), its feed socket turned to the body's back so the child's first cell faces the body's
// forward (makeChild's frame rule: its frame turn is then 0), on a stand-in bud of `genome` (its
// plan, its parts library). Its builder head runs the whole program from instruction 1, as a bud's placenta
// does (cord socket 0 first), all steps at once, with nothing paid: `endow` books what is built as if
// born (endowAsIfBorn at `entropyRate`, D117), otherwise nothing is booked (the caller books it). The
// launch loop's fill tests read true (setAsIfBorn). BIRTH then runs its release without a parent
// (releaseBudAsIfBorn: releaseBud's viability rule and makeChild; the stand-in placenta and its feed
// axon removed, nothing reabsorbed); the child is moved whole so its first cell lies exactly on the
// spawn point, and its cells, axons and root are moved into `body`
// (its axons numbered from 1 in body order; its endowment: what its cells and axons hold). Its
// adult values are the ones its program's setters laid in before BIRTH (D181).
// False (and `why`; `body` left without cells) if the program has none, never reaches BIRTH
// (runAsIfBorn's halting rule; its bound: the placenta's store capacity over the instruction price
// at `entropyRate`, the world's dial if that is 0), or the child is not viable at BIRTH.
struct AsIfBornBuild {
  bool built = false;
  int executed = 0;
  int fizzled = 0;
  std::uint64_t endowed = 0;
  std::string why;
};
AsIfBornBuild buildAsIfBorn(Organism& body, const Genome& genome, float x, float z, float y,
                            bool endow, float entropyRate);

// D181 (Paul 2026-12-04): a child is built on its recipes' values (its gestation values); after the
// launch loop the program's SETs lay in its adult values, then BIRTH. buildAsIfBorn runs the whole
// program (D187), so a body spawned as if born (gen-0, a genome file) ends on its adult values by
// those same SETs: the hook that was named for them (applyAdultValuesAsIfBorn) was removed
// (2026-12-04, agent "adult").

}  // namespace build
}  // namespace evolab
