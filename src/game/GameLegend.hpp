#pragma once

#include "engine/core/gfx/ShaderProgram.hpp"
#include "engine/core/gfx/UiFont.hpp"

#include <string>
#include <vector>

namespace evolab::game {

class GameRenderer;

// The HUD legend (Paul, 2026-12-10: "draw the picture, then the legend of what the image is"): a
// panel of rows, a small drawing on the left made by the world view's own drawing code
// (OrganismDrawer, EnergonDrawer, the renderer's sprites) and a few words on the right. It sits at
// the top left, clear of the diagnostics (top right) and the inspector (bottom left).
class GameLegend {
public:
  GameLegend();
  ~GameLegend();

  GameLegend(const GameLegend&) = delete;
  GameLegend& operator=(const GameLegend&) = delete;

  bool init(const engine::core::gfx::UiFont& font);
  void shutdown();
  void draw(GameRenderer& renderer, int viewportW, int viewportH);

private:
  bool initialized_ = false;
  engine::core::gfx::ShaderProgram cellProgram_;
  engine::core::gfx::ShaderProgram lineProgram_;
  engine::core::gfx::ShaderProgram textProgram_;
  unsigned vao_ = 0;
  unsigned vbo_ = 0;
  unsigned labelTexture_ = 0;
  int labelW_ = 0;
  int labelH_ = 0;
  float panelW_ = 0.0f;
  float panelH_ = 0.0f;
  std::vector<float> tableX_;    // left edge of each table, from the panel's content origin
  std::vector<float> labelColX_; // left edge of each table's label column
};

}  // namespace evolab::game
