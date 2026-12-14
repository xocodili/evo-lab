// Body physics v1 (D159, X10; 2026-12-01): small swimmers are overdamped. Every wet cell drags
// against its motion relative to the water at kCellWaterDrag; a body moves by net external force
// / total drag, turns by torque about its centre / rotational drag (kCellWaterDrag x sum r^2),
// and its own forces (bones, rest angles, contraction, excluded volume) change its shape but
// never move or turn it. Every expected number is derived from the constant and the pose.

#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemBinding.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <iostream>
#include <optional>
#include <utility>

namespace {

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

std::optional<std::pair<float, float>> wetSite(const evolab::BarrenWorld& world, float clearance) {
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * kCell * 0.5f;
  for (float x = -half + clearance; x <= half - clearance; x += kCell) {
    for (float z = -half + clearance; z <= half - clearance; z += kCell) {
      bool ok = true;
      for (int i = 0; i < 16 && ok; ++i) {
        const float a = static_cast<float>(i) * 6.2831853f / 16.0f;
        for (float r = 0.0f; r <= clearance && ok; r += 0.5f * kCell) {
          ok = world.isWetWorld(x + std::sin(a) * r, z + std::cos(a) * r, kCell);
        }
      }
      if (ok) {
        return std::make_pair(x, z);
      }
    }
  }
  return std::nullopt;
}

// A gen-0 kite in still water, every drive zero (it pushes nothing by itself).
evolab::Organism stillKite(const evolab::BarrenWorld& world, float x, float z, float yaw) {
  evolab::Rng rng = evolab::chaosSpawnRng(7, evolab::kChaosSaltCamper);
  evolab::Organism kite = evolab::makeCamperOrganism(1, x, z, 0.0f, 4000, world.tickCount(),
                                                     evolab::nominalBoneLength(kCell), yaw);
  kite.finalizeSpawn(evolab::kEntropyRate, rng);
  evolab::initializeArticulatedSpawnPose(kite, world, kCell, kHeight, yaw);
  kite.disableTideAdvection = true;
  for (evolab::SkeletonNode& n : kite.nodes) {
    for (evolab::RegisterTemplate& t : n.energyRegister.templates) {
      t.drive.fill(0.0f);
    }
  }
  return kite;
}

struct Frame {
  std::vector<double> x, z;
  double cx = 0.0, cz = 0.0;
};

Frame frameOf(const evolab::Organism& o) {
  Frame f;
  for (const evolab::SkeletonNode& n : o.nodes) {
    f.x.push_back(n.worldX);
    f.z.push_back(n.worldZ);
    f.cx += n.worldX;
    f.cz += n.worldZ;
  }
  f.cx /= static_cast<double>(f.x.size());
  f.cz /= static_cast<double>(f.z.size());
  return f;
}

// Best-fit turn (yaw, positive north -> east) carrying pose a onto pose b about their centres.
double turnBetween(const Frame& a, const Frame& b) {
  double cross = 0.0;
  double dot = 0.0;
  for (std::size_t i = 0; i < a.x.size(); ++i) {
    const double qx = a.x[i] - a.cx, qz = a.z[i] - a.cz;
    const double px = b.x[i] - b.cx, pz = b.z[i] - b.cz;
    cross += qz * px - qx * pz;
    dot += qx * px + qz * pz;
  }
  return std::atan2(cross, dot);
}

double halfExtent(const evolab::BarrenWorld& world) {
  return static_cast<double>(world.heightmap().resolution - 1) * kCell * 0.5;
}

}  // namespace

TEST_CASE("body physics 1: a push through the centre swims straight at force / total drag",
          "[body-physics][kinematics][law][gate1]") {
  evolab::SimConfig config;
  const evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const auto site = wetSite(world, 8.0f);
  REQUIRE(site.has_value());
  evolab::Organism kite = stillKite(world, site->first, site->second, 0.4f);
  evolab::Rng rng(3);
  const Frame f0 = frameOf(kite);
  const evolab::SkeletonNode* a = nullptr;
  for (const evolab::SkeletonNode& n : kite.nodes) {
    if (n.neuron == evolab::NeuronType::Actuator) {
      a = &n;
    }
  }
  REQUIRE(a != nullptr);
  // A force at the actuator aimed at the centre: its line passes through the centre.
  const double ux = f0.cx - a->worldX;
  const double uz = f0.cz - a->worldZ;
  const double len = std::hypot(ux, uz);
  const float force = 0.01f;
  kite.pendingImpulseNodeId = a->id;
  kite.pendingImpulseX = static_cast<float>(force * ux / len);
  kite.pendingImpulseZ = static_cast<float>(force * uz / len);
  evolab::capacity::runLocomotion(kite, world, kCell, kHeight,
                                  static_cast<float>(halfExtent(world)), rng);
  const Frame f1 = frameOf(kite);
  const double expected =
      force / (static_cast<double>(kite.nodes.size()) * evolab::kCellWaterDrag);
  const double along = ((f1.cx - f0.cx) * ux + (f1.cz - f0.cz) * uz) / len;
  const double across = (-(f1.cx - f0.cx) * uz + (f1.cz - f0.cz) * ux) / len;
  const double turn = turnBetween(f0, f1);
  std::cout << "[body physics 1] expected " << expected << " along " << along << " across "
            << across << " turn " << turn << '\n';
  CHECK(along == Catch::Approx(expected).epsilon(1e-3));
  CHECK(std::abs(across) < 1e-4);
  CHECK(std::abs(turn) < 1e-5);
}

TEST_CASE("body physics 2: an off-axis push turns the body by torque / rotational drag",
          "[body-physics][kinematics][law][gate1]") {
  evolab::SimConfig config;
  const evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const auto site = wetSite(world, 8.0f);
  REQUIRE(site.has_value());
  evolab::Organism kite = stillKite(world, site->first, site->second, -0.3f);
  evolab::Rng rng(3);
  const Frame f0 = frameOf(kite);
  const evolab::SkeletonNode* a = nullptr;
  for (const evolab::SkeletonNode& n : kite.nodes) {
    if (n.neuron == evolab::NeuronType::Actuator) {
      a = &n;
    }
  }
  REQUIRE(a != nullptr);
  // A force at the actuator square to its lever from the centre.
  const double rx = a->worldX - f0.cx;
  const double rz = a->worldZ - f0.cz;
  const double r = std::hypot(rx, rz);
  const double force = 0.004;
  const double fx = force * rz / r;
  const double fz = -force * rx / r;
  kite.pendingImpulseNodeId = a->id;
  kite.pendingImpulseX = static_cast<float>(fx);
  kite.pendingImpulseZ = static_cast<float>(fz);
  double rotationalDrag = 0.0;
  for (std::size_t i = 0; i < f0.x.size(); ++i) {
    rotationalDrag += evolab::kCellWaterDrag * ((f0.x[i] - f0.cx) * (f0.x[i] - f0.cx) +
                                                (f0.z[i] - f0.cz) * (f0.z[i] - f0.cz));
  }
  const double torque = rz * fx - rx * fz;  // yaw convention: positive north -> east
  evolab::capacity::runLocomotion(kite, world, kCell, kHeight,
                                  static_cast<float>(halfExtent(world)), rng);
  const Frame f1 = frameOf(kite);
  const double turn = turnBetween(f0, f1);
  const double move = std::hypot(f1.cx - f0.cx, f1.cz - f0.cz);
  const double expectedMove =
      force / (static_cast<double>(kite.nodes.size()) * evolab::kCellWaterDrag);
  std::cout << "[body physics 2] torque/rotational drag " << torque / rotationalDrag << " turn "
            << turn << " move " << move << " expected " << expectedMove << '\n';
  CHECK(turn == Catch::Approx(torque / rotationalDrag).epsilon(1e-3));
  CHECK(move == Catch::Approx(expectedMove).epsilon(1e-3));
}

TEST_CASE("body physics 3: a body's own forces change its shape but never move or turn it",
          "[body-physics][kinematics][law][gate1]") {
  evolab::SimConfig config;
  const evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const auto site = wetSite(world, 8.0f);
  REQUIRE(site.has_value());
  evolab::Organism kite = stillKite(world, site->first, site->second, 1.1f);
  evolab::Rng rng(3);
  kite.updateKinematics(world, kCell, kHeight);
  REQUIRE(kite.kinematicsSkeletonScratchValid_);
  // Bend every joint off its rest angle (the rest-angle creep, D156, pulls it back) and set one
  // cell onto another (excluded volume, D47, pushes them apart): internal forces only.
  for (float& d : kite.bodyDynamics.jointYawDelta) {
    d += 0.35f;
  }
  kite.nodes[1].worldX = kite.nodes[0].worldX + 0.3f * kCell;
  kite.nodes[1].worldZ = kite.nodes[0].worldZ;
  const Frame f0 = frameOf(kite);
  double worstMove = 0.0;
  double worstTurn = 0.0;
  double shapeChange = 0.0;
  Frame prev = f0;
  for (int t = 0; t < 40; ++t) {
    evolab::capacity::runLocomotion(kite, world, kCell, kHeight,
                                    static_cast<float>(halfExtent(world)), rng);
    const Frame f = frameOf(kite);
    worstMove = std::max(worstMove, std::hypot(f.cx - f0.cx, f.cz - f0.cz));
    worstTurn = std::max(worstTurn, std::abs(turnBetween(prev, f)));
    for (std::size_t i = 0; i < f.x.size(); ++i) {
      shapeChange = std::max(shapeChange, std::hypot(f.x[i] - f0.x[i], f.z[i] - f0.z[i]));
    }
    prev = f;
  }
  std::cout << "[body physics 3] worst centre move " << worstMove << " worst tick turn "
            << worstTurn << " largest cell move " << shapeChange << '\n';
  CHECK(shapeChange > 0.1 * kCell);  // the internal forces did act
  CHECK(worstMove < 1e-4);
  CHECK(worstTurn < 1e-4);
}

TEST_CASE("body physics 4: ground friction (D161): a dry cell drags kCellLandDragFactor times a "
          "wet one, and a push through the drag-weighted centre moves the body by force / total "
          "drag without turning it",
          "[body-physics][kinematics][shore][law][gate1]") {
  evolab::SimConfig config;
  const evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const auto site = wetSite(world, 8.0f);
  REQUIRE(site.has_value());
  const float dryDrag = evolab::kCellLandDragFactor * evolab::kCellWaterDrag;
  const auto isDry = [&](const evolab::SkeletonNode& n) {
    return !world.isWetWorld(n.worldX, n.worldZ, kCell);
  };
  // The kite carried rigidly (no step) to the first place where `wanted` of its cells are dry.
  const auto placeWithDry = [&](evolab::Organism& kite, int wanted) {
    const double half = halfExtent(world) - 4.0;
    const float x0 = kite.nodes.front().worldX;
    const float z0 = kite.nodes.front().worldZ;
    for (double x = -half; x <= half; x += 0.37 * kCell) {
      for (double z = -half; z <= half; z += 0.37 * kCell) {
        const float dx = static_cast<float>(x) - x0;
        const float dz = static_cast<float>(z) - z0;
        int dry = 0;
        for (const evolab::SkeletonNode& n : kite.nodes) {
          dry += world.isWetWorld(n.worldX + dx, n.worldZ + dz, kCell) ? 0 : 1;
        }
        if (dry == wanted) {
          for (evolab::SkeletonNode& n : kite.nodes) {
            n.worldX += dx;
            n.worldZ += dz;
          }
          return true;
        }
      }
    }
    return false;
  };
  for (const int wanted : {0, 2, 4}) {
    INFO("dry cells " << wanted);
    evolab::Organism kite = stillKite(world, site->first, site->second, 0.7f);
    REQUIRE(placeWithDry(kite, wanted));
    evolab::Rng rng(3);
    // The drag-weighted centre and the total drag, from the constants and the pose.
    double cx = 0.0;
    double cz = 0.0;
    double total = 0.0;
    const evolab::SkeletonNode* a = nullptr;
    for (const evolab::SkeletonNode& n : kite.nodes) {
      const double k = isDry(n) ? dryDrag : evolab::kCellWaterDrag;
      cx += k * n.worldX;
      cz += k * n.worldZ;
      total += k;
      if (n.neuron == evolab::NeuronType::Actuator) {
        a = &n;
      }
    }
    cx /= total;
    cz /= total;
    REQUIRE(a != nullptr);
    const Frame f0 = frameOf(kite);
    const double ux = cx - a->worldX;
    const double uz = cz - a->worldZ;
    const double len = std::hypot(ux, uz);
    const double force = 0.01;
    kite.pendingImpulseNodeId = a->id;
    kite.pendingImpulseX = static_cast<float>(force * ux / len);
    kite.pendingImpulseZ = static_cast<float>(force * uz / len);
    evolab::capacity::runLocomotion(kite, world, kCell, kHeight,
                                    static_cast<float>(halfExtent(world)), rng);
    const Frame f1 = frameOf(kite);
    const double along = ((f1.cx - f0.cx) * ux + (f1.cz - f0.cz) * uz) / len;
    const double turn = turnBetween(f0, f1);
    const double expected = force / total;
    std::cout << "[body physics 4] dry " << wanted << " expected " << expected << " along "
              << along << " turn " << turn << '\n';
    CHECK(along == Catch::Approx(expected).epsilon(2e-3));
    CHECK(std::abs(turn) < 1e-4);
  }
}
