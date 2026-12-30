#pragma once
#include "../tools/Selection.hpp"
#include "../tools/UndoHistory.hpp"
#include "../ui/Theme.hpp"
#include <Game.hpp>
#include <functional>
#include <string>

namespace fr {

enum class HierarchyFilter { All = 0, Meshes, Lights, Physics, Scripts };

struct HierarchyState {
  char search[128]{};
  HierarchyFilter filter = HierarchyFilter::All;
  std::string renamingGuid;
  char renameBuf[256]{};
  bool startRenameFocus = false;
  std::vector<int> lastVisibleOrder;

  void beginRename(const Object &o);
};

struct HierarchyCallbacks {
  std::function<void(const std::string &kind)> createEntity;
  std::function<void()> duplicateSelected;
  std::function<void()> deleteSelected;
  std::function<void(int idx)> focusObject;
  std::function<void(const fs::path &modelPath)> importModel;
  std::function<void(int idx, const fs::path &scriptPath)> assignScript;
  std::function<void()> markDirty;
};

void drawHierarchyPanel(HierarchyState &state, Project &doc,
                        SelectionState &sel, UndoHistory &undo, bool playing,
                        const ThemePalette &pal, const EditorFonts &fonts,
                        const HierarchyCallbacks &cb, bool *open, double now);

} // namespace fr
