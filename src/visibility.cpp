#include "visibility.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
namespace fr {
namespace {
// Project the local box onto each Vulkan clip plane. Testing the support
// vertex keeps meshes crossing a plane, even with non-uniform scaling.
bool outside(const glm::mat4 &mvp, const Geometry &g) {
  const auto rows = glm::transpose(mvp);
  const auto center = mvp * glm::vec4(g.boundsCenter, 1);
  auto misses = [&](float distance, glm::vec4 plane) {
    return distance + glm::dot(glm::abs(glm::vec3(plane)), g.boundsExtent)
           < -1e-4f * (1.f + std::abs(center.w));
  };
  return misses(center.w + center.x, rows[3] + rows[0]) ||
         misses(center.w - center.x, rows[3] - rows[0]) ||
         misses(center.w + center.y, rows[3] + rows[1]) ||
         misses(center.w - center.y, rows[3] - rows[1]) ||
         misses(center.z, rows[2]) ||
         misses(center.w - center.z, rows[3] - rows[2]);
}
float cross(glm::vec2 a, glm::vec2 b) { return a.x * b.y - a.y * b.x; }
} // namespace
// Only cells strictly inside one front-facing triangle can prove occlusion.
void Visibility::raster(const Item &item, const Camera &cam) {
  auto mvp = vp * item.model;
  auto &positions = item.geo->triangles;
  for (size_t i = 0; i < positions.size(); i += 3) {
    glm::vec2 p[3];
    float z = 0;
    bool clipped = false;
    for (int k = 0; k < 3; ++k) {
      auto v = mvp * glm::vec4(positions[i + k], 1);
      if (v.w <= cam.nearPlane) {
        clipped = true;
        break;
      }
      p[k] = (glm::vec2(v) / v.w + 1.f) * glm::vec2(width, height) * .5f;
      z = std::max(z, v.w);
    }
    if (clipped || cross(p[1] - p[0], p[2] - p[0]) >= 0)
      continue;
    auto lo = glm::max(glm::vec2(0), glm::min(p[0], glm::min(p[1], p[2])));
    auto hi = glm::min(glm::vec2(width, height),
                       glm::max(p[0], glm::max(p[1], p[2])));
    if (lo.x >= hi.x || lo.y >= hi.y)
      continue;
    for (int y = int(lo.y); y < hi.y; ++y)
      for (int x = int(lo.x); x < hi.x; ++x) {
        bool full = true;
        for (int k = 0; k < 3; ++k) {
          auto edge = p[(k + 1) % 3] - p[k];
          auto margin = .51f * (std::abs(edge.x) + std::abs(edge.y));
          if (cross(edge, glm::vec2(x + .5f, y + .5f) - p[k]) >= -margin) {
            full = false;
            break;
          }
        }
        auto &cell = depth[y * width + x];
        if (full)
          cell = std::min(cell, z);
      }
  }
}
bool Visibility::hidden(glm::vec3 c, float r, float nearPlane) const {
  float z = -c.z;
  if (z - r <= nearPlane)
    return false;
  auto uv = glm::vec2(c.x, -c.y) / glm::vec2(tx, ty);
  auto e = glm::vec2(r / tx, r / ty);
  auto a = glm::min((uv - e) / (z - r), (uv - e) / (z + r));
  auto b = glm::max((uv + e) / (z - r), (uv + e) / (z + r));
  auto bound = [](glm::vec2 v) {
    return glm::ivec2(glm::clamp((v + 1.f) * glm::vec2(width, height) * .5f,
                                 glm::vec2(0),
                                 glm::vec2(width - 1, height - 1)));
  };
  auto lo = bound(a), hi = bound(b);
  for (int y = lo.y; y <= hi.y; ++y)
    for (int x = lo.x; x <= hi.x; ++x)
      if (depth[y * width + x] >= z - r)
        return false;
  return true;
}
void SkinFrame::prepare(std::span<const Draw> list, const MeshTable &meshes) {
  matrices.clear();
  matrices.emplace_back(1.f); // offset zero denotes rigid geometry
  ranges.clear();
  const Skin *last = nullptr;
  const Animator *owner = nullptr;
  const glm::mat4 *lastPalette = nullptr;
  Range cached{};
  static const Animator rest{};
  for (auto &d : list) {
    auto &g = meshes.at(d.mesh);
    // Append per-instance deltas to the same per-frame SSBO as the skin.
    // The header stores the page-relative vertex base for indexed draws.
    uint32_t morph = 0;
    float baseRadius = g.radius;
    bool hasMorphVerts = false;
    if (g.morph) {
      auto weights = g.morph->sample(d.animator);
      for (size_t t = 0; t < weights.size(); ++t) {
        float w = weights[t];
        if (w == 0.f) continue;
        const auto &target = g.morph->targets.at(t);
        if (target.size() != g.vertexCount || matrices.size()+(!morph ? target.size()+1 : 0)>2097152)
          throw std::runtime_error("Invalid morph data or SSBO limit exceeded");
        if (!morph) {
          morph = uint32_t(matrices.size());
          matrices.resize(morph + 1 + target.size(), glm::mat4(0.f));
          matrices[morph][0].x = float(g.region.offset / sizeof(Vertex));
          matrices[morph][0].y = 1.f;
          hasMorphVerts = true;
        }
        float maxDelta = 0;
        for (size_t i = 0; i < target.size(); ++i) {
          auto &delta = matrices[morph + 1 + i];
          delta[0] += glm::vec4(target[i].position * w, 0);
          delta[1] += glm::vec4(target[i].normal * w, 0);
          delta[2] += glm::vec4(target[i].tangent * w, 0);
          maxDelta = std::max(maxDelta, glm::dot(delta[0],delta[0]));
        }
        baseRadius = g.radius + std::sqrt(maxDelta);
      }
    }
    if (d.deform && d.deform->isActive()) {
      const auto &def = *d.deform;
      const size_t needed = (morph ? 0u : 1u) + 2u;
      if (matrices.size() + needed > 2097152)
        throw std::runtime_error("Procedural deform SSBO limit exceeded");
      if (!morph) {
        morph = uint32_t(matrices.size());
        matrices.resize(morph + 1, glm::mat4(0.f));
        matrices[morph][0].x = float(g.region.offset / sizeof(Vertex));
        matrices[morph][0].y = hasMorphVerts ? 1.f : 0.f;
      }
      const uint32_t procIdx = uint32_t(matrices.size());
      matrices.resize(procIdx + 2, glm::mat4(0.f));
      matrices[morph][0].z = float(procIdx);

      const float minY = (def.maxY > def.minY)
                             ? def.minY
                             : (g.boundsCenter.y - g.boundsExtent.y);
      const float maxY = (def.maxY > def.minY)
                             ? def.maxY
                             : (g.boundsCenter.y + g.boundsExtent.y);
      const float height = std::max(maxY - minY, 1e-4f);

      glm::mat4 m0(0.f), m1(0.f);
      m0[0] = glm::vec4(std::clamp(def.weight, 0.f, 1.f), def.squash,
                        def.bendAngle, def.bendDir);
      m0[1] = glm::vec4(def.twistAngle, def.taper, def.waveAmp, def.waveFreq);
      m0[2] = glm::vec4(def.wavePhase, def.waveDir.x, def.waveDir.y, def.waveDir.z);
      m0[3] = glm::vec4(def.jelly.x, def.jelly.y, def.jelly.z, def.jellyWobble);
      m1[0] = glm::vec4(def.jellyFreq, def.jellyPhase, minY, maxY);
      m1[1] = glm::vec4(g.boundsCenter.x, g.boundsCenter.y, g.boundsCenter.z, height);
      matrices[procIdx + 0] = m0;
      matrices[procIdx + 1] = m1;

      const float sy = std::max(1.f + def.squash, 0.1f);
      const float sxz = 1.f / std::sqrt(sy);
      const float tapMax = std::max({1.f, 1.f + def.taper, 0.05f});
      const float jsy = std::max(1.f + std::clamp(def.jelly.y, -0.7f, 1.5f), 0.25f);
      const float jxz = 1.f / std::sqrt(jsy);
      const float scaleBound = std::max(sy * jsy, sxz * tapMax * jxz) *
                               (1.f + std::abs(def.jellyWobble) * 0.25f);
      const float extra = std::abs(def.waveAmp) +
                          std::hypot(def.jelly.x, def.jelly.z) +
                          (std::abs(def.bendAngle) > 1e-4f ? g.radius * 0.5f : 0.f);
      baseRadius = baseRadius * scaleBound + extra;
    }
    if (!g.skin) {
      ranges.push_back({0,baseRadius,morph});
      continue;
    }
    auto &skin = *g.skin;
    const bool paletteMatches =
        !d.skinPalette.empty() &&
        d.skinPalette.size() == skin.joints.size() &&
        (!d.paletteSkin || d.paletteSkin == &skin);
    if (paletteMatches) {
      if (last != &skin || lastPalette != d.skinPalette.data()) {
        last = &skin;
        owner = nullptr;
        lastPalette = d.skinPalette.data();
        cached = {uint32_t(matrices.size()), 0};
        matrices.insert(matrices.end(), d.skinPalette.begin(),
                        d.skinPalette.end());
      }
    } else if (last != &skin || owner != d.animator || lastPalette != nullptr) {
      owner = d.animator;
      last = &skin;
      lastPalette = nullptr;
      sampler.evaluate(*skin.rig, owner ? *owner : rest);
      cached = {uint32_t(matrices.size()), 0};
      for (size_t j = 0; j < skin.joints.size(); ++j)
        matrices.push_back(sampler.global[skin.joints[j]] * skin.inverseBind[j]);
    }
    // A convex blend stays inside the union's bounding sphere.
    float radius = 0;
    for (size_t j = cached.offset; j < cached.offset + skin.joints.size() && j < matrices.size(); ++j) {
      auto &m = matrices[j];
      float norm2 = 0;
      for (int k = 0; k < 3; ++k)
        norm2 += glm::dot(m[k], m[k]);
      radius = std::max(radius, glm::length(glm::vec3(m[3])) + baseRadius * std::sqrt(norm2));
    }
    ranges.push_back({cached.offset, radius, morph});
  }
}
void Visibility::prepare(const Camera &cam, float aspect,
                         std::span<const Draw> list, const MeshTable &meshes,
                         const SkinFrame &skins, Frame &frame,
                         float shadowRadius,
                         const OverrideSurfaceFn &resolveOverride) {
  clear();
  if (list.empty())
    return;
  ty = cam.orthographic ? std::max(cam.orthoSize, 0.01f)
                        : std::tan(glm::radians(cam.verticalFov) * .5f);
  tx = ty * std::max(aspect, 1e-4f);
  float sx = std::sqrt(1 + tx * tx), sy = std::sqrt(1 + ty * ty);
  const float zFarOrtho = cam.nearPlane + std::max(cam.orthoDepth, 1.f);
  glm::mat4 proj = cameraProjection(cam, aspect);
  auto view = cameraViewMatrix(cam);
  vp = proj * view;
  bool masked = false;
  for (auto &d : list) {
    glm::dvec3 delta = d.position - cam.position;
    double dist2 = glm::dot(delta, delta);
    auto relative = glm::vec3(delta);
    auto center = glm::mat3(view) * relative;
    Mesh id = d.mesh;
    for (auto lod : d.lods) {
      double lodDist = double(lod.distance);
      if (dist2 < lodDist * lodDist)
        break;
      id = lod.mesh;
    }
    frame.lodSwitches += id != d.mesh;
    auto &g = meshes.at(id);
    auto pose = skins.ranges[&d - list.data()];
    if (id != d.mesh)
      pose = {};
    auto scale = glm::abs(d.scale);
    float maxScale = std::max({scale.x, scale.y, scale.z});
    float r = ((pose.offset || pose.morph) ? pose.radius : g.radius) * maxScale;
    if (shadowRadius > 0) {
      const double limit = double(shadowRadius) * 2.0 + double(r);
      if (dist2 > limit * limit)
        continue;
    } else if (cam.orthographic) {
      if (-center.z + r < cam.nearPlane || -center.z - r > zFarOrtho ||
          std::abs(center.x) > tx + r || std::abs(center.y) > ty + r)
        continue;
    } else if (-center.z + r < cam.nearPlane ||
               std::abs(center.x) > -center.z * tx + r * sx ||
               std::abs(center.y) > -center.z * ty + r * sy)
      continue;
    auto model = glm::mat4_cast(glm::normalize(d.rotation));
    model[0] *= d.scale.x;
    model[1] *= d.scale.y;
    model[2] *= d.scale.z;
    model[3] = glm::vec4(relative, 1);

    if (!shadowRadius && !pose.offset && !pose.morph && outside(vp * model, g))
      continue;

    // Resolve effective surface / material override without duplicating mesh buffers.
    std::shared_ptr<Surface> surf = g.surface;
    bool hasOv = false;
    std::array<glm::vec4, 4> factors{};
    AlphaMode am = AlphaMode::Opaque;
    bool ds = false;
    if (resolveOverride) {
      const MaterialOverride *ov =
          (d.materialOverride && d.materialOverride->enabled &&
           d.materialOverride->hasAnyOverride())
              ? d.materialOverride
              : nullptr;
      hasOv = (ov != nullptr);
      surf = resolveOverride(g, ov, factors, am, ds);
    }
    if (am == AlphaMode::Blend) {
      if (shadowRadius > 0)
        continue; // Transparent objects do not cast opaque shadow maps.
      transparentItems.push_back(
          {id, &g, std::move(surf), factors, am, ds, hasOv, center, dist2, model, pose.offset, pose.morph});
      continue;
    }
    // Opaque shadow draws need only the geometry page and culling mode.
    if (shadowRadius && am == AlphaMode::Opaque) {
      surf.reset();
      hasOv = false;
      factors = {};
    }
    Item item{id, &g, std::move(surf), factors, am, ds, hasOv, center, dist2, model, pose.offset, pose.morph};
    items.push_back(std::move(item));
    if (!g.skin && !g.morph && !shadowRadius && !cam.orthographic &&
        am == AlphaMode::Opaque && d.occluder && !g.triangles.empty()) {
      if (!masked) {
        depth.fill(INFINITY);
        masked = true;
      }
      raster(items.back(), cam);
    }
  }
  if (masked) {
    auto isHidden = [&](auto &i) {
      float ms = std::max({glm::length(glm::vec3(i.model[0])),
                           glm::length(glm::vec3(i.model[1])),
                           glm::length(glm::vec3(i.model[2]))});
      return !i.palette && !i.morph && hidden(i.center, i.geo->radius * ms, cam.nearPlane);
    };
    frame.occluded = unsigned(std::erase_if(items, isHidden));
    frame.occluded += unsigned(std::erase_if(transparentItems, isHidden));
  }
  auto factorsEqual = [](const std::array<glm::vec4, 4> &a,
                         const std::array<glm::vec4, 4> &b) {
    return std::memcmp(a.data(), b.data(), sizeof(a)) == 0;
  };
  auto factorsLess = [](const std::array<glm::vec4, 4> &a,
                        const std::array<glm::vec4, 4> &b) {
    return std::memcmp(a.data(), b.data(), sizeof(a)) < 0;
  };
  std::sort(items.begin(), items.end(), [&](auto &a, auto &b) {
    if (a.geo->region.page != b.geo->region.page)
      return a.geo->region.page < b.geo->region.page;
    if (a.alphaMode != b.alphaMode)
      return int(a.alphaMode) < int(b.alphaMode);
    if (a.doubleSided != b.doubleSided)
      return a.doubleSided < b.doubleSided;
    if (a.surface != b.surface)
      return a.surface < b.surface;
    if (a.hasOverride != b.hasOverride)
      return a.hasOverride < b.hasOverride;
    if (a.hasOverride && !factorsEqual(a.factors, b.factors))
      return factorsLess(a.factors, b.factors);
    return a.mesh < b.mesh;
  });
  if (shadowRadius) {
    instances.reserve(items.size());
    for (auto &i : items)
      instances.push_back({i.model, i.palette, i.morph});
    layerOffsets.push_back(0);
    return;
  }
  Mesh last = 0;
  for (auto &i : items) {
    auto &g = *i.geo;
    const bool sameBatch =
        !batches.empty() && batches.back().page == g.region.page &&
        batches.back().surface == i.surface &&
        batches.back().alphaMode == i.alphaMode &&
        batches.back().doubleSided == i.doubleSided &&
        batches.back().hasOverride == i.hasOverride &&
        factorsEqual(batches.back().factors, i.factors);
    if (last != i.mesh || !sameBatch) {
      if (!sameBatch)
        batches.push_back({g.region.page, uint32_t(commands.size()), 0,
                           i.surface, i.factors, i.alphaMode, i.doubleSided,
                           i.hasOverride});
      ++batches.back().count;
      commands.push_back({g.count, 0, g.firstIndex,
                          int32_t(g.region.offset / sizeof(Vertex)),
                          uint32_t(instances.size())});
      last = i.mesh;
    }
    ++commands.back().instanceCount;
    instances.push_back({i.model, i.palette, i.morph});
  }
  // Transparent pass: sort back-to-front by double-precision squared distance.
  if (!transparentItems.empty()) {
    std::stable_sort(transparentItems.begin(), transparentItems.end(),
                     [](const Item &a, const Item &b) {
                       return a.dist2 > b.dist2;
                     });
    for (auto &i : transparentItems) {
      auto &g = *i.geo;
      transparentBatches.push_back({g.region.page, uint32_t(commands.size()), 1,
                                    i.surface, i.factors, i.alphaMode,
                                    i.doubleSided, i.hasOverride});
      commands.push_back({g.count, 1, g.firstIndex,
                          int32_t(g.region.offset / sizeof(Vertex)),
                          uint32_t(instances.size())});
      instances.push_back({i.model, i.palette, i.morph});
    }
  }
  frame.visible = unsigned(instances.size());
  frame.batches = unsigned(commands.size());
}
bool Visibility::reuseShadows(ShadowSnapshot &cache,
                              std::span<const glm::mat4> views,
                              const SkinFrame &skins) const {
  bool same = cache.valid && cache.casters.size() == items.size() &&
              std::equal(views.begin(), views.end(), cache.views.begin(),
                         cache.views.end()) && cache.bones == skins.matrices;
  for (size_t n = 0; same && n < items.size(); ++n) {
    const auto &a = items[n];
    const auto &b = cache.casters[n];
    same = a.mesh == b.mesh && a.model == b.model && a.palette == b.palette && a.morph == b.morph &&
           a.doubleSided == b.doubleSided && a.alphaMode == b.alphaMode &&
           (a.alphaMode != AlphaMode::Mask ||
            (a.surface == b.mask.lock() && a.factors == b.factors));
  }
  if (same)
    return true;

  cache.views.assign(views.begin(), views.end());
  cache.bones = skins.matrices;
  cache.casters.clear();
  cache.casters.reserve(items.size());
  for (const auto &i : items)
    cache.casters.push_back({i.mesh, i.model, i.palette, i.morph, i.doubleSided,
                             i.alphaMode, i.surface, i.factors});
  cache.valid = true;
  return false;
}

bool Visibility::hasDynamicCasters() const {
  for (const auto &i : items)
    if (i.palette || i.morph)
      return true;
  return false;
}

bool Visibility::reuseStaticShadows(ShadowSnapshot &cache,
                                    std::span<const glm::mat4> views) const {
  bool same = cache.valid &&
              std::equal(views.begin(), views.end(), cache.views.begin(),
                         cache.views.end());
  size_t staticIdx = 0;
  for (size_t n = 0; same && n < items.size(); ++n) {
    const auto &a = items[n];
    if (a.palette || a.morph)
      continue;
    if (staticIdx >= cache.casters.size()) {
      same = false;
      break;
    }
    const auto &b = cache.casters[staticIdx++];
    same = a.mesh == b.mesh && a.model == b.model &&
           a.doubleSided == b.doubleSided && a.alphaMode == b.alphaMode &&
           (a.alphaMode != AlphaMode::Mask ||
            (a.surface == b.mask.lock() && a.factors == b.factors));
  }
  if (same && staticIdx == cache.casters.size())
    return true;

  cache.views.assign(views.begin(), views.end());
  cache.bones.clear();
  cache.casters.clear();
  cache.casters.reserve(items.size());
  for (const auto &i : items) {
    if (i.palette || i.morph)
      continue;
    cache.casters.push_back({i.mesh, i.model, 0, 0, i.doubleSided,
                             i.alphaMode, i.surface, i.factors});
  }
  cache.valid = true;
  return false;
}

// All shadow views share one instance buffer. Each layer has its own
// contiguous command range, so later views never overwrite earlier draws.
void Visibility::appendShadowLayer(const glm::mat4 &lightVP) {
  (void)appendShadowLayerFiltered(lightVP, 0);
}

int Visibility::appendShadowLayerFiltered(const glm::mat4 &lightVP, int filter) {
  const Item *last = nullptr;
  for (size_t index = 0; index < items.size(); ++index) {
    const auto &i = items[index];
    const bool isDyn = (i.palette || i.morph);
    if (filter == 1 && isDyn)
      continue;
    if (filter == 2 && !isDyn)
      continue;
    const auto &g = *i.geo;
    if (!isDyn && outside(lightVP * i.model, g))
      continue;
    const bool sameBatch = last && last->geo->region.page == g.region.page &&
        last->doubleSided == i.doubleSided && last->alphaMode == i.alphaMode &&
        last->surface == i.surface &&
        (!i.surface || std::memcmp(last->factors.data(), i.factors.data(),
                                   sizeof(i.factors)) == 0);
    if (!sameBatch)
      batches.push_back({g.region.page, uint32_t(commands.size()), 0,
                         i.surface, i.factors, i.alphaMode, i.doubleSided,
                         i.hasOverride});
    if (sameBatch && last->mesh == i.mesh &&
        commands.back().firstInstance + commands.back().instanceCount == index) {
      ++commands.back().instanceCount;
    } else {
      ++batches.back().count;
      commands.push_back({g.count, 1, g.firstIndex,
                          int32_t(g.region.offset / sizeof(Vertex)), uint32_t(index)});
    }
    last = &i;
  }
  const int layerIdx = int(layerOffsets.size()) - 1;
  layerOffsets.push_back(batches.size());
  return layerIdx;
}
} // namespace fr
