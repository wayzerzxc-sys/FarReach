#include "PickModelCache.hpp"
#include <AssetLoader.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <mutex>

namespace fr {
namespace {

constexpr uint32_t kLeafMaxTris = 4;
constexpr int kMaxBvhDepth = 60;
constexpr int kNumBins = 8;
constexpr float kAabbPad = 1e-5f;

struct BuildTri {
  glm::vec3 v0, v1, v2;
  glm::vec3 bmin, bmax;
  glm::vec3 centroid;
};

struct Aabb {
  glm::vec3 bmin{std::numeric_limits<float>::infinity()};
  glm::vec3 bmax{-std::numeric_limits<float>::infinity()};

  void grow(const glm::vec3 &p) {
    bmin = glm::min(bmin, p);
    bmax = glm::max(bmax, p);
  }
  void grow(const Aabb &other) {
    bmin = glm::min(bmin, other.bmin);
    bmax = glm::max(bmax, other.bmax);
  }
  float halfArea() const {
    glm::vec3 e = bmax - bmin;
    if (e.x < 0.f || e.y < 0.f || e.z < 0.f)
      return 0.f;
    return e.x * e.y + e.y * e.z + e.z * e.x;
  }
};

struct BvhBuilder {
  const std::vector<BuildTri> &srcTris;
  std::vector<uint32_t> triOrder;
  std::vector<PickBvhNode> &nodes;

  void build() {
    const uint32_t n = uint32_t(srcTris.size());
    if (n == 0)
      return;
    triOrder.resize(n);
    for (uint32_t i = 0; i < n; ++i)
      triOrder[i] = i;
    nodes.clear();
    nodes.reserve(std::min<size_t>(size_t(n) * 2u, size_t(n) + 65536u));
    nodes.emplace_back();
    buildNode(0, 0, n, 0);
  }

  void buildNode(uint32_t nodeIdx, uint32_t start, uint32_t count, int depth) {
    Aabb bounds;
    Aabb centroidBounds;
    for (uint32_t i = 0; i < count; ++i) {
      const auto &t = srcTris[triOrder[start + i]];
      bounds.grow(t.bmin);
      bounds.grow(t.bmax);
      centroidBounds.grow(t.centroid);
    }
    nodes[nodeIdx].bmin = bounds.bmin - glm::vec3(kAabbPad);
    nodes[nodeIdx].bmax = bounds.bmax + glm::vec3(kAabbPad);

    if (count <= kLeafMaxTris || depth >= kMaxBvhDepth) {
      nodes[nodeIdx].leftFirst = start;
      nodes[nodeIdx].triCount = count;
      return;
    }

    const glm::vec3 cExt = centroidBounds.bmax - centroidBounds.bmin;
    int bestAxis = -1;
    float bestSplitPos = 0.f;
    float bestCost = std::numeric_limits<float>::infinity();

    // Binned SAH across axes with non-degenerate centroid extent.
    for (int axis = 0; axis < 3; ++axis) {
      const float extent = cExt[axis];
      if (extent <= 1e-6f)
        continue;

      struct Bin {
        Aabb box;
        uint32_t count = 0;
      };
      std::array<Bin, kNumBins> bins{};
      const float scale = float(kNumBins) / extent;
      const float cMin = centroidBounds.bmin[axis];

      for (uint32_t i = 0; i < count; ++i) {
        const auto &t = srcTris[triOrder[start + i]];
        int b = int((t.centroid[axis] - cMin) * scale);
        b = std::clamp(b, 0, kNumBins - 1);
        bins[b].count++;
        bins[b].box.grow(t.bmin);
        bins[b].box.grow(t.bmax);
      }

      std::array<float, kNumBins - 1> leftArea{};
      std::array<uint32_t, kNumBins - 1> leftCount{};
      Aabb runLeft;
      uint32_t runLeftN = 0;
      for (int i = 0; i < kNumBins - 1; ++i) {
        if (bins[i].count > 0) {
          runLeft.grow(bins[i].box);
          runLeftN += bins[i].count;
        }
        leftArea[i] = runLeft.halfArea();
        leftCount[i] = runLeftN;
      }

      Aabb runRight;
      uint32_t runRightN = 0;
      for (int i = kNumBins - 2; i >= 0; --i) {
        if (bins[i + 1].count > 0) {
          runRight.grow(bins[i + 1].box);
          runRightN += bins[i + 1].count;
        }
        if (leftCount[i] == 0 || runRightN == 0)
          continue;
        const float cost = float(leftCount[i]) * leftArea[i] +
                           float(runRightN) * runRight.halfArea();
        if (cost < bestCost) {
          bestCost = cost;
          bestAxis = axis;
          bestSplitPos = cMin + extent * (float(i + 1) / float(kNumBins));
        }
      }
    }

    uint32_t mid = start;
    if (bestAxis >= 0) {
      const float parentCost = float(count) * bounds.halfArea();
      // Only early-stop into a leaf when small enough and SAH sees no gain.
      if (count <= 8 && bestCost >= parentCost) {
        nodes[nodeIdx].leftFirst = start;
        nodes[nodeIdx].triCount = count;
        return;
      }
      auto itBegin = triOrder.begin() + ptrdiff_t(start);
      auto itEnd = itBegin + ptrdiff_t(count);
      auto itMid = std::partition(itBegin, itEnd, [&](uint32_t idx) {
        return srcTris[idx].centroid[bestAxis] < bestSplitPos;
      });
      mid = uint32_t(itMid - triOrder.begin());
    }

    // Fallback to even median split if partition was degenerate.
    if (mid == start || mid == start + count)
      mid = start + count / 2;

    const uint32_t leftIdx = uint32_t(nodes.size());
    nodes.emplace_back();
    nodes.emplace_back();
    nodes[nodeIdx].leftFirst = leftIdx;
    nodes[nodeIdx].triCount = 0;

    buildNode(leftIdx, start, mid - start, depth + 1);
    buildNode(leftIdx + 1, mid, start + count - mid, depth + 1);
  }
};

inline bool rayAabbLocal(const glm::vec3 &bmin, const glm::vec3 &bmax,
                         const glm::vec3 &orig, const glm::vec3 &dir,
                         const glm::vec3 &invDir, float maxT, float &outTMin) {
  float tNear = 0.f;
  float tFar = maxT;
  for (int i = 0; i < 3; ++i) {
    if (std::abs(dir[i]) < 1e-12f) {
      if (orig[i] < bmin[i] || orig[i] > bmax[i])
        return false;
    } else {
      float t1 = (bmin[i] - orig[i]) * invDir[i];
      float t2 = (bmax[i] - orig[i]) * invDir[i];
      if (t1 > t2)
        std::swap(t1, t2);
      tNear = std::max(tNear, t1);
      tFar = std::min(tFar, t2);
      if (tNear > tFar)
        return false;
    }
  }
  outTMin = tNear;
  return true;
}

bool readFileStamp(const std::filesystem::path &path,
                   std::filesystem::file_time_type &outMtime,
                   uintmax_t &outSize) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec) || ec)
    return false;
  outMtime = std::filesystem::last_write_time(path, ec);
  if (ec)
    return false;
  outSize = std::filesystem::file_size(path, ec);
  return !ec;
}

} // namespace

PickModel PickModel::build(std::span<const MeshData> parts) {
  PickModel out;
  Aabb totalBounds;
  size_t totalTris = 0;
  for (const auto &part : parts) {
    totalTris += part.indices.size() / 3;
  }

  std::vector<BuildTri> buildTris;
  buildTris.reserve(totalTris);
  out.subMeshes.reserve(parts.size());

  for (const auto &part : parts) {
    Aabb subBounds;
    bool subHasVerts = false;
    for (const auto &v : part.vertices) {
      if (!std::isfinite(v.position.x) || !std::isfinite(v.position.y) ||
          !std::isfinite(v.position.z))
        continue;
      totalBounds.grow(v.position);
      subBounds.grow(v.position);
      subHasVerts = true;
      out.hasBounds = true;
    }

    uint32_t subTriCount = 0;
    const size_t idxCount = part.indices.size();
    const size_t vertCount = part.vertices.size();
    for (size_t i = 0; i + 2 < idxCount; i += 3) {
      const uint32_t i0 = part.indices[i + 0];
      const uint32_t i1 = part.indices[i + 1];
      const uint32_t i2 = part.indices[i + 2];
      if (i0 >= vertCount || i1 >= vertCount || i2 >= vertCount)
        continue;
      const glm::vec3 &v0 = part.vertices[i0].position;
      const glm::vec3 &v1 = part.vertices[i1].position;
      const glm::vec3 &v2 = part.vertices[i2].position;
      const glm::vec3 e1 = v1 - v0;
      const glm::vec3 e2 = v2 - v0;
      const glm::vec3 cr = glm::cross(e1, e2);
      const float area2 = glm::dot(cr, cr);
      if (!std::isfinite(area2) || area2 <= 1e-18f)
        continue;
      BuildTri bt;
      bt.v0 = v0;
      bt.v1 = v1;
      bt.v2 = v2;
      bt.bmin = glm::min(v0, glm::min(v1, v2));
      bt.bmax = glm::max(v0, glm::max(v1, v2));
      bt.centroid = (v0 + v1 + v2) * (1.f / 3.f);
      buildTris.push_back(bt);
      ++subTriCount;
    }

    if (subHasVerts) {
      out.subMeshes.push_back({subBounds.bmin, subBounds.bmax, subTriCount});
    }
  }

  if (out.hasBounds) {
    out.localMin = totalBounds.bmin;
    out.localMax = totalBounds.bmax;
  }

  if (!buildTris.empty()) {
    BvhBuilder builder{buildTris, {}, out.nodes};
    builder.build();
    out.triangles.resize(buildTris.size());
    for (size_t i = 0; i < builder.triOrder.size(); ++i) {
      const auto &bt = buildTris[builder.triOrder[i]];
      out.triangles[i] = {bt.v0, bt.v1 - bt.v0, bt.v2 - bt.v0};
    }
  }

  return out;
}

bool PickModel::raycastLocal(const glm::vec3 &orig, const glm::vec3 &dir,
                             float maxT, float &outT,
                             glm::vec3 *outLocalNormal) const {
  if (nodes.empty() || triangles.empty() || maxT <= 0.f)
    return false;

  const glm::vec3 invDir{
      std::abs(dir.x) > 1e-12f ? (1.f / dir.x) : 0.f,
      std::abs(dir.y) > 1e-12f ? (1.f / dir.y) : 0.f,
      std::abs(dir.z) > 1e-12f ? (1.f / dir.z) : 0.f,
  };

  float rootTMin = 0.f;
  if (!rayAabbLocal(nodes[0].bmin, nodes[0].bmax, orig, dir, invDir, maxT,
                    rootTMin))
    return false;

  float bestT = maxT;
  bool hit = false;
  glm::vec3 bestNormal{0.f, 1.f, 0.f};

  uint32_t stack[kMaxBvhDepth + 8];
  int sp = 0;
  uint32_t cur = 0;

  for (;;) {
    const PickBvhNode &node = nodes[cur];
    if (node.triCount > 0) {
      const uint32_t end = node.leftFirst + node.triCount;
      for (uint32_t i = node.leftFirst; i < end; ++i) {
        const PickTriangle &tri = triangles[i];
        const glm::vec3 pvec = glm::cross(dir, tri.e2);
        const float det = glm::dot(tri.e1, pvec);
        if (std::abs(det) < 1e-10f)
          continue;
        const float invDet = 1.f / det;
        const glm::vec3 tvec = orig - tri.v0;
        const float u = glm::dot(tvec, pvec) * invDet;
        if (u < -1e-6f || u > 1.f + 1e-6f)
          continue;
        const glm::vec3 qvec = glm::cross(tvec, tri.e1);
        const float v = glm::dot(dir, qvec) * invDet;
        if (v < -1e-6f || u + v > 1.f + 1e-6f)
          continue;
        const float t = glm::dot(tri.e2, qvec) * invDet;
        if (t >= 0.f && t < bestT) {
          bestT = t;
          hit = true;
          if (outLocalNormal) {
            glm::vec3 n = glm::cross(tri.e1, tri.e2);
            if (det < 0.f)
              n = -n;
            bestNormal = n;
          }
        }
      }
      if (sp == 0)
        break;
      cur = stack[--sp];
      continue;
    }

    const uint32_t leftIdx = node.leftFirst;
    const uint32_t rightIdx = leftIdx + 1;
    float tLeft = 0.f, tRight = 0.f;
    const bool hitLeft = rayAabbLocal(nodes[leftIdx].bmin, nodes[leftIdx].bmax,
                                      orig, dir, invDir, bestT, tLeft);
    const bool hitRight =
        rayAabbLocal(nodes[rightIdx].bmin, nodes[rightIdx].bmax, orig, dir,
                     invDir, bestT, tRight);

    if (hitLeft && hitRight) {
      if (tLeft <= tRight) {
        stack[sp++] = rightIdx;
        cur = leftIdx;
      } else {
        stack[sp++] = leftIdx;
        cur = rightIdx;
      }
    } else if (hitLeft) {
      cur = leftIdx;
    } else if (hitRight) {
      cur = rightIdx;
    } else {
      if (sp == 0)
        break;
      cur = stack[--sp];
    }
  }

  if (hit) {
    outT = bestT;
    if (outLocalNormal) {
      float nLen = glm::length(bestNormal);
      *outLocalNormal =
          nLen > 1e-8f ? (bestNormal / nLen) : glm::vec3(0.f, 1.f, 0.f);
    }
  }
  return hit;
}

std::shared_ptr<const PickModel>
PickModelCache::find(const std::filesystem::path &path) const {
  if (path.empty())
    return {};

  // Fast path: 0 syscalls, 0 heap allocations.
  {
    std::shared_lock lock(mutex_);
    if (auto it = byRawPath_.find(NativeView(path.native()));
        it != byRawPath_.end()) {
      return it->second;
    }
    if (byCanonical_.empty())
      return {};
  }

  // Slow path (first time seeing an alias of an already-cached canonical path).
  const std::string key = assetCanonicalKey(path);
  std::unique_lock lock(mutex_);
  if (auto it = byRawPath_.find(NativeView(path.native()));
      it != byRawPath_.end()) {
    return it->second;
  }
  auto cit = byCanonical_.find(key);
  if (cit != byCanonical_.end()) {
    auto ptr = cit->second.model;
    byRawPath_.emplace(path.native(), ptr);
    return ptr;
  }
  byRawPath_.emplace(path.native(), nullptr);
  return {};
}

bool PickModelCache::contains(const std::filesystem::path &path) const {
  return find(path) != nullptr;
}

void PickModelCache::put(const std::filesystem::path &path,
                         std::shared_ptr<const PickModel> model) {
  if (path.empty() || !model)
    return;
  const std::string key = assetCanonicalKey(path);
  Entry entry;
  entry.model = model;
  entry.hasStamp = readFileStamp(path, entry.mtime, entry.fileSize);
  entry.failed = false;

  std::unique_lock lock(mutex_);
  byCanonical_[key] = std::move(entry);
  byRawPath_.clear();
  byRawPath_.emplace(path.native(), std::move(model));
  inFlight_.erase(key);
}

std::shared_ptr<const PickModel>
PickModelCache::putMeshData(const std::filesystem::path &path,
                            std::span<const MeshData> parts) {
  auto model = std::make_shared<PickModel>(PickModel::build(parts));
  put(path, model);
  return model;
}

std::shared_ptr<const PickModel>
PickModelCache::ensureLoaded(const std::filesystem::path &path) {
  if (path.empty())
    return {};
  const std::string key = assetCanonicalKey(path);
  std::filesystem::file_time_type curMtime{};
  uintmax_t curSize = 0;
  const bool exists = readFileStamp(path, curMtime, curSize);

  {
    std::shared_lock lock(mutex_);
    if (auto it = byCanonical_.find(key); it != byCanonical_.end()) {
      const Entry &e = it->second;
      if (!e.hasStamp ||
          (exists && e.mtime == curMtime && e.fileSize == curSize)) {
        return e.model;
      }
    }
  }

  if (!exists) {
    std::unique_lock lock(mutex_);
    Entry neg;
    neg.failed = true;
    neg.hasStamp = false;
    byCanonical_[key] = std::move(neg);
    byRawPath_.clear();
    return {};
  }

  try {
    auto parts = loadGltf(path);
    auto model = std::make_shared<PickModel>(PickModel::build(parts));
    Entry entry;
    entry.model = model;
    entry.mtime = curMtime;
    entry.fileSize = curSize;
    entry.hasStamp = true;
    entry.failed = false;
    std::unique_lock lock(mutex_);
    byCanonical_[key] = std::move(entry);
    byRawPath_.clear();
    byRawPath_.emplace(path.native(), model);
    inFlight_.erase(key);
    return model;
  } catch (...) {
    std::unique_lock lock(mutex_);
    Entry neg;
    neg.mtime = curMtime;
    neg.fileSize = curSize;
    neg.hasStamp = true;
    neg.failed = true;
    byCanonical_[key] = std::move(neg);
    byRawPath_.clear();
    inFlight_.erase(key);
    return {};
  }
}

void PickModelCache::requestAsync(const std::filesystem::path &path,
                                  Jobs &jobs) {
  if (path.empty())
    return;
  const std::string key = assetCanonicalKey(path);
  {
    std::unique_lock lock(mutex_);
    if (byCanonical_.contains(key) || inFlight_.contains(key))
      return;
    inFlight_.insert(key);
  }
  jobs.submit([this, path, key]() {
    std::filesystem::file_time_type curMtime{};
    uintmax_t curSize = 0;
    const bool exists = readFileStamp(path, curMtime, curSize);
    if (!exists) {
      std::unique_lock lock(mutex_);
      Entry neg;
      neg.failed = true;
      byCanonical_[key] = std::move(neg);
      inFlight_.erase(key);
      return;
    }
    try {
      auto parts = loadGltf(path);
      auto model = std::make_shared<PickModel>(PickModel::build(parts));
      Entry entry;
      entry.model = model;
      entry.mtime = curMtime;
      entry.fileSize = curSize;
      entry.hasStamp = true;
      std::unique_lock lock(mutex_);
      byCanonical_[key] = std::move(entry);
      byRawPath_.clear();
      inFlight_.erase(key);
    } catch (...) {
      std::unique_lock lock(mutex_);
      Entry neg;
      neg.mtime = curMtime;
      neg.fileSize = curSize;
      neg.hasStamp = true;
      neg.failed = true;
      byCanonical_[key] = std::move(neg);
      inFlight_.erase(key);
    }
  });
}

void PickModelCache::invalidate(const std::filesystem::path &path) {
  if (path.empty())
    return;
  const std::string key = assetCanonicalKey(path);
  std::unique_lock lock(mutex_);
  byCanonical_.erase(key);
  byRawPath_.clear();
  inFlight_.erase(key);
}

void PickModelCache::clear() {
  std::unique_lock lock(mutex_);
  byCanonical_.clear();
  byRawPath_.clear();
  inFlight_.clear();
}

} // namespace fr
