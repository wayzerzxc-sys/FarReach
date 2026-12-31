#pragma once
#include "../tools/UndoHistory.hpp"
#include "../ui/Theme.hpp"
#include <Game.hpp>
#include <functional>

namespace fr {

struct InspectorState;
struct ParticleInspectorCallbacks {
  std::function<void()> markDirty;
  std::function<void()> onBurst;
  std::function<void()> onClear;
  std::function<uint32_t()> liveCount;
};

void drawParticleInspector(InspectorState &state, Object &o, int idx, UndoHistory &undo,
                           const ThemePalette &pal, const EditorFonts &fonts,
                           const ParticleInspectorCallbacks &cb, double now);

} // namespace fr
