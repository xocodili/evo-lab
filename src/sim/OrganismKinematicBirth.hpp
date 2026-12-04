#pragma once

#include "sim/Organism.hpp"

namespace evolab {

class BarrenWorld;

// Apply local stem records → world link joint angles for a spawn/root yaw.
void reconcileLinkJointAnglesFromSpawnYaw(Organism& organism, float spawnWorldYaw);

// Expand collapsed spawn stacks into rest-length chain / hub layout (XZ; Y unchanged).
void layoutNodesFromSkeletonLinks(Organism& organism);

// Birth pose: bodyDynamics seed, link reconcile, node layout, rest FK (no dynamics step).
// A body built from its genome where the genome places its cells (D187, D185: it carries a plan and
// its cells are not all on one spot; gen-0 and genome-file spawns built as if born, and the factory
// of a genome with no program, which places them by plannedLayout) is posed as a born child is
// (releaseBud): its cells stay where they were built,
// turned rigidly about its root from its link frame to `spawnWorldYaw`, and its kinematic state is
// measured from that pose (adoptKinematicStateFromWorldPose). Since D185 its loop-closing bones
// run along their sockets, so its tree's rest directions need not agree with where its cells are;
// a re-layout from them would move its cells off its bones' lengths.
void initializeArticulatedSpawnPose(Organism& organism, const BarrenWorld& world, float cellSize,
                                    float heightScale, float spawnWorldYaw);

}  // namespace evolab
