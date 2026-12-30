#pragma once
#include "EditorPrefs.hpp"
#include "Selection.hpp"
#include "../ui/Theme.hpp"
#include <Game.hpp>
#include <glm/glm.hpp>
#include <imgui.h>

namespace fr {

struct ViewportRect {
  float x = 0, y = 0, w = 1, h = 1;
  bool valid() const { return w >= 4.f && h >= 4.f; }
  bool contains(ImVec2 p) const {
    return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h;
  }
};

struct Ray {
  glm::dvec3 origin{};
  glm::dvec3 dir{0, 0, -1};
};

// Camera-relative projection matching FarReach Vulkan shaders exactly.
bool projectPoint(const Camera &cam, const ViewportRect &vp,
                  const glm::dvec3 &worldPos, ImVec2 &outScreen,
                  float *outDepth = nullptr);
Ray screenToRay(const Camera &cam, const ViewportRect &vp, ImVec2 screenPos);
glm::vec3 objectHalfExtents(const Object &o);
int pickObject(const Project &doc, const SelectionState &sel,
               const Camera &cam, const ViewportRect &vp, ImVec2 mousePos);

// Wireframe visualizers drawn via ImDrawList clipped to viewport.
void drawWireBox(ImDrawList *dl, const Camera &cam, const ViewportRect &vp,
                 const glm::dvec3 &center, const glm::quat &rot,
                 const glm::vec3 &halfExtents, ImU32 color,
                 float thickness = 1.4f, bool dashed = false);
void drawWireSphere(ImDrawList *dl, const Camera &cam, const ViewportRect &vp,
                    const glm::dvec3 &center, float radius, ImU32 color,
                    float thickness = 1.2f, int segments = 24);
void drawWireCapsule(ImDrawList *dl, const Camera &cam, const ViewportRect &vp,
                     const glm::dvec3 &center, float radius, float height,
                     ImU32 color, float thickness = 1.3f);

void drawSceneOverlays(ImDrawList *dl, const Project &doc,
                       const SelectionState &sel, const Camera &cam,
                       const ViewportRect &vp, const EditorPrefs &prefs,
                       const ThemePalette &pal);

void drawAnimationDebugOverlays(
    ImDrawList *dl, const Project &doc, const SelectionState &sel,
    const Camera &cam, const ViewportRect &vp, const EditorPrefs &prefs,
    const ThemePalette &pal, const std::function<const Rig *(Mesh)> &getRig,
    const Game *liveGame, int selectedIkIndex);

} // namespace fr
