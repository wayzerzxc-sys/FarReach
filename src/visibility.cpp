#include "visibility.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace fr {
namespace {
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
    if (!g.skin) {
      ranges.push_back({});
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
      radius = std::max(radius, glm::length(glm::vec3(m[3])) + g.radius * std::sqrt(norm2));
    }
    ranges.push_back({cached.offset, radius});
  }
}
void Visibility::prepare(const Camera &cam, float aspect,
                         std::span<const Draw> list, const MeshTable &meshes,
                         const SkinFrame &skins, Frame &frame,
                         float shadowRadius,
                         const OverrideSurfaceFn &resolveOverride) {
  items.clear();
  transparentItems.clear();
  instances.clear();
  commands.clear();
  batches.clear();
  transparentBatches.clear();
  if (list.empty())
    return;
  ty = std::tan(glm::radians(cam.verticalFov) * .5f);
  tx = ty * aspect;
  float sx = std::sqrt(1 + tx * tx), sy = std::sqrt(1 + ty * ty);
  glm::mat4 proj(0);
  proj[0][0] = 1 / tx;
  proj[1][1] = -1 / ty;
  proj[2][3] = -1;
  proj[3][2] = cam.nearPlane;
  auto view = glm::mat4_cast(glm::conjugate(glm::normalize(cam.rotation)));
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
    float maxScale = std::max({d.scale.x, d.scale.y, d.scale.z});
    float r = (pose.offset ? pose.radius : g.radius) * maxScale;
    if (shadowRadius > 0) {
      if (std::sqrt(dist2) > double(shadowRadius) * 2.0 + double(r))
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
          {id, &g, std::move(surf), factors, am, ds, hasOv, center, dist2, model, pose.offset});
      continue;
    }
    Item item{id, &g, std::move(surf), factors, am, ds, hasOv, center, dist2, model, pose.offset};
    items.push_back(std::move(item));
    if (!g.skin && !shadowRadius && am == AlphaMode::Opaque && d.occluder &&
        !g.triangles.empty()) {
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
      return !i.palette && hidden(i.center, i.geo->radius * ms, cam.nearPlane);
    };
    frame.occluded = unsigned(std::erase_if(items, isHidden));
    frame.occluded += unsigned(std::erase_if(transparentItems, isHidden));
  }
  auto factorsEqual = [](const std::array<glm::vec4, 4> &a,
                         const std::array<glm::vec4, 4> &b) {
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3];
  };
  auto factorsLess = [](const std::array<glm::vec4, 4> &a,
                        const std::array<glm::vec4, 4> &b) {
    for (int i = 0; i < 4; ++i)
      for (int k = 0; k < 4; ++k)
        if (a[i][k] != b[i][k])
          return a[i][k] < b[i][k];
    return false;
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
    instances.push_back({i.model, i.palette});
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
      instances.push_back({i.model, i.palette});
    }
  }
  frame.visible = unsigned(instances.size());
  frame.batches = unsigned(commands.size());
}
} // namespace fr
