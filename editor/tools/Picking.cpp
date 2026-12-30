#include "Picking.hpp"
#include "../ui/Icons.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace fr {

namespace {
void camBasis(const Camera &cam, const ViewportRect &vp, glm::vec3 &right,
              glm::vec3 &up, glm::vec3 &fwd, float &tx, float &ty) {
  float aspect = vp.h > 1.f ? vp.w / vp.h : 1.f;
  ty = std::tan(glm::radians(cam.verticalFov) * 0.5f);
  tx = ty * aspect;
  glm::mat3 m = glm::mat3_cast(glm::normalize(cam.rotation));
  right = m[0];
  up = m[1];
  fwd = -m[2];
}

void drawLineClipped(ImDrawList *dl, const Camera &cam, const ViewportRect &vp,
                     const glm::dvec3 &a, const glm::dvec3 &b, ImU32 color,
                     float thickness) {
  glm::quat inv = glm::conjugate(glm::normalize(cam.rotation));
  glm::vec3 va = inv * glm::vec3(a - cam.position);
  glm::vec3 vb = inv * glm::vec3(b - cam.position);
  float nearZ = std::max(0.05f, cam.nearPlane * 0.6f);
  if (-va.z < nearZ && -vb.z < nearZ)
    return;
  if (-va.z < nearZ) {
    float t = (-nearZ - va.z) / (vb.z - va.z);
    va = va + (vb - va) * t;
  } else if (-vb.z < nearZ) {
    float t = (-nearZ - vb.z) / (va.z - vb.z);
    vb = vb + (va - vb) * t;
  }
  float aspect = vp.h > 1.f ? vp.w / vp.h : 1.f;
  float ty = std::tan(glm::radians(cam.verticalFov) * 0.5f);
  float tx = ty * aspect;
  auto toScr = [&](const glm::vec3 &v) -> ImVec2 {
    float nx = v.x / (-v.z * tx);
    float ny = -v.y / (-v.z * ty);
    return {vp.x + (nx * 0.5f + 0.5f) * vp.w, vp.y + (ny * 0.5f + 0.5f) * vp.h};
  };
  dl->AddLine(toScr(va), toScr(vb), color, thickness);
}

bool rayOBB(const Ray &ray, const glm::dvec3 &center, const glm::quat &rot,
            const glm::vec3 &half, double &outT) {
  glm::dquat inv = glm::conjugate(glm::dquat(glm::normalize(rot)));
  glm::dvec3 o = inv * (ray.origin - center);
  glm::dvec3 d = inv * ray.dir;
  double tMin = 0.0, tMax = std::numeric_limits<double>::infinity();
  for (int i = 0; i < 3; ++i) {
    double h = std::max(0.2, double(half[i]));
    if (std::abs(d[i]) < 1e-8) {
      if (o[i] < -h || o[i] > h)
        return false;
    } else {
      double invD = 1.0 / d[i];
      double t1 = (-h - o[i]) * invD;
      double t2 = (h - o[i]) * invD;
      if (t1 > t2)
        std::swap(t1, t2);
      tMin = std::max(tMin, t1);
      tMax = std::min(tMax, t2);
      if (tMin > tMax)
        return false;
    }
  }
  outT = tMin >= 0.0 ? tMin : tMax;
  return outT >= 0.0;
}
} // namespace

bool projectPoint(const Camera &cam, const ViewportRect &vp,
                  const glm::dvec3 &worldPos, ImVec2 &outScreen,
                  float *outDepth) {
  glm::vec3 rel = glm::vec3(worldPos - cam.position);
  glm::vec3 v = glm::conjugate(glm::normalize(cam.rotation)) * rel;
  float depth = -v.z;
  if (depth <= cam.nearPlane * 0.5f)
    return false;
  float aspect = vp.h > 1.f ? vp.w / vp.h : 1.f;
  float ty = std::tan(glm::radians(cam.verticalFov) * 0.5f);
  float tx = ty * aspect;
  float ndcX = v.x / (depth * tx);
  float ndcY = -v.y / (depth * ty);
  outScreen = {vp.x + (ndcX * 0.5f + 0.5f) * vp.w,
               vp.y + (ndcY * 0.5f + 0.5f) * vp.h};
  if (outDepth)
    *outDepth = depth;
  return true;
}

Ray screenToRay(const Camera &cam, const ViewportRect &vp, ImVec2 screenPos) {
  glm::vec3 right, up, fwd;
  float tx, ty;
  camBasis(cam, vp, right, up, fwd, tx, ty);
  float ndcX = ((screenPos.x - vp.x) / std::max(1.f, vp.w)) * 2.f - 1.f;
  float ndcY = ((screenPos.y - vp.y) / std::max(1.f, vp.h)) * 2.f - 1.f;
  glm::vec3 d = glm::normalize(fwd + right * (ndcX * tx) - up * (ndcY * ty));
  return {cam.position, glm::dvec3(d)};
}

glm::vec3 objectHalfExtents(const Object &o) {
  if (o.body == Body::Static || o.body == Body::Dynamic)
    return glm::max(o.size * 0.5f, glm::vec3(0.25f));
  if (o.body == Body::Character)
    return {std::max(0.25f, o.width), std::max(0.5f, o.height * 0.5f),
            std::max(0.25f, o.width)};
  float s = std::max(0.45f, o.scale * 0.55f);
  return {s, s, s};
}

int pickObject(const Project &doc, const SelectionState &sel,
               const Camera &cam, const ViewportRect &vp, ImVec2 mousePos) {
  Ray ray = screenToRay(cam, vp, mousePos);
  int best = -1;
  double bestT = std::numeric_limits<double>::infinity();
  for (int i = 0; i < int(doc.objects.size()); ++i) {
    const auto &o = doc.objects[i];
    if (sel.isHidden(o.guid) || sel.isLocked(o.guid))
      continue;
    glm::quat rot = orientation(o.angles.y, o.angles.x, o.angles.z);
    glm::dvec3 center = o.pos;
    if (o.body == Body::Static || o.body == Body::Dynamic)
      center += glm::dvec3(rot * o.offset);
    double t = 0.0;
    if (rayOBB(ray, center, rot, objectHalfExtents(o), t) && t < bestT) {
      bestT = t;
      best = i;
    }
  }
  return best;
}

void drawWireBox(ImDrawList *dl, const Camera &cam, const ViewportRect &vp,
                 const glm::dvec3 &center, const glm::quat &rot,
                 const glm::vec3 &h, ImU32 color, float thickness,
                 bool dashed) {
  glm::dvec3 corners[8];
  for (int i = 0; i < 8; ++i) {
    glm::vec3 local{(i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y,
                    (i & 4) ? h.z : -h.z};
    corners[i] = center + glm::dvec3(rot * local);
  }
  static constexpr int kEdges[12][2] = {
      {0, 1}, {2, 3}, {4, 5}, {6, 7},
      {0, 2}, {1, 3}, {4, 6}, {5, 7},
      {0, 4}, {1, 5}, {2, 6}, {3, 7},
  };
  for (auto &e : kEdges) {
    if (!dashed) {
      drawLineClipped(dl, cam, vp, corners[e[0]], corners[e[1]], color,
                      thickness);
    } else {
      glm::dvec3 a = corners[e[0]], b = corners[e[1]];
      for (int s = 0; s < 5; ++s) {
        double t0 = s / 5.0;
        double t1 = t0 + 0.11;
        drawLineClipped(dl, cam, vp, a + (b - a) * t0, a + (b - a) * t1, color,
                        thickness);
      }
    }
  }
}

void drawWireSphere(ImDrawList *dl, const Camera &cam, const ViewportRect &vp,
                    const glm::dvec3 &center, float radius, ImU32 color,
                    float thickness, int segs) {
  const float step = 6.2831853f / float(segs);
  for (int plane = 0; plane < 3; ++plane) {
    for (int i = 0; i < segs; ++i) {
      float a0 = i * step, a1 = (i + 1) * step;
      glm::vec3 p0(0), p1(0);
      if (plane == 0) {
        p0 = {std::cos(a0) * radius, std::sin(a0) * radius, 0};
        p1 = {std::cos(a1) * radius, std::sin(a1) * radius, 0};
      } else if (plane == 1) {
        p0 = {std::cos(a0) * radius, 0, std::sin(a0) * radius};
        p1 = {std::cos(a1) * radius, 0, std::sin(a1) * radius};
      } else {
        p0 = {0, std::cos(a0) * radius, std::sin(a0) * radius};
        p1 = {0, std::cos(a1) * radius, std::sin(a1) * radius};
      }
      drawLineClipped(dl, cam, vp, center + glm::dvec3(p0),
                      center + glm::dvec3(p1), color, thickness);
    }
  }
}

void drawWireCapsule(ImDrawList *dl, const Camera &cam, const ViewportRect &vp,
                     const glm::dvec3 &center, float radius, float height,
                     ImU32 color, float thickness) {
  float halfCyl = std::max(0.05f, height * 0.5f - radius);
  const int segs = 16;
  const float step = 6.2831853f / float(segs);
  for (int i = 0; i < segs; ++i) {
    float a0 = i * step, a1 = (i + 1) * step;
    glm::dvec3 r0{std::cos(a0) * radius, 0, std::sin(a0) * radius};
    glm::dvec3 r1{std::cos(a1) * radius, 0, std::sin(a1) * radius};
    drawLineClipped(dl, cam, vp, center + glm::dvec3(0, halfCyl, 0) + r0,
                    center + glm::dvec3(0, halfCyl, 0) + r1, color, thickness);
    drawLineClipped(dl, cam, vp, center - glm::dvec3(0, halfCyl, 0) + r0,
                    center - glm::dvec3(0, halfCyl, 0) + r1, color, thickness);
  }
  for (int k = 0; k < 4; ++k) {
    float a = k * 1.5707963f;
    glm::dvec3 r{std::cos(a) * radius, 0, std::sin(a) * radius};
    drawLineClipped(dl, cam, vp, center + glm::dvec3(0, halfCyl, 0) + r,
                    center - glm::dvec3(0, halfCyl, 0) + r, color, thickness);
  }
}

void drawSceneOverlays(ImDrawList *dl, const Project &doc,
                       const SelectionState &sel, const Camera &cam,
                       const ViewportRect &vp, const EditorPrefs &prefs,
                       const ThemePalette &pal) {
  dl->PushClipRect({vp.x, vp.y}, {vp.x + vp.w, vp.y + vp.h}, true);

  for (int i = 0; i < int(doc.objects.size()); ++i) {
    const auto &o = doc.objects[i];
    if (sel.isHidden(o.guid))
      continue;
    bool isSel = sel.isSelected(o.guid);
    glm::quat rot = orientation(o.angles.y, o.angles.x, o.angles.z);

    // Selection bounding box / outline
    if (isSel && prefs.showBoundingBox) {
      glm::vec3 h = objectHalfExtents(o);
      glm::dvec3 c = o.pos;
      if (o.body == Body::Static || o.body == Body::Dynamic)
        c += glm::dvec3(rot * o.offset);
      ImU32 glowCol = toU32(pal.accent, 0.28f);
      ImU32 lineCol = toU32(pal.accent, 0.95f);
      drawWireBox(dl, cam, vp, c, rot, h * 1.02f, glowCol, 3.6f, false);
      drawWireBox(dl, cam, vp, c, rot, h, lineCol, 1.5f, false);
    }

    // Physics collider / trigger / character visualization
    if (prefs.showColliders && (o.body != Body::None)) {
      if (isSel || o.trigger) {
        if (o.body == Body::Character) {
          drawWireCapsule(dl, cam, vp, o.pos, o.width, o.height,
                          isSel ? IM_COL32(100, 232, 148, 220)
                                : IM_COL32(100, 232, 148, 90),
                          1.35f);
        } else {
          glm::dvec3 c = o.pos + glm::dvec3(rot * o.offset);
          ImU32 col = o.trigger ? IM_COL32(250, 185, 65, isSel ? 235 : 130)
                                : IM_COL32(95, 225, 130, 210);
          drawWireBox(dl, cam, vp, c, rot, o.size * 0.5f, col, 1.3f,
                      o.trigger);
        }
      }
    }

    // Point light gizmo icon + range sphere when selected
    if (prefs.showLightGizmos && o.light) {
      ImVec2 sp;
      if (projectPoint(cam, vp, o.pos, sp)) {
        ImU32 lcol = ImGui::ColorConvertFloat4ToU32(
            {std::clamp(o.color.r, 0.15f, 1.f),
             std::clamp(o.color.g, 0.15f, 1.f),
             std::clamp(o.color.b, 0.15f, 1.f), 1.f});
        dl->AddCircleFilled(sp, isSel ? 12.f : 9.f, IM_COL32(16, 18, 22, 185),
                            16);
        dl->AddCircle(sp, isSel ? 12.f : 9.f, isSel ? toU32(pal.accent) : lcol,
                      16, isSel ? 1.8f : 1.1f);
        drawIcon(dl, Icon::Light, sp, isSel ? 15.f : 12.f, lcol, 1.3f);
      }
      if (isSel) {
        drawWireSphere(dl, cam, vp, o.pos, o.radius,
                       ImGui::ColorConvertFloat4ToU32(
                           {std::clamp(o.color.r, 0.2f, 1.f),
                            std::clamp(o.color.g, 0.2f, 1.f),
                            std::clamp(o.color.b, 0.2f, 1.f), 0.38f}),
                       1.1f, 28);
      }
    }

    // Script marker icon for selected objects with Lua
    if (isSel && !o.script.empty() && !o.light) {
      ImVec2 sp;
      if (projectPoint(cam, vp, o.pos + glm::dvec3(0, objectHalfExtents(o).y + 0.35f, 0), sp)) {
        dl->AddCircleFilled(sp, 9.f, IM_COL32(16, 18, 22, 180), 14);
        drawIcon(dl, Icon::Script, sp, 11.f, toU32(pal.info), 1.25f);
      }
    }
  }

  dl->PopClipRect();
}

} // namespace fr
