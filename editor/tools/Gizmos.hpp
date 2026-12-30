#pragma once
#include "EditorPrefs.hpp"
#include "Picking.hpp"
#include "Selection.hpp"
#include "../ui/Theme.hpp"
#include "UndoHistory.hpp"
#include <Game.hpp>
#include <imgui.h>

namespace fr {

enum class GizmoTool { Select = 0, Move = 1, Rotate = 2, Scale = 3 };
enum class GizmoSpace { World = 0, Local = 1 };

struct GizmoState {
  GizmoTool tool = GizmoTool::Move;
  GizmoSpace space = GizmoSpace::World;
  int hoveredAxis = -1; // -1 none, 0=X, 1=Y, 2=Z, 3=uniform/free
  int activeAxis = -1;
  bool dragging = false;
  int selectedIkIndex = -1; // >=0 drags selected object's IK target instead of object transform.

  // Start state captured on drag begin
  glm::dvec3 startPos{};
  glm::vec3 startAngles{};
  glm::vec3 startScale{1.f};
  glm::dvec3 dragOrigin{};
  glm::dvec3 dragPlaneNormal{};
  glm::dvec3 dragStartHit{};
  ImVec2 dragStartMouse{};
  glm::quat dragBasis{1, 0, 0, 0};

  // Returns true if the gizmo captured mouse interaction this frame.
  bool updateAndDraw(ImDrawList *dl, Project &doc, const SelectionState &sel,
                     const Camera &cam, const ViewportRect &vp,
                     const EditorPrefs &prefs, const ThemePalette &pal,
                     UndoHistory &undo, bool &outDirty, double now);
};

// Interactive 3D Orientation ViewCube (click faces to snap Top/Bottom/Front/Back/Left/Right).
struct ViewCubeResult {
  bool clicked = false;
  float targetYaw = 0.f;
  float targetPitch = 0.f;
};
ViewCubeResult drawOrientationCube(ImDrawList *dl, const Camera &cam,
                                   ImVec2 center, float size,
                                   const ThemePalette &pal,
                                   const EditorFonts &fonts, bool interactive);

} // namespace fr
