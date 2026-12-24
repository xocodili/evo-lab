#include "sim/Identity.hpp"

#include "sim/Genome.hpp"
#include "sim/Organism.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <vector>

namespace evolab {

void stampIdentities(std::vector<Organism>& population, IdentityCounters& counters) {
  // The organisms in id order (ids are unique in a world), whatever the list order.
  std::vector<Organism*> order;
  order.reserve(population.size());
  for (Organism& organism : population) {
    order.push_back(&organism);
  }
  std::sort(order.begin(), order.end(),
            [](const Organism* a, const Organism* b) { return a->id < b->id; });

  // Plans: a stamped one moves the counter past its id (a loaded plan keeps its id); an
  // unstamped one gets the next id, in the order its holders are met (organism id, then its
  // cells by node id, then its buds), and every holder is pointed at the stamped copy.
  std::map<const Genome*, std::shared_ptr<const Genome>> stamped;
  const auto stampPlan = [&](const std::shared_ptr<const Genome>& plan) {
    if (plan == nullptr) {
      return;
    }
    if (plan->lineage.planId != 0) {
      counters.nextPlanId = std::max(counters.nextPlanId, plan->lineage.planId + 1);
      return;
    }
    if (stamped.count(plan.get()) == 0) {
      auto copy = std::make_shared<Genome>(*plan);
      copy->lineage.planId = counters.nextPlanId++;
      stamped[plan.get()] = std::move(copy);
    }
  };
  for (Organism* organism : order) {
    stampCellLineage(*organism);  // D263: pedigree, bookkeeping only (no draws, not hashed)
    std::vector<SkeletonNode*> nodes;
    for (SkeletonNode& node : organism->nodes) {
      nodes.push_back(&node);
    }
    std::sort(nodes.begin(), nodes.end(),
              [](const SkeletonNode* a, const SkeletonNode* b) { return a->id < b->id; });
    for (SkeletonNode* node : nodes) {
      if (node->uid == 0 && node->alive) {
        node->uid = counters.nextCellUid++;
      }
      stampPlan(node->plan);
    }
    std::vector<NeuralAxon*> axons;
    for (NeuralAxon& axon : organism->neuralAxons) {
      axons.push_back(&axon);
    }
    std::sort(axons.begin(), axons.end(),
              [](const NeuralAxon* a, const NeuralAxon* b) { return a->id < b->id; });
    for (NeuralAxon* axon : axons) {
      if (axon->uid == 0) {
        axon->uid = counters.nextAxonUid++;
      }
    }
    for (const BudState& bud : organism->buds) {
      stampPlan(bud.plan);
    }
  }
  if (stamped.empty()) {
    return;
  }
  const auto replace = [&](std::shared_ptr<const Genome>& plan) {
    if (plan == nullptr) {
      return;
    }
    const auto it = stamped.find(plan.get());
    if (it != stamped.end()) {
      plan = it->second;
    }
  };
  for (Organism& organism : population) {
    for (SkeletonNode& node : organism.nodes) {
      replace(node.plan);
    }
    for (BudState& bud : organism.buds) {
      replace(bud.plan);
      if (bud.plan != nullptr) {
        bud.genome.lineage = bud.plan->lineage;  // the bud's genome is its plan (D123)
      }
    }
  }
}

}  // namespace evolab
