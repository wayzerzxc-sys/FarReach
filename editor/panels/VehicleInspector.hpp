#pragma once
#include "../tools/UndoHistory.hpp"
#include "../ui/Theme.hpp"
#include <Game.hpp>
#include <functional>

namespace fr {

struct VehicleInspectorCallbacks {
  std::function<void()> markDirty;
};

void drawVehicleInspector(Object &o, int idx, UndoHistory &undo, bool playing,
                          const Game *liveGame, const ThemePalette &pal,
                          const EditorFonts &fonts,
                          const VehicleInspectorCallbacks &cb, double now);

} // namespace fr
