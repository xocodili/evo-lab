#pragma once

// engine::core::collision — planar collision detection for articulated bodies.
// Standard library only; no simulation code.
//
//   Geometry.hpp     Vec2, Aabb, closest points (point-segment, segment-segment)
//   Collider.hpp     Collider (circle / capsule, start and end of a step), Contact
//   NarrowPhase.hpp  discrete and continuous (swept) pair tests
//   SpatialHash.hpp  uniform spatial-hash broad phase, O(n) average
//   GridDistanceField.hpp  a static boundary as a grid signed distance field, swept circle
//                    query (stops and slides; never pushes)
//   Contacts.hpp     broad phase + caller pair filter + narrow phase -> contact list
//   Resolve.hpp      position projections the caller may apply (min distance, half-space,
//                    capsule sides, rigid bodies); the engine applies none by itself

#include "engine/core/collision/Collider.hpp"
#include "engine/core/collision/Contacts.hpp"
#include "engine/core/collision/Geometry.hpp"
#include "engine/core/collision/GridDistanceField.hpp"
#include "engine/core/collision/NarrowPhase.hpp"
#include "engine/core/collision/Resolve.hpp"
#include "engine/core/collision/SpatialHash.hpp"
