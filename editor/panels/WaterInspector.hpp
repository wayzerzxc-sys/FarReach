#pragma once
#include "../tools/UndoHistory.hpp"
#include "../ui/Theme.hpp"
#include <Game.hpp>
#include <functional>

namespace fr {

struct WaterInspectorCallbacks {
  std::function<void()> markDirty;
};

void drawWaterInspector(Object &o, int idx, UndoHistory &undo,
                        const ThemePalette &pal, const EditorFonts &fonts,
                        const WaterInspectorCallbacks &cb, double now);

} // namespace fr
