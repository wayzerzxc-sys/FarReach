#pragma once
#include "../tools/EditorPrefs.hpp"
#include "../ui/Theme.hpp"
#include <functional>

namespace fr {

struct PreferencesCallbacks {
  std::function<void()> applyThemeAndScale;
  std::function<void()> reloadFonts;
  std::function<void()> resetLayout;
  std::function<void()> savePrefs;
  std::function<void(bool vsync)> setVsync;
};

void drawPreferencesPanel(EditorPrefs &prefs, const ThemePalette &pal,
                          const EditorFonts &fonts,
                          const PreferencesCallbacks &cb);

} // namespace fr
