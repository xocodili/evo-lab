#pragma once

#include "engine/core/gfx/TextPanel.hpp"
#include "engine/core/gfx/UiFont.hpp"

#include <string>

namespace evolab::game {

class GameInspector {
public:
  bool init(const engine::core::gfx::UiFont& font);
  void shutdown();
  void draw(const std::string& text, int viewportW, int viewportH);

private:
  engine::core::gfx::TextPanel panel_;
};

}  // namespace evolab::game
