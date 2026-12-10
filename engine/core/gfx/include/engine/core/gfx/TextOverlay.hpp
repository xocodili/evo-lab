#pragma once

#include "engine/core/gfx/UiFont.hpp"

#include <string>

namespace engine::core::gfx {

// HUD panel chrome, shared by every overlay panel (TextOverlay and game panels that draw their own
// contents): background, top accent bar, screen margin.
struct HudPanelStyle {
  float bgR = 0.04f, bgG = 0.06f, bgB = 0.10f, bgA = 0.88f;
  float accentR = 0.35f, accentG = 0.65f, accentB = 0.95f, accentA = 0.95f;
  float accentHeight = 3.0f;
  float margin = 14.0f;
};
inline constexpr HudPanelStyle kHudPanelStyle{};

enum class TextOverlayAnchor {
  TopRight,
  BottomLeft,
};

class TextOverlay {
public:
  TextOverlay();
  ~TextOverlay();

  TextOverlay(const TextOverlay&) = delete;
  TextOverlay& operator=(const TextOverlay&) = delete;

  bool init(const UiFont& font, const std::string& sizeTemplate);
  void shutdown();
  void draw(const std::string& text, int viewportW, int viewportH,
            TextOverlayAnchor anchor = TextOverlayAnchor::TopRight);

private:
  bool initialized_ = false;
  const UiFont* font_ = nullptr;
  unsigned textTexture_ = 0;
  int atlasW_ = 0;
  int atlasH_ = 0;
  float panelW_ = 0.0f;
  float panelH_ = 0.0f;
};

}  // namespace engine::core::gfx
