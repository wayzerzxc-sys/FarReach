#pragma once
#include "../tools/UndoHistory.hpp"
#include "../ui/Theme.hpp"
#include <Game.hpp>
#include <functional>

namespace fr {

struct MaterialInspectorCallbacks {
  std::function<void()> markDirty;
};

void drawMaterialInspector(Object &o, int idx, UndoHistory &undo,
                           const ThemePalette &pal, const EditorFonts &fonts,
                           const MaterialInspectorCallbacks &cb, double now);

} // namespace fr
