#pragma once
#include "../tools/EditorPrefs.hpp"
#include "../ui/Theme.hpp"
#include <Game.hpp>
#include <functional>
#include <string>
#include <vector>

namespace fr {

struct EnvironmentCallbacks {
  std::function<void(const std::string &name)> applyPreset;
  std::function<void(const std::string &name)> savePreset;
  std::function<std::vector<fs::path>()> userPresets;
  std::function<void()> markDirty;
  std::function<std::string()> giStatus;
  std::function<void()> bakeGi;
};

void drawEnvironmentPanel(Project &doc, Engine &engine, EditorPrefs &prefs,
                          bool playing, const std::string &gpuName,
                          const ThemePalette &pal, const EditorFonts &fonts,
                          const EnvironmentCallbacks &cb, bool *open);

} // namespace fr
