#pragma once

#include "engine/core/gfx/sprites/SpriteAtlas.hpp"
#include "engine/core/gfx/sprites/SpriteTypes.hpp"

#include <vector>

namespace engine::core::gfx::sprites {

struct SpriteVertex {
  float x, y, z;
  float r, g, b, a;
  float lx, ly;
  float u, v;
};

void appendSpriteBillboard(std::vector<SpriteVertex>& out, const SpriteDrawInstance& instance,
                           const SpriteFrame& frame, const SpriteAtlas& atlas, float eyeX,
                           float eyeY, float eyeZ);

}  // namespace engine::core::gfx::sprites
