#pragma once
#include "../tools/EditorPrefs.hpp"
#include "Theme.hpp"
#include <imgui.h>

namespace fr {

struct DockLayout {
  bool initialized = false;
  bool resetRequested = false;
  bool viewportMaximized = false;
  float toolbarHeight = 40.f;
  float statusHeight = 24.f;
  ImGuiID dockspaceId = 0;

  void buildDefault(ImGuiID dockId, ImVec2 workSize);
  void beginFrame(const EditorPrefs &prefs, const ThemePalette &pal);
  void endFrame();
  void requestReset() { resetRequested = true; }
};

// Stable window IDs so DockBuilder and Window menu always match.
namespace PanelIds {
inline constexpr const char *Hierarchy   = "Иерархия###Hierarchy";
inline constexpr const char *Scene       = "Сцена###Scene";
inline constexpr const char *Game        = "Игра###Game";
inline constexpr const char *Inspector   = "Инспектор###Inspector";
inline constexpr const char *Environment = "Окружение###Environment";
inline constexpr const char *Assets      = "Ресурсы###Assets";
inline constexpr const char *Console     = "Консоль###Console";
inline constexpr const char *Preferences = "Настройки редактора###Preferences";
} // namespace PanelIds

} // namespace fr
