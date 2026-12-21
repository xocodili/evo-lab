#include "sim/MemoryAudit.hpp"

#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/Organism.hpp"
#include "sim/BuildProgram.hpp"

#if defined(__GLIBC__)
#include <malloc.h>
#endif

#include <map>
#include <unordered_set>
#include <unordered_map>
#include <vector>

namespace evolab {
namespace {

template <typename T>
std::size_t vec(const std::vector<T>& v) {
  return v.capacity() * sizeof(T);
}
std::size_t vec(const std::vector<bool>& v) { return v.capacity() / 8; }

// An unordered_map's buckets plus one heap node per entry (the node: the pair and its links).
template <typename K, typename V>
std::size_t umap(const std::unordered_map<K, V>& m) {
  return m.bucket_count() * sizeof(void*) + m.size() * (sizeof(std::pair<const K, V>) + 2 * sizeof(void*));
}

std::size_t genomeBytes(const Genome& g) {
  return vec(g.morphology.loci) + vec(g.morphology.binds) + vec(g.morphology.chains) + vec(g.loci) +
         vec(g.axons);
}

}  // namespace

// The population's private maps and scratch are read through this friend.
struct MemoryAuditAccess {
  static void population(const CellPopulation& c, MemoryAudit& a) {
    a.organisms += vec(c.organisms_);
    a.populationMaps += umap(c.rootCellOf_) + vec(c.preShove_) +
                        c.strandsScratch_.bucket_count() * sizeof(void*);
    for (const auto& [id, list] : c.strandsScratch_) {
      (void)id;
      a.populationMaps += sizeof(std::pair<const std::uint32_t, std::vector<std::size_t>>) +
                          2 * sizeof(void*) + vec(list);
    }
    const PopulationStericScratch& s = c.stericScratch_;
    a.stericScratch += vec(s.bodyStarts) + vec(s.startNodeId) + vec(s.startX) + vec(s.startZ) +
                       vec(s.startTipAxonId) + vec(s.startTipX) + vec(s.startTipZ) + vec(s.points) +
                       vec(s.colliderPointA) + vec(s.colliderPointB) + vec(s.colliders) +
                       vec(s.atPose) + vec(s.bodyOrganism) + vec(s.bodyPointBegin) +
                       vec(s.bodyPointEnd) + vec(s.bodyCells) + vec(s.meets) + vec(s.shoveX) +
                       vec(s.shoveZ) + vec(s.stepX) + vec(s.stepZ) + vec(s.touched) +
                       vec(s.responses) + vec(s.organismShoveX) + vec(s.organismShoveZ);
  }
  static void energon(const EnergonField& e, MemoryAudit& a) {
    a.energonBlobs += vec(e.blobs_);
    for (const EnergonBlob& b : e.blobs_) {
      a.energonBlobs += vec(b.bytes);
    }
    a.energonPoemRecords += vec(e.poemRecords_) + umap(e.poemRecordOf_);
    a.energonPoemBites += vec(e.poemBites_);
    a.energonOther += vec(e.mouthAnchors_);
  }
};

MemoryAudit auditMemory(const CellPopulation& cells, const EnergonField& energon) {
  MemoryAudit a;
  MemoryAuditAccess::population(cells, a);
  std::unordered_set<const Genome*> plans;
  const auto plan = [&](const Genome* g) {
    if (g != nullptr && plans.insert(g).second) {
      a.plans += sizeof(Genome) + genomeBytes(*g);
    }
  };
  for (const Organism& o : cells.organisms()) {
    for (const SkeletonNode& n : o.nodes) {
      plan(n.plan.get());
    }
    for (const BudState& b : o.buds) {
      plan(b.plan.get());
      if (b.library) {
        plan(b.library->genome.get());
      }
    }
    a.nodes += vec(o.nodes);
    for (const SkeletonNode& n : o.nodes) {
      a.nodeStores += vec(n.store);
    }
    a.axons += vec(o.neuralAxons);
    a.buds += vec(o.buds);
    for (const BudState& b : o.buds) {
      a.buds += genomeBytes(b.genome) + vec(b.builtNodeIds);
      for (const auto& [id, lengths] : b.builder.lengths) {
        (void)id;
        a.buds += sizeof(std::pair<const std::uint32_t, std::vector<float>>) + 4 * sizeof(void*) +
                  vec(lengths);
      }
    }
    a.sacs += vec(o.sacs);
    for (const BudSac& s : o.sacs) {
      a.sacs += vec(s.store);
    }
    a.stemRecords += vec(o.stemAssembly.loci) + vec(o.stemAssembly.binds) + vec(o.stemAssembly.chains);
    a.stemRecordCount += o.stemAssembly.binds.size() + o.stemAssembly.chains.size();
    a.organismOther += vec(o.withdrawals) + vec(o.emissions) + vec(o.queuedImpulses) +
                       vec(o.colonyAxons) + vec(o.nodeTideVelX) + vec(o.nodeTideVelZ);
  }
  a.planCount = plans.size();
  MemoryAuditAccess::energon(energon, a);
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 33))
  const struct mallinfo2 mi = mallinfo2();
  a.heapInUse = mi.uordblks + mi.hblkhd;
#endif
  return a;
}

}  // namespace evolab
