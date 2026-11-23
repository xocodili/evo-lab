#pragma once

#include "engine/core/gfx/TextOverlay.hpp"
#include "engine/core/gfx/UiFont.hpp"

#include <string>

namespace engine::core::gfx {

// Fixed-size labeled panel for HUD / inspector overlays. Rendering lives in the engine;
// game code supplies text content and layout templates only.
class TextPanel {
public:
  bool init(const UiFont& font, const std::string& sizeTemplate,
            TextOverlayAnchor anchor = TextOverlayAnchor::TopRight);
  void shutdown();

  void draw(const std::string& text, int viewportW, int viewportH);
  bool initialized() const { return initialized_; }

private:
  TextOverlay overlay_;
  TextOverlayAnchor anchor_ = TextOverlayAnchor::TopRight;
  bool initialized_ = false;
};

}  // namespace engine::core::gfx
