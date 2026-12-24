#pragma once



#include "sim/Energon.hpp"
#include "sim/Chaos.hpp"

#include "engine/core/kinematics/ArticulatedBodyState.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"
#include "engine/core/collision/Contacts.hpp"
#include "engine/core/collision/Resolve.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Genome.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/StemPhysicsConstants.hpp"



#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>



namespace evolab {



class BarrenWorld;

class EnergonField;



// Staged death (D236, Paul 2026-12-11). A dying cell is dead for every check (alive is false: no
// viability, camper or organism-alive count, no eating, sensing, upkeep, learning, signal); it
// keeps its body place and pushes its store out through the ordinary push with its drives frozen at
// the moment it began dying, until a push moves nothing; then it is Dead and the deletion pass
// removes it (stem::disposeDeadCells), its own axons with it. The placenta dies by the same
// stages when its pregnancy ends (Paul 2026-12-24: one rule set for every cell type; from
// 2026-12-11 until then it was withdrawn into the mother, D236).
// None on a live cell, and on a cell set dead outside that path (a test).
enum class CellDeathStage : std::uint8_t {
  None = 0,
  Dying = 1,
  Dead = 2,
  Withdrawn = 3,  // retired 2026-12-24: only read in older checkpoints, as Dying
};

// Joint / attachment site. World pose is filled each tick by engine forward kinematics
// (KinematicSkeleton + KinematicLocalPose — see docs/KINEMATICS.md) via Organism::updateKinematics.

struct SkeletonNode {

  std::uint32_t id = 0;
  // Its world-unique id for its whole life (D129, Paul 2026-11-29): kept through splits, fusions
  // and birth (the cell itself moves), given by the world's identity pass (Identity.hpp; 0 until
  // then). The per-body `id` stays the body's own reference. A socket is (this uid, its local
  // index): stable for the cell's life, as a socket count changes only at a copy.
  std::uint64_t uid = 0;
  // Pedigree (D263, Paul 2026-12-21; bookkeeping only, nothing the simulation reads): the creature
  // this cell was originally made for. Set when a body is made (gen-0 and seeded bodies: their own
  // organism id, by the identity pass; a born or early-released child's cells: the child's id,
  // makeChild; a bud's cells in gestation: their hub's line, the identity pass) and carried
  // unchanged through fusion, split, graft and checkpoint. 0: unknown, read as the id of the
  // organism the cell is in (cellLineageOrganismId); fusion and split resolve it before the old id
  // ends. Not in the world-state hash.
  std::uint32_t lineageOrganismId = 0;

  NeuronType neuron = NeuronType::None;

  bool alive = true;
  // D236: where the cell is in its death (CellDeathStage), the template whose drives it pushes by
  // while dying (frozen at its death: the winner of its last push; -1: none, it pushes nothing), and
  // the bytes its last push moved out of its store while dying.
  CellDeathStage deathStage = CellDeathStage::None;
  int dyingTemplate = -1;
  std::uint32_t dyingMovedBytes = 0;

  float worldX = 0.0f;

  float worldY = 0.0f;

  float worldZ = 0.0f;

  std::vector<std::uint8_t> store;
  // D157 (Paul 2026-11-30): the cell's tank, the bytes of storage built so far (state, not a
  // gene). The store never holds more. Bytes landing beyond it grow it byte for byte, up to the
  // cell's capacity, paying its price from themselves (stem::landInStore); its structure
  // (stem::tankStructure) is part of structuralMass. It rents by the structure rule
  // (stem::tankRentPerTick), paid first from the store; what the store cannot pay digests it
  // (stem::payUpkeep), never debt. It does not shrink when the store is spent.
  std::uint32_t tankBytes = 0;


  bool ateThisTick = false;


  // Passive stem taste (every live cell except the perceptor and the actuator, whose own sense
  // and resistance receptors supersede it): omnidirectional dissolved-energon intensity around this
  // cell's own position (0-1). No peak, no bearing; change over time is carried by the outbound
  // axons. Paid with upkeep (capacity::tasteCostPerTick of tasteRadiusFactor).
  float tasteSalience = 0.0f;

  // The cell's own signal (D202): what it emitted last, per sense its Gray-coded level at its
  // emission width (the finest that sense has on its outbound axons; 0: not heard). Empty (dark,
  // nothing heard) until it first emits.
  OwnSignal lastEmitted;

  // Perceptor (P) receptor (D94): energon intensity in its sense cone (0-1): within the cone's
  // range and half-angle of its direction, fixed in the body frame. Valid when neuron ==
  // Perceptor. No target, bearing, range or lock.
  float perceptIntensity = 0.0f;
  // Last emitted stem-state byte (telemetry / musculature).
  std::uint8_t perceptConfidence = 0;
  // Ambient light sample (0..kSignalLevelMax, 0-63).
  std::uint8_t perceptDiurnalConfidence = 0;
  float perceptSunIntensity = 0.0f;
  // Runtime (D162): the perceptor's cone, the share of its area over solid it cannot swim
  // through (land, another body), 0-1 (capacity::senseContacts); 0 on every other cell.
  float coneSolidShare = 0.0f;
  // Runtime (D162): touch, every cell's. Its collision circle's hard contacts at the start of the
  // tick (the shore, other bodies' cells and bones, its own cells it is not bonded to): yes or
  // no, 1 in contact with anything, else 0 (Paul 2026-12-02; capacity::senseContacts).
  float touchReading = 0.0f;
  // Actuator (A) receptor: resistance, r/(1+r) with r = actual / intended stroke displacement.
  // 0.5 = moved as intended, > 0.5 = carried (with the tide), < 0.5 = held back.
  float actuatorResistance = 0.5f;

  // Consecutive ticks basal cost could not be paid from this neuron's fuel pool.
  std::uint16_t basalArrearsTicks = 0;

  // --- Generic stem-cell core (StemPhysics) ---
  // Heritable: resting activation (the cell's drive with no inbound signal).
  float activationBias = 0.5f;
  // Heritable sense thresholds of the cell's 6-bit signal (D165, Genome.hpp: SenseBit, replacing
  // D162's attention weights): bit b of its signal is set when sense b's reading, on the level
  // scale, is above 0 and at least its threshold (senseThresholds[senseThresholdSlot(b)];
  // stem::stemStateByte). Touch has none (yes or no, 2026-12-02). Type-blind (D5).
  SenseThresholds senseThresholds = seedSenseThresholds();
  // Heritable: the cell's signal register (push v2, D57): a stack of templates, each an expected
  // pattern over its own byte and its sockets and a routing vector over its sockets.
  EnergyRegister energyRegister;
  // Heritable: passive taste radius in cell sizes (D42, 2026-11-25). Read and paid for only by
  // a cell that stem-tastes (capacity::stemTastes); inert on the perceptor and the actuator.
  float tasteRadiusFactor = kStemTasteRadiusSeedFactor;
  // Heritable: the sense cone (D94, Genome.hpp: LocusGenes). Read and paid for only by the
  // perceptor; inert on every other cell.
  float senseConeDirection = 0.0f;
  float senseConeHalfAngle = kPerceptorFocusHalfAngle;
  float senseConeRangeFactor = senseConeRangeSeedFactor(kPerceptorFocusHalfAngle);
  // Heritable: the mouth's largest bite in bytes (Genome.hpp: LocusGenes::biteBytes). Read only
  // by a mouth's bite (capacity::biteBytes); inert on every other cell.
  float biteBytesGene = static_cast<float>(kChompFieldBytes);
  // Heritable (D134; Genome.hpp: LocusGenes::cellGraceGene): the debt the cell may carry is this
  // gene x its whole upkeep a tick (stem::cellUpkeepPerTick); past it the cell dies. Gen-0 seed 3.
  float cellGraceGene = 3.0f;
  // Heritable (D148; Genome.hpp: LocusGenes::selfWeight): the weight of the cell's own signal, as
  // each sense's deviation from its recent mean (selfSenseMean, D202), in its activation
  // (stem::computeActivations). Seed 0.
  float selfWeight = 0.0f;
  // Heritable: the type of each of the cell's sockets (D71, Genome.hpp: SocketType). It decides
  // what a drive on an empty socket does (stem::push). A cell nothing seeded has vents only.
  SocketTypes socketTypes = allVents();
  // The cell's local frame (D98, 2026-11-28, LocalFrames.hpp; generalises D88): the turn from
  // the body's link frame its socket 0 points along (toward the cell it grew from: its build
  // attachment, the placenta for a first cell, the join for a placenta; a fused body's cells
  // keep theirs, D259), and the hand it counts its sockets in (its genome's). Every socket index, bone
  // turn and cone turn the cell holds is read in it. A child's cell in its parent's body carries
  // the child's frame turned by the cord (gestation, and a colony after a failed cut); at birth it
  // takes the genome's own frame. Not a gene: geometry of where the cell was built.
  float socketFrameTurn = 0.0f;
  Handedness socketHand = Handedness::Right;
  // Heritable (D33 fruiting factory): the store the placenta gives this cell when it builds it
  // (LocusGenes::startingStore; negative = not seeded yet).
  float startingStoreGene = -1.0f;
  // Store capacity of a placenta (and of a blank cell, NeuronType::None): built
  // from the bud genome's placenta capacity gene (D33). Differentiated cells take theirs from the
  // organism's cap factors and ignore it. Default: the old fixed kStemCellStorageMaxBytes.
  // (Until 2026-12-24 stemStoreCapacity; a checkpoint's key still is.)
  std::uint32_t placentaStoreCapacity = kStemCellStorageMaxBytes;
  // Store ceiling (D194; Genome.hpp: LocusGenes::storeCeiling): the cell's own capacity in bytes,
  // built from its recipe's (gestation) ceiling and changed by the program's SET ceiling (the
  // adult size, before BIRTH). Read by capacity::storeCapacity for a computer, actuator or
  // perceptor; inert on the mouth (symmorphosis) and the placenta (placentaStoreCapacity). 0: none
  // (a cell no recipe ceiling built, e.g. a hand-made test body): the organism's legacy cap-factor
  // rule (capacity::legacyStoreCeiling).
  std::uint32_t storeCeiling = 0;
  // Telemetry: cumulative storage units this cell paid as register upkeep (inside ledgerSpent).
  std::uint64_t registerUpkeepPaidTotal = 0;
  // Telemetry (push v2): the template that won the last push (-1 = none, an empty register), and
  // its match. The last winner is also how the cell's valves are set (the price of change).
  int lastTemplate = -1;
  float lastMatch = 0.0f;
  // Runtime, the price of change (D62/D69/D116): this tick's bits flipped by the cell's signal
  // level (emitSignals) and by its valves when its winning template switched (push); paid and
  // cleared in payUpkeep.
  std::uint8_t levelBitsFlipped = 0;
  std::uint16_t valveBitsFlipped = 0;
  // Telemetry: cumulative storage units this cell paid as the price of change (inside ledgerSpent).
  std::uint64_t changeCostPaidTotal = 0;
  // Telemetry: cumulative storage units this cell paid as sensing upkeep (inside ledgerSpent):
  // taste for a tasting cell, the perceptor's cone for the perceptor (D94, same price per area).
  std::uint64_t tasteUpkeepPaidTotal = 0;
  // Runtime: this tick's activation (0-1); drives the cell's capacity (scan, bite, stroke).
  float activation = 0.0f;
  // Runtime: unpaid cost carried forward (repaid first from any income).
  std::uint32_t debtBytes = 0;
  // Runtime: recent mean of this cell's own per-tick energy change (modulator baseline).
  float energyMean = 0.0f;
  bool energyMeanPrimed = false;
  // Runtime (D148, D165, D202): the recent mean of each sense of the cell's own signal, as the
  // fraction of its emission width (primed by its first signal, then a running mean over the
  // organism's eligibility window), read by activation sense by sense; updated where the signal
  // is emitted (stem::emitSignals).
  bool selfMeanPrimed = false;
  std::array<float, kSignalBits> selfSenseMean{};
  // Runtime (D73 ticker tape): where the cell's emission cycle stands, the index into its winning
  // template's 3-byte pattern of the next byte it lays (each tick's tape continues the cycle where
  // the last left off, over every socket and open axon the cell emits from, in its own count).
  std::uint8_t emissionPhase = 0;
  // Energy ledger (storage units, cumulative). Every change to store is booked here.
  std::uint64_t ledgerIngested = 0;
  std::uint64_t ledgerAxonIn = 0;
  std::uint64_t ledgerAxonOut = 0;
  std::uint64_t ledgerSpent = 0;     // costs: basal, upkeep, capacity use, plasticity, debt repaid
  std::uint64_t ledgerReleased = 0;  // to the field (death)
  std::uint64_t ledgerBirthIn = 0;
  std::uint64_t ledgerBirthOut = 0;
  // The one-cell graft's books (D22, D24; removed 2026-12-19, HGT is fusion, D259: no cell moves
  // between bodies). Nothing books them any more; kept (0) for the ledger check, the checkpoint
  // and the world-state hash.
  std::uint64_t ledgerGraftIn = 0;   // store this cell brought when grafted onto a new body
  std::uint64_t ledgerGraftOut = 0;  // store that left with this cell when it was grafted away
  std::uint64_t ledgerDiscarded = 0;  // over-cap pushes that found no room (entropy)
  // Store this cell paid to build structure (a cell, a bone, an axon it placed, or an HGT
  // insertion): held as structural mass where it was placed, not lost (D55, 2026-11-26).
  std::uint64_t ledgerBuiltOut = 0;

  // Structural mass (D55, 2026-11-26): what this cell's own build cost, held in the cell (not in
  // its store) for as long as the cell exists. When the cell is deleted it is released to the
  // water as raw energon less the world entropy rate (stem::releaseNodeStructure). Its own
  // ledger: structuralMass == ledgerStructureIn - ledgerStructureOut. Gen-0 cells are given it as
  // part of their endowment (Organism::finalizeSpawn).
  std::uint32_t structuralMass = 0;
  // The plan this cell carries (D123, Paul 2026-11-29: like DNA in every cell; there is no
  // organism-wide genome): the build plan it was built from, shared (immutable) by every cell
  // built from the same plan. A cell built by a placenta carries its bud's plan (the zygote: the
  // budding cell's plan copied once with entropy when the bud started); a gen-0 cell the genome
  // its seeds made (finalizeSpawn); a cell of a body spawned from a genome that genome; a fused
  // body's cells keep their own (D259: C carries both plans). When the cell starts a bud, the bud's plan is a copy of this one
  // (OrganismParthenogenesis.cpp, budGenome). Nothing that happens to the body reaches it (D53).
  // Empty only for a cell assembled by hand outside those paths (tests): its body is read as its
  // plan when one of its cells first fruits.
  std::shared_ptr<const Genome> plan;
  std::uint64_t ledgerStructureIn = 0;   // booked when built (or endowed; graft-era field)
  std::uint64_t ledgerStructureOut = 0;  // released at deletion (graft-era: left with a graft)

  // Prior-tick store bytes for Black Queen equilibrium (stop sharing while draining).
  std::size_t storeBytesPriorTick = 0;
  // Telemetry: cumulative energon bytes delivered into this node by axon conveyance.
  std::uint64_t conveyInBytesTotal = 0;


  // The read head (Paul 2026-12-24): the placenta's organ, there while it carries a bud (made with
  // the placenta, gone when the bud ends: birth, a colony, or any early release). Priced as a seed
  // sense (capacity::SpecialtySize::readHead).
  bool readHead = false;
};
// The placenta, dead or alive (NeuronType::Placenta).
inline bool isPlacenta(const SkeletonNode& node) { return node.neuron == NeuronType::Placenta; }



// A kinematic edge: a derived view of the bones on one pair of cells (2026-11-26, axon bones).
// Bones live on the axons (NeuralAxon::bone*); there is no separate bone list. One edge per pair
// of cells joined by at least one axon whose both ends are in the body, in either direction:
// its rest length and bind direction are the means over every axon on the pair (D52, the bundle
// averaged). Built by sim/AxonBones.cpp and cached on the organism (Organism::skeletonLinks).
// Kinematic fields mirror engine::core::kinematics::KinematicBone for FK solvers.

struct SkeletonLink {

  std::uint32_t parentNodeId = 0;

  std::uint32_t childNodeId = 0;

  // Mean rest length of the pair's bones.
  float restLength = 0.0f;

  // Mean bind direction parent -> child in the body's link frame (linkFrameYaw + mean offset).
  float jointAngle = 0.0f;

  // Any of the pair's bones is a muscle (the joint follows the fibre bundle).
  bool muscleBundle = false;

  // Axons (bones) on the pair, either direction.
  int axonCount = 0;

  // The edge is one of the kinematic tree's (the articulated solver's) edges; the others close a
  // loop and are not held (see AxonBones.hpp).
  bool inTree = false;

};



namespace build {

struct PartsLibrary;  // BuildProgram.hpp

// The builder head (D173; BuildProgram.hpp has the machine that moves it). Defined here because a
// bud carries its head between ticks (BudState::builder).
struct BuildHead {
  std::uint32_t cursor = 0;
  std::uint8_t pointer = 0;
  bool flag = false;
  std::map<int, int> loopMarks;  // LOOP instruction index -> turns left
  int pc = 0;
};

// What a builder head's run keeps between ticks (D173 ruling 2: one instruction a tick; D177: the
// program replaces the old builder): the head, the planned lengths of the cells it built as built
// (their phenotype: setters change these, never the plan), and its counts. Machine state, not
// genes (the head is world physics, as a ribosome is).
struct MachineState {
  bool started = false;
  BuildHead head;
  std::map<std::uint32_t, std::vector<float>> lengths;
  int executed = 0;  // instructions executed (the serial the cost draws fork by)
  int fizzled = 0;
  int waits = 0;
  int roomWaits = 0;  // D208: a GROW waited for room
  // D213: the axon the last WIRE started, holding the head on that WIRE until it is fully grown
  // (0: none), and the ticks the head has waited so (growth waits).
  std::uint32_t wireHoldAxon = 0;
  int growthWaits = 0;
  bool halted = false;
  bool birth = false;
  // A reading for reports only (D211: the birth score's launch checks; the machine never reads
  // them): the index of the last executed instruction (-1: none yet) and, when it was a test, its
  // own reading with its NOT applied, before the flag combines it by IF, AND or OR.
  int lastPc = -1;
  bool lastTestRead = false;
  // And what it built (D211 rev, Paul 2026-12-07: plan progress counts what is built): a GROW's
  // new cell and its joining axon, a WIRE's axon (ids in this body; 0: none, or not a GROW/WIRE,
  // or it fizzled).
  std::uint32_t lastCell = 0;
  std::uint32_t lastAxon = 0;
};

}  // namespace build

// A bud in gestation (budding reproduction v1). The bud is part of the parent's body: the
// placenta (a cell of its own type, NeuronType::Placenta) hangs off the hub on a cord, and the child's cells are
// built by the placenta's builder head running the bud's program, one instruction a tick (D173,
// D177, 2026-12-04; until then the old builder placed one plan step at a time in build order).
struct BudState {
  std::uint32_t hubNodeId = 0;
  std::uint32_t placentaNodeId = 0;
  // Placenta on the mother (Paul 2026-12-19):
  //   hub ─ join ─ placenta ══ cord ══ the child's first cell (its mouth)
  // The join (hub -> placenta) by its axon id: a bone plus an axon fixed at one cell width
  // (kWorldCellSize, touching), paid by the hub; it can shear, which ends the pregnancy (D257).
  std::uint32_t joinAxonId = 0;
  // The cord (placenta -> the child's first cell) by its axon id: the axon of the first GROW off the
  // placenta (the feed recipe), paid by the placenta (the sender, D86). 0 until that cell is grown.
  // Once set, a cord no longer joining the placenta to that cell (sheared, withered, or open at a
  // dead cell) is a torn cord: the child is released early (releaseBud, ruling 2).
  std::uint32_t cordAxonId = 0;
  std::uint64_t startTick = 0;
  Genome genome;
  // Per morphology locus (same index): the node id the built cell has in this body (0 = not
  // built yet). Cells are built in the genome's build order (genome.fruiting.buildOrder), each
  // with its locus's starting-store gene.
  std::vector<std::uint32_t> builtNodeIds;
  // Index of the next step in the build order (== its size when the plan is complete).
  std::size_t nextStep = 0;
  // The placenta's planned feed socket (build plans, D71; GrowthPlacement.hpp:
  // plannedPlacentaSockets): the socket of the placenta its one feed axon, into the child's first
  // cell (D89, 2026-11-27), occupies, a junction from the moment the placenta is built (kNoSocket:
  // not planned, seated where the axon lands). Since 2026-12-19 that axon is the cord. The
  // placenta counts from its join to the mother (D98: its socket 0): seed socket 1 of 2 (2026-12-24).
  std::uint8_t placentaFeedSocket = kNoSocket;
  // The copy this bud was made from could not seat a new cell (D67: no socket with room; the
  // duplication fails and the bud dies, D99, Q24, Paul 2026-11-28). Such a bud is released unborn
  // in the next reproduction pass. Bookkeeping, not a gene.
  bool unseatedCell = false;
  // The bud's plan (D123): its genome, shared by every cell its placenta builds (and the placenta).
  std::shared_ptr<const Genome> plan;
  // The placenta's builder head on this bud (D173, D177): its state between ticks, and the parts
  // library it reads (the bud's genome's recipes, made once when the placenta is built).
  build::MachineState builder;
  std::shared_ptr<const build::PartsLibrary> library;
  // The read head's decay molecule (Paul 2026-12-24): the bytes left of its strand, held in the
  // placenta's structure (build::decayHeadStrand). kNoHeadStrand: it has none, no timeout.
  std::int32_t headStrand = kNoHeadStrand;
};

// A bud sac (push v2, D57, 2026-11-26): what a cell has pushed into one of its empty bud sites
// (socket types, D71, 2026-11-27: the only socket type a sac forms on).
// It is placenta tissue being laid down (D146, `built`) and loose bytes (`store`), not a cell yet.
// When it holds the placenta's build cost the placenta, its join axon and the join bone are built
// at that socket from it, and the rest becomes the placenta's store. A sac
// left unfed for the organism's forgetting time, or whose socket is no longer empty or whose cell
// is gone, decays: its contents go to the field less the world entropy rate.
struct BudSac {
  std::uint32_t cellId = 0;
  std::uint8_t socket = 0;
  std::vector<std::uint8_t> store;
  // D146 (Paul 2026-11-30): the placenta tissue laid down so far, in units. Bytes pushed in are
  // laid down as they arrive (less the conversion's entropy share) until it reaches the
  // placenta's price (placentaBuildBytes); it is structure: it does not leak, and it pays the
  // placenta's upkeep x the fraction built, first from that tick's inflow into the sac, the rest
  // from itself (it digests itself; Paul 2026-11-30, B with resorption): the budding cell is not
  // charged. `store` holds only the loose, unbuilt bytes, which leak (D70).
  std::uint64_t built = 0;
  std::uint64_t startTick = 0;
  std::uint64_t lastFedTick = 0;
};

// What leaves a body into the water through its sockets (D70, D71, D73, D74, D101-D103, D107;
// 2026-11-29), from the push (stem::push) until the tick's emission phase puts it there
// (stem::releaseEmissions, CellPopulation::tick, right after the push). Costs are not here: they
// are entropy the moment they are paid (Organism::ledgerEntropy). Until it is released a parcel's
// units count as the body's energy (stem::organismEnergy), so the ledger balances at every point.
enum class EmissionKind : std::uint8_t {
  Tape = 0,       // a vent's tape at its socket (D73): `tape` holds the bytes, their value the units'
  Bleed = 1,      // an open axon's tape at its tip (D101, D102), as a vent's
  SacLeak = 2,    // a leaky sac's 3% at its socket (D70): plain energon (releaseUnitsToFieldAt)
  Flagellum = 3,  // a flagellum's stroke (D74, D103): `work` units, already entropy; thrust if wet
};

struct EmissionParcel {
  EmissionKind kind = EmissionKind::Tape;
  std::uint32_t nodeId = 0;      // the cell it leaves
  std::uint8_t socket = 0xFFu;   // the socket it leaves by
  std::uint32_t axonId = 0;      // Bleed: the open axon it leaves by (its poop's strand key)
  float x = 0.0f;                // where it enters the water (fixed when booked)
  float y = 0.0f;
  float z = 0.0f;
  float yaw = 0.0f;              // world direction out of the socket (or along the open axon)
  std::uint64_t units = 0;       // energy held, in storage units (0 for a flagellum's stroke)
  std::uint64_t work = 0;        // a flagellum's units, spent as work (entropy, booked at the push)
  std::vector<std::uint8_t> tape;  // Tape, Bleed: the bytes in order; their sum is the value
};

struct ColonyAxon {

  std::uint32_t targetOrganismId = 0;

  float trust = 1.0f;

};



// How an organism began (D129, Paul 2026-11-29).
enum class OrganismOrigin : std::uint8_t {
  Gen0 = 0,              // seeded by the world
  Birth = 1,             // a bud released (releaseBud)
  Split = 2,             // a piece of a body that fell apart (disposal, a shear or prune)
  ColonySeparation = 3,  // a piece of a colony whose placenta died (D45)
  Fusion = 4,            // two bodies joined by a loose axon's tip docking (HGT is fusion, D259)
};

class Organism {

public:

  std::uint32_t id = 0;

  std::uint64_t createdAtTick = 0;

  // Its origin (D129): any split ends the old id (every piece, the root's included, is a new
  // organism); each new organism records the organism it came from (0 for gen-0), how, and the
  // tick. Not genes. A fusion (D259) has two parents: parentOrganismId is the body whose loose
  // axon docked, fusionParentOrganismId the body it docked into (0 for every other origin).
  std::uint32_t parentOrganismId = 0;
  std::uint32_t fusionParentOrganismId = 0;
  // Pedigree (D263; bookkeeping only, not in the world-state hash): for a child (origin Birth, born
  // or released early) the creature that originally owned the budding computer, the
  // lineageOrganismId of its bud's hub cell. A colony or a split piece is never a parent in its own
  // right: a fused body's bud is credited to A or B, whichever computer budded. 0 for every other
  // origin. parentOrganismId stays the body the child left.
  std::uint32_t pedigreeParentOrganismId = 0;
  OrganismOrigin origin = OrganismOrigin::Gen0;
  std::uint64_t originTick = 0;

  std::uint32_t rootNodeId = 0;

  std::vector<SkeletonNode> nodes;

  // Every axon is also a bone (sim/AxonBones.hpp): the body is one graph.
  std::vector<NeuralAxon> neuralAxons;

  // The kinematic tree's edges (one per pair of cells, the means of the pair's bones), derived
  // from the axons and cached; the order is the order of each pair's first axon. These are the
  // bones the articulated solver holds.
  const std::vector<SkeletonLink>& skeletonLinks() const;
  // Every pair edge: the tree's and the ones that close a loop (inTree false), same order.
  const std::vector<SkeletonLink>& bonePairs() const;

  std::vector<ColonyAxon> colonyAxons;

  bool landAdjacent = false;

  bool alive = true;

  float heading = 0.0f;

  // (The organism-level perceptor range senseRadiusFactor was retired 2026-11-27, D94: the range
  // is the per-cell sense-cone gene SkeletonNode::senseConeRangeFactor.)
  // Heritable run-and-tumble phenotype (Berg analogue; jittered at spawn / reproduction).
  float tumbleRateFactor = kDefaultTumbleRateFactor;
  float tumbleTurnFactor = kDefaultTumbleTurnFactor;
  // Signed bias: -1 prefers left tumbles, +1 prefers right (0 = fair coin).
  float tumbleChiralityBias = kDefaultTumbleChiralityBias;
  // Heritable handedness of the body's geometry (D67; Genome.hpp): socket ties and the socket
  // search of a new locus. Gen-0 seed right; not steering (that is tumbleChiralityBias).
  Handedness handedness = Handedness::Right;
  // Heritable mitochondrial wallet nominal caps (± jitter at spawn / reproduction).
  float peripheralStoreCapFactor = kDefaultPeripheralStoreCapFactor;
  float hubStoreCapFactor = kDefaultHubStoreCapFactor;
  // Retired gene (D162): the perceptor's light vs cone-food mix, organism-wide. Never read since
  // D165 (the per-cell weights it seeded gave way to the sense thresholds); it is still drawn at
  // spawn, copied, jittered and written with the genome only because the genome file's field list
  // (GenomeIO) carries it (removal pending, 2026-12-02).
  float perceptorLightWeight = kPerceptorLightWeightSeed;


  // Proprioception (A neuron / pre-P): did the last stroke move us?
  float lastDisplacement = 0.0f;
  float lastIntendedThrust = 0.0f;
  float lastMechanicalThrust = 0.0f;
  float lastTranslationEntropyLoss = 0.0f;
  std::uint32_t lastStrokeBytesPaid = 0;
  float lastMouthBiteDrive = 0.0f;
  bool lastMouthFeedSuppressed = false;
  bool lastMouthHadFoodContact = false;
  // Telemetry: the strongest passive taste reading of any cell this tick.
  float lastTasteSalience = 0.0f;
  bool lastInWater = false;
  float lastTideDelta = 0.0f;
  bool lastStrokePaid = false;
  bool lastTumbled = false;

  // R1 parthenogenesis telemetry (inspector / research).
  std::uint32_t lastParthenogenesisBytesSpent = 0;
  bool lastParthenogenesisSpawned = false;
  std::uint32_t offspringSpawnedCount = 0;
  std::uint64_t parthenogenesisCelebrationStartTick = 0;
  float parthenogenesisBirthHeading = 0.0f;
  bool disableTideAdvection = false;
  // Nursery harness: no flagellum thrust (its units are still spent, D74) so babies graze in place.
  bool disableNurseryLocomotion = false;
  // Nursery / chemotaxis harness: skip terrain boundary dry threat scans (scanBlocks).
  bool disableTerrainThreatScan = false;
  std::uint64_t lastParthenogenesisSuccessTick = 0;

  // Heritable stem assembly: locus inventory + hub bind records (see docs/WORLD-BINDING-GRAMMAR.md).
  StemAssemblyPlan stemAssembly;

  // Mirror of the primary perceptor's receptor (inspector / debug). D202: its signal's senses on
  // (bit s: sense s above threshold).
  std::uint8_t lastPerceptConfidence = 0;
  std::uint8_t lastPerceptDiurnalConfidence = 0;
  float lastPerceptSunIntensity = 0.0f;
  float lastPerceptIntensity = 0.0f;
  // Since D94 the perceptor senses every tick and pays by upkeep (tasteUpkeepPaidTotal):
  // lastPerceptScanPaid is true when a live perceptor sensed, lastPerceptBytesPaid stays 0.
  bool lastPerceptScanPaid = false;
  std::uint32_t lastPerceptBytesPaid = 0;

  std::uint32_t computerNodeId = 0;

  // --- Generic stem-cell core genes (heritable, per organism) ---
  float eligibilityTicks = 32.0f;
  float forgetTicks = 1800.0f;
  // --- Budding (heritable, per organism) ---
  // Fruiting factory genes (D33): cord, placenta and build order (ids here are node ids).
  FruitingGenes fruiting;
  // Buds in gestation (attached to this body), each on its own socket of its hub cell (push v2:
  // any cell type; one bud per socket, the sac being the clock).
  std::vector<BudState> buds;
  // Bud sacs being filled by pushes into empty sockets (push v2, D57).
  std::vector<BudSac> sacs;
  // Body frame the bones' joint angles were written in (set when the body is laid out); the
  // genome stores bone angles relative to it.
  float linkFrameYaw = 0.0f;
  // Cumulative entropy (storage units, D107) of this organism: hop loss, mastication, costs.
  std::uint64_t ledgerEntropy = 0;
  // Cumulative storage units this organism returned to the field (cell death releases, and
  // structural mass released when tissue is deleted).
  std::uint64_t ledgerReleasedToField = 0;
  // Emissions on their way into the water (left a store in the push, released by the tick's
  // emission phase; held energy of the body until then).
  std::vector<EmissionParcel> emissions;
  // Flagellum thrust (D74) and emission recoil (D239) queued by the emission phase for the next body
  // step: each an impulse at a cell (summed in translation, each with its own lever in the turn).
  struct QueuedImpulse {
    std::uint32_t nodeId = 0;
    float x = 0.0f;
    float z = 0.0f;
  };
  std::vector<QueuedImpulse> queuedImpulses;
  // Telemetry of the last emission phase: units driven into flagella, the thrust impulse queued,
  // free blobs the wake parcels carried, units vented as tape, bled at open tips, leaked by sacs,
  // and the entropy of the emission dial (vents and bleeds).
  std::uint64_t lastFlagellumUnits = 0;
  float lastThrustImpulse = 0.0f;
  // The recoil queued by the last emission phase (D239), the sum of its magnitudes
  // (stem::ventTapeRecoil of each wet emission's bytes), in the units of lastThrustImpulse: the
  // vents', the open axons' bleeds', the sacs' leaks'.
  float lastVentRecoil = 0.0f;
  float lastBleedRecoil = 0.0f;
  float lastSacLeakRecoil = 0.0f;
  // The strands' pull in the last strand pass (poop, stem::tendStrands; applied that tick, split
  // by drag, QA9 B1), the sum of the tether forces' magnitudes, in the units of lastThrustImpulse.
  float lastStrandPull = 0.0f;
  int lastWakeParcelBlobs = 0;
  std::uint64_t lastVentedUnits = 0;
  std::uint64_t lastBledUnits = 0;
  std::uint64_t lastSacLeakUnits = 0;
  // Telemetry (D236): units refunded into this body's stores by withering axons, after the hop
  // loss: cumulative, and in the last deletion pass.
  std::uint64_t retractRefundTotal = 0;
  std::uint64_t lastRetractRefund = 0;
  // World ledger inflows (D55, 2026-11-26). Gen-0 endowment: the stores its factory placed plus
  // the structural mass of its cells (finalizeSpawn). From the field: the gross units its mouths
  // took from the field (what a bite yields before its mastication cost). A body made inside the
  // world (a child, a piece that split off) starts both at zero: its energy came from its parent.
  std::uint64_t ledgerEndowment = 0;
  std::uint64_t ledgerFromField = 0;

  // Articulated-body dynamics (engine E1/E2 — impulse at A, muscle PD flex).
  engine::core::kinematics::ArticulatedBodyState bodyDynamics;
  float pendingImpulseX = 0.0f;
  float pendingImpulseZ = 0.0f;
  std::uint32_t pendingImpulseNodeId = 0;
  float lastTideVelX = 0.0f;
  float lastTideVelZ = 0.0f;
  // Each cell's own current this tick, by index into nodes (0 for a dry cell; D97), for the
  // body step's per-cell drag. lastTideVelX/Z is their mean over every cell (the resultant).
  std::vector<float> nodeTideVelX;
  std::vector<float> nodeTideVelZ;

  // Reused by syncKinematicsPose when it immediately follows updateKinematics (one build/tick).
  engine::core::kinematics::KinematicSkeleton kinematicsSkeletonScratch_;
  bool kinematicsSkeletonScratchValid_ = false;
  bool kinematicsBirthApplied_ = false;
  // Root of the skeleton the joint state (bodyDynamics) was last written against; 0 = none yet.
  std::uint32_t kinematicStateRootId_ = 0;
  // The skeleton lost nodes since the joint state was written (dead-cell deletion): the next body
  // step measures the joint state from where the cells are (as on a root change), not by index.
  bool kinematicStateStale_ = false;
  // Fingerprint of the skeleton the joint state was last written against (its node set, tree
  // edges and edge rest lengths: kinematicSkeletonGraphKey). When it changes (a fusion, a build
  // step, an internal dock, a prune, a deletion or a split changed the bone graph), the next body
  // step re-measures the joint state from the pose, as on a root change (2026-11-27). Before, the
  // state was zeroed only when the joint count changed, and kept by index otherwise.
  std::uint64_t kinematicStateGraphKey_ = 0;
  bool kinematicStateGraphKeyValid_ = false;
  // Cache of the derived bone graph (skeletonLinks / bonePairs), keyed by a fingerprint of the
  // axons, the node ids and the link frame.
  mutable std::uint64_t boneGraphKey_ = 0;
  mutable bool boneGraphValid_ = false;
  mutable std::vector<SkeletonLink> boneGraphPairs_;
  mutable std::vector<SkeletonLink> boneGraphTree_;

  SkeletonNode* findNode(std::uint32_t nodeId);

  const SkeletonNode* findNode(std::uint32_t nodeId) const;

  // The first axon from src to dst. Twins share a pair, so this answers only "is there one";
  // code that acts on one wire holds its id (findNeuralAxonById).
  NeuralAxon* findNeuralAxon(std::uint32_t srcNodeId, std::uint32_t dstNodeId);

  const NeuralAxon* findNeuralAxon(std::uint32_t srcNodeId, std::uint32_t dstNodeId) const;

  // Axon identity (twins are distinct wires).
  NeuralAxon* findNeuralAxonById(std::uint32_t axonId);
  const NeuralAxon* findNeuralAxonById(std::uint32_t axonId) const;
  // Append an axon under a fresh id of this body (whatever id it carried) and return it.
  NeuralAxon& addNeuralAxon(NeuralAxon axon);
  // Give a fresh id to every axon without one, or whose id an earlier axon in the list already
  // holds (an axon copied in directly). Idempotent once ids are unique.
  void ensureUniqueAxonIds();
  // Highest axon id handed out in this body.
  std::uint32_t lastAxonId = 0;
  // A node id no node and no axon end of this body uses (one above the highest). A deleted
  // cell's id stays on its dangling axons as their open end, so it is never handed out again
  // while one of them holds it.
  std::uint32_t freshNodeId() const;



  float rootWorldX() const;

  float rootWorldY() const;

  float rootWorldZ() const;



  void updateKinematics(const BarrenWorld& world, float cellSize, float heightScale);

  // FK-only pass from current bodyDynamics joint state (after clamp / pose edits).
  void syncKinematicsPose(const BarrenWorld& world, float cellSize, float heightScale);

  // The cells stay where they are and become the body's pose: root yaw and joint state are
  // measured from their world positions (no FK, no layout). Body velocities start at rest.
  void adoptKinematicStateFromWorldPose(const BarrenWorld& world, float cellSize,
                                        float heightScale);

  // Render-only: FK from bodyDynamics without mutating sim node positions.
  using RenderNodePoseMap = std::unordered_map<std::uint32_t, std::array<float, 3>>;
  bool sampleArticulatedRenderPoses(const BarrenWorld& world, float cellSize, float heightScale,
                                    RenderNodePoseMap& outPoses) const;

  // True when updateKinematics runs articulated dynamics (not static FK-only).
  bool usesArticulatedLocomotion() const;

  // Clamp root to world bounds; articulated bodies propagate delta without FK reset.
  void finalizeKinematicsBoundary(const BarrenWorld& world, float cellSize, float heightScale,
                                  float halfExtent);




  int mouthCount() const;
  int perceptorCount() const;
  int actuatorCount() const;

  bool hasMouthNeurons() const;
  bool hasPerceptorNeurons() const;
  bool hasActuatorNeurons() const;
  bool hasLiveActuatorNeurons() const;
  bool hasLiveFunctionalNeurons() const;
  bool isCamper() const;

  bool hasNeuralAxons() const;

  // Single spawn hook: developmental axon trust + skeleton jitter (once per parameter).
  // At the world's entropy rate (D138): every jitter of the spawn is chaosJitterRate of it.
  void finalizeSpawn(float entropyRate, Rng& rng);
  // The gen-0 endowment of structure (D55, D117): the structure a placenta would have booked
  // building the same body (each cell's step cost and gape, each axon's length price, each build
  // step's bone), booked as endowment (Organism.cpp). The last step of
  // finalizeSpawn, and the only one a body spawned from a loaded genome takes (its genes are the
  // genome's; spawnOrganismFromGenome, StemBinding.hpp). No draws.
  void endowGen0Structure(float entropyRate);

  // Remove neural edges whose trust has degraded fully to zero (structural pruning).
  void pruneNeuralAxons();

  bool allLocalStoresEmpty() const;

  std::size_t totalFuelBytes() const;

};



Organism makeUndifferentiatedOrganism(std::uint32_t id, float wx, float wz, float wy,

                                      std::size_t storageBytes, std::uint64_t createdAtTick);

Organism makeActuatorOrganism(std::uint32_t id, float wx, float wz, float wy,
                              std::size_t storageBytes, std::uint64_t createdAtTick);

Organism makeCamperOrganism(std::uint32_t id, float wx, float wz, float wy, std::size_t storageBytes,
                             std::uint64_t createdAtTick, float boneLength,
                             float spawnWorldYaw = 0.0f);

void ensureCampDevelopmentalAxons(Organism& organism);

// Pedigree (D263; bookkeeping only, no draws, nothing the simulation reads). The creature a cell of
// `organism` was originally made for: its lineageOrganismId, or (0, unknown) the organism's own id;
// a cell of a bud in gestation (its placenta or a cell it built) with none is its hub's.
std::uint32_t cellLineageOrganismId(const Organism& organism, const SkeletonNode& node);
// Writes that into every cell of `organism` that has none (lineageOrganismId 0). Run by the
// identity pass (seeding and each tick's end) and by fusion and split before the old id ends.
void stampCellLineage(Organism& organism);

// PMCCAM chain: two computers sharing one hub, for multi-C pattern/dispatch tests.
Organism makeDualComputerCampOrganism(std::uint32_t id, float wx, float wz, float wy,
                                      std::size_t storageBytes, std::uint64_t createdAtTick,
                                      float boneLength);

// Random chain mutant: 4–8 CAMP-class neurons, neighbour wiring, non-canonical topology.
Organism makeRandomCampMutant(std::uint32_t id, float wx, float wz, float wy,
                              std::size_t storageBytes, std::uint64_t createdAtTick,
                              float boneLength, std::uint64_t mutantSeed);

Organism makeStarMouthOrganism(std::uint32_t id, float wx, float wz, float wy,
                               std::size_t storageBytes, std::uint64_t createdAtTick,
                               int mouthCount, float boneLength);

bool organismLandAdjacent(const BarrenWorld& world, float wx, float wz, float cellSize);

// Steric exclusion between bodies (world physics, docs/KINEMATICS.md, sim/CollisionRules.hpp):
// no two cells of different organisms closer than one cell diameter (the world cell size),
// centre to centre, and (2026-11-26, axon bones) no bone of one through a cell or a bone of
// another: every bone is a capsule of radius kBoneColliderRadius (AxonBones.hpp). Energon is not
// a body. Runs once per tick after every body has moved; each body's own colliders are kept
// apart inside its body step (ArticulatedStepParams). Detection is continuous over the tick's
// motion (from capturePopulationStartPose), so two bodies cannot pass through each other within
// one tick: bodies that would cross are moved along their paths in sub-steps of at most half the
// smallest mean radius (rA + rB) / 2 of a pair that would cross, excluded at each. A contact shoves the two
// bodies as wholes (shared by cell count), so it never changes a body's shape.
// Simultaneous (2026-11-28, like the push, D11): every response of a sweep is computed from the
// same pose and they are applied together, so the result does not depend on the order of the
// population, of a body's cells or bones, or of the contact list. The colliders are built in an
// order derived from what they are (organism id, then node / axon ids), so the sums are the same
// to the bit whatever the input order.
struct PopulationStericScratch {
  // Start-of-tick positions, by organism (capturePopulationStartPose): every node, and the free
  // tip of every bone that has one.
  struct BodyStart {
    std::uint32_t organismId = 0;
    std::uint32_t offset = 0;
    std::uint32_t count = 0;
    std::uint32_t tipOffset = 0;
    std::uint32_t tipCount = 0;
  };
  std::vector<BodyStart> bodyStarts;
  std::vector<std::uint32_t> startNodeId;
  std::vector<float> startX;
  std::vector<float> startZ;
  std::vector<std::uint32_t> startTipAxonId;
  std::vector<float> startTipX;
  std::vector<float> startTipZ;
  bool hasStart = false;

  // A point of a body this tick: a cell's centre or a bone's free tip. Its path is start -> end;
  // worldX / worldZ is where it is at the current sub-step.
  struct Point {
    float worldX = 0.0f;
    float worldZ = 0.0f;
    float startX = 0.0f;
    float startZ = 0.0f;
    float endX = 0.0f;
    float endZ = 0.0f;
    float alongX = 0.0f;  // where its path puts it at the current sub-step (before any shove)
    float alongZ = 0.0f;
    std::uint32_t body = 0;  // the body's rank by organism id (bodyOrganism maps it back)
    SkeletonNode* node = nullptr;
    NeuralAxon* tip = nullptr;
  };
  std::vector<Point> points;
  // Per collider: its point (a circle) or its two end points (a capsule).
  std::vector<std::uint32_t> colliderPointA;
  std::vector<std::uint32_t> colliderPointB;
  std::vector<engine::core::collision::Collider> colliders;  // each shape's path this tick
  std::vector<engine::core::collision::Collider> atPose;     // where the shapes are, a sub-step
  engine::core::collision::ContactScratch contacts;
  // Bodies by rank (the live organisms sorted by id): body rank -> index into the population.
  std::vector<std::uint32_t> bodyOrganism;
  std::vector<std::uint32_t> bodyPointBegin;  // by body: its points are contiguous
  std::vector<std::uint32_t> bodyPointEnd;
  std::vector<float> bodyCells;  // by body: its cell count (its mass in a shove)
  std::vector<bool> meets;  // by body: would cross another body this tick (sub-stepped)
  std::vector<float> shoveX;  // by body: rigid shove so far this tick
  std::vector<float> shoveZ;
  std::vector<float> stepX;  // by body: this sweep's shove (all responses from one pose)
  std::vector<float> stepZ;
  std::vector<bool> touched;
  // One sweep's responses, one per pair of bodies in contact (its deepest contact).
  struct PairResponse {
    std::uint32_t bodyA = 0;  // bodyA < bodyB (ranks)
    std::uint32_t bodyB = 0;
    float normalX = 0.0f;  // from A to B
    float normalZ = 0.0f;
    float correction = 0.0f;
  };
  std::vector<PairResponse> responses;
  // Output, by index into the population: the rigid shove the pass gave each organism this tick
  // (0 for one it did not move).
  std::vector<float> organismShoveX;
  std::vector<float> organismShoveZ;
};

struct PopulationStericReport {
  std::size_t contactPairs = 0;
  // Contacts first met during the tick's motion (toi > 0): crossings the end pose alone would
  // have missed or put on the wrong side.
  std::size_t sweptContacts = 0;
  // Of those, contacts whose end pose is more than half the two radii deep along their normal
  // (a radius, for two cells): the end pose alone would resolve them from the wrong side or not
  // at all (they are sub-stepped).
  std::size_t crossings = 0;
  // Sub-steps the pass took (1 = the end pose only).
  int substeps = 0;
  int bodiesMoved = 0;
};

// Record every node's position (and every free bone tip's) at the start of the tick (before any
// body moves), for the continuous cross-body test. Without it the pass tests the end pose only.
void capturePopulationStartPose(const std::vector<Organism>& population,
                                PopulationStericScratch& scratch);

PopulationStericReport resolvePopulationStericExclusion(std::vector<Organism>& population,
                                                        const BarrenWorld& world, float cellSize,
                                                        float heightScale,
                                                        PopulationStericScratch& scratch);



}  // namespace evolab

