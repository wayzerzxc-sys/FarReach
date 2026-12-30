#include "Gizmos.hpp"
#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>

namespace fr {
namespace {

float distPointSegment(ImVec2 p, ImVec2 a, ImVec2 b) {
  ImVec2 ab{b.x - a.x, b.y - a.y};
  float len2 = ab.x * ab.x + ab.y * ab.y;
  if (len2 < 1e-4f) {
    float dx = p.x - a.x, dy = p.y - a.y;
    return std::sqrt(dx * dx + dy * dy);
  }
  float t = std::clamp(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / len2, 0.f, 1.f);
  float dx = p.x - (a.x + ab.x * t);
  float dy = p.y - (a.y + ab.y * t);
  return std::sqrt(dx * dx + dy * dy);
}

bool rayPlane(const Ray &r, const glm::dvec3 &p0, const glm::dvec3 &n,
              glm::dvec3 &outHit) {
  double denom = glm::dot(r.dir, n);
  if (std::abs(denom) < 1e-6)
    return false;
  double t = glm::dot(p0 - r.origin, n) / denom;
  if (t < 0.0)
    return false;
  outHit = r.origin + r.dir * t;
  return true;
}

float snapVal(float v, float step, bool enabled) {
  if (!enabled || step <= 1e-5f)
    return v;
  return std::round(v / step) * step;
}

void propagateDeltaPos(Project &doc, const std::string &parentGuid,
                       const glm::dvec3 &delta) {
  for (auto &child : doc.objects) {
    if (child.parentGuid == parentGuid) {
      child.pos += delta;
      propagateDeltaPos(doc, child.guid, delta);
    }
  }
}

} // namespace

bool GizmoState::updateAndDraw(ImDrawList *dl, Project &doc,
                               const SelectionState &sel, const Camera &cam,
                               const ViewportRect &vp, const EditorPrefs &prefs,
                               const ThemePalette &pal, UndoHistory &undo,
                               bool &outDirty, double now) {
  if (tool == GizmoTool::Select || sel.primary < 0 ||
      sel.primary >= int(doc.objects.size())) {
    hoveredAxis = -1;
    if (dragging) {
      undo.endEdit(doc, now);
      dragging = false;
      activeAxis = -1;
    }
    return false;
  }

  Object &obj = doc.objects[sel.primary];
  if (sel.isHidden(obj.guid) || sel.isLocked(obj.guid)) {
    hoveredAxis = -1;
    return false;
  }

  // Optional IK target gizmo mode: Move tool drags the selected IK target directly.
  const bool editingIkTarget =
      (tool == GizmoTool::Move && selectedIkIndex >= 0 &&
       selectedIkIndex < int(obj.animConfig.ikConstraints.size()));
  if (selectedIkIndex >= int(obj.animConfig.ikConstraints.size()))
    selectedIkIndex = -1;

  glm::quat objRot = orientation(obj.angles.y, obj.angles.x, obj.angles.z);
  glm::dvec3 gizmoPos = obj.pos;
  if (editingIkTarget) {
    const auto &ikc = obj.animConfig.ikConstraints[size_t(selectedIkIndex)];
    if (ikc.space == IKSpace::World)
      gizmoPos = ikc.targetPos;
    else
      gizmoPos = ik::modelToWorldPoint(glm::vec3(ikc.targetPos), obj.pos, objRot,
                                       obj.scale.y);
  }

  ImVec2 originScr;
  float depth = 1.f;
  if (!projectPoint(cam, vp, gizmoPos, originScr, &depth))
    return false;

  // Keep gizmo screen size visually constant regardless of distance.
  float fovTan = std::tan(glm::radians(cam.verticalFov) * 0.5f);
  float worldPerPx = (2.f * depth * fovTan) / std::max(1.f, vp.h);
  float handleLenWorld = worldPerPx * 82.f;

  glm::quat basis = (space == GizmoSpace::Local && !editingIkTarget)
                        ? objRot
                        : glm::quat(1, 0, 0, 0);
  glm::vec3 axes[3] = {
      basis * glm::vec3(1, 0, 0),
      basis * glm::vec3(0, 1, 0),
      basis * glm::vec3(0, 0, 1),
  };
  const ImVec4 axisColors[3] = {pal.axisX, pal.axisY, pal.axisZ};
  ImGuiIO &io = ImGui::GetIO();
  ImVec2 mouse = io.MousePos;
  bool overVp = vp.contains(mouse);

  // Collect selected indices (primary + multi-selected unlocked) for undo
  auto makeUndoIndices = [&]() {
    std::vector<int> idxs;
    idxs.push_back(sel.primary);
    if (!editingIkTarget) {
      for (int i = 0; i < int(doc.objects.size()); ++i)
        if (doc.objects[i].parentGuid == obj.guid)
          idxs.push_back(i);
    }
    return idxs;
  };

  // Hit-testing when not dragging
  if (!dragging) {
    hoveredAxis = -1;
    if (overVp && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
      if (tool == GizmoTool::Move || tool == GizmoTool::Scale) {
        float best = 10.f;
        for (int a = 0; a < 3; ++a) {
          ImVec2 tip;
          if (!projectPoint(cam, vp, gizmoPos + glm::dvec3(axes[a] * handleLenWorld),
                            tip))
            continue;
          float d = distPointSegment(mouse, originScr, tip);
          if (d < best) {
            best = d;
            hoveredAxis = a;
          }
        }
        if (tool == GizmoTool::Scale) {
          float dc = std::hypot(mouse.x - originScr.x, mouse.y - originScr.y);
          if (dc < 13.f)
            hoveredAxis = 3; // uniform scale center handle
        }
      } else if (tool == GizmoTool::Rotate) {
        const int segs = 40;
        float rWorld = handleLenWorld * 0.9f;
        float best = 9.f;
        for (int a = 0; a < 3; ++a) {
          glm::vec3 u = axes[(a + 1) % 3], v = axes[(a + 2) % 3];
          ImVec2 prev{};
          bool hasPrev = false;
          for (int s = 0; s <= segs; ++s) {
            float ang = float(s) / float(segs) * glm::two_pi<float>();
            glm::dvec3 wp =
                gizmoPos + glm::dvec3((u * std::cos(ang) + v * std::sin(ang)) * rWorld);
            ImVec2 sp;
            if (projectPoint(cam, vp, wp, sp)) {
              if (hasPrev) {
                float d = distPointSegment(mouse, prev, sp);
                if (d < best) {
                  best = d;
                  hoveredAxis = a;
                }
              }
              prev = sp;
              hasPrev = true;
            }
          }
        }
      }
    }

    if (hoveredAxis >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      dragging = true;
      activeAxis = hoveredAxis;
      startPos = gizmoPos;
      startAngles = obj.angles;
      startScale = obj.scale;
      dragOrigin = gizmoPos;
      dragBasis = basis;
      dragStartMouse = mouse;
      glm::vec3 camFwd = glm::normalize(cam.rotation * glm::vec3(0, 0, -1));
      if (activeAxis < 3) {
        glm::vec3 axis = axes[activeAxis];
        glm::vec3 side = glm::cross(axis, camFwd);
        glm::vec3 n = glm::cross(side, axis);
        if (glm::length(n) < 1e-4f)
          n = -camFwd;
        dragPlaneNormal = glm::dvec3(glm::normalize(n));
        rayPlane(screenToRay(cam, vp, mouse), dragOrigin, dragPlaneNormal,
                 dragStartHit);
      }
      undo.beginEdit(editingIkTarget ? ("ik:" + obj.guid) : ("gizmo:" + obj.guid),
                     editingIkTarget ? "Перемещение IK цели"
                     : tool == GizmoTool::Move     ? "Перемещение"
                     : tool == GizmoTool::Rotate   ? "Поворот"
                                                   : "Масштаб",
                     doc, makeUndoIndices());
    }
  }

  // Handle active drag
  if (dragging) {
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      undo.endEdit(doc, now);
      dragging = false;
      activeAxis = -1;
    } else if (tool == GizmoTool::Move && activeAxis < 3) {
      glm::dvec3 hit;
      if (rayPlane(screenToRay(cam, vp, mouse), dragOrigin, dragPlaneNormal,
                   hit)) {
        glm::dvec3 axisD(dragBasis * glm::vec3(activeAxis == 0 ? 1 : 0,
                                               activeAxis == 1 ? 1 : 0,
                                               activeAxis == 2 ? 1 : 0));
        double deltaScalar = glm::dot(hit - dragStartHit, axisD);
        bool snap = prefs.snapEnabled || io.KeyCtrl;
        if (snap)
          deltaScalar = snapVal(float(deltaScalar), prefs.snapMove, true);
        glm::dvec3 newPos = startPos + axisD * deltaScalar;
        if (editingIkTarget) {
          auto &ikc = obj.animConfig.ikConstraints[size_t(selectedIkIndex)];
          if (ikc.space == IKSpace::World)
            ikc.targetPos = newPos;
          else
            ikc.targetPos = glm::dvec3(
                ik::worldToModelPoint(newPos, obj.pos, objRot, obj.scale.y));
          gizmoPos = newPos;
          outDirty = true;
        } else {
          glm::dvec3 step = newPos - obj.pos;
          if (glm::dot(step, step) > 1e-10) {
            obj.pos = newPos;
            gizmoPos = newPos;
            propagateDeltaPos(doc, obj.guid, step);
            outDirty = true;
          }
        }
      }
    } else if (tool == GizmoTool::Rotate && activeAxis < 3) {
      float dx = (mouse.x - dragStartMouse.x) * 0.6f;
      bool snap = prefs.snapEnabled || io.KeyCtrl;
      if (snap)
        dx = snapVal(dx, prefs.snapRotate, true);
      // Map gizmo axis X(0)->pitch(x), Y(1)->yaw(y), Z(2)->roll(z)
      glm::vec3 newAngles = startAngles;
      newAngles[activeAxis] += dx;
      if (newAngles != obj.angles) {
        obj.angles = newAngles;
        outDirty = true;
      }
    } else if (tool == GizmoTool::Scale) {
      bool snap = prefs.snapEnabled || io.KeyCtrl;
      if (activeAxis == 3) {
        float base = std::max({startScale.x, startScale.y, startScale.z, 0.25f});
        float delta = (mouse.x - dragStartMouse.x - (mouse.y - dragStartMouse.y)) *
                      0.01f * base;
        float ratio = std::max(0.01f, (base + delta) / base);
        glm::vec3 target = glm::max(glm::vec3(0.001f), startScale * ratio);
        if (snap) {
          for (int k = 0; k < 3; ++k)
            target[k] = std::max(0.001f, snapVal(target[k], prefs.snapScale, true));
        }
        if (glm::length(target - obj.scale) > 1e-5f) {
          obj.scale = target;
          outDirty = true;
        }
      } else if (activeAxis >= 0 && activeAxis < 3) {
        float delta = (mouse.x - dragStartMouse.x - (mouse.y - dragStartMouse.y)) *
                      0.01f * std::max(0.25f, startScale[activeAxis]);
        float target = std::max(0.001f, startScale[activeAxis] + delta);
        if (snap)
          target = std::max(0.001f, snapVal(target, prefs.snapScale, true));
        if (std::abs(target - obj.scale[activeAxis]) > 1e-5f) {
          obj.scale[activeAxis] = target;
          outDirty = true;
        }
      }
    }
  }

  // Draw gizmo geometry clipped to viewport
  dl->PushClipRect({vp.x, vp.y}, {vp.x + vp.w, vp.y + vp.h}, true);
  const ImU32 hiCol = IM_COL32(255, 224, 92, 255);

  if (tool == GizmoTool::Move || tool == GizmoTool::Scale) {
    for (int a = 0; a < 3; ++a) {
      ImVec2 tip;
      if (!projectPoint(cam, vp, gizmoPos + glm::dvec3(axes[a] * handleLenWorld),
                        tip))
        continue;
      bool act = (dragging ? activeAxis == a : hoveredAxis == a);
      ImU32 col = act ? hiCol : toU32(axisColors[a]);
      dl->AddLine(originScr, tip, IM_COL32(0, 0, 0, 120), act ? 5.f : 4.f);
      dl->AddLine(originScr, tip, col, act ? 3.2f : 2.3f);

      ImVec2 dir{tip.x - originScr.x, tip.y - originScr.y};
      float len = std::hypot(dir.x, dir.y);
      if (len > 4.f) {
        dir.x /= len;
        dir.y /= len;
        ImVec2 perp{-dir.y, dir.x};
        if (tool == GizmoTool::Move) {
          float al = act ? 14.f : 12.f, aw = act ? 6.f : 5.f;
          ImVec2 base{tip.x - dir.x * al, tip.y - dir.y * al};
          dl->AddTriangleFilled(
              tip, {base.x + perp.x * aw, base.y + perp.y * aw},
              {base.x - perp.x * aw, base.y - perp.y * aw}, col);
        } else {
          float hs = act ? 5.5f : 4.5f;
          dl->AddRectFilled({tip.x - hs, tip.y - hs}, {tip.x + hs, tip.y + hs},
                            col, 1.5f);
        }
      }
    }
    if (tool == GizmoTool::Scale) {
      bool act = (dragging ? activeAxis == 3 : hoveredAxis == 3);
      dl->AddRectFilled({originScr.x - 6.f, originScr.y - 6.f},
                        {originScr.x + 6.f, originScr.y + 6.f},
                        act ? hiCol : IM_COL32(235, 240, 245, 240), 2.f);
    } else {
      dl->AddCircleFilled(originScr, 4.f, IM_COL32(240, 244, 248, 255), 12);
    }
  } else if (tool == GizmoTool::Rotate) {
    const int segs = 48;
    float rWorld = handleLenWorld * 0.9f;
    for (int a = 0; a < 3; ++a) {
      glm::vec3 u = axes[(a + 1) % 3], v = axes[(a + 2) % 3];
      bool act = (dragging ? activeAxis == a : hoveredAxis == a);
      ImU32 col = act ? hiCol : toU32(axisColors[a], 0.92f);
      ImVec2 prev{};
      bool hasPrev = false;
      for (int s = 0; s <= segs; ++s) {
        float ang = float(s) / float(segs) * glm::two_pi<float>();
        glm::dvec3 wp = obj.pos +
                        glm::dvec3((u * std::cos(ang) + v * std::sin(ang)) * rWorld);
        ImVec2 sp;
        if (projectPoint(cam, vp, wp, sp)) {
          if (hasPrev)
            dl->AddLine(prev, sp, col, act ? 3.2f : 2.0f);
          prev = sp;
          hasPrev = true;
        } else
          hasPrev = false;
      }
    }
  }

  dl->PopClipRect();
  return dragging || hoveredAxis >= 0;
}

ViewCubeResult drawOrientationCube(ImDrawList *dl, const Camera &cam,
                                   ImVec2 center, float size,
                                   const ThemePalette &pal,
                                   const EditorFonts &fonts,
                                   bool interactive) {
  ViewCubeResult res{};
  glm::quat inv = glm::conjugate(glm::normalize(cam.rotation));
  float r = size * 0.42f;

  // Soft circular backing plate
  dl->AddCircleFilled(center, size * 0.56f, IM_COL32(15, 17, 21, 175), 24);
  dl->AddCircle(center, size * 0.56f, toU32(pal.border, 0.85f), 24, 1.f);

  struct Face {
    const char *label;
    glm::vec3 dir;
    ImVec4 col;
    float yaw, pitch;
  };
  const Face faces[6] = {
      {"X", {1, 0, 0}, pal.axisX, 90.f, 0.f},
      {"-X", {-1, 0, 0}, {pal.axisX.x * 0.65f, pal.axisX.y * 0.65f, pal.axisX.z * 0.65f, 1}, -90.f, 0.f},
      {"Y", {0, 1, 0}, pal.axisY, 0.f, -89.f},
      {"-Y", {0, -1, 0}, {pal.axisY.x * 0.65f, pal.axisY.y * 0.65f, pal.axisY.z * 0.65f, 1}, 0.f, 89.f},
      {"Z", {0, 0, 1}, pal.axisZ, 0.f, 0.f},
      {"-Z", {0, 0, -1}, {pal.axisZ.x * 0.65f, pal.axisZ.y * 0.65f, pal.axisZ.z * 0.65f, 1}, 180.f, 0.f},
  };

  struct Projected {
    int idx;
    ImVec2 pos;
    float depth;
  };
  Projected proj[6];
  for (int i = 0; i < 6; ++i) {
    glm::vec3 v = inv * faces[i].dir;
    proj[i] = {i, {center.x + v.x * r, center.y - v.y * r}, v.z};
  }
  std::sort(proj, proj + 6,
            [](const Projected &a, const Projected &b) { return a.depth < b.depth; });

  ImVec2 mouse = ImGui::GetIO().MousePos;
  int hovered = -1;
  if (interactive) {
    for (int k = 5; k >= 0; --k) {
      float dx = mouse.x - proj[k].pos.x;
      float dy = mouse.y - proj[k].pos.y;
      if (dx * dx + dy * dy <= 11.f * 11.f) {
        hovered = proj[k].idx;
        break;
      }
    }
  }

  for (int k = 0; k < 6; ++k) {
    const auto &p = proj[k];
    const auto &f = faces[p.idx];
    bool front = p.depth >= -0.05f;
    bool isHov = (p.idx == hovered);
    if (front)
      dl->AddLine(center, p.pos, toU32(f.col, 0.8f), 2.f);
    float rad = front ? (isHov ? 10.5f : 9.f) : (isHov ? 8.5f : 6.5f);
    dl->AddCircleFilled(p.pos, rad, toU32(f.col, front ? 1.f : 0.45f), 16);
    if (isHov)
      dl->AddCircle(p.pos, rad + 1.5f, IM_COL32_WHITE, 16, 1.4f);
    if (front || isHov) {
      if (fonts.monoSmall)
        ImGui::PushFont(fonts.monoSmall);
      ImVec2 ts = ImGui::CalcTextSize(f.label);
      dl->AddText({p.pos.x - ts.x * 0.5f, p.pos.y - ts.y * 0.5f},
                  IM_COL32(12, 16, 22, 255), f.label);
      if (fonts.monoSmall)
        ImGui::PopFont();
    }
  }
  dl->AddCircleFilled(center, 3.f, IM_COL32(240, 244, 248, 220), 10);

  if (hovered >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    res.clicked = true;
    res.targetYaw = faces[hovered].yaw;
    res.targetPitch = faces[hovered].pitch;
  }
  return res;
}

} // namespace fr
