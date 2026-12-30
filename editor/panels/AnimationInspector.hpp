#pragma once
#include "../tools/Selection.hpp"
#include "../tools/UndoHistory.hpp"
#include "../ui/Theme.hpp"
#include <Game.hpp>
#include <functional>

namespace fr {

struct AnimationInspectorState {
  int selectedIkIndex = -1;
  char newSocketName[64]{};
  char newEventName[64]{};
  float newEventTime = 0.0f;
};

void drawAnimationConfigInspector(
    AnimationInspectorState &animState, Object &o, int objIdx,
    const Rig *rig, UndoHistory &undo, const ThemePalette &pal,
    const EditorFonts &fonts, const std::function<void()> &markDirty,
    double now, int &outGizmoIkIndex);

} // namespace fr
