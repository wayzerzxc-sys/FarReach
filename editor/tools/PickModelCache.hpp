#pragma once
#include <FarReach.hpp>
#include <Runtime.hpp>
#include <filesystem>
#include <glm/glm.hpp>
#include <memory>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fr {

struct PickTriangle {
  glm::vec3 v0{};
  glm::vec3 e1{}; // v1 - v0
  glm::vec3 e2{}; // v2 - v0
};

struct PickBvhNode {
  glm::vec3 bmin{0.f};
  uint32_t leftFirst = 0; // internal: left child index (right = left + 1); leaf: first triangle index
  glm::vec3 bmax{0.f};
  uint32_t triCount = 0;  // 0 = internal node, >0 = leaf triangle count
};

struct PickSubMesh {
  glm::vec3 bmin{0.f};
  glm::vec3 bmax{0.f};
  uint32_t triCount = 0;
};

struct PickModel {
  glm::vec3 localMin{0.f};
  glm::vec3 localMax{0.f};
  bool hasBounds = false;
  std::vector<PickSubMesh> subMeshes;
  std::vector<PickTriangle> triangles; // Reordered into BVH leaf order.
  std::vector<PickBvhNode> nodes;

  glm::vec3 localCenter() const { return (localMin + localMax) * 0.5f; }
  glm::vec3 localHalfExtents() const { return (localMax - localMin) * 0.5f; }
  bool hasGeometry() const { return !triangles.empty() && !nodes.empty(); }

  // Build once from decoded MeshData parts (0 allocations during queries).
  static PickModel build(std::span<const MeshData> parts);

  // Double-sided raycast in model local space.
  // Expects finite `orig`, unit-length `dir`, and `maxT > 0`.
  // Returns true on hit with 0 <= t < maxT and writes nearest hit distance `outT`.
  bool raycastLocal(const glm::vec3 &orig, const glm::vec3 &dir, float maxT,
                    float &outT, glm::vec3 *outLocalNormal = nullptr) const;
};

// Thread-safe per-model cache of local AABB + BVH triangle geometry for editor picking.
// Per-frame find() does 0 heap allocations and 0 filesystem syscalls on cached paths.
class PickModelCache {
public:
  // Fast read-only lookup for hot paths (render overlays, picking).
  // Never performs disk I/O; returns nullptr if not yet loaded or failed.
  std::shared_ptr<const PickModel> find(const std::filesystem::path &path) const;

  bool contains(const std::filesystem::path &path) const;

  // Insert a pre-built PickModel (safe to call from worker threads).
  void put(const std::filesystem::path &path,
           std::shared_ptr<const PickModel> model);

  // Build and store directly from in-memory MeshData (useful for tests & imports).
  std::shared_ptr<const PickModel>
  putMeshData(const std::filesystem::path &path,
              std::span<const MeshData> parts);

  // Synchronously load via loadGltf(path) if missing or stale on disk.
  // Records negative entries for missing/invalid files until invalidated.
  std::shared_ptr<const PickModel>
  ensureLoaded(const std::filesystem::path &path);

  // Non-blocking background decode + BVH build via Jobs pool.
  // While loading, find(path) returns nullptr (callers fall back to OBB).
  void requestAsync(const std::filesystem::path &path, Jobs &jobs);

  void invalidate(const std::filesystem::path &path);
  void clear();

private:
  using NativeStr = std::filesystem::path::string_type;
  using NativeView = std::basic_string_view<std::filesystem::path::value_type>;

  struct NativeHash {
    using is_transparent = void;
    size_t operator()(NativeView sv) const noexcept {
      return std::hash<NativeView>{}(sv);
    }
    size_t operator()(const NativeStr &s) const noexcept {
      return std::hash<NativeView>{}(s);
    }
  };
  struct NativeEq {
    using is_transparent = void;
    bool operator()(NativeView a, NativeView b) const noexcept { return a == b; }
  };

  struct Entry {
    std::shared_ptr<const PickModel> model;
    std::filesystem::file_time_type mtime{};
    uintmax_t fileSize = 0;
    bool hasStamp = false;
    bool failed = false;
  };

  mutable std::shared_mutex mutex_;
  std::unordered_map<std::string, Entry> byCanonical_;
  // Mutable fast-path cache mapping raw path.native() -> model (0 syscalls, 0 allocs on hit).
  mutable std::unordered_map<NativeStr, std::shared_ptr<const PickModel>,
                             NativeHash, NativeEq>
      byRawPath_;
  std::unordered_set<std::string> inFlight_;
};

} // namespace fr
