#pragma once
#include "../tools/EditorPrefs.hpp"
#include "../tools/Selection.hpp"
#include "../tools/UndoHistory.hpp"
#include "../ui/Theme.hpp"
#include "AnimationInspector.hpp"
#include <Game.hpp>
#include <functional>
#include <string>

namespace fr {

struct ComponentClipboard {
  enum class Kind { None, Transform, Light, Physics, Character, Script };
  Kind kind = Kind::None;
  Object data;
};

struct InspectorState {
  char propSearch[128]{};
  char addCompSearch[96]{};
  char newParamKey[64]{};
  bool linkedScale = true;
  ComponentClipboard clipboard;
  AnimationInspectorState animState;
  std::string previewOwner;
  Animator preview;
  bool particlePreview = true;
  unsigned particleRevision = 0;
  char particleSearch[96]{};
  ParticleEmitter copiedEmitter;
  bool hasCopiedEmitter = false;
};

struct InspectorCallbacks {
  std::function<const Rig *(Mesh)> rig;
  std::function<void(int idx)> focusObject;
  std::function<void(int idx, bool create)> pickScript;
  std::function<void(const fs::path &file, int line)> openFileAtLine;
  std::function<void(const fs::path &file)> reloadScript;
  std::function<void()> markDirty;
  std::function<void()> deleteSelected;
  std::function<bool(const fs::path &scriptPath)> hasLuaError;
};

void drawInspectorPanel(InspectorState &state, Project &doc,
                        SelectionState &sel, UndoHistory &undo, bool playing,
                        const Game *liveGame, const EditorPrefs &prefs,
                        const ThemePalette &pal, const EditorFonts &fonts,
                        const InspectorCallbacks &cb, bool *open, double now,
                        int *selectedIkIndex = nullptr);

} // namespace fr
