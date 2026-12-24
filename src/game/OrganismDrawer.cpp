#include "game/OrganismDrawer.hpp"

#include "sim/LocalFrames.hpp"
#include "sim/AxonBones.hpp"

#include "engine/core/kinematics/Math.hpp"
#include "sim/Capacities.hpp"
#include "sim/CampLocomotionBody.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CampTopology.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <cmath>

namespace evolab::game {

namespace {

bool projectWithMvp(const engine::core::gfx::Mat4& mvp, int viewportW, int viewportH, float wx, float wy,
                    float wz, float& outX, float& outY) {
  if (viewportW <= 0 || viewportH <= 0) {
    return false;
  }
  const float x = mvp.m[0] * wx + mvp.m[4] * wy + mvp.m[8] * wz + mvp.m[12];
  const float y = mvp.m[1] * wx + mvp.m[5] * wy + mvp.m[9] * wz + mvp.m[13];
  const float w = mvp.m[3] * wx + mvp.m[7] * wy + mvp.m[11] * wz + mvp.m[15];
  if (w <= 0.0001f) {
    return false;
  }
  const float ndcX = x / w;
  const float ndcY = y / w;
  outX = (ndcX * 0.5f + 0.5f) * static_cast<float>(viewportW);
  outY = (1.0f - (ndcY * 0.5f + 0.5f)) * static_cast<float>(viewportH);
  return true;
}

float worldUnitsPerPixel(const engine::core::gfx::Mat4& mvp, int viewportW, int viewportH, float wx, float wy,
                         float wz) {
  float s0x = 0.0f;
  float s0y = 0.0f;
  float s1x = 0.0f;
  float s1y = 0.0f;
  if (!projectWithMvp(mvp, viewportW, viewportH, wx, wy, wz, s0x, s0y) ||
      !projectWithMvp(mvp, viewportW, viewportH, wx + 1.0f, wy, wz, s1x, s1y)) {
    return 0.01f;
  }
  const float pxPerWorld = std::hypot(s1x - s0x, s1y - s0y);
  if (pxPerWorld <= 0.0001f) {
    return 0.01f;
  }
  return 1.0f / pxPerWorld;
}

}  // namespace

void appendCellBillboard(std::vector<CellVertex>& verts, float wx, float wy, float wz, float eyeX,
                         float eyeY, float eyeZ, float r, float g, float b, float a,
                         float halfSize) {
  float toEyeX = eyeX - wx;
  float toEyeY = eyeY - wy;
  float toEyeZ = eyeZ - wz;
  const float toEyeLen = std::sqrt(toEyeX * toEyeX + toEyeY * toEyeY + toEyeZ * toEyeZ);
  if (toEyeLen <= 0.0001f) {
    return;
  }
  toEyeX /= toEyeLen;
  toEyeY /= toEyeLen;
  toEyeZ /= toEyeLen;

  float rightX = toEyeZ;
  float rightY = 0.0f;
  float rightZ = -toEyeX;
  float rightLen = std::sqrt(rightX * rightX + rightZ * rightZ);
  if (rightLen <= 0.0001f) {
    rightX = 1.0f;
    rightZ = 0.0f;
    rightLen = 1.0f;
  }
  rightX /= rightLen;
  rightZ /= rightLen;

  const float upX = rightY * toEyeZ - rightZ * toEyeY;
  const float upY = rightZ * toEyeX - rightX * toEyeZ;
  const float upZ = rightX * toEyeY - rightY * toEyeX;

  const struct {
    float lx, ly, sx, sy;
  } corners[] = {
      {-1.0f, -1.0f, -1.0f, -1.0f}, {1.0f, -1.0f, 1.0f, -1.0f},
      {1.0f, 1.0f, 1.0f, 1.0f},     {-1.0f, 1.0f, -1.0f, 1.0f},
  };

  CellVertex quad[4];
  for (int i = 0; i < 4; ++i) {
    const auto& corner = corners[i];
    const float px = wx + halfSize * (corner.sx * rightX + corner.sy * upX);
    const float py = wy + halfSize * (corner.sx * rightY + corner.sy * upY);
    const float pz = wz + halfSize * (corner.sx * rightZ + corner.sy * upZ);
    quad[i] = {px, py, pz, r, g, b, a, corner.lx, corner.ly};
  }

  verts.push_back(quad[0]);
  verts.push_back(quad[1]);
  verts.push_back(quad[2]);
  verts.push_back(quad[0]);
  verts.push_back(quad[2]);
  verts.push_back(quad[3]);
}

void appendMuscleLine(std::vector<OrganismLineVertex>& verts, float x0, float y0, float z0, float x1,
                      float y1, float z1, float r, float g, float b, float a) {
  const float dx = x1 - x0;
  const float dz = z1 - z0;
  if (dx * dx + dz * dz < 1.0e-8f) {
    return;
  }
  verts.push_back({x0, y0, z0, r, g, b, a});
  verts.push_back({x1, y1, z1, r, g, b, a});
}

void appendGroundLinkStrip(std::vector<CellVertex>& verts, float x0, float z0, float x1, float z1,
                           float y, float halfWidth, float r, float g, float b, float a) {
  const float dx = x1 - x0;
  const float dz = z1 - z0;
  const float lenSq = dx * dx + dz * dz;
  if (lenSq < 1.0e-8f) {
    return;
  }
  const float len = std::sqrt(lenSq);
  const float nx = -dz / len;
  const float nz = dx / len;

  const float px0 = x0 - nx * halfWidth;
  const float pz0 = z0 - nz * halfWidth;
  const float px1 = x0 + nx * halfWidth;
  const float pz1 = z0 + nz * halfWidth;
  const float cx0 = x1 - nx * halfWidth;
  const float cz0 = z1 - nz * halfWidth;
  const float cx1 = x1 + nx * halfWidth;
  const float cz1 = z1 + nz * halfWidth;

  const CellVertex quad[] = {
      {px0, y, pz0, r, g, b, a, 0.0f, 0.0f}, {px1, y, pz1, r, g, b, a, 0.0f, 0.0f},
      {cx1, y, cz1, r, g, b, a * 0.9f, 0.0f, 0.0f}, {px0, y, pz0, r, g, b, a, 0.0f, 0.0f},
      {cx1, y, cz1, r, g, b, a * 0.9f, 0.0f, 0.0f}, {cx0, y, cz0, r, g, b, a * 0.9f, 0.0f, 0.0f},
  };
  for (const CellVertex& vertex : quad) {
    verts.push_back(vertex);
  }
}

namespace {

void appendShortAxonStub(std::vector<CellVertex>& verts, const SkeletonNode& src,
                         const SkeletonNode& dst, float yOffset, float r, float g, float b,
                         float a, float maxWorldLength, float halfWidth) {
  const float dx = dst.worldX - src.worldX;
  const float dz = dst.worldZ - src.worldZ;
  const float distSq = dx * dx + dz * dz;
  if (distSq < 1.0e-8f || maxWorldLength <= 0.0f) {
    return;
  }
  const float dist = std::sqrt(distSq);
  const float useLen = std::min(dist, maxWorldLength);
  const float nx = dx / dist;
  const float nz = dz / dist;
  const float y = std::max(src.worldY, dst.worldY) + yOffset;
  const float endX = src.worldX + nx * useLen;
  const float endZ = src.worldZ + nz * useLen;
  appendGroundLinkStrip(verts, src.worldX, src.worldZ, endX, endZ, y, halfWidth, r, g, b, a);
}

}  // namespace

void appendHeadingChevron(std::vector<CellVertex>& verts, float wx, float wy, float wz, float heading,
                          float length, float r, float g, float b, float a) {
  const float y = wy + 0.04f;
  const float fx = std::sin(heading);
  const float fz = std::cos(heading);
  const float px = -fz;
  const float pz = fx;
  const float back = length * 0.42f;
  const float wing = length * 0.58f;

  const float tipX = wx + fx * length;
  const float tipZ = wz + fz * length;
  const float leftX = wx - fx * back + px * wing;
  const float leftZ = wz - fz * back + pz * wing;
  const float rightX = wx - fx * back - px * wing;
  const float rightZ = wz - fz * back - pz * wing;

  const CellVertex tri[] = {
      {tipX, y, tipZ, r, g, b, a, 0.5f, 1.0f},
      {leftX, y, leftZ, r * 0.92f, g * 0.92f, b * 0.92f, a * 0.88f, 0.0f, 0.0f},
      {rightX, y, rightZ, r * 0.92f, g * 0.92f, b * 0.92f, a * 0.88f, 1.0f, 0.0f},
  };
  for (const CellVertex& vertex : tri) {
    verts.push_back(vertex);
  }
}

namespace {

std::size_t totalOrganismFuel(const Organism& organism) {
  return organism.totalFuelBytes();
}

float campBindAngleForNode(const SkeletonNode& node) {
  switch (node.neuron) {
    case NeuronType::Perceptor:
      return kCampPerceptorBindAngle;
    case NeuronType::Mouth:
      return kCampMouthBindAngle;
    case NeuronType::Actuator:
      return kCampActuatorBindAngle;
    default:
      return 0.0f;
  }
}

bool camperVisuallyIntact(const Organism& organism) {
  if (!organismUsesCampSkeletonVisual(organism)) {
    return false;
  }
  for (const SkeletonNode& node : organism.nodes) {
    if (isBodyCellType(node.neuron) && !node.alive) {
      return false;
    }
  }
  return true;
}

const SkeletonNode* campHeadingAnchor(const Organism& organism) {
  const NeuronType priority[] = {NeuronType::Actuator, NeuronType::Mouth, NeuronType::Perceptor};
  for (NeuronType type : priority) {
    for (const SkeletonNode& node : organism.nodes) {
      if (node.alive && node.neuron == type) {
        return organism.findNode(node.id);
      }
    }
  }
  return organism.findNode(organism.rootNodeId);
}

float campRenderBodyYaw(const Organism& organism) {
  if (const SkeletonNode* mouth = findPrimaryMouthNode(organism)) {
    const SkeletonNode* actuator = organism.findNode(kCampActuatorId);
    if (actuator != nullptr && actuator->alive) {
      const float dx = mouth->worldX - actuator->worldX;
      const float dz = mouth->worldZ - actuator->worldZ;
      if (dx * dx + dz * dz > 1.0e-6f) {
        return std::atan2(dx, dz);
      }
    }
  }
  return campLocomotionBodyYaw(organism);
}

float campBodySpanWorld(const Organism& organism) {
  if (organismHasCampTorpedoChain(organism)) {
    const SkeletonNode* mouth = organism.findNode(kCampMouthId);
    const SkeletonNode* actuator = organism.findNode(kCampActuatorId);
    if (mouth != nullptr && actuator != nullptr) {
      return std::hypot(mouth->worldX - actuator->worldX, mouth->worldZ - actuator->worldZ);
    }
  }
  float maxSpan = 0.0f;
  const SkeletonNode* root = organism.findNode(organism.rootNodeId);
  if (root == nullptr) {
    return 0.0f;
  }
  for (const SkeletonNode& node : organism.nodes) {
    if (!node.alive) {
      continue;
    }
    maxSpan = std::max(maxSpan, std::hypot(node.worldX - root->worldX, node.worldZ - root->worldZ));
  }
  return maxSpan;
}

float perceptorDiagnosticSenseRadius(float cellSize, const Organism& organism,
                                     const SkeletonNode& perceptor) {
  const float authored = capacity::senseConeRange(perceptor, cellSize);
  const float bodySpan = campBodySpanWorld(organism);
  if (bodySpan <= 1.0e-4f) {
    return authored;
  }
  return std::min(authored, std::max(bodySpan * 1.05f, cellSize * 0.75f));
}

void campVisualNodePosition(const Organism& organism, const SkeletonNode& node,
                            const SkeletonNode& hub, float worldPerPx, float& outX, float& outY,
                            float& outZ) {
  outX = node.worldX;
  outY = node.worldY + kOrganismRenderLiftY;
  outZ = node.worldZ;
  if (!organismUsesCampSkeletonVisual(organism) || !node.alive ||
      node.neuron == NeuronType::Computer || !isBodyCellType(node.neuron)) {
    return;
  }
  if (organismHasCampTorpedoChain(organism)) {
    return;
  }
  const float armWorld = kNeuralAxonMaxLengthPx * worldPerPx;
  const float bindAngle = campBindAngleForNode(node);
  const float worldYaw = campLocomotionBodyYaw(organism) + bindAngle;
  outX = hub.worldX + std::sin(worldYaw) * armWorld;
  outZ = hub.worldZ + std::cos(worldYaw) * armWorld;
}

}  // namespace

void appendBirthFirework(std::vector<CellVertex>& verts, float eyeX, float eyeY, float eyeZ,
                         float hubX, float hubY, float hubZ, float birthHeading,
                         float worldPerPx, float parentAlpha, std::uint64_t simTick,
                         std::uint64_t celebrationStartTick, int viewportW, int viewportH) {
  if (celebrationStartTick == 0 || simTick < celebrationStartTick) {
    return;
  }

  const std::uint64_t elapsed = simTick - celebrationStartTick;
  if (elapsed >= kParthenogenesisCelebrationTicks) {
    return;
  }

  const float maxTicks = static_cast<float>(kParthenogenesisCelebrationTicks);
  const float age = static_cast<float>(elapsed) / maxTicks;
  const float fade = std::max(0.08f, 1.0f - age * age);
  const float burstAlpha = std::min(1.0f, parentAlpha * fade + 0.35f);

  const float minScreenPx = static_cast<float>(std::min(viewportW, viewportH));
  const float windowThirdWorld = worldPerPx * minScreenPx * 0.33f;
  const float burstRadius = windowThirdWorld * (0.25f + age * 0.95f);
  const float ringRadius = windowThirdWorld * (0.12f + age * 0.55f);
  const float y = hubY + 0.12f + age * 0.14f;
  const float spin = age * 1.35f;
  const float pulse = 0.85f + 0.15f * std::sin(age * kTwoPi * 3.0f);

  appendCellBillboard(verts, hubX, hubY + 0.1f, hubZ, eyeX, eyeY, eyeZ, 1.0f, 0.98f, 0.62f,
                      burstAlpha * 0.98f, windowThirdWorld * 0.14f * pulse);
  appendCellBillboard(verts, hubX, hubY + 0.14f, hubZ, eyeX, eyeY, eyeZ, 1.0f, 0.72f, 0.95f,
                      burstAlpha * 0.55f, windowThirdWorld * 0.22f * pulse);

  constexpr int kRayCount = 24;
  for (int ray = 0; ray < kRayCount; ++ray) {
    const float t = static_cast<float>(ray) / static_cast<float>(kRayCount);
    const float angle = birthHeading + t * kTwoPi + spin;
    const float dirX = std::sin(angle);
    const float dirZ = std::cos(angle);
    const float tipX = hubX + dirX * burstRadius;
    const float tipZ = hubZ + dirZ * burstRadius;

    const float hueShift = std::sin(t * kTwoPi * 3.0f + age * 8.0f) * 0.5f + 0.5f;
    const float r = 0.98f + hueShift * 0.02f;
    const float g = 0.45f + hueShift * 0.55f;
    const float b = 0.22f + (1.0f - hueShift) * 0.45f;
    const float rayAlpha = burstAlpha * (0.72f + 0.28f * (1.0f - age));
    const float halfWidth =
        worldPerPx * 4.5f * (1.0f - age * 0.25f) * (0.65f + 0.35f * pulse);

    appendGroundLinkStrip(verts, hubX, hubZ, tipX, tipZ, y, halfWidth, r, g, b, rayAlpha);

    const float midX = hubX + dirX * burstRadius * 0.55f;
    const float midZ = hubZ + dirZ * burstRadius * 0.55f;
    appendCellBillboard(verts, midX, y + 0.04f, midZ, eyeX, eyeY, eyeZ, 1.0f, 0.92f, 0.48f,
                        rayAlpha * 0.75f, worldPerPx * 14.0f * (1.0f - age * 0.4f));

    const float sparkSize = worldPerPx * 18.0f * (1.0f - age * 0.35f);
    appendCellBillboard(verts, tipX, y + 0.06f, tipZ, eyeX, eyeY, eyeZ, 1.0f, 0.88f, 0.35f,
                        rayAlpha, sparkSize);
  }

  for (int ring = 0; ring < 3; ++ring) {
    const float ringAge = std::clamp(age - static_cast<float>(ring) * 0.12f, 0.0f, 1.0f);
    if (ringAge <= 0.0f) {
      continue;
    }
    const float thisRadius = ringRadius * (0.6f + static_cast<float>(ring) * 0.35f + ringAge * 0.4f);
    constexpr int kRingSegments = 20;
    for (int seg = 0; seg < kRingSegments; ++seg) {
      const float a0 = birthHeading + (static_cast<float>(seg) / static_cast<float>(kRingSegments)) *
                                          kTwoPi +
                       spin * (0.35f + static_cast<float>(ring) * 0.2f);
      const float a1 =
          birthHeading +
          (static_cast<float>(seg + 1) / static_cast<float>(kRingSegments)) * kTwoPi +
          spin * (0.35f + static_cast<float>(ring) * 0.2f);
      const float x0 = hubX + std::sin(a0) * thisRadius;
      const float z0 = hubZ + std::cos(a0) * thisRadius;
      const float x1 = hubX + std::sin(a1) * thisRadius;
      const float z1 = hubZ + std::cos(a1) * thisRadius;
      appendGroundLinkStrip(verts, x0, z0, x1, z1, y - 0.03f * static_cast<float>(ring),
                            worldPerPx * 3.2f, 1.0f, 0.78f + static_cast<float>(ring) * 0.08f,
                            0.95f, burstAlpha * 0.55f * (1.0f - ringAge * 0.55f));
    }
  }

  const float spawnOffset = kParthenogenesisSpawnOffsetFactor * windowThirdWorld * 0.35f;
  const float spawnX = hubX + std::sin(birthHeading) * spawnOffset;
  const float spawnZ = hubZ + std::cos(birthHeading) * spawnOffset;
  appendHeadingChevron(verts, spawnX, y, spawnZ, birthHeading, windowThirdWorld * 0.28f, 1.0f,
                       0.92f, 0.38f, burstAlpha * 0.95f);
  appendHeadingChevron(verts, spawnX, y + 0.05f, spawnZ, birthHeading + 0.35f,
                       windowThirdWorld * 0.18f, 1.0f, 0.65f, 0.95f, burstAlpha * 0.7f);
}

void appendGroundCircleRing(std::vector<CellVertex>& verts, float cx, float cz, float y,
                            float radius, int segments, float halfWidth, float r, float g, float b,
                            float a) {
  if (radius <= 0.0f || segments < 3) {
    return;
  }
  for (int seg = 0; seg < segments; ++seg) {
    const float t0 = static_cast<float>(seg) / static_cast<float>(segments);
    const float t1 = static_cast<float>(seg + 1) / static_cast<float>(segments);
    const float a0 = t0 * kTwoPi;
    const float a1 = t1 * kTwoPi;
    appendGroundLinkStrip(verts, cx + std::sin(a0) * radius, cz + std::cos(a0) * radius,
                          cx + std::sin(a1) * radius, cz + std::cos(a1) * radius, y, halfWidth, r,
                          g, b, a);
  }
}

void appendPerceptorFocusArc(std::vector<CellVertex>& verts, float cx, float cz, float y,
                             float heading, float halfAngle, float radius, float halfWidth,
                             float r, float g, float b, float a) {
  if (radius <= 0.0f || halfAngle <= 0.0f) {
    return;
  }
  constexpr int kArcSegments = 24;
  const float start = heading - halfAngle;
  const float end = heading + halfAngle;
  const float sx = cx + std::sin(start) * radius;
  const float sz = cz + std::cos(start) * radius;
  const float ex = cx + std::sin(end) * radius;
  const float ez = cz + std::cos(end) * radius;
  appendGroundLinkStrip(verts, cx, cz, sx, sz, y, halfWidth, r, g, b, a * 0.85f);
  appendGroundLinkStrip(verts, cx, cz, ex, ez, y, halfWidth, r, g, b, a * 0.85f);
  for (int seg = 0; seg < kArcSegments; ++seg) {
    const float u0 = static_cast<float>(seg) / static_cast<float>(kArcSegments);
    const float u1 = static_cast<float>(seg + 1) / static_cast<float>(kArcSegments);
    const float ang0 = start + (end - start) * u0;
    const float ang1 = start + (end - start) * u1;
    appendGroundLinkStrip(verts, cx + std::sin(ang0) * radius, cz + std::cos(ang0) * radius,
                          cx + std::sin(ang1) * radius, cz + std::cos(ang1) * radius, y,
                          halfWidth, r, g, b, a);
    if (seg % 3 == 0) {
      const float midAng = (ang0 + ang1) * 0.5f;
      appendGroundLinkStrip(verts, cx, cz, cx + std::sin(midAng) * radius * 0.55f,
                            cz + std::cos(midAng) * radius * 0.55f, y, halfWidth * 0.65f, r, g,
                            b, a * 0.35f);
    }
  }
}

// --- The world view's elements: one colour and one shape each (the HUD legend draws these) ---

namespace {

// Cell bodies by kind.
constexpr ViewColour kMouthBody{1.0f, 0.55f, 0.22f, 1.0f};
constexpr ViewColour kPerceptorBody{0.35f, 0.78f, 0.95f, 1.0f};
constexpr ViewColour kActuatorBody{0.55f, 0.95f, 0.45f, 1.0f};
constexpr ViewColour kComputerBody{0.98f, 0.92f, 0.45f, 1.0f};
constexpr ViewColour kStemBody{0.55f, 0.82f, 0.95f, 1.0f};
// The small-cell marker ring (legibility overlay).
constexpr ViewColour kCellMarker{0.72f, 0.95f, 1.0f, 0.45f};
// Bones: held between two live cells, or open (a dead cell's or a free tip's).
constexpr ViewColour kBoneHeld{0.86f, 0.82f, 0.70f, 0.9f};
constexpr ViewColour kBoneOpen{0.62f, 0.58f, 0.52f, 0.7f};
// Muscle bundle (CAMP skeleton visual): a line and a strip.
constexpr ViewColour kMuscleLine{0.98f, 0.88f, 0.22f, 1.0f};
constexpr ViewColour kMuscleStrip{0.72f, 0.96f, 0.34f, 1.0f};
// Axon stub (bodies without the CAMP skeleton visual).
constexpr ViewColour kAxonStub{0.72f, 0.86f, 0.34f, 0.92f};
// Heading chevron: idle, and on a tick the flagellum's stroke was paid.
constexpr ViewColour kHeadingIdle{0.28f, 0.98f, 1.0f, 0.75f};
constexpr ViewColour kHeadingStroke{0.55f, 1.0f, 1.0f, 1.0f};
// Neuron diagnostics overlay (V).
constexpr ViewColour kTasteRing{0.25f, 0.92f, 0.95f, 0.42f};
constexpr ViewColour kStickyRing{0.98f, 0.88f, 0.22f, 0.55f};
constexpr ViewColour kBiteRing{1.0f, 0.45f, 0.18f, 0.62f};
constexpr ViewColour kTasteFlash{0.35f, 1.0f, 0.55f, 0.75f};

}  // namespace

ViewColour cellBodyColour(NeuronType neuron) {
  switch (neuron) {
    case NeuronType::Mouth:
      return kMouthBody;
    case NeuronType::Perceptor:
      return kPerceptorBody;
    case NeuronType::Actuator:
      return kActuatorBody;
    case NeuronType::Computer:
      return kComputerBody;
    case NeuronType::Placenta:  // the look it always had
    case NeuronType::None:
      return kStemBody;
  }
  return kCellMarker;
}

void appendCellBody(std::vector<CellVertex>& verts, NeuronType neuron, float wx, float wy, float wz,
                    float eyeX, float eyeY, float eyeZ, float alpha, float halfSize) {
  const ViewColour c = cellBodyColour(neuron);
  appendCellBillboard(verts, wx, wy, wz, eyeX, eyeY, eyeZ, c.r, c.g, c.b, alpha * c.a, halfSize);
}

void appendCellMarkerRing(std::vector<CellVertex>& verts, float cx, float cz, float y,
                          float markerRadius, float worldPerPx, float alpha) {
  appendGroundCircleRing(verts, cx, cz, y, markerRadius, 20, std::max(worldPerPx * 0.6f, 1.0e-4f),
                         kCellMarker.r, kCellMarker.g, kCellMarker.b, alpha * kCellMarker.a);
}

void appendBoneStrip(std::vector<CellVertex>& verts, float ax, float az, float bx, float bz,
                     float y, bool open, float alpha) {
  const ViewColour& c = open ? kBoneOpen : kBoneHeld;
  appendGroundLinkStrip(verts, ax, az, bx, bz, y, kBoneColliderRadius, c.r, c.g, c.b,
                        alpha * c.a);
}

void appendMuscleLink(std::vector<OrganismLineVertex>& lineVerts, std::vector<CellVertex>& verts,
                      float px, float pz, float cx, float cz, float y, float halfWidth,
                      float alpha) {
  appendMuscleLine(lineVerts, px, y, pz, cx, y, cz, kMuscleLine.r, kMuscleLine.g, kMuscleLine.b,
                   alpha * kMuscleLine.a);
  appendGroundLinkStrip(verts, px, pz, cx, cz, y, halfWidth, kMuscleStrip.r, kMuscleStrip.g,
                        kMuscleStrip.b, alpha * kMuscleStrip.a);
}

void appendAxonStub(std::vector<CellVertex>& verts, float sx, float sz, float ex, float ez, float y,
                    float halfWidth, float alpha) {
  appendGroundLinkStrip(verts, sx, sz, ex, ez, y, halfWidth, kAxonStub.r, kAxonStub.g, kAxonStub.b,
                        alpha * kAxonStub.a);
}

void appendHeadingMark(std::vector<CellVertex>& verts, float wx, float wy, float wz, float heading,
                       float length, bool strokePaid, float alpha) {
  const ViewColour& c = strokePaid ? kHeadingStroke : kHeadingIdle;
  appendHeadingChevron(verts, wx, wy, wz, heading, length * (strokePaid ? 1.35f : 1.0f), c.r, c.g,
                       c.b, alpha * c.a);
}

void appendTasteRing(std::vector<CellVertex>& verts, float cx, float cz, float y, float radius,
                     float lineWidth) {
  appendGroundCircleRing(verts, cx, cz, y, radius, 48, lineWidth, kTasteRing.r, kTasteRing.g,
                         kTasteRing.b, kTasteRing.a);
}

void appendStickyRing(std::vector<CellVertex>& verts, float cx, float cz, float y, float radius,
                      float lineWidth) {
  appendGroundCircleRing(verts, cx, cz, y, radius, 36, lineWidth, kStickyRing.r, kStickyRing.g,
                         kStickyRing.b, kStickyRing.a);
}

void appendBiteRing(std::vector<CellVertex>& verts, float cx, float cz, float y, float radius,
                    float lineWidth) {
  appendGroundCircleRing(verts, cx, cz, y, radius, 28, lineWidth, kBiteRing.r, kBiteRing.g,
                         kBiteRing.b, kBiteRing.a);
}

void appendTasteFlash(std::vector<CellVertex>& verts, float cx, float cz, float y, float biteRadius,
                      float lineWidth) {
  appendGroundCircleRing(verts, cx, cz, y, biteRadius * 1.08f, 28, lineWidth * 1.35f,
                         kTasteFlash.r, kTasteFlash.g, kTasteFlash.b, kTasteFlash.a);
}

void appendPerceptorCone(std::vector<CellVertex>& verts, float cx, float cz, float y, float heading,
                         float halfAngle, float radius, float lineWidth, float intensity) {
  const float arcAlpha = 0.38f + 0.24f * intensity;
  const float arcG = 0.72f + 0.26f * intensity;
  appendPerceptorFocusArc(verts, cx, cz, y, heading, halfAngle, radius, lineWidth, 0.35f, arcG,
                          0.78f, arcAlpha);
}

namespace {

OrganismSpriteInstance makeSpriteInstance(const char* atlasId, const char* clipName, float wx,
                                          float wy, float wz, float halfSizeWorld, float alpha,
                                          float simTimeSec) {
  OrganismSpriteInstance sprite;
  sprite.atlasId = atlasId;
  sprite.clipName = clipName;
  sprite.draw.worldX = wx;
  sprite.draw.worldY = wy;
  sprite.draw.worldZ = wz;
  sprite.draw.halfSizeWorld = halfSizeWorld;
  sprite.draw.tintR = 1.0f;
  sprite.draw.tintG = 1.0f;
  sprite.draw.tintB = 1.0f;
  sprite.draw.tintA = alpha;
  sprite.draw.animTimeSec = simTimeSec;
  return sprite;
}

}  // namespace

void appendCellVisual(std::vector<CellVertex>& verts, std::vector<OrganismSpriteInstance>& sprites,
                      NeuronType neuron, bool campVisual, const OrganismDrawSpriteSupport& support,
                      float wx, float wy, float wz, float eyeX, float eyeY, float eyeZ, float alpha,
                      float halfSize, float simTimeSec) {
  // Sprites (bodies without the CAMP skeleton visual, the gen-0 kite among them, when the atlas
  // loaded); otherwise the coloured disc.
  const char* atlas = nullptr;
  const char* clip = nullptr;
  if (!campVisual) {
    if (neuron == NeuronType::Mouth && support.mouthSprites()) {
      atlas = "mouth";
      clip = "mouth_idle";
    } else if (neuron == NeuronType::Perceptor && support.perceptorSprites()) {
      atlas = "perceptor";
      clip = "eye_open";
    } else if (neuron == NeuronType::Actuator && support.actuatorSprites()) {
      atlas = "actuator";
      clip = "flagella_idle";
    }
  }
  if (atlas != nullptr) {
    sprites.push_back(makeSpriteInstance(atlas, clip, wx, wy, wz, halfSize, alpha, simTimeSec));
  } else {
    appendCellBody(verts, neuron, wx, wy, wz, eyeX, eyeY, eyeZ, alpha, halfSize);
  }
}

OrganismDrawBatch buildOrganismDrawBatch(const std::vector<Organism>& organisms, float eyeX,
                                         float eyeY, float eyeZ, const engine::core::gfx::Mat4& mvp,
                                         int viewportW, int viewportH, std::uint64_t simTick,
                                         float fixedSimHz, float cellSize,
                                         bool showNeuronDiagnostics,
                                         OrganismDrawSpriteSupport spriteSupport,
                                         OrganismDrawOptions options) {
  if (options.billboardsOnly) {
    spriteSupport.billboardsOnly = true;
  }
  OrganismDrawBatch batch;
  batch.cellVerts.reserve(organisms.size() * 128);

  for (const Organism& organism : organisms) {
    if (!organism.alive) {
      continue;
    }

    const float fill = static_cast<float>(totalOrganismFuel(organism)) /
                       static_cast<float>(kStemCellStorageMaxBytes);
    const float alpha = 0.55f + 0.45f * std::min(1.0f, fill);

    Organism::RenderNodePoseMap renderPoses;
    if (options.world != nullptr) {
      organism.sampleArticulatedRenderPoses(*options.world, cellSize, kTerrainHeightScale,
                                            renderPoses);
    }

    const SkeletonNode* hub = organism.findNode(organism.rootNodeId);
    float hubRefX = 0.0f;
    float hubRefY = 0.0f;
    float hubRefZ = 0.0f;
    if (hub != nullptr) {
      const auto hubPose = renderPoses.find(hub->id);
      if (hubPose != renderPoses.end()) {
        hubRefX = hubPose->second[0];
        hubRefY = hubPose->second[1];
        hubRefZ = hubPose->second[2];
      } else {
        hubRefX = hub->worldX;
        hubRefY = hub->worldY;
        hubRefZ = hub->worldZ;
      }
    }
    const float hubWorldPerPx =
        hub != nullptr ? worldUnitsPerPixel(mvp, viewportW, viewportH, hubRefX, hubRefY, hubRefZ)
                       : worldUnitsPerPixel(mvp, viewportW, viewportH, 0.0f, 0.0f, 0.0f);

    auto visualPos = [&](const SkeletonNode& node, float& vx, float& vy, float& vz) {
      const auto posed = renderPoses.find(node.id);
      if (posed != renderPoses.end()) {
        const float py = posed->second[1];
        if (std::isfinite(posed->second[0]) && std::isfinite(py) &&
            std::isfinite(posed->second[2]) && py > -100.0f && py < 500.0f) {
          vx = posed->second[0];
          vy = py + kOrganismRenderLiftY;
          vz = posed->second[2];
          return;
        }
      }
      if (hub != nullptr) {
        campVisualNodePosition(organism, node, *hub, hubWorldPerPx, vx, vy, vz);
      } else {
        vx = node.worldX;
        vy = node.worldY + kOrganismRenderLiftY;
        vz = node.worldZ;
      }
    };

    const bool campVisual = organismUsesCampSkeletonVisual(organism);

    // Bones (2026-11-26: every axon is a bone): each bone collider at its collider thickness in
    // world units (2 x kBoneColliderRadius), at every zoom: the kinematic tree's edges and the
    // open bones, a dead cell's and a free tip's included (AxonBones.hpp).
    {
      std::vector<BoneSegment> segments;
      collectBoneSegments(organism, segments);
      for (const BoneSegment& bone : segments) {
        const SkeletonNode* a = organism.findNode(bone.keyA);
        const SkeletonNode* b = bone.keyB != 0 ? organism.findNode(bone.keyB) : nullptr;
        if (a == nullptr) {
          continue;
        }
        float ax = bone.ax;
        float ay = a->worldY + kOrganismRenderLiftY;
        float az = bone.az;
        if (a->alive) {
          visualPos(*a, ax, ay, az);
        }
        float bx = bone.bx;
        float by = ay;
        float bz = bone.bz;
        if (b != nullptr && b->alive) {
          visualPos(*b, bx, by, bz);
        }
        const bool open = b == nullptr || !a->alive || !b->alive;
        const float y = (ay + by) * 0.5f;
        appendBoneStrip(batch.cellVerts, ax, az, bx, bz, y, open, alpha);
      }
    }

    if (campVisual) {
      for (const SkeletonLink& link : organism.skeletonLinks()) {
        const SkeletonNode* parent = organism.findNode(link.parentNodeId);
        const SkeletonNode* child = organism.findNode(link.childNodeId);
        if (parent == nullptr || child == nullptr || !link.muscleBundle || !parent->alive ||
            !child->alive) {
          continue;
        }
        float px = 0.0f;
        float py = 0.0f;
        float pz = 0.0f;
        float cx = 0.0f;
        float cy = 0.0f;
        float cz = 0.0f;
        visualPos(*parent, px, py, pz);
        visualPos(*child, cx, cy, cz);
        const float worldPerPx = worldUnitsPerPixel(mvp, viewportW, viewportH, px, py, pz);
        const float halfWidth = (kNeuralAxonWidthPx * 0.5f) * worldPerPx;
        const float linkY = (py + cy) * 0.5f;
        appendMuscleLink(batch.boneLineVerts, batch.cellVerts, px, pz, cx, cz, linkY, halfWidth,
                         alpha);
      }
    } else {
      for (const NeuralAxon& axon : organism.neuralAxons) {
        const SkeletonNode* src = organism.findNode(axon.srcNodeId);
        const SkeletonNode* dst = organism.findNode(axon.dstNodeId);
        const bool srcDangling = axon.uncappedNodeId == axon.srcNodeId;
        const bool dstDangling = axon.uncappedNodeId == axon.dstNodeId;
        if (!srcDangling && src == nullptr) {
          continue;
        }
        if (!dstDangling && dst == nullptr) {
          continue;
        }
        float sx = 0.0f;
        float sy = 0.0f;
        float sz = 0.0f;
        float dx = 0.0f;
        float dy = 0.0f;
        float dz = 0.0f;
        if (srcDangling) {
          axonUncappedWorldPos(organism, axon, sx, sz);
          sy = (src != nullptr ? src->worldY : 0.0f) + 0.06f;
        } else {
          visualPos(*src, sx, sy, sz);
        }
        if (dstDangling) {
          axonUncappedWorldPos(organism, axon, dx, dz);
          dy = (dst != nullptr ? dst->worldY : 0.0f) + 0.06f;
        } else {
          visualPos(*dst, dx, dy, dz);
        }
        const float worldPerPx = worldUnitsPerPixel(mvp, viewportW, viewportH, sx, sy, sz);
        const float halfWidth = (kNeuralAxonWidthPx * 0.5f) * worldPerPx;
        const float segDx = dx - sx;
        const float segDz = dz - sz;
        const float segLen = std::hypot(segDx, segDz);
        const float maxAxonLen = kNeuralAxonMaxLengthPx * worldPerPx;
        float endX = dx;
        float endZ = dz;
        if (segLen > maxAxonLen + 1.0e-5f) {
          endX = sx + segDx * (maxAxonLen / segLen);
          endZ = sz + segDz * (maxAxonLen / segLen);
        }
        appendAxonStub(batch.cellVerts, sx, sz, endX, endZ, sy + 0.06f, halfWidth, alpha);
      }
    }

    if (const SkeletonNode* root = organism.findNode(organism.rootNodeId)) {
      const SkeletonNode* headingAnchor = root;
      if (organismUsesCampSkeletonVisual(organism)) {
        headingAnchor = campHeadingAnchor(organism);
      }
      const bool showHeading =
          (root->neuron == NeuronType::Computer && organism.mouthCount() > 0) ||
          (root->neuron == NeuronType::Actuator && organism.hasActuatorNeurons()) ||
          organismUsesCampSkeletonVisual(organism);
      if (showHeading && headingAnchor != nullptr) {
        const bool torpedoChain = organismHasCampTorpedoChain(organism);
        if (!torpedoChain) {
          float ax = headingAnchor->worldX;
          float ay = headingAnchor->worldY;
          float az = headingAnchor->worldZ;
          visualPos(*headingAnchor, ax, ay, az);
          const float worldPerPx =
              worldUnitsPerPixel(mvp, viewportW, viewportH, ax, ay, az);
          const float chevronLen = kNeuralAxonMaxLengthPx * worldPerPx;
          appendHeadingMark(batch.cellVerts, ax, ay, az, campRenderBodyYaw(organism), chevronLen,
                            organism.lastStrokePaid, alpha);
        }
      }
    }

    for (const SkeletonNode& node : organism.nodes) {
      if (!node.alive) {
        continue;
      }
      float vx = 0.0f;
      float vy = 0.0f;
      float vz = 0.0f;
      visualPos(node, vx, vy, vz);
      const float worldPerPx = worldUnitsPerPixel(mvp, viewportW, viewportH, vx, vy, vz);
      // The body: the cell's collider disc at its world radius, whatever the zoom.
      const float halfSize = cellColliderRadius(cellSize);
      const float simTimeSec =
          fixedSimHz > 0.0f ? static_cast<float>(simTick) / fixedSimHz : 0.0f;

      // Legibility overlay: a cell smaller on screen than the marker gets a thin ring of the
      // marker's size around it, so it can still be found when zoomed out. It is a ring, not a
      // fill, and does not collide.
      const float markerRadius = kCellMarkerMinDiameterPx * 0.5f * worldPerPx;
      if (markerRadius > halfSize) {
        appendCellMarkerRing(batch.cellVerts, vx, vz, vy, markerRadius, worldPerPx, alpha);
      }

      if (showNeuronDiagnostics && organismUsesCampNeuronPhases(organism)) {
        const float diagY = vy + 0.03f;
        const float lineWidth = std::max(worldPerPx * 1.8f, 0.015f);
        // Taste ring on every cell that stem-tastes, at its own heritable radius.
        if (capacity::stemTastes(node)) {
          appendTasteRing(batch.cellVerts, vx, vz, diagY, capacity::tasteRadius(node, cellSize),
                          lineWidth);
        }
        if (node.neuron == NeuronType::Mouth) {
          const float stickyR = cellSize * kMouthStickyRadiusFactor;
          const float biteR = cellSize * kMouthContactRadiusFactor;
          appendStickyRing(batch.cellVerts, vx, vz, diagY + 0.004f, stickyR, lineWidth);
          appendBiteRing(batch.cellVerts, vx, vz, diagY + 0.008f, biteR, lineWidth);
          if (node.tasteSalience > kOrganismCampReflexMinValence) {
            appendTasteFlash(batch.cellVerts, vx, vz, diagY + 0.012f, biteR, lineWidth);
          }
        } else if (node.neuron == NeuronType::Perceptor) {
          const float senseR = perceptorDiagnosticSenseRadius(cellSize, organism, node);
          // The perceptor's cone, fixed in the body frame (D94). Brighter arc = more energon in
          // the cone.
          const float arcHeading = campLocomotionBodyYaw(organism) + senseConeLinkTurn(node);
          appendPerceptorCone(batch.cellVerts, vx, vz, diagY + 0.01f, arcHeading,
                              node.senseConeHalfAngle, senseR, lineWidth, node.perceptIntensity);
        }
      }

      appendCellVisual(batch.cellVerts, batch.spriteInstances, node.neuron, campVisual,
                       spriteSupport, vx, vy, vz, eyeX, eyeY, eyeZ, alpha, halfSize, simTimeSec);
    }

    if (organism.parthenogenesisCelebrationStartTick != 0 && hub != nullptr) {
      float hx = hub->worldX;
      float hy = hub->worldY;
      float hz = hub->worldZ;
      visualPos(*hub, hx, hy, hz);
      appendBirthFirework(batch.cellVerts, eyeX, eyeY, eyeZ, hx, hy, hz,
                          organism.parthenogenesisBirthHeading, hubWorldPerPx, alpha, simTick,
                          organism.parthenogenesisCelebrationStartTick, viewportW, viewportH);
    }
  }

  return batch;
}

}  // namespace evolab::game
