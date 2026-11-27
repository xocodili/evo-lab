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
// (J junction, V vent, B bud site, F flagellum; socket 0..7):
//   M (locus 1)  V V V J J J V V   C 3, A 4, P 5
//   A (locus 2)  J J V V F V V J   M 0, C 1, flagellum 4, P 7
//   P (locus 3)  V J J J V V V V   M 1, C 2, A 3
//   C (locus 4)  V V B V V J J J   bud site 2 (kComputerBudSiteSocketSeed), A 5, P 6, M 7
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
Organism assembleOrganismFromGenome(const Genome& genome, std::uint32_t id, float wx, float wz,
                                    float wy, std::size_t storageBytes,
                                    std::uint64_t createdAtTick, float heading);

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
