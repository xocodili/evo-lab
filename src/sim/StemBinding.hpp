#pragma once

#include "sim/NeuronStem.hpp"
#include "sim/Chaos.hpp"
#include "sim/Genome.hpp"
#include "sim/Organism.hpp"
#include "sim/WorldBinding.hpp"

#include <cstdint>
#include <random>
#include <vector>

namespace evolab {

// Assembly plans and organism build — stem bind operator lives in NeuronStem.hpp.

// The gen-0 kite (D79, D81, D85; Paul, 2026-11-27). Four cells in a diamond, the body frame's
// forward (socket 0) at the mouth: M north, P west, C east, A south (sockets 0 = forward,
// k x 45 degrees, WorldBinding.hpp). Every pair is wired, one axon each way (12 axons, D81), and
// every axon is a bone at its socket's direction (AxonGenes): the four sides at `sideLength`
// (gen-0: nominalBoneLength of the world cell, 1.26) and the two diagonals M-A and P-C at
// sideLength x sqrt 2 (derived geometry, 1.78). Every bone is held (D79; AxonBones.hpp). Sockets
// (J junction, V vent, B bud site, F flagellum; socket 0..7), as authored in the body frame's
// count (socket k at k x 45 degrees from the body's forward, north -> east):
//   M (locus 1)  V V V J J J V V   C 3, A 4, P 5
//   A (locus 2)  J J V V F V V J   M 0, C 1, flagellum 4, P 7
//   P (locus 3)  V J J J V V V V   M 1, C 2, A 3
//   C (locus 4)  V V B V V J J J   bud site 2 (kComputerBudSiteSocketSeed), A 5, P 6, M 7
// The genome holds them in each cell's own count (D98, LocalFrames.hpp: socket 0 toward the cell
// it grows from, M's toward where its placenta would be, i.e. north; counted clockwise, north ->
// east, the gen-0 hand being right; 2026-11-28: clockwise runs right): the same directions,
//   M  V V V J J J V V   C 3, A 4, P 5          (frame: north)
//   A  J J V V F V V J   M 0, C 1, flagellum 4, P 7   (frame: north, toward M)
//   P  J J J V V V V V   M 0, C 1, A 2          (frame: north-east, toward M)
//   C  J V V B V V J J   M 0, bud site 3, A 6, P 7   (frame: north-west, toward M)
// and every bone as a turn from its source cell's socket 0.
// Build order (D85): M, A, P, C (locus ids 1..4: id 0 is "no cell" in the body code). By the
// build step's attach rule (planBuildAttach) M is the root, A hangs off M by the diagonal (its
// only built neighbour), P off M at M 5 and C off M at M 3; the other bonds close as loops. The
// four sides are muscles (as the torpedo's chain bones were), the diagonals passive. Every other
// gene is left at its default: the gen-0 per-cell, axon, organism and fruiting seeds are applied
// where the body is spawned (finalizeSpawn), as before.
Genome gen0KiteGenome(float sideLength = nominalBoneLength(kWorldCellSize));

// The assembly records of a genome's build plan: for each locus after the first in the build
// order, the bone a build step places it on with every earlier locus built (planBuildAttach): the
// built cell, the direction (a turn from the body frame) and the rest length. The gen-0 factory
// lays the body out along them and the spawn jitter draws on them (one record per placed cell).
StemAssemblyPlan assemblyPlanFromGenome(const Genome& genome);

// The gen-0 assembly plan: the kite's (assemblyPlanFromGenome(gen0KiteGenome())).
StemAssemblyPlan defaultCampStemAssemblyPlan();

// A gen-0 body from its genome (D59, factory path, 2026-11-27): one cell per locus (node id =
// locus id, its per-cell genes and socket types), one axon per axon gene (its genes, its bone, its
// sockets), the build order and factory genes, the assembly records of its build plan
// (assemblyPlanFromGenome), the mouth as root, the body frame at `heading`, every cell at
// (wx, wz, wy) until the spawn pose lays it out, and `storageBytes` water-filled across the
// cells. Not built by a placenta: see docs/RESEARCH-LOG.md 2026-11-27 (i) for what D59 still needs.
// D187 (2026-12-04): a genome with a program is built as if born by exactly the child's path
// (build::buildAsIfBorn: its first cell at (wx, wz, wy) facing `heading`, every cell under its
// locus id); one whose program gives no birth to a viable child gives no body (no cells). Only a
// genome with no program takes the factory above.
Organism assembleOrganismFromGenome(const Genome& genome, std::uint32_t id, float wx, float wz,
                                    float wy, std::size_t storageBytes,
                                    std::uint64_t createdAtTick, float heading);

// A body spawned from a loaded genome (D59, 2026-11-28: plans saved at the end of a run and
// reloaded to start the next), through the gen-0 path: the same factory
// (assembleOrganismFromGenome: cells, axons grown at the plan, the build plan's records, sockets)
// and the same world-given endowment (`storageBytes` water-filled across the cells, by the
// capacities of the genome's own organism genes; the structural mass of D55,
// Organism::endowGen0Structure). Unlike a gen-0 spawn nothing is seeded or jittered: every gene is
// the genome's (finalizeSpawn's seeds and spawn jitter are not applied), and every axon that grew
// to its target carries its own bone and socket genes (the factory's re-derivation from the plan
// records is for gen-0's spawn jitter). Its plan is a new plan (D129: plan ids are world-unique): it
// gets a fresh plan id when identities are stamped, with the genome's plan id as its parent plan
// id and the genome's generation. No draws. `entropyRate`: the world's (D138), which prices
// the endowed structure (its entropy-priced capacities). D187: with a program, as if born by the
// child's path, booked as it is built (endowAsIfBorn); no body (no cells) if it gives no birth.
Organism spawnOrganismFromGenome(const Genome& genome, std::uint32_t id, float wx, float wz,
                                 float wy, std::size_t storageBytes, std::uint64_t createdAtTick,
                                 float heading, float entropyRate);

// The gen-0 spawn jitter of a body built by its program (D185, D187, 2026-12-04; called by
// Organism::finalizeSpawn after it has jittered the assembly records' rest lengths, which are the
// program's build tree, D177): the carried plan takes each jittered tree length on both axon genes
// of that pair (the GROW's and its twin's), held to 6 decimals (D121); every other bonded pair's
// two genes take the distance the program then places its cells at (so the bones agree, as the
// records' straight lines did; measured on that plan's body built at the origin facing north, so
// the genes do not depend on the spawn site), held; and the body is built again by that plan as if born
// (assembleOrganismFromGenome) at its first cell's spot and its link frame. Its cells take the new
// positions and frames, its axons are the new ones (no structure booked yet); every other cell
// value (stores, genes) is kept. No draws. False if the body carries no program or the plan gives
// no birth (the body is left as it was).
bool rejitterProgramBody(Organism& organism);
// The gen-0 endowment of a body built by its program (D117, D187; called by finalizeSpawn in place
// of Organism::endowGen0Structure): the structure the as-if-born build of its carried plan books
// (build::buildAsIfBorn with endowAsIfBorn at `entropyRate`, on a scratch body: what a body spawned
// from that plan as a file books), added to its cells and axons and to its endowment. No draws.
// False (nothing booked) if it carries no program, or the scratch build is not this body's cells
// and axons.
bool endowProgramBodyAsIfBorn(Organism& organism, float entropyRate);

StemAssemblyPlan extractStemAssemblyPlan(const Organism& organism);

void assignStemAssemblyPlan(Organism& organism, StemAssemblyPlan plan);

void closeStemNeuralGraphAmongLoci(Organism& organism);

Organism assembleOrganismFromStemPlan(std::uint32_t id, float wx, float wz, float wy,
                                      std::size_t storageBytes, std::uint64_t createdAtTick,
                                      float boneLength, const StemAssemblyPlan& plan,
                                      float heading);

bool organismStemBindGeometryMatchesCamp(const Organism& organism, float headingToleranceRad =
                                                                               0.05f);

bool organismUsesStemBindRecords(const Organism& organism);

std::uint32_t stemBindStepCount(const Organism& organism);


}  // namespace evolab
