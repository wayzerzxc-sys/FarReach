#pragma once
#include "../tools/EditorPrefs.hpp"
#include "../tools/Gizmos.hpp"
#include "../tools/Picking.hpp"
#include "../tools/Selection.hpp"
#include "../tools/UndoHistory.hpp"
#include "../ui/Dockspace.hpp"
#include "../ui/Theme.hpp"
#include <Game.hpp>
#include <functional>

namespace fr {

struct ViewportState {
  ViewportRect rect{240, 80, 900, 560};
  bool sceneHovered = false;
  bool gameHovered = false;
  bool activeIsGame = false, wasPlaying = false;
  bool orthographic = false;
  float savedFov = 65.f;
  float orthoSize = 8.f;
  bool gizmoInteracting = false;

  // Smooth camera focus interpolation (F key)
  bool focusing = false;
  glm::dvec3 focusStartPos{};
  glm::dvec3 focusTargetPos{};
  float focusProgress = 1.f;

  void startFocus(const Camera &cam, const glm::dvec3 &targetPos, float dist);
  void updateFocus(Camera &cam, float dt);
};

struct ViewportCallbacks {
  std::function<void(const fs::path &modelPath, const glm::dvec3 &dropPos)>
      dropModel;
  std::function<void(int objIdx, const fs::path &scriptPath)> dropScript;
  std::function<const Rig *(Mesh)> rig;
  const PickModelCache *pickCache = nullptr;
  std::function<void()> markDirty;
  std::function<void()> toggleMaximize;
  std::function<void()> fullscreen;
  std::function<void()> resetCamera;
};

// Draws docked Scene & Game viewport tabs (transparent background so Vulkan renders inside).
// Returns true if user clicked to select an object or interacted with gizmo/cube.
void drawViewportPanels(ViewportState &state, Project &doc,
                        SelectionState &sel, GizmoState &gizmo,
                        UndoHistory &undo, EditorPrefs &prefs,
                        DockLayout &dock, bool playing, bool paused,
                        const Game *liveGame, const ThemePalette &pal,
                        const EditorFonts &fonts, const ViewportCallbacks &cb,
                        double now);

} // namespace fr
