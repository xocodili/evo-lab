#pragma once
// Memory audit (Paul, 2026-12-21: "build the memory audit before anything else"). Like the energy
// ledger's drift check, but for the process's memory: how many bytes each part of the simulation
// holds, measured from the containers themselves (capacity, not size: what is reserved), against
// the allocator's own total. Whatever the named parts do not explain shows up as "unnamed"; a
// leak in a named part shows by name, one elsewhere shows as a growing unnamed share.
//
// Measurement only: nothing here changes the simulation.

#include <cstddef>

namespace evolab {

class CellPopulation;
class EnergonField;

struct MemoryAudit {
  // Organisms (the living bodies and everything they hold).
  std::size_t organisms = 0;    // the Organism objects themselves (the population's vector)
  std::size_t nodes = 0;        // their cells (SkeletonNode records)
  std::size_t nodeStores = 0;   // the cells' energon stores (bytes reserved)
  std::size_t axons = 0;        // their axons
  std::size_t buds = 0;         // their buds: the records, each bud's genome copy, builder state
  std::size_t sacs = 0;         // their sacs (with their stores)
  std::size_t organismOther = 0;  // withdrawals, emissions, impulses, colony axons, caches
  std::size_t stemRecords = 0;    // their stem-assembly records (loci, binds, chains)
  std::size_t stemRecordCount = 0;  // how many bind + chain records (a count, not bytes)
  std::size_t plans = 0;          // the distinct plan copies the cells and buds point at (D123)
  std::size_t planCount = 0;      // how many distinct plan copies (a count, not bytes)
  // The population's own maps and per-tick scratch.
  std::size_t populationMaps = 0;  // root-cell map, strand scratch, pre-shove poses
  std::size_t stericScratch = 0;   // the cross-body collision pass's buffers
  // The energon field (the free food and its records).
  std::size_t energonBlobs = 0;        // free blobs and their bytes
  std::size_t energonPoemRecords = 0;  // one record per poem ever ejected (grows with time)
  std::size_t energonPoemBites = 0;    // the bite log
  std::size_t energonOther = 0;        // mouth anchors
  // The allocator's own count of bytes in use (malloc'd and mmapped; 0 where not available).
  std::size_t heapInUse = 0;

  std::size_t named() const {
    return organisms + nodes + nodeStores + axons + buds + sacs + organismOther + stemRecords + plans + populationMaps +
           stericScratch + energonBlobs + energonPoemRecords + energonPoemBites + energonOther;
  }
  // Heap bytes no named part accounts for (0 when the heap total is not available).
  std::size_t unnamed() const { return heapInUse > named() ? heapInUse - named() : 0; }
};

MemoryAudit auditMemory(const CellPopulation& cells, const EnergonField& energon);

}  // namespace evolab
