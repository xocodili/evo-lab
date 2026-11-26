#pragma once

// engine::core::collision — contact collection: broad phase, the caller's pair filter, narrow
// phase. Standard library only.
//
// The engine decides only whether two shapes touch. Which pairs respond (e.g. none within one
// body, or a bone against its own end cells) is the caller's filter, which sees both colliders
// and their caller data (body, keys, layer) before any narrow-phase work.

#include "engine/core/collision/Collider.hpp"
#include "engine/core/collision/NarrowPhase.hpp"
#include "engine/core/collision/SpatialHash.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace engine::core::collision {

enum class Detection : std::uint8_t {
  Discrete = 0,    // end poses only (toi = 1)
  Continuous = 1,  // swept over the motion: first touch in the step
};

// A runtime pair filter (for callers that pass policy through a plain params struct).
class PairFilter {
 public:
  virtual ~PairFilter() = default;
  // a is the collider with the lower index. True = the pair responds (is reported).
  virtual bool responds(const Collider& a, const Collider& b) const = 0;
};

// Ready-made filters. Neither is a default the engine applies: the caller picks one.
struct AllPairs {
  bool operator()(const Collider&, const Collider&) const { return true; }
};
struct DifferentBodies {
  bool operator()(const Collider& a, const Collider& b) const { return a.body != b.body; }
};
// Adapts a PairFilter pointer (null = every pair responds).
struct PairFilterRef {
  const PairFilter* filter = nullptr;
  bool operator()(const Collider& a, const Collider& b) const {
    return filter == nullptr || filter->responds(a, b);
  }
};

struct CollectParams {
  Detection detection = Detection::Continuous;
  // Broad-phase grid cell (world units); <= 0 = the mean swept box extent.
  float cellSize = 0.0f;
};

struct ContactScratch {
  std::vector<Aabb> boxes;
  SpatialHashScratch hash;
  std::vector<Contact> contacts;  // output
};

namespace contacts_detail {

inline bool narrowPhase(const Collider& a, const Collider& b, Detection detection, Contact& out) {
  return detection == Detection::Continuous ? intersectSwept(a, b, out)
                                            : intersectAtEnd(a, b, out);
}

}  // namespace contacts_detail

// Spatial-hash broad phase over the swept bounds, then filter, then narrow phase. Writes the
// contacts to scratch.contacts (sorted by (a, b)) and returns their count.
template <typename Filter>
std::size_t collectContacts(std::span<const Collider> colliders, Filter&& responds,
                            const CollectParams& params, ContactScratch& scratch) {
  scratch.contacts.clear();
  scratch.boxes.resize(colliders.size());
  for (std::size_t i = 0; i < colliders.size(); ++i) {
    scratch.boxes[i] = params.detection == Detection::Continuous ? sweptBounds(colliders[i])
                                                                 : endBounds(colliders[i]);
  }
  findOverlappingPairs(std::span<const Aabb>(scratch.boxes), params.cellSize, scratch.hash);
  for (const auto& [i, j] : scratch.hash.pairs) {
    const Collider& a = colliders[i];
    const Collider& b = colliders[j];
    if (!responds(a, b)) {
      continue;
    }
    Contact contact;
    if (contacts_detail::narrowPhase(a, b, params.detection, contact)) {
      contact.a = i;
      contact.b = j;
      scratch.contacts.push_back(contact);
    }
  }
  return scratch.contacts.size();
}

// Every pair (i < j), no broad phase: for small sets such as one body's cells. Appends to out.
template <typename Filter>
std::size_t collectContactsBruteForce(std::span<const Collider> colliders, Filter&& responds,
                                      Detection detection, std::vector<Contact>& out) {
  const std::size_t before = out.size();
  for (std::uint32_t i = 0; i < colliders.size(); ++i) {
    const Aabb boxA = detection == Detection::Continuous ? sweptBounds(colliders[i])
                                                         : endBounds(colliders[i]);
    for (std::uint32_t j = i + 1; j < colliders.size(); ++j) {
      const Aabb boxB = detection == Detection::Continuous ? sweptBounds(colliders[j])
                                                           : endBounds(colliders[j]);
      if (!overlaps(boxA, boxB) || !responds(colliders[i], colliders[j])) {
        continue;
      }
      Contact contact;
      if (contacts_detail::narrowPhase(colliders[i], colliders[j], detection, contact)) {
        contact.a = i;
        contact.b = j;
        out.push_back(contact);
      }
    }
  }
  return out.size() - before;
}

}  // namespace engine::core::collision
