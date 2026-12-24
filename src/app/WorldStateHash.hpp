#pragma once

// World state hashes for the law tests (test protocol D87, 2026-11-28): determinism (the same
// seed twice gives the same world) and order-independence (reordering the organisms before a tick
// gives the same result). Test infrastructure only: it reads the state, it changes nothing.
//
// The hash covers what a tick can change: every organism's cells (position, store bytes, ledger,
// debt, activation, register telemetry), its axons (wiring, sockets, bones, learned weights,
// carried bytes), its body dynamics, buds and sacs; and every energon string of
// the field (id, bytes, position, origin). Floats are hashed by their bit pattern, so two states
// hash the same only if they are bit-identical.

#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Organism.hpp"

#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

namespace evolab::testsupport {

class StateHasher {
public:
  void bytes(const void* data, std::size_t size) {
    const auto* p = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < size; ++i) {
      h_ ^= p[i];
      h_ *= 1099511628211ull;
    }
  }
  template <typename T>
  void value(const T& v) {
    bytes(&v, sizeof(T));
  }
  void f(float v) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof bits);
    value(bits);
  }
  template <typename T>
  void vec(const std::vector<T>& v) {
    value(v.size());
    if (!v.empty()) {
      bytes(v.data(), v.size() * sizeof(T));
    }
  }
  std::uint64_t digest() const { return h_; }

private:
  std::uint64_t h_ = 1469598103934665603ull;
};

inline void hashRegister(StateHasher& h, const EnergyRegister& reg) {
  h.value(reg.templates.size());
  for (const RegisterTemplate& t : reg.templates) {
    for (const evolab::SenseLevels& b : t.expected) {  // D202: the expected and care levels
      h.value(b);
    }
    for (const evolab::SenseLevels& b : t.care) {
      h.value(b);
    }
    for (std::uint8_t d : t.drive) {
      h.value(d);
    }
    for (float e : t.emission) {
      h.f(e);
    }
  }
}

inline void hashNode(StateHasher& h, const SkeletonNode& n) {
  h.value(n.id);
  h.value(n.uid);  // its world id and its plan's lineage (D129)
  h.value(n.plan != nullptr ? n.plan->lineage.planId : 0);
  h.value(n.plan != nullptr ? n.plan->lineage.generation : 0);
  h.value(n.plan != nullptr ? n.plan->lineage.parentPlanId : 0);
  h.value(n.neuron);
  h.value(n.alive);
  h.f(n.worldX);
  h.f(n.worldY);
  h.f(n.worldZ);
  h.vec(n.store);
  h.f(n.activation);
  h.f(n.activationBias);
  h.f(n.tasteRadiusFactor);
  h.f(n.senseConeDirection);
  h.f(n.senseConeHalfAngle);
  h.f(n.senseConeRangeFactor);
  h.f(n.biteBytesGene);
  h.f(n.cellGraceGene);
  h.f(n.socketFrameTurn);
  h.f(n.startingStoreGene);
  h.f(n.tasteSalience);
  h.f(n.perceptIntensity);
  h.f(n.actuatorResistance);
  h.f(n.energyMean);
  h.f(n.selfWeight);  // D148: the gene (the recent means of its own bits: selfSenseMean below)
  for (std::uint8_t t : n.senseThresholds) {  // D165: the sense thresholds, the bit means
    h.value(t);
  }
  for (float m : n.selfSenseMean) {
    h.f(m);
  }
  h.f(n.touchReading);
  h.f(n.coneSolidShare);
  h.vec<SocketType>(n.socketTypes);
  h.value(n.placentaStoreCapacity);
  h.value(n.readHead);  // the placenta's organ (2026-12-24)
  h.value(n.tankBytes);  // the storage tank (D157): grown and rented down tick by tick
  h.value(n.debtBytes);
  h.value(n.basalArrearsTicks);
  for (std::size_t s = 0; s < n.lastEmitted.width.size(); ++s) {  // D202: the own signal
    h.value(n.lastEmitted.width[s]);
    h.value(n.lastEmitted.code[s]);
  }
  h.value(n.lastTemplate);
  h.f(n.lastMatch);
  h.value(n.levelBitsFlipped);
  h.value(n.valveBitsFlipped);
  h.value(n.emissionPhase);
  h.value(n.ledgerIngested);
  h.value(n.ledgerAxonIn);
  h.value(n.ledgerAxonOut);
  h.value(n.ledgerSpent);
  h.value(n.ledgerReleased);
  h.value(n.ledgerBirthIn);
  h.value(n.ledgerBirthOut);
  h.value(n.ledgerGraftIn);
  h.value(n.ledgerGraftOut);
  h.value(n.ledgerDiscarded);
  h.value(n.ledgerBuiltOut);
  h.value(n.structuralMass);
  h.value(n.ledgerStructureIn);
  h.value(n.ledgerStructureOut);
  h.value(n.registerUpkeepPaidTotal);
  h.value(n.tasteUpkeepPaidTotal);
  h.value(n.changeCostPaidTotal);
  hashRegister(h, n.energyRegister);
}

inline void hashAxon(StateHasher& h, const NeuralAxon& a) {
  h.value(a.id);
  h.value(a.uid);  // its world id (D129)
  h.value(a.srcNodeId);
  h.value(a.dstNodeId);
  h.value(a.srcSocket);
  h.value(a.dstSocket);
  h.value(a.uncappedNodeId);
  h.value(a.placentaJoin);
  h.f(a.boneRestLength);
  h.f(a.boneAngle);
  h.value(a.boneMuscle);
  h.value(a.structuralMass);
  h.f(a.believeWeight);
  h.f(a.feedWeight);
  h.f(a.eligibility);
  h.f(a.preMean);
  for (std::size_t b = 0; b < a.senseWeight.size(); ++b) {  // D165: per-bit learned state
    h.f(a.senseWeight[b]);
    h.f(a.senseEligibility[b]);
    h.f(a.senseMean[b]);
  }
  h.value(a.lastCarriedBytes);
  h.value(a.lastDeliveredBytes);
  h.value(a.lastBandwidthBytes);
  h.f(a.lastDrive);
  h.value(a.lastSentWord);
  for (std::uint8_t w : a.layout) {  // D202: the layout gene
    h.value(w);
  }
  h.value(a.growthShare);  // D207: the growth share gene
  h.value(a.growing);      // D207: still being built
  h.f(a.boneReach);        // D205, D206: its reach
  h.value(a.upkeepDebtBytes);
  h.f(a.upkeepGraceGene);
}

// Everything a tick can change in one organism (its id included).
inline std::uint64_t organismStateHash(const Organism& o) {
  StateHasher h;
  h.value(o.id);
  h.value(o.parentOrganismId);  // its origin (D129)
  h.value(o.fusionParentOrganismId);  // a fusion's second parent (D259)
  h.value(o.origin);
  h.value(o.originTick);
  h.value(o.alive);
  h.value(o.rootNodeId);
  h.value(o.computerNodeId);
  h.f(o.heading);
  h.f(o.linkFrameYaw);
  h.value(o.handedness);
  h.value(o.ledgerEntropy);
  h.value(o.ledgerReleasedToField);
  h.value(o.emissions.size());
  for (const EmissionParcel& p : o.emissions) {
    h.value(p.kind);
    h.value(p.nodeId);
    h.value(p.socket);
    h.f(p.x);
    h.f(p.z);
    h.f(p.yaw);
    h.value(p.units);
    h.value(p.work);
    h.vec(p.tape);
  }
  h.value(o.queuedImpulses.size());
  for (const Organism::QueuedImpulse& q : o.queuedImpulses) {
    h.value(q.nodeId);
    h.f(q.x);
    h.f(q.z);
  }
  h.value(o.ledgerEndowment);
  h.value(o.ledgerFromField);
  h.value(o.offspringSpawnedCount);
  h.f(o.bodyDynamics.rootWorldYaw);
  h.f(o.bodyDynamics.rootYawRate);
  h.f(o.bodyDynamics.rootVelX);
  h.f(o.bodyDynamics.rootVelZ);
  h.value(o.bodyDynamics.jointYawDelta.size());
  for (float d : o.bodyDynamics.jointYawDelta) {
    h.f(d);
  }
  h.value(o.nodes.size());
  for (const SkeletonNode& n : o.nodes) {
    hashNode(h, n);
  }
  h.value(o.neuralAxons.size());
  for (const NeuralAxon& a : o.neuralAxons) {
    hashAxon(h, a);
  }
  h.value(o.buds.size());
  for (const BudState& b : o.buds) {
    h.value(b.hubNodeId);
    h.value(b.placentaNodeId);
    h.value(b.joinAxonId);
    h.value(b.cordAxonId);
    h.value(b.startTick);
    h.vec(b.builtNodeIds);
    h.value(b.nextStep);
    h.value(b.unseatedCell);
    h.value(b.headStrand);  // what is left of its read head's strand (2026-12-24)
  }
  h.value(o.sacs.size());
  for (const BudSac& s : o.sacs) {
    h.value(s.cellId);
    h.value(s.socket);
    h.vec(s.store);
    h.value(s.lastFedTick);
  }
  return h.digest();
}

// Every energon blob of the field, in the field's own order: its bytes (every one, in order),
// value, place, radius and state.
inline void hashBlob(StateHasher& h, const EnergonBlob& b) {
  h.value(b.bytes.size());
  if (!b.bytes.empty()) {
    h.bytes(b.bytes.data(), b.bytes.size());
  }
  h.value(b.value);
  h.value(b.origin);
  h.f(b.x);
  h.f(b.y);
  h.f(b.z);
  h.f(b.radius);
  h.f(b.vy);
  h.value(b.grounded);
  h.value(b.onWet);
  h.value(b.strandOrganism);  // poop: the strand (0 = free) and its socket
  h.value(b.strandNode);
  h.value(b.strandSocket);
  h.value(b.strandKind);
  h.value(b.strandSince);
}

inline std::uint64_t fieldStateHash(const EnergonField& field) {
  StateHasher h;
  h.value(field.blobs().size());
  for (const EnergonBlob& b : field.blobs()) {
    h.value(b.id);
    hashBlob(h, b);
  }
  return h.digest();
}

// The field's blobs by id (insensitive to the order of the field's vector).
inline std::map<std::uint32_t, std::uint64_t> fieldBlobsById(const EnergonField& field) {
  std::map<std::uint32_t, std::uint64_t> out;
  for (const EnergonBlob& b : field.blobs()) {
    StateHasher h;
    hashBlob(h, b);
    out[b.id] = h.digest();
  }
  return out;
}

// The population's organisms by id (insensitive to the order of the population's vector).
inline std::map<std::uint32_t, std::uint64_t> organismsById(const CellPopulation& population) {
  std::map<std::uint32_t, std::uint64_t> out;
  for (const Organism& o : population.organisms()) {
    out[o.id] = organismStateHash(o);
  }
  return out;
}

// The whole population in its own order, plus the field.
inline std::uint64_t worldStateHash(const CellPopulation& population, const EnergonField& field) {
  StateHasher h;
  h.value(population.organisms().size());
  for (const Organism& o : population.organisms()) {
    h.value(organismStateHash(o));
  }
  h.value(fieldStateHash(field));
  const PopulationEnergyAudit audit = population.energyAudit();
  h.value(audit.held);
  h.value(audit.endowment);
  h.value(audit.fromField);
  h.value(audit.entropy);
  h.value(audit.toField);
  return h.digest();
}

}  // namespace evolab::testsupport
