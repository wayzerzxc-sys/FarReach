#pragma once
#include "../tools/UndoHistory.hpp"
#include "../ui/Theme.hpp"
#include <Game.hpp>
#include <functional>

namespace fr {

struct FluidInspectorCallbacks {
  std::function<void()> markDirty;
};

void drawFluidInspector(Object &o, int idx, UndoHistory &undo,
                        const ThemePalette &pal, const EditorFonts &fonts,
                        const FluidInspectorCallbacks &cb, double now);

} // namespace fr
