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
  ty = cam.orthographic
           ? std::max(cam.orthoSize, 0.01f)
           : std::tan(glm::radians(cam.verticalFov) * 0.5f);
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
  float aspect = vp.h > 1.f ? vp.w / vp.h : 1.f;
  if (cam.orthographic) {
    float halfH = std::max(cam.orthoSize, 0.01f);
    float halfW = halfH * aspect;
    auto toScr = [&](const glm::vec3 &v) -> ImVec2 {
      float nx = v.x / halfW;
      float ny = -v.y / halfH;
      return {vp.x + (nx * 0.5f + 0.5f) * vp.w,
              vp.y + (ny * 0.5f + 0.5f) * vp.h};
    };
    dl->AddLine(toScr(va), toScr(vb), color, thickness);
    return;
  }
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
  float ty = std::tan(glm::radians(cam.verticalFov) * 0.5f);
  float tx = ty * aspect;
  auto toScr = [&](const glm::vec3 &v) -> ImVec2 {
    float nx = v.x / (-v.z * tx);
    float ny = -v.y / (-v.z * ty);
    return {vp.x + (nx * 0.5f + 0.5f) * vp.w, vp.y + (ny * 0.5f + 0.5f) * vp.h};
  };
  dl->AddLine(toScr(va), toScr(vb), color, thickness);
}

bool rayOBBInterval(const Ray &ray, const glm::dvec3 &center,
                    const glm::quat &rot, const glm::vec3 &half, double minHalf,
                    double &outTMin, double &outTMax,
                    glm::vec3 *outWorldNormal = nullptr) {
  const glm::quat q = glm::normalize(rot);
  const glm::dquat inv = glm::conjugate(glm::dquat(q));
  const glm::dvec3 o = inv * (ray.origin - center);
  const glm::dvec3 d = inv * ray.dir;
  double tMin = -std::numeric_limits<double>::infinity();
  double tMax = std::numeric_limits<double>::infinity();
  int hitAxis = 1;
  double hitSign = 1.0;
  for (int i = 0; i < 3; ++i) {
    const double h = std::max(minHalf, double(half[i]));
    if (std::abs(d[i]) < 1e-10) {
      if (o[i] < -h || o[i] > h)
        return false;
    } else {
      const double invD = 1.0 / d[i];
      double t1 = (-h - o[i]) * invD;
      double t2 = (h - o[i]) * invD;
      double s1 = -1.0;
      if (t1 > t2) {
        std::swap(t1, t2);
        s1 = 1.0;
      }
      if (t1 > tMin) {
        tMin = t1;
        hitAxis = i;
        hitSign = s1;
      }
      tMax = std::min(tMax, t2);
      if (tMin > tMax)
        return false;
    }
  }
  if (tMax < 0.0)
    return false;
  outTMin = tMin;
  outTMax = tMax;
  if (outWorldNormal) {
    glm::vec3 localN(0.f);
    localN[hitAxis] = float(hitSign);
    *outWorldNormal = q * localN;
  }
  return true;
}

bool rayOBB(const Ray &ray, const glm::dvec3 &center, const glm::quat &rot,
            const glm::vec3 &half, double minHalf, double &outT,
            glm::vec3 *outWorldNormal = nullptr) {
  double tMin = 0.0, tMax = 0.0;
  if (!rayOBBInterval(ray, center, rot, half, minHalf, tMin, tMax,
                      outWorldNormal))
    return false;
  outT = tMin >= 0.0 ? tMin : tMax;
  return outT >= 0.0;
}
} // namespace

glm::quat objectRotation(const Object &o) {
  return glm::quat(glm::radians(o.angles));
}

bool projectPoint(const Camera &cam, const ViewportRect &vp,
                  const glm::dvec3 &worldPos, ImVec2 &outScreen,
                  float *outDepth) {
  glm::vec3 rel = glm::vec3(worldPos - cam.position);
  glm::vec3 v = glm::conjugate(glm::normalize(cam.rotation)) * rel;
  float depth = -v.z;
  float aspect = vp.h > 1.f ? vp.w / vp.h : 1.f;
  float ndcX = 0.f, ndcY = 0.f;
  if (cam.orthographic) {
    float halfH = std::max(cam.orthoSize, 0.01f);
    float halfW = halfH * aspect;
    float zFar = cam.nearPlane + std::max(cam.orthoDepth, 1.f);
    if (depth < cam.nearPlane * 0.5f || depth > zFar)
      return false;
    ndcX = v.x / halfW;
    ndcY = -v.y / halfH;
  } else {
    if (depth <= cam.nearPlane * 0.5f)
      return false;
    float ty = std::tan(glm::radians(cam.verticalFov) * 0.5f);
    float tx = ty * aspect;
    ndcX = v.x / (depth * tx);
    ndcY = -v.y / (depth * ty);
  }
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
  if (cam.orthographic) {
    glm::dvec3 origin = cam.position + glm::dvec3(right * (ndcX * tx) - up * (ndcY * ty));
    return {origin, glm::dvec3(glm::normalize(fwd))};
  }
  glm::vec3 d = glm::normalize(fwd + right * (ndcX * tx) - up * (ndcY * ty));
  return {cam.position, glm::dvec3(d)};
}

static glm::vec3 colliderHalfExtents(Collider c, const glm::vec3 &size,
                                     const glm::vec3 &scale) {
  const glm::vec3 s = glm::abs(scale);
  switch (c) {
  case Collider::Sphere: {
    float r = size.x * std::max({s.x, s.y, s.z}) * 0.5f;
    return glm::vec3(std::max(0.25f, r));
  }
  case Collider::Capsule:
  case Collider::Cylinder: {
    float r = size.x * std::max(s.x, s.z) * 0.5f;
    float hy = size.y * s.y * 0.5f;
    if (c == Collider::Capsule)
      hy = std::max(hy, r);
    return {std::max(0.25f, r), std::max(0.25f, hy), std::max(0.25f, r)};
  }
  default:
    return glm::max(size * s * 0.5f, glm::vec3(0.25f));
  }
}

static ObjectBounds fallbackObjectBounds(const Object &o) {
  const glm::quat rot = objectRotation(o);
  const glm::vec3 absScale = glm::abs(o.scale);
  if (o.body == Body::Static || o.body == Body::Dynamic) {
    if (o.collider == Collider::Compound && !o.compoundShapes.empty()) {
      glm::vec3 bmin(std::numeric_limits<float>::infinity());
      glm::vec3 bmax(-std::numeric_limits<float>::infinity());
      for (const auto &part : o.compoundShapes) {
        const glm::vec3 ph = colliderHalfExtents(part.shape, part.size, absScale);
        const glm::mat3 pr = glm::mat3_cast(glm::quat(glm::radians(part.rotation)));
        const glm::mat3 absR(glm::abs(pr[0]), glm::abs(pr[1]), glm::abs(pr[2]));
        const glm::vec3 rotExt = absR * ph;
        const glm::vec3 pc = part.offset * o.scale;
        bmin = glm::min(bmin, pc - rotExt);
        bmax = glm::max(bmax, pc + rotExt);
      }
      const glm::vec3 localCenter = (bmin + bmax) * 0.5f;
      const glm::vec3 half = glm::max((bmax - bmin) * 0.5f, glm::vec3(0.25f));
      const glm::dvec3 center =
          o.pos + glm::dvec3(rot * (o.offset * o.scale + localCenter));
      return {center, rot, half, false};
    }
    const glm::vec3 half = colliderHalfExtents(o.collider, o.size, o.scale);
    const glm::dvec3 center = o.pos + glm::dvec3(rot * (o.offset * o.scale));
    return {center, rot, half, false};
  }
  if (o.body == Body::Character) {
    const float r = o.width * std::max(absScale.x, absScale.z);
    const float h = o.height * absScale.y;
    const glm::dvec3 center = o.pos + glm::dvec3(0.0, double(h) * 0.5, 0.0);
    return {center,
            glm::quat(1.f, 0.f, 0.f, 0.f),
            {std::max(0.25f, r), std::max(0.5f, h * 0.5f), std::max(0.25f, r)},
            false};
  }
  return {o.pos, rot, glm::max(glm::vec3(0.45f), absScale * 0.55f), false};
}

ObjectBounds objectBounds(const Object &o, const PickModelCache *cache) {
  if (cache && !o.source.empty()) {
    if (auto model = cache->find(o.source); model && model->hasBounds) {
      const glm::quat rot = objectRotation(o);
      const glm::vec3 absScale = glm::abs(o.scale);
      const glm::vec3 half =
          glm::max(model->localHalfExtents() * absScale, glm::vec3(0.01f));
      const glm::dvec3 center =
          o.pos + glm::dvec3(rot * (model->localCenter() * o.scale));
      return {center, rot, half, true};
    }
  }
  return fallbackObjectBounds(o);
}

glm::vec3 worldAabbHalfExtents(const ObjectBounds &b) {
  const glm::mat3 r = glm::mat3_cast(glm::normalize(b.rotation));
  const glm::mat3 absR(glm::abs(r[0]), glm::abs(r[1]), glm::abs(r[2]));
  return absR * b.halfExtents;
}

glm::vec3 objectHalfExtents(const Object &o, const PickModelCache *cache) {
  return objectBounds(o, cache).halfExtents;
}

PickHit raycastObjects(const Project &doc, const SelectionState *sel,
                       const Ray &ray, double maxDist,
                       const PickModelCache *cache, bool ignoreHiddenLocked) {
  PickHit best{};
  double bestT = maxDist;
  const double dirNorm = glm::length(ray.dir);
  if (dirNorm < 1e-12 || bestT <= 0.0)
    return best;
  const Ray unitRay{ray.origin, ray.dir / dirNorm};

  for (int i = 0; i < int(doc.objects.size()); ++i) {
    const auto &o = doc.objects[i];
    if (ignoreHiddenLocked && sel &&
        (sel->isHidden(o.guid) || sel->isLocked(o.guid)))
      continue;

    std::shared_ptr<const PickModel> model;
    if (cache && !o.source.empty())
      model = cache->find(o.source);

    if (model && model->hasGeometry()) {
      // Phase 1 (broadphase): world ray vs actual model OBB.
      const glm::quat rot = objectRotation(o);
      const glm::vec3 absScale = glm::abs(o.scale);
      const glm::vec3 obbHalf =
          model->localHalfExtents() * absScale + glm::vec3(1e-3f);
      const glm::dvec3 obbCenter =
          o.pos + glm::dvec3(rot * (model->localCenter() * o.scale));
      double tBoxMin = 0.0, tBoxMax = 0.0;
      if (!rayOBBInterval(unitRay, obbCenter, rot, obbHalf, 1e-3, tBoxMin,
                          tBoxMax))
        continue;
      const double tEnter = std::max(0.0, tBoxMin);
      if (tEnter >= bestT)
        continue;

      // Phase 2 (narrowphase): local ray vs model BVH triangles (Möller–Trumbore).
      const glm::dvec3 safeScale{
          std::abs(o.scale.x) > 1e-6f ? double(o.scale.x)
                                      : (o.scale.x < 0.f ? -1e-6 : 1e-6),
          std::abs(o.scale.y) > 1e-6f ? double(o.scale.y)
                                      : (o.scale.y < 0.f ? -1e-6 : 1e-6),
          std::abs(o.scale.z) > 1e-6f ? double(o.scale.z)
                                      : (o.scale.z < 0.f ? -1e-6 : 1e-6),
      };
      // Shift ray origin near entry on far objects to retain float precision.
      const double tBias = tEnter > 100.0 ? (tEnter - 1.0) : 0.0;
      const glm::dvec3 shiftedOrig = unitRay.origin + unitRay.dir * tBias;
      const glm::dquat invRot = glm::conjugate(glm::dquat(glm::normalize(rot)));
      const glm::dvec3 localOrigD = (invRot * (shiftedOrig - o.pos)) / safeScale;
      const glm::dvec3 localDirD = (invRot * unitRay.dir) / safeScale;
      const double localDirLen = glm::length(localDirD);
      if (localDirLen < 1e-12)
        continue;

      const double remWorldT = bestT - tBias;
      if (remWorldT <= 0.0)
        continue;
      const double maxLocalTD = remWorldT * localDirLen;
      const float maxLocalT =
          maxLocalTD > double(std::numeric_limits<float>::max() * 0.5f)
              ? std::numeric_limits<float>::max()
              : float(maxLocalTD);

      float localHitT = 0.f;
      glm::vec3 localNormal{0.f, 1.f, 0.f};
      if (model->raycastLocal(glm::vec3(localOrigD),
                              glm::vec3(localDirD / localDirLen), maxLocalT,
                              localHitT, &localNormal)) {
        const double worldT = tBias + double(localHitT) / localDirLen;
        if (worldT >= 0.0 && worldT < bestT) {
          bestT = worldT;
          best.objectIndex = i;
          best.distance = worldT;
          best.point = unitRay.origin + unitRay.dir * worldT;
          glm::vec3 invScaledN = localNormal / glm::vec3(safeScale);
          float nLen = glm::length(invScaledN);
          best.normal = nLen > 1e-8f ? glm::normalize(rot * (invScaledN / nLen))
                                     : glm::vec3(0.f, 1.f, 0.f);
          best.meshHit = true;
        }
      }
      continue;
    }

    // Fallback for objects without a loaded mesh (pure colliders, lights,
    // markers, empty entities, or models still loading asynchronously).
    if ((o.body == Body::Static || o.body == Body::Dynamic) &&
        o.collider == Collider::Compound && !o.compoundShapes.empty()) {
      const glm::quat rot = objectRotation(o);
      const glm::dvec3 base = o.pos + glm::dvec3(rot * (o.offset * o.scale));
      for (const auto &part : o.compoundShapes) {
        const glm::dvec3 pc = base + glm::dvec3(rot * (part.offset * o.scale));
        const glm::quat pr = rot * glm::quat(glm::radians(part.rotation));
        const glm::vec3 ph = colliderHalfExtents(part.shape, part.size, o.scale);
        double t = 0.0;
        glm::vec3 n{0.f, 1.f, 0.f};
        if (rayOBB(unitRay, pc, pr, ph, 0.15, t, &n) && t < bestT) {
          bestT = t;
          best.objectIndex = i;
          best.distance = t;
          best.point = unitRay.origin + unitRay.dir * t;
          best.normal = n;
          best.meshHit = false;
        }
      }
      continue;
    }

    const ObjectBounds b = objectBounds(o, cache);
    double t = 0.0;
    glm::vec3 n{0.f, 1.f, 0.f};
    if (rayOBB(unitRay, b.center, b.rotation, b.halfExtents, 0.2, t, &n) &&
        t < bestT) {
      bestT = t;
      best.objectIndex = i;
      best.distance = t;
      best.point = unitRay.origin + unitRay.dir * t;
      best.normal = n;
      best.meshHit = false;
    }
  }
  return best;
}

int pickObject(const Project &doc, const SelectionState &sel,
               const Camera &cam, const ViewportRect &vp, ImVec2 mousePos,
               const PickModelCache *cache) {
  const Ray ray = screenToRay(cam, vp, mousePos);
  return raycastObjects(doc, &sel, ray, std::numeric_limits<double>::infinity(),
                        cache, true)
      .objectIndex;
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
  float halfCyl = std::max(0.0f, height * 0.5f - radius);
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
  // Top and bottom hemisphere arcs matching Jolt CapsuleShape bounds.
  const int arcSegs = 8;
  for (int k = 0; k < 2; ++k) {
    glm::dvec3 ax = (k == 0) ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 0, 1);
    for (int i = 0; i < arcSegs; ++i) {
      float a0 = (float(i) / arcSegs) * 3.14159265f;
      float a1 = (float(i + 1) / arcSegs) * 3.14159265f;
      glm::dvec3 d0 = ax * double(std::cos(a0) * radius) +
                      glm::dvec3(0.0, double(std::sin(a0) * radius), 0.0);
      glm::dvec3 d1 = ax * double(std::cos(a1) * radius) +
                      glm::dvec3(0.0, double(std::sin(a1) * radius), 0.0);
      drawLineClipped(dl, cam, vp, center + glm::dvec3(0, halfCyl, 0) + d0,
                      center + glm::dvec3(0, halfCyl, 0) + d1, color,
                      thickness);
      drawLineClipped(dl, cam, vp, center - glm::dvec3(0, halfCyl, 0) - d0,
                      center - glm::dvec3(0, halfCyl, 0) - d1, color,
                      thickness);
    }
  }
}

static void drawWireSphereRot(ImDrawList *dl, const Camera &cam,
                              const ViewportRect &vp, const glm::dvec3 &center,
                              const glm::quat &rot, float radius, ImU32 color,
                              float thickness, int segs = 24) {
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
      drawLineClipped(dl, cam, vp, center + glm::dvec3(rot * p0),
                      center + glm::dvec3(rot * p1), color, thickness);
    }
  }
}

static void drawWireCapsuleRot(ImDrawList *dl, const Camera &cam,
                               const ViewportRect &vp, const glm::dvec3 &center,
                               const glm::quat &rot, float radius, float height,
                               ImU32 color, float thickness) {
  float halfCyl = std::max(0.0f, height * 0.5f - radius);
  const int segs = 16;
  const float step = 6.2831853f / float(segs);
  for (int i = 0; i < segs; ++i) {
    float a0 = i * step, a1 = (i + 1) * step;
    glm::vec3 r0{std::cos(a0) * radius, 0, std::sin(a0) * radius};
    glm::vec3 r1{std::cos(a1) * radius, 0, std::sin(a1) * radius};
    drawLineClipped(dl, cam, vp, center + glm::dvec3(rot * (glm::vec3(0, halfCyl, 0) + r0)),
                    center + glm::dvec3(rot * (glm::vec3(0, halfCyl, 0) + r1)), color, thickness);
    drawLineClipped(dl, cam, vp, center + glm::dvec3(rot * (glm::vec3(0, -halfCyl, 0) + r0)),
                    center + glm::dvec3(rot * (glm::vec3(0, -halfCyl, 0) + r1)), color, thickness);
  }
  for (int k = 0; k < 4; ++k) {
    float a = k * 1.5707963f;
    glm::vec3 r{std::cos(a) * radius, 0, std::sin(a) * radius};
    drawLineClipped(dl, cam, vp, center + glm::dvec3(rot * (glm::vec3(0, halfCyl, 0) + r)),
                    center + glm::dvec3(rot * (glm::vec3(0, -halfCyl, 0) + r)), color, thickness);
  }
  const int arcSegs = 8;
  for (int k = 0; k < 2; ++k) {
    glm::vec3 ax = (k == 0) ? glm::vec3(1, 0, 0) : glm::vec3(0, 0, 1);
    for (int i = 0; i < arcSegs; ++i) {
      float a0 = (float(i) / arcSegs) * 3.14159265f;
      float a1 = (float(i + 1) / arcSegs) * 3.14159265f;
      glm::vec3 d0 = ax * (std::cos(a0) * radius) + glm::vec3(0.f, std::sin(a0) * radius, 0.f);
      glm::vec3 d1 = ax * (std::cos(a1) * radius) + glm::vec3(0.f, std::sin(a1) * radius, 0.f);
      drawLineClipped(dl, cam, vp, center + glm::dvec3(rot * (glm::vec3(0, halfCyl, 0) + d0)),
                      center + glm::dvec3(rot * (glm::vec3(0, halfCyl, 0) + d1)), color, thickness);
      drawLineClipped(dl, cam, vp, center + glm::dvec3(rot * (glm::vec3(0, -halfCyl, 0) - d0)),
                      center + glm::dvec3(rot * (glm::vec3(0, -halfCyl, 0) - d1)), color, thickness);
    }
  }
}

static void drawWireCylinderRot(ImDrawList *dl, const Camera &cam,
                                const ViewportRect &vp, const glm::dvec3 &center,
                                const glm::quat &rot, float radius, float height,
                                ImU32 color, float thickness) {
  float hh = height * 0.5f;
  const int segs = 16;
  const float step = 6.2831853f / float(segs);
  for (int i = 0; i < segs; ++i) {
    float a0 = i * step, a1 = (i + 1) * step;
    glm::vec3 r0{std::cos(a0) * radius, 0, std::sin(a0) * radius};
    glm::vec3 r1{std::cos(a1) * radius, 0, std::sin(a1) * radius};
    drawLineClipped(dl, cam, vp, center + glm::dvec3(rot * (glm::vec3(0, hh, 0) + r0)),
                    center + glm::dvec3(rot * (glm::vec3(0, hh, 0) + r1)), color, thickness);
    drawLineClipped(dl, cam, vp, center + glm::dvec3(rot * (glm::vec3(0, -hh, 0) + r0)),
                    center + glm::dvec3(rot * (glm::vec3(0, -hh, 0) + r1)), color, thickness);
  }
  for (int k = 0; k < 4; ++k) {
    float a = k * 1.5707963f;
    glm::vec3 r{std::cos(a) * radius, 0, std::sin(a) * radius};
    drawLineClipped(dl, cam, vp, center + glm::dvec3(rot * (glm::vec3(0, hh, 0) + r)),
                    center + glm::dvec3(rot * (glm::vec3(0, -hh, 0) + r)), color, thickness);
  }
}

static void drawPrimitiveColliderWire(ImDrawList *dl, const Camera &cam,
                                      const ViewportRect &vp, Collider shape,
                                      const glm::dvec3 &center,
                                      const glm::quat &rot,
                                      const glm::vec3 &size,
                                      const glm::vec3 &scale, ImU32 col,
                                      float thickness, bool dashed) {
  const glm::vec3 s = glm::abs(scale);
  switch (shape) {
  case Collider::Sphere: {
    float r = size.x * std::max({s.x, s.y, s.z}) * 0.5f;
    drawWireSphereRot(dl, cam, vp, center, rot, r, col, thickness, 20);
    break;
  }
  case Collider::Capsule: {
    float r = size.x * std::max(s.x, s.z) * 0.5f;
    float h = size.y * s.y;
    drawWireCapsuleRot(dl, cam, vp, center, rot, r, h, col, thickness);
    break;
  }
  case Collider::Cylinder: {
    float r = size.x * std::max(s.x, s.z) * 0.5f;
    float h = size.y * s.y;
    drawWireCylinderRot(dl, cam, vp, center, rot, r, h, col, thickness);
    break;
  }
  default:
    drawWireBox(dl, cam, vp, center, rot, size * s * 0.5f, col, thickness,
                dashed);
    break;
  }
}

void drawSceneOverlays(ImDrawList *dl, const Project &doc,
                       const SelectionState &sel, const Camera &cam,
                       const ViewportRect &vp, const EditorPrefs &prefs,
                       const ThemePalette &pal, const PickModelCache *cache) {
  dl->PushClipRect({vp.x, vp.y}, {vp.x + vp.w, vp.y + vp.h}, true);

  for (int i = 0; i < int(doc.objects.size()); ++i) {
    const auto &o = doc.objects[i];
    if (sel.isHidden(o.guid))
      continue;
    bool isSel = sel.isSelected(o.guid);
    glm::quat rot = objectRotation(o);
    const bool needBounds =
        (isSel && prefs.showBoundingBox) ||
        (prefs.showColliders && (isSel || o.trigger) &&
         (o.body == Body::Static || o.body == Body::Dynamic) &&
         (o.collider == Collider::Mesh || o.collider == Collider::HeightField ||
          o.collider == Collider::ConvexHull)) ||
        (isSel && !o.script.empty() && !o.light);
    ObjectBounds bounds{};
    if (needBounds)
      bounds = objectBounds(o, cache);

    // Selection bounding box / outline
    if (isSel && prefs.showBoundingBox) {
      ImU32 glowCol = toU32(pal.accent, 0.28f);
      ImU32 lineCol = toU32(pal.accent, 0.95f);
      drawWireBox(dl, cam, vp, bounds.center, bounds.rotation,
                  bounds.halfExtents * 1.02f, glowCol, 3.6f, false);
      drawWireBox(dl, cam, vp, bounds.center, bounds.rotation,
                  bounds.halfExtents, lineCol, 1.5f, false);
    }

    // Physics collider / trigger / character visualization
    if (prefs.showColliders && (o.body != Body::None)) {
      if (isSel || o.trigger) {
        if (o.body == Body::Character) {
          float r = o.width * std::max(o.scale.x, o.scale.z);
          float h = o.height * o.scale.y;
          glm::dvec3 capCenter = o.pos + glm::dvec3(0.0, double(h) * 0.5, 0.0);
          drawWireCapsule(dl, cam, vp, capCenter, r, h,
                          isSel ? IM_COL32(100, 232, 148, 220)
                                : IM_COL32(100, 232, 148, 90),
                          1.35f);
        } else if (o.collider == Collider::Mesh ||
                   o.collider == Collider::HeightField ||
                   o.collider == Collider::ConvexHull) {
          // Real model bounds (dashed envelope) + collider type label.
          glm::dvec3 colCenter = bounds.center;
          if (bounds.fromModel)
            colCenter += glm::dvec3(rot * (o.offset * o.scale));
          ImU32 col = o.trigger ? IM_COL32(250, 185, 65, isSel ? 235 : 130)
                                : IM_COL32(95, 225, 130, 210);
          drawWireBox(dl, cam, vp, colCenter, bounds.rotation,
                      bounds.halfExtents, col, 1.3f, true);
          ImVec2 label;
          glm::dvec3 labelAnchor =
              colCenter +
              glm::dvec3(bounds.rotation *
                         glm::vec3(0.f, bounds.halfExtents.y, 0.f));
          if (projectPoint(cam, vp, labelAnchor, label) ||
              projectPoint(cam, vp, colCenter, label))
            dl->AddText(label, col, colliderLabel(o.collider));
        } else if (o.collider == Collider::Compound) {
          glm::dvec3 base = o.pos + glm::dvec3(rot * (o.offset * o.scale));
          ImU32 col = o.trigger ? IM_COL32(250, 185, 65, isSel ? 235 : 130)
                                : IM_COL32(95, 225, 130, 210);
          for (const auto &part : o.compoundShapes) {
            glm::dvec3 pc = base + glm::dvec3(rot * (part.offset * o.scale));
            glm::quat pr = rot * glm::quat(glm::radians(part.rotation));
            drawPrimitiveColliderWire(dl, cam, vp, part.shape, pc, pr,
                                      part.size, o.scale, col, 1.3f, o.trigger);
          }
        } else {
          glm::dvec3 c = o.pos + glm::dvec3(rot * (o.offset * o.scale));
          ImU32 col = o.trigger ? IM_COL32(250, 185, 65, isSel ? 235 : 130)
                                : IM_COL32(95, 225, 130, 210);
          drawPrimitiveColliderWire(dl, cam, vp, o.collider, c, rot, o.size,
                                    o.scale, col, 1.3f, o.trigger);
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
      glm::vec3 worldExt = worldAabbHalfExtents(bounds);
      if (projectPoint(
              cam, vp,
              bounds.center + glm::dvec3(0.0, double(worldExt.y) + 0.35, 0.0),
              sp)) {
        dl->AddCircleFilled(sp, 9.f, IM_COL32(16, 18, 22, 180), 14);
        drawIcon(dl, Icon::Script, sp, 11.f, toU32(pal.info), 1.25f);
      }
    }
  }

  dl->PopClipRect();
}

void drawAnimationDebugOverlays(
    ImDrawList *dl, const Project &doc, const SelectionState &sel,
    const Camera &cam, const ViewportRect &vp, const EditorPrefs &prefs,
    const ThemePalette &pal, const std::function<const Rig *(Mesh)> &getRig,
    const Game *liveGame, int selectedIkIndex) {
  if (!prefs.showSkeleton && !prefs.showBoneNames && !prefs.showIKTargets &&
      !prefs.showFootRays && !prefs.showRootMotionPath)
    return;

  dl->PushClipRect({vp.x, vp.y}, {vp.x + vp.w, vp.y + vp.h}, true);
  static PoseSampler editSampler;
  static std::vector<glm::vec3> rmPath;

  for (int i = 0; i < int(doc.objects.size()); ++i) {
    const auto &o = doc.objects[i];
    if (sel.isHidden(o.guid))
      continue;
    bool isSel = sel.isSelected(o.guid);

    const Rig *rig = nullptr;
    if (getRig) {
      for (auto m : o.meshes)
        if ((rig = getRig(m)))
          break;
    }

    const AnimationRuntime *liveRt = nullptr;
    glm::dvec3 entityPos = o.pos;
    glm::quat entityRot = orientation(o.angles.y, o.angles.x, o.angles.z);
    float entityScale = o.scale.y;
    if (liveGame) {
      entt::entity e = liveGame->findByGuid(o.guid);
      if (e != entt::null) {
        liveRt = liveGame->animationRuntime(e);
        if (auto *tr = liveGame->scene().entities.try_get<Transform>(e)) {
          entityPos = tr->position;
          entityRot = glm::quat(glm::radians(tr->angles));
          entityScale = tr->scale.y;
        }
        if (!rig && liveRt && liveRt->skin)
          rig = liveRt->skin->rig.get();
      }
    }

    const std::vector<glm::mat4> *globals = nullptr;
    if (liveRt && !liveRt->sampler.global.empty()) {
      globals = &liveRt->sampler.global;
    } else if (rig && (prefs.showSkeleton || prefs.showBoneNames || prefs.showIKTargets)) {
      editSampler.evaluate(*rig, o.animation);
      globals = &editSampler.global;
    }

    // 1. Skeleton wireframe & bone names (for selected object or all if showSkeleton is on).
    if (rig && globals && (prefs.showSkeleton || (isSel && prefs.showBoneNames))) {
      ImU32 boneCol = isSel ? toU32(pal.accent, 0.9f) : IM_COL32(180, 210, 235, 110);
      ImU32 jointCol = isSel ? IM_COL32(255, 224, 102, 230) : IM_COL32(190, 215, 240, 140);
      for (size_t ni = 0; ni < rig->nodes.size() && ni < globals->size(); ++ni) {
        const auto &node = rig->nodes[ni];
        glm::dvec3 wp = ik::modelToWorldPoint(ik::extractPosition((*globals)[ni]),
                                              entityPos, entityRot, entityScale);
        if (prefs.showSkeleton) {
          if (node.parent >= 0 && size_t(node.parent) < globals->size()) {
            glm::dvec3 pp = ik::modelToWorldPoint(
                ik::extractPosition((*globals)[size_t(node.parent)]), entityPos,
                entityRot, entityScale);
            drawLineClipped(dl, cam, vp, pp, wp, boneCol, isSel ? 1.8f : 1.1f);
          }
          ImVec2 sp;
          if (projectPoint(cam, vp, wp, sp))
            dl->AddCircleFilled(sp, isSel ? 3.2f : 2.0f, jointCol, 8);
        }
        if (isSel && prefs.showBoneNames && !node.name.empty()) {
          ImVec2 sp;
          if (projectPoint(cam, vp, wp, sp))
            dl->AddText({sp.x + 5.f, sp.y - 6.f}, IM_COL32(240, 245, 250, 220),
                        node.name.c_str());
        }
      }
    }

    // 2. IK targets & pole vectors.
    if (prefs.showIKTargets && isSel && !o.animConfig.ikConstraints.empty()) {
      for (size_t k = 0; k < o.animConfig.ikConstraints.size(); ++k) {
        const auto &ikc = o.animConfig.ikConstraints[k];
        if (!ikc.enabled)
          continue;
        glm::dvec3 targetW =
            ikc.space == IKSpace::World
                ? ikc.targetPos
                : ik::modelToWorldPoint(glm::vec3(ikc.targetPos), entityPos,
                                        entityRot, entityScale);
        bool activeIk = (int(k) == selectedIkIndex);
        ImU32 tCol = activeIk ? IM_COL32(255, 220, 64, 255)
                              : IM_COL32(255, 118, 92, 235);
        ImVec2 sp;
        if (projectPoint(cam, vp, targetW, sp)) {
          float r = activeIk ? 9.f : 7.f;
          dl->AddQuadFilled({sp.x, sp.y - r}, {sp.x + r, sp.y},
                            {sp.x, sp.y + r}, {sp.x - r, sp.y}, tCol);
          dl->AddQuad({sp.x, sp.y - r}, {sp.x + r, sp.y}, {sp.x, sp.y + r},
                      {sp.x - r, sp.y}, IM_COL32(15, 18, 22, 230), 1.5f);
          if (!ikc.id.empty())
            dl->AddText({sp.x + 10.f, sp.y - 6.f}, tCol, ikc.id.c_str());
        }
        if ((ikc.type == IKChainType::TwoBone || ikc.type == IKChainType::Hand) &&
            ikc.usePole && rig && globals) {
          int midIdx = rig->findNode(ikc.midBone);
          if (midIdx >= 0 && size_t(midIdx) < globals->size()) {
            glm::dvec3 midW = ik::modelToWorldPoint(
                ik::extractPosition((*globals)[size_t(midIdx)]), entityPos,
                entityRot, entityScale);
            glm::vec3 poleDir = ikc.poleWorldSpace
                                    ? ikc.poleVector
                                    : (entityRot * ikc.poleVector);
            poleDir = ik::safeNormalize(poleDir, {0, 0, -1});
            glm::dvec3 poleW = midW + glm::dvec3(poleDir * 0.45f * entityScale);
            drawLineClipped(dl, cam, vp, midW, poleW,
                            IM_COL32(95, 205, 255, 210), 1.5f);
            ImVec2 ps;
            if (projectPoint(cam, vp, poleW, ps))
              dl->AddCircleFilled(ps, 4.0f, IM_COL32(95, 205, 255, 240), 10);
          }
        }
      }
    }

    // 3. Foot Placement raycast visualization (live Play Mode).
    if (prefs.showFootRays && liveRt && o.animConfig.footPlacement.enabled) {
      for (int side = 0; side < 2; ++side) {
        const auto &dr = liveRt->footPlacement.legs[side].debugRay;
        if (glm::dot(dr.end - dr.origin, dr.end - dr.origin) < 1e-6)
          continue;
        ImU32 rayCol = dr.locked ? IM_COL32(255, 215, 65, 240)
                                 : (dr.hit ? IM_COL32(90, 235, 130, 220)
                                           : IM_COL32(255, 90, 90, 200));
        drawLineClipped(dl, cam, vp, dr.origin, dr.hit ? dr.hitPoint : dr.end,
                        rayCol, 1.8f);
        if (dr.hit) {
          drawLineClipped(dl, cam, vp, dr.hitPoint,
                          dr.hitPoint + glm::dvec3(dr.hitNormal * 0.22f),
                          IM_COL32(120, 210, 255, 240), 1.5f);
          ImVec2 hs;
          if (projectPoint(cam, vp, dr.hitPoint, hs))
            dl->AddCircleFilled(hs, dr.locked ? 5.f : 3.5f, rayCol, 10);
        }
      }
    }

    // 4. Root Motion trajectory preview curve.
    if (prefs.showRootMotionPath && isSel && rig &&
        o.animConfig.rootMotion.enabled && !o.animation.current.clip.empty()) {
      sampleRootMotionTrajectory(*rig, o.animation.current.clip,
                                 o.animConfig.rootMotion, rmPath, 32);
      if (rmPath.size() >= 2) {
        ImU32 pCol = IM_COL32(255, 178, 62, 225);
        for (size_t k = 1; k < rmPath.size(); ++k) {
          glm::dvec3 a = ik::modelToWorldPoint(rmPath[k - 1], entityPos,
                                               entityRot, entityScale);
          glm::dvec3 b = ik::modelToWorldPoint(rmPath[k], entityPos,
                                               entityRot, entityScale);
          drawLineClipped(dl, cam, vp, a, b, pCol, 2.2f);
        }
        glm::dvec3 endW = ik::modelToWorldPoint(rmPath.back(), entityPos,
                                                entityRot, entityScale);
        ImVec2 es;
        if (projectPoint(cam, vp, endW, es))
          dl->AddCircleFilled(es, 4.5f, pCol, 12);
      }
    }
  }

  dl->PopClipRect();
}

} // namespace fr
