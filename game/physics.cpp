#include "internal.hpp"
#include "rider.hpp"
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Vehicle/VehicleAntiRollBar.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include "navigation.hpp"
#include "ragdoll.hpp"
#include <array>
#include <chrono>
#include <mutex>
#include <thread>
#include <unordered_map>
namespace fr {
namespace {
constexpr float kMinShapeExtent = 0.0001f;
constexpr float kMinConvexRadius = 0.001f;
constexpr float kMaxConvexRadius = 0.05f;
constexpr size_t kMaxConvexHullVerts = size_t(JPH::ConvexHullShape::cMaxPointsInHull);
constexpr float kHullDedupEps = 1e-4f;
constexpr float kHullDegenerateEps = 1e-5f;

JPH::Vec3 vec(glm::vec3 v);
JPH::Quat quat(glm::quat q);

bool isFiniteVec3(const glm::vec3 &v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

JPH::ShapeRefC checkedShape(JPH::ShapeSettings::ShapeResult result) {
  if (result.HasError())
    throw std::runtime_error(result.GetError().c_str());
  if (!result.IsValid())
    throw std::runtime_error("Failed to create physics shape");
  return result.Get();
}

JPH::ShapeRefC buildPrimitiveShape(Collider shape, const glm::vec3 &size,
                                   const glm::vec3 &scale) {
  if (!isFiniteVec3(size) || !isFiniteVec3(scale))
    throw std::runtime_error("Collider dimensions and scale must be finite");
  const glm::vec3 absScale = glm::abs(scale);
  switch (shape) {
  case Collider::Box: {
    const glm::vec3 half = size * absScale * 0.5f;
    if (!(half.x > kMinShapeExtent && half.y > kMinShapeExtent &&
          half.z > kMinShapeExtent))
      throw std::runtime_error("Invalid box collider dimensions");
    return new JPH::BoxShape(vec(half), 0.0f);
  }
  case Collider::Sphere: {
    const float maxS = std::max({absScale.x, absScale.y, absScale.z});
    const float radius = size.x * maxS * 0.5f;
    if (!(std::isfinite(radius) && radius > kMinShapeExtent))
      throw std::runtime_error("Invalid sphere collider radius");
    return checkedShape(JPH::SphereShapeSettings(radius).Create());
  }
  case Collider::Capsule: {
    const float radialS = std::max(absScale.x, absScale.z);
    const float radius = size.x * radialS * 0.5f;
    const float totalHeight = size.y * absScale.y;
    if (!(std::isfinite(radius) && std::isfinite(totalHeight) &&
          radius > kMinShapeExtent && totalHeight > kMinShapeExtent))
      throw std::runtime_error("Invalid capsule collider dimensions");
    const float halfCyl = std::max(0.0f, (totalHeight - 2.0f * radius) * 0.5f);
    if (halfCyl <= kMinShapeExtent)
      return checkedShape(JPH::SphereShapeSettings(radius).Create());
    return checkedShape(JPH::CapsuleShapeSettings(halfCyl, radius).Create());
  }
  case Collider::Cylinder: {
    const float radialS = std::max(absScale.x, absScale.z);
    const float radius = size.x * radialS * 0.5f;
    const float halfHeight = size.y * absScale.y * 0.5f;
    if (!(std::isfinite(radius) && std::isfinite(halfHeight) &&
          radius > kMinShapeExtent && halfHeight > kMinShapeExtent))
      throw std::runtime_error("Invalid cylinder collider dimensions");
    const float minDim = std::min(radius, halfHeight);
    const float convexR =
        (minDim > kMinConvexRadius)
            ? std::min(kMaxConvexRadius, minDim * 0.25f)
            : 0.0f;
    return checkedShape(
        JPH::CylinderShapeSettings(halfHeight, radius, convexR).Create());
  }
  default:
    throw std::runtime_error(
        "Primitive collider must be Box, Sphere, Capsule, or Cylinder");
  }
}

JPH::ShapeRefC buildConvexHullShape(const std::vector<MeshData> &parts,
                                    const glm::vec3 &scale) {
  if (!isFiniteVec3(scale) || std::abs(scale.x) <= kMinShapeExtent ||
      std::abs(scale.y) <= kMinShapeExtent ||
      std::abs(scale.z) <= kMinShapeExtent)
    throw std::runtime_error("ConvexHull collider requires finite non-zero scale");
  struct GridKey {
    int64_t x, y, z;
    bool operator==(const GridKey &o) const {
      return x == o.x && y == o.y && z == o.z;
    }
  };
  struct GridHash {
    size_t operator()(const GridKey &k) const {
      size_t h = std::hash<int64_t>{}(k.x);
      h ^= std::hash<int64_t>{}(k.y) + 0x9e3779b9 + (h << 6) + (h >> 2);
      h ^= std::hash<int64_t>{}(k.z) + 0x9e3779b9 + (h << 6) + (h >> 2);
      return h;
    }
  };
  std::vector<glm::vec3> scaledVerts;
  double maxAbsCoord = 0.0;
  for (const auto &part : parts) {
    for (const auto &vertex : part.vertices) {
      const glm::vec3 v = vertex.position * scale;
      if (!isFiniteVec3(v))
        throw std::runtime_error("ConvexHull mesh contains non-finite vertex");
      maxAbsCoord = std::max(
          {maxAbsCoord, std::abs(double(v.x)), std::abs(double(v.y)),
           std::abs(double(v.z))});
      scaledVerts.push_back(v);
    }
  }
  const double dedupEps = std::max(double(kHullDedupEps), maxAbsCoord * 1e-7);
  if (!(std::isfinite(dedupEps) && dedupEps > 0.0))
    throw std::runtime_error(
        "ConvexHull vertex coordinate out of supported range");
  auto quantize = [dedupEps](float c) -> int64_t {
    const double q = double(c) / dedupEps;
    if (!std::isfinite(q) || std::abs(q) > 1e15)
      throw std::runtime_error(
          "ConvexHull vertex coordinate out of supported range");
    return int64_t(std::llround(q));
  };
  std::unordered_map<GridKey, size_t, GridHash> grid;
  std::vector<glm::vec3> unique;
  glm::vec3 bmin(std::numeric_limits<float>::max());
  glm::vec3 bmax(std::numeric_limits<float>::lowest());
  for (const auto &v : scaledVerts) {
    const GridKey key{quantize(v.x), quantize(v.y), quantize(v.z)};
    if (grid.contains(key))
      continue;
    grid.emplace(key, unique.size());
    unique.push_back(v);
    bmin = glm::min(bmin, v);
    bmax = glm::max(bmax, v);
  }
  if (unique.size() < 4)
    throw std::runtime_error(
        "ConvexHull collider requires at least 4 distinct vertices");
  const glm::vec3 extents = bmax - bmin;
  const float minHalfExtent =
      0.5f * std::min({extents.x, extents.y, extents.z});
  // Explicit non-coincident / non-collinear / non-coplanar degeneracy checks.
  const glm::vec3 p0 = unique[0];
  size_t i1 = 0;
  float bestD2 = -1.f;
  for (size_t i = 1; i < unique.size(); ++i) {
    const float d2 = glm::dot(unique[i] - p0, unique[i] - p0);
    if (d2 > bestD2) {
      bestD2 = d2;
      i1 = i;
    }
  }
  if (!(bestD2 > kHullDegenerateEps * kHullDegenerateEps))
    throw std::runtime_error("ConvexHull collider mesh is degenerate (coincident vertices)");
  const glm::vec3 e1 = glm::normalize(unique[i1] - p0);
  size_t i2 = 0;
  float bestLineDist2 = -1.f;
  for (size_t i = 1; i < unique.size(); ++i) {
    const glm::vec3 d = unique[i] - p0;
    const glm::vec3 perp = d - e1 * glm::dot(d, e1);
    const float dist2 = glm::dot(perp, perp);
    if (dist2 > bestLineDist2) {
      bestLineDist2 = dist2;
      i2 = i;
    }
  }
  if (!(bestLineDist2 > kHullDegenerateEps * kHullDegenerateEps))
    throw std::runtime_error("ConvexHull collider mesh is degenerate (collinear vertices)");
  const glm::vec3 n = glm::normalize(glm::cross(e1, unique[i2] - p0));
  float bestPlaneDist = 0.f;
  for (size_t i = 1; i < unique.size(); ++i) {
    bestPlaneDist =
        std::max(bestPlaneDist, std::abs(glm::dot(unique[i] - p0, n)));
  }
  if (!(bestPlaneDist > kHullDegenerateEps))
    throw std::runtime_error("ConvexHull collider mesh is degenerate (coplanar vertices)");
  JPH::Array<JPH::Vec3> joltPts;
  joltPts.reserve(unique.size());
  for (const auto &v : unique)
    joltPts.push_back(vec(v));
  const float convexR =
      (minHalfExtent > kMinConvexRadius)
          ? std::min(kMaxConvexRadius, minHalfExtent * 0.25f)
          : 0.0f;
  JPH::ConvexHullShapeSettings settings(joltPts, convexR);
  auto res = settings.Create();
  if (res.HasError() && unique.size() > kMaxConvexHullVerts) {
    settings.mHullTolerance =
        std::max(settings.mHullTolerance, 0.01f * std::max({extents.x, extents.y, extents.z}));
    res = settings.Create();
  }
  return checkedShape(std::move(res));
}

JPH::ShapeRefC buildCompoundShape(const std::vector<CompoundPart> &parts,
                                  const glm::vec3 &scale) {
  if (parts.empty())
    throw std::runtime_error("Compound collider requires at least one sub-shape");
  if (!isFiniteVec3(scale) || std::abs(scale.x) <= kMinShapeExtent ||
      std::abs(scale.y) <= kMinShapeExtent ||
      std::abs(scale.z) <= kMinShapeExtent)
    throw std::runtime_error("Compound collider requires finite non-zero scale");
  JPH::StaticCompoundShapeSettings compound;
  for (const auto &part : parts) {
    if (!isCompoundAllowedCollider(part.shape))
      throw std::runtime_error(
          "Compound sub-shape must be Box, Sphere, Capsule, or Cylinder");
    if (!isFiniteVec3(part.offset) || !isFiniteVec3(part.rotation))
      throw std::runtime_error(
          "Compound sub-shape offset and rotation must be finite");
    JPH::ShapeRefC child = buildPrimitiveShape(part.shape, part.size, scale);
    const glm::quat rq = glm::quat(glm::radians(part.rotation));
    compound.AddShape(vec(part.offset * scale), quat(rq), child.GetPtr());
  }
  return checkedShape(compound.Create());
}

JPH::ShapeRefC staticShape(const std::vector<MeshData> &parts, glm::vec3 scale,
                           Collider collider) {
  if (collider == Collider::Mesh) {
    JPH::TriangleList tris;
    for (const auto &part : parts) {
      auto point = [&](size_t i) {
        return vec(part.vertices.at(part.indices.at(i)).position * scale);
      };
      for (size_t i = 0; i < part.indices.size(); i += 3)
        tris.emplace_back(point(i), point(i + 1), point(i + 2));
    }
    return checkedShape(JPH::MeshShapeSettings(tris).Create());
  }
  // Recover the regular grid even when the exporter reordered vertices
  // or duplicated them at UV seams.
  std::set<float> xs, zs;
  size_t count = 0;
  for (const auto &part : parts)
    for (const auto &vertex : part.vertices) {
      auto v = vertex.position * scale;
      if (!std::isfinite(glm::dot(v, v)))
        throw std::runtime_error("Invalid terrain vertex");
      ++count;
      xs.insert(v.x);
      zs.insert(v.z);
    }
  unsigned n = unsigned(xs.size());
  if (n < 3 || n > 4096 || n != zs.size() || size_t(n) * n > count)
    throw std::runtime_error(
        "HeightField needs a square XZ grid (3..4096 samples per side)");
  glm::vec3 origin(*xs.begin(), 0, *zs.begin());
  float dx = (*xs.rbegin() - origin.x) / (n - 1),
        dz = (*zs.rbegin() - origin.z) / (n - 1);
  std::vector<float> samples(n * n, NAN);
  for (const auto &part : parts)
    for (const auto &vertex : part.vertices) {
      auto v = vertex.position * scale;
      float x = (v.x - origin.x) / dx, z = (v.z - origin.z) / dz;
      unsigned i = unsigned(std::round(x)), j = unsigned(std::round(z));
      if (i >= n || j >= n || std::abs(x - i) > .001f ||
          std::abs(z - j) > .001f)
        throw std::runtime_error("HeightField grid spacing must be uniform");
      auto &h = samples[j * n + i];
      if (std::isfinite(h) && std::abs(h - v.y) > .0001f)
        throw std::runtime_error("Use Mesh collider for overhangs");
      h = v.y;
    }
  for (auto h : samples)
    if (!std::isfinite(h))
      throw std::runtime_error("HeightField has missing samples");
  JPH::HeightFieldShapeSettings settings(samples.data(), vec(origin),
                                         {dx, 1, dz}, n);
  settings.mBlockSize = n < 8 ? 2 : 4;
  settings.mBitsPerSample = 8;
  return checkedShape(settings.Create());
}

struct Registry {
  Registry() {
    JPH::RegisterDefaultAllocator();
    JPH::Factory::sInstance = new JPH::Factory;
    JPH::RegisterTypes();
  }
  ~Registry() {
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
  }
};
JPH::Vec3 vec(glm::vec3 v) { return {v.x, v.y, v.z}; }
JPH::RVec3 rvec(glm::dvec3 v) { return {v.x, v.y, v.z}; }
glm::vec3 from(JPH::Vec3 v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
glm::dvec3 fromR(JPH::RVec3 v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
JPH::Quat quat(glm::quat q) { return {q.x, q.y, q.z, q.w}; }
} // namespace
struct Contacts final : JPH::ContactListener {
  std::mutex guard;
  std::set<std::pair<uint32_t, uint32_t>> pairs;
  void OnContactAdded(const JPH::Body &a, const JPH::Body &b,
                      const JPH::ContactManifold &,
                      JPH::ContactSettings &) override {
    std::lock_guard lock(guard);
    pairs.insert(std::minmax(a.GetID().GetIndexAndSequenceNumber(),
                             b.GetID().GetIndexAndSequenceNumber()));
  }
  void OnContactRemoved(const JPH::SubShapeIDPair &pair) override {
    std::lock_guard lock(guard);
    pairs.erase(std::minmax(pair.GetBody1ID().GetIndexAndSequenceNumber(),
                            pair.GetBody2ID().GetIndexAndSequenceNumber()));
  }
};
struct Physics::Impl {
  Contacts contacts;
  Navigation navigation;
  // Immutable cooked shapes can be shared by bodies with the same scale.
  // Never hold the cache lock while decoding a file or building a BVH.
  struct CookedShape {
    fs::path path;
    Collider type;
    glm::vec3 scale;
    JPH::ShapeRefC shape;
  };
  std::mutex shapeMutex;
  std::deque<CookedShape> shapeCache;
  JPH::ShapeRefC modelShape(const fs::path &path, Collider type,
                            glm::vec3 scale,
                            const std::vector<MeshData> *decoded = nullptr) {
    if (path.empty())
      throw std::runtime_error("Model collider requires a glTF model");
    {
      std::lock_guard lock(shapeMutex);
      for (auto it = shapeCache.begin(); it != shapeCache.end(); ++it) {
        if (it->path == path && it->type == type && it->scale == scale) {
          auto value = std::move(*it);
          shapeCache.erase(it);
          shapeCache.push_front(std::move(value));
          return shapeCache.front().shape;
        }
      }
    }
    std::vector<MeshData> loaded;
    if (!decoded) {
      loaded = loadGltf(path);
      decoded = &loaded;
    }
    auto shape = type == Collider::ConvexHull
                     ? buildConvexHullShape(*decoded, scale)
                     : staticShape(*decoded, scale, type);
    std::lock_guard lock(shapeMutex);
    shapeCache.push_front({path, type, scale, shape});
    if (shapeCache.size() > 32)
      shapeCache.pop_back();
    return shape;
  }
  std::set<std::pair<int, int>> dirtyTiles;
  auto tileBounds(const JPH::Body &body) const {
    auto center = fromR(body.GetCenterOfMassPosition());
    auto box = body.GetShape()->GetWorldSpaceBounds(
        JPH::Mat44::sRotation(body.GetRotation()), JPH::Vec3::sReplicate(1));
    auto lo = navigation.worldToTile(center + glm::dvec3(from(box.mMin)) -
                                     double(navigation.borderWidth()));
    auto hi = navigation.worldToTile(center + glm::dvec3(from(box.mMax)) +
                                     double(navigation.borderWidth()));
    return std::pair{lo, hi};
  }
  bool collectTriangles(glm::dvec3 &origin, std::vector<float> &triangles) {
    for (auto &[entity, id] : bodies) {
      JPH::BodyLockRead lock(system.GetBodyLockInterface(), id);
      if (!lock.Succeeded())
        continue;
      const auto &body = lock.GetBody();
      if (!body.IsStatic() || body.IsSensor())
        continue;
      auto center = fromR(body.GetCenterOfMassPosition());
      if (!dirtyTiles.empty()) {
        // Only feed Recast colliders overlapping the dirty tiles and border.
        auto [lo, hi] = tileBounds(body);
        auto it = dirtyTiles.lower_bound(lo);
        while (it != dirtyTiles.end() && it->first <= hi.first &&
               (it->second < lo.second || it->second > hi.second))
          ++it;
        if (it == dirtyTiles.end() || it->first > hi.first)
          continue;
      }
      if (triangles.empty() && !navigation.isBuilt())
        origin = center;
      auto *shape = body.GetShape();
      JPH::Shape::GetTrianglesContext context;
      shape->GetTrianglesStart(context, JPH::AABox::sBiggest(),
                               vec(glm::vec3(center - origin)),
                               body.GetRotation(), JPH::Vec3::sReplicate(1));
      JPH::Float3 vertices[3 * 128];
      while (int n = shape->GetTrianglesNext(context, 128, vertices)) {
        if (triangles.size() + n * 9 > 18000000)
          return false;
        for (int i = 0; i < n * 3; ++i) {
          auto &v = vertices[i];
          triangles.insert(triangles.end(), {v.x, v.y, v.z});
        }
      }
    }
    return true;
  }
  void dirtyStatic(JPH::BodyID id) {
    if (!navigation.isBuilt())
      return;
    JPH::BodyLockRead lock(system.GetBodyLockInterface(), id);
    if (!lock.Succeeded())
      return;
    auto &body = lock.GetBody();
    if (!body.IsStatic() || body.IsSensor())
      return;
    auto [lo, hi] = tileBounds(body);
    if ((int64_t(hi.first) - lo.first + 1) *
            (int64_t(hi.second) - lo.second + 1) >
        Navigation::kMaxTiles * 2) {
      clearNavigation();
      return;
    }
    for (int x = lo.first; x <= hi.first; ++x)
      for (int z = lo.second; z <= hi.second; ++z)
        dirtyTiles.emplace(x, z);
  }
  std::unordered_map<entt::entity, int> crowdBindings;
  std::unordered_map<int, entt::entity> crowdOwners;
  std::unordered_map<entt::entity, std::vector<uint32_t>> obstacleBindings;
  void clearNavigation() {
    navigation.clear();
    dirtyTiles.clear();
    crowdBindings.clear();
    crowdOwners.clear();
    obstacleBindings.clear();
  }
  struct RayFilter : JPH::BodyFilter {
    const Impl &physics;
    entt::entity ignore;
    RayFilter(const Impl &p, entt::entity e) : physics(p), ignore(e) {}
    bool ShouldCollide(const JPH::BodyID &id) const override {
      if (ignore == entt::null) return true;
      auto it = physics.owners.find(id.GetIndexAndSequenceNumber());
      return it == physics.owners.end() || it->second != ignore;
    }
  };
  std::unordered_map<entt::entity,RagdollPose> dolls;
  float lastStepDt = 0.f;
  std::unordered_map<entt::entity, JPH::BodyID> bodies;
  std::unordered_map<uint32_t, entt::entity> owners;

  JPH::BroadPhaseLayerInterfaceTable layers{2, 2};
  JPH::ObjectLayerPairFilterTable pairs{2};
  std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterTable> broad;
  JPH::TempAllocatorImplWithMallocFallback arena{16 * 1024 * 1024};
  JPH::JobSystemThreadPool jobs{JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers,
                                2};
  JPH::PhysicsSystem system;
  JPH::CharacterVsCharacterCollisionSimple charVsChar;
  std::unordered_map<entt::entity, JPH::Ref<JPH::CharacterVirtual>> characters;
  std::unordered_map<uint32_t, entt::entity> charOwners;
  struct BalanceState {
    glm::vec3 localForward{0.f, 0.f, 1.f};
    bool balanceRoll = false;
    bool balancePitch = false;
    bool stuntActive = false;
    float baseMaxPitchRollRad = 0.f;
    float maxPitchRollRad = 0.f;
    float maxLeanRad = 0.f;
    float smoothedLeanRad = 0.f;
  };
  struct VehicleEntry {
    JPH::Ref<JPH::VehicleConstraint> constraint;
    JPH::Ref<JPH::VehicleCollisionTester> tester;
    glm::vec3 localForward{0.f, 0.f, 1.f};
    std::shared_ptr<BalanceState> balance;
    std::vector<entt::entity> wheelVisuals;
    std::vector<glm::vec3> wheelVisOffsets;
  };
  std::unordered_map<entt::entity, VehicleEntry> vehicles;
  JPH::Ref<JPH::SphereShape> unitSphere;
  uint64_t stepCount = 0;
  float lastStepMs = 0.f;

  explicit Impl(Scene &scene) {
    unitSphere = new JPH::SphereShape(1.f);
    layers.MapObjectToBroadPhaseLayer(0, JPH::BroadPhaseLayer(0));
    layers.MapObjectToBroadPhaseLayer(1, JPH::BroadPhaseLayer(1));
    pairs.EnableCollision(0, 1);
    pairs.EnableCollision(1, 1);
    broad = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(layers, 2,
                                                                      pairs, 2);
    system.Init(32768, 0, 65536, 32768, layers, *broad, pairs);
    system.SetContactListener(&contacts);
    try {
      for (auto e : scene.entities.view<Identity, Transform>())
        add(scene.entities, e);
      system.OptimizeBroadPhase();
    } catch (...) {
      cleanup();
      throw;
    }
  }
  void cleanup() {
    system.SetContactListener(nullptr);
    while (!dolls.empty()) removeBody(dolls.begin()->first);
    for (auto &[e, ve] : vehicles) {
      if (ve.constraint) {
        system.RemoveStepListener(ve.constraint);
        system.RemoveConstraint(ve.constraint);
      }
    }
    vehicles.clear();
    for (auto &[e, chVirt] : characters) {
      if (chVirt)
        charVsChar.Remove(chVirt.GetPtr());
    }
    characters.clear();
    charOwners.clear();
    auto &bi = system.GetBodyInterface();
    for (auto &[e, id] : bodies)
      if (!id.IsInvalid()) {
        bi.RemoveBody(id);
        bi.DestroyBody(id);
      }
    bodies.clear();
    owners.clear();
  }
  void removeBody(entt::entity e) {
    if (auto it = crowdBindings.find(e); it != crowdBindings.end()) {
      const int agentId = it->second;
      navigation.removeAgent(agentId);
      crowdOwners.erase(agentId);
      crowdBindings.erase(it);
    }
    if (auto it = obstacleBindings.find(e); it != obstacleBindings.end()) {
      for (uint32_t h : it->second)
        navigation.removeObstacle(h);
      obstacleBindings.erase(it);
    }
    if (auto it=dolls.find(e);it!=dolls.end()) {
      for (auto id:it->second.body->GetBodyIDs()) owners.erase(id.GetIndexAndSequenceNumber());
      it->second.body->RemoveFromPhysicsSystem();
      dolls.erase(it);
    }
    if (auto vit = vehicles.find(e); vit != vehicles.end()) {
      if (vit->second.constraint) {
        system.RemoveStepListener(vit->second.constraint);
        system.RemoveConstraint(vit->second.constraint);
      }
      vehicles.erase(vit);
    }
    if (auto cit = characters.find(e); cit != characters.end()) {
      if (cit->second) {
        charOwners.erase(cit->second->GetID().GetValue());
        charVsChar.Remove(cit->second.GetPtr());
      }
      characters.erase(cit);
    }
    auto it = bodies.find(e);
    if (it == bodies.end())
      return;
    auto id = it->second;
    dirtyStatic(id);
    owners.erase(id.GetIndexAndSequenceNumber());
    bodies.erase(it);
    if (!id.IsInvalid()) {
      auto &bi = system.GetBodyInterface();
      bi.RemoveBody(id);
      bi.DestroyBody(id);
    }
  }
  static entt::entity resolveVisualEntity(entt::registry &reg,
                                          const std::string &key,
                                          entt::entity self) {
    if (key.empty())
      return entt::null;
    for (auto cand : reg.view<Identity, Transform>(entt::exclude<PendingDestroy>)) {
      if (cand == self)
        continue;
      const auto &cid = reg.get<Identity>(cand);
      if (cid.guid == key || cid.name == key)
        return cand;
    }
    return entt::null;
  }
  void addVehicle(entt::registry &reg, entt::entity e, const Transform &tr,
                  const Vehicle &veh) {
    const glm::vec3 scl = glm::max(tr.scale, glm::vec3(0.01f));
    const glm::vec3 half = glm::max(veh.chassisSize * scl * 0.5f, glm::vec3(0.02f));
    const float convexR = std::min({half.x, half.y, half.z, 0.04f});
    JPH::RefConst<JPH::Shape> box = new JPH::BoxShape(vec(half), convexR);
    JPH::RefConst<JPH::Shape> placed = new JPH::RotatedTranslatedShape(
        vec(veh.chassisOffset * scl), JPH::Quat::sIdentity(), box);
    JPH::RefConst<JPH::Shape> shape = new JPH::OffsetCenterOfMassShape(
        placed, vec(veh.centerOfMassOffset * scl));

    const float effMass = std::clamp(veh.mass, 1.f, 100000.f);

    glm::vec3 fwd = veh.forward;
    fwd.y = 0.f;
    if (glm::length(fwd) < 1e-4f)
      fwd = {0.f, 0.f, 1.f};
    else
      fwd = glm::normalize(fwd);
    const glm::vec3 right = glm::normalize(glm::cross(glm::vec3(0.f, 1.f, 0.f), fwd));

    // Detect narrow-track (inline 2-wheelers: bikes/scooters/motorcycles) and
    // single-axle (gyroscooters/hoverboards) layouts purely from wheel geometry.
    auto bal = std::make_shared<BalanceState>();
    bal->localForward = fwd;
    const float maxPRRad =
        JPH::DegreesToRadians(std::clamp(veh.maxPitchRollAngle, 2.f, 180.f));
    if (!veh.wheels.empty() && veh.maxPitchRollAngle < 45.f) {
      float minLat = 1e9f, maxLat = -1e9f, minLon = 1e9f, maxLon = -1e9f;
      for (const auto &w : veh.wheels) {
        const float lat = glm::dot(w.position, right);
        const float lon = glm::dot(w.position, fwd);
        minLat = std::min(minLat, lat);
        maxLat = std::max(maxLat, lat);
        minLon = std::min(minLon, lon);
        maxLon = std::max(maxLon, lon);
      }
      if (maxLat - minLat < 0.12f) {
        bal->balanceRoll = true;
        bal->maxLeanRad = std::min(JPH::DegreesToRadians(14.f), maxPRRad);
      }
      if (maxLon - minLon < 0.12f)
        bal->balancePitch = true;
    }

    auto q = glm::quat(glm::radians(tr.angles));
    JPH::BodyCreationSettings bcs(shape, rvec(tr.position), quat(q),
                                  JPH::EMotionType::Dynamic, 1);
    if (bal->balanceRoll || bal->balancePitch) {
      JPH::MassProperties mp = shape->GetMassProperties();
      mp.ScaleToMass(effMass);
      // Thin decks / narrow frames pack rider mass into a tiny box with
      // unrealistically tiny roll/pitch inertia (~0.3 kg*m^2), causing 60 Hz
      // chatter under wheel impulses. Raise only the balanced roll/pitch axis
      // inertia to a realistic rider+frame floor; keep yaw inertia untouched.
      const float minAxisI = effMass * 0.45f;
      auto bumpAxis = [&](const glm::vec3 &axG) {
        const JPH::Vec3 ax = vec(axG);
        const float curI = ax.Dot(mp.mInertia * ax);
        if (curI < minAxisI) {
          const float add = minAxisI - curI;
          for (int c = 0; c < 3; ++c) {
            JPH::Vec4 col = mp.mInertia.GetColumn4(c);
            col.SetX(col.GetX() + add * ax.GetX() * ax[c]);
            col.SetY(col.GetY() + add * ax.GetY() * ax[c]);
            col.SetZ(col.GetZ() + add * ax.GetZ() * ax[c]);
            mp.mInertia.SetColumn4(c, col);
          }
        }
      };
      if (bal->balanceRoll)
        bumpAxis(fwd);
      if (bal->balancePitch)
        bumpAxis(right);
      bcs.mOverrideMassProperties =
          JPH::EOverrideMassProperties::MassAndInertiaProvided;
      bcs.mMassPropertiesOverride = mp;
    } else {
      bcs.mOverrideMassProperties =
          JPH::EOverrideMassProperties::CalculateInertia;
      bcs.mMassPropertiesOverride.mMass = effMass;
    }
    bcs.mLinearDamping = std::clamp(veh.linearDamping, 0.f, 10.f);
    bcs.mAngularDamping = std::clamp(veh.angularDamping, 0.f, 10.f);
    bcs.mMotionQuality = JPH::EMotionQuality::LinearCast;

    auto &bi = system.GetBodyInterface();
    JPH::Body *bodyPtr = bi.CreateBody(bcs);
    if (!bodyPtr)
      throw std::runtime_error("Jolt body limit");
    const JPH::BodyID id = bodyPtr->GetID();
    bi.AddBody(id, JPH::EActivation::Activate);
    bodies[e] = id;
    owners[id.GetIndexAndSequenceNumber()] = e;

    if (veh.wheels.empty())
      return;

    JPH::VehicleConstraintSettings vcs;
    vcs.mUp = JPH::Vec3(0.f, 1.f, 0.f);
    vcs.mForward = vec(fwd);
    // Keep Jolt's hard cone wall as an emergency safety net above the smooth
    // active balancer so normal riding never slams and chatters off the stop.
    vcs.mMaxPitchRollAngle =
        (bal->balanceRoll || bal->balancePitch)
            ? std::max(maxPRRad, JPH::DegreesToRadians(20.f))
            : maxPRRad;
    bal->baseMaxPitchRollRad = vcs.mMaxPitchRollAngle;
    bal->maxPitchRollRad = vcs.mMaxPitchRollAngle;

    auto *ctrl = new JPH::WheeledVehicleControllerSettings;
    ctrl->mEngine.mMaxTorque = std::clamp(veh.maxTorque, 1.f, 20000.f);
    ctrl->mEngine.mMinRPM = std::clamp(veh.minRpm, 100.f, 5000.f);
    ctrl->mEngine.mMaxRPM = std::max(ctrl->mEngine.mMinRPM + 200.f,
                                     std::clamp(veh.maxRpm, 500.f, 25000.f));
    ctrl->mEngine.mInertia = std::clamp(effMass * 0.00035f, 0.02f, 2.f);
    ctrl->mTransmission.mMode = veh.automaticTransmission
                                    ? JPH::ETransmissionMode::Auto
                                    : JPH::ETransmissionMode::Manual;
    ctrl->mTransmission.mGearRatios.clear();
    if (!veh.gearRatios.empty()) {
      for (float g : veh.gearRatios)
        if (std::isfinite(g) && g > 0.05f)
          ctrl->mTransmission.mGearRatios.push_back(g);
    }
    if (ctrl->mTransmission.mGearRatios.empty())
      ctrl->mTransmission.mGearRatios.push_back(2.5f);
    ctrl->mTransmission.mReverseGearRatios.clear();
    if (!veh.reverseGearRatios.empty()) {
      for (float g : veh.reverseGearRatios)
        if (std::isfinite(g) && std::abs(g) > 0.05f)
          ctrl->mTransmission.mReverseGearRatios.push_back(-std::abs(g));
    }
    if (ctrl->mTransmission.mReverseGearRatios.empty())
      ctrl->mTransmission.mReverseGearRatios.push_back(-2.5f);
    ctrl->mTransmission.mShiftUpRPM = std::clamp(
        veh.shiftUpRpm, ctrl->mEngine.mMinRPM + 100.f, ctrl->mEngine.mMaxRPM);
    ctrl->mTransmission.mShiftDownRPM = std::clamp(
        veh.shiftDownRpm, ctrl->mEngine.mMinRPM,
        std::max(ctrl->mEngine.mMinRPM, ctrl->mTransmission.mShiftUpRPM - 100.f));
    ctrl->mTransmission.mSwitchTime = 0.20f;
    ctrl->mTransmission.mClutchReleaseTime = 0.12f;
    ctrl->mTransmission.mSwitchLatency = 0.22f;

    std::vector<int> drivenIdx;
    VehicleEntry entry;
    entry.localForward = fwd;
    entry.balance = bal;
    entry.wheelVisuals.reserve(veh.wheels.size());
    entry.wheelVisOffsets.reserve(veh.wheels.size());

    const float perWheelMassEst = std::clamp(effMass * 0.015f, 0.5f, 120.f);
    for (size_t wi = 0; wi < veh.wheels.size(); ++wi) {
      const auto &w = veh.wheels[wi];
      auto *ws = new JPH::WheelSettingsWV;
      ws->mPosition = vec(w.position * scl);
      ws->mSuspensionDirection = JPH::Vec3(0.f, -1.f, 0.f);
      ws->mSteeringAxis = JPH::Vec3(0.f, 1.f, 0.f);
      ws->mWheelUp = JPH::Vec3(0.f, 1.f, 0.f);
      ws->mWheelForward = vec(fwd);
      ws->mRadius = std::max(0.03f, w.radius * scl.y);
      ws->mWidth = std::max(0.01f, w.width * scl.x);
      ws->mInertia = std::clamp(0.5f * perWheelMassEst * ws->mRadius * ws->mRadius,
                                0.015f, 25.f);
      ws->mSuspensionMinLength = std::max(0.005f, w.suspensionMin * scl.y);
      ws->mSuspensionMaxLength =
          std::max(ws->mSuspensionMinLength + 0.01f, w.suspensionMax * scl.y);
      ws->mSuspensionSpring.mFrequency =
          std::clamp(w.suspensionFrequency, 0.2f, 20.f);
      ws->mSuspensionSpring.mDamping =
          std::clamp(w.suspensionDamping, 0.05f, 4.f);
      ws->mMaxSteerAngle =
          JPH::DegreesToRadians(std::clamp(w.maxSteerAngle, 0.f, 80.f));
      ws->mMaxBrakeTorque = std::max(0.f, veh.maxBrakeTorque);
      ws->mMaxHandBrakeTorque =
          w.handBrake ? std::max(0.f, veh.maxHandBrakeTorque) : 0.f;
      for (auto &pt : ws->mLongitudinalFriction.mPoints)
        pt.mY *= std::clamp(w.frictionLongitudinal, 0.05f, 5.f);
      for (auto &pt : ws->mLateralFriction.mPoints)
        pt.mY *= std::clamp(w.frictionLateral, 0.05f, 5.f);

      vcs.mWheels.push_back(ws);
      if (w.driven)
        drivenIdx.push_back(int(wi));
      entry.wheelVisuals.push_back(resolveVisualEntity(reg, w.visualEntity, e));
      entry.wheelVisOffsets.push_back(w.visualRotationOffset);
    }

    // Pair driven wheels into differentials and distribute torque evenly.
    // Supports 0 (trailer), 1 (bike/unicycle), 2 (gyroscooter/RWD/FWD), 4/6/8+ (AWD).
    for (size_t i = 0; i < drivenIdx.size(); i += 2) {
      JPH::VehicleDifferentialSettings diff;
      diff.mLeftWheel = drivenIdx[i];
      diff.mRightWheel = (i + 1 < drivenIdx.size()) ? drivenIdx[i + 1] : -1;
      diff.mDifferentialRatio = std::clamp(veh.differentialRatio, 0.1f, 25.f);
      diff.mLimitedSlipRatio = 1.4f;
      ctrl->mDifferentials.push_back(diff);
    }
    if (!ctrl->mDifferentials.empty()) {
      const float share = 1.f / float(ctrl->mDifferentials.size());
      for (auto &d : ctrl->mDifferentials)
        d.mEngineTorqueRatio = share;
    }

    // Anti-roll bars only for actual opposite-side wheel pairs on the same axle
    // (never connects front & rear wheels of a 2-wheel bicycle!).
    if (veh.antiRollStiffness > 0.f && veh.wheels.size() >= 2) {
      std::vector<bool> paired(veh.wheels.size(), false);
      for (size_t i = 0; i < veh.wheels.size(); ++i) {
        if (paired[i])
          continue;
        const float latI = glm::dot(veh.wheels[i].position, right);
        const float lonI = glm::dot(veh.wheels[i].position, fwd);
        if (std::abs(latI) < 0.05f)
          continue;
        int bestJ = -1;
        float bestLonDiff = 0.35f;
        for (size_t j = i + 1; j < veh.wheels.size(); ++j) {
          if (paired[j])
            continue;
          const float latJ = glm::dot(veh.wheels[j].position, right);
          const float lonJ = glm::dot(veh.wheels[j].position, fwd);
          if (latI * latJ >= -0.0025f)
            continue;
          float lonDiff = std::abs(lonI - lonJ);
          if (lonDiff < bestLonDiff) {
            bestLonDiff = lonDiff;
            bestJ = int(j);
          }
        }
        if (bestJ >= 0) {
          paired[i] = true;
          paired[size_t(bestJ)] = true;
          JPH::VehicleAntiRollBar arb;
          arb.mLeftWheel = int(i);
          arb.mRightWheel = bestJ;
          arb.mStiffness = veh.antiRollStiffness;
          vcs.mAntiRollBars.push_back(arb);
        }
      }
    }

    vcs.mController = ctrl;
    entry.constraint = new JPH::VehicleConstraint(*bodyPtr, vcs);
    entry.tester = new JPH::VehicleCollisionTesterCastCylinder(1, 0.1f);
    entry.constraint->SetVehicleCollisionTester(entry.tester);
    entry.constraint->SetCombineFriction(
        [](JPH::uint, float &ioLong, float &ioLat, const JPH::Body &inBody2,
           const JPH::SubShapeID &) {
          float surface = std::clamp(inBody2.GetFriction() / 0.2f, 0.1f, 2.5f);
          ioLong *= surface;
          ioLat *= surface;
        });
    if (bal->balanceRoll || bal->balancePitch) {
      entry.constraint->SetPostStepCallback(
          [bal](JPH::VehicleConstraint &vc,
                const JPH::PhysicsStepListenerContext &ctx) {
            const float subDt = ctx.mDeltaTime;
            if (!(subDt > 1e-6f))
              return;
            bool anyContact = false;
            for (const JPH::Wheel *w : vc.GetWheels()) {
              if (w->HasContact()) {
                anyContact = true;
                break;
              }
            }
            if (!anyContact)
              return;
            JPH::Body *body = vc.GetVehicleBody();
            if (!body || !body->IsActive())
              return;
            JPH::MotionProperties *mp = body->GetMotionProperties();
            if (!mp)
              return;

            const JPH::Quat jq = body->GetRotation();
            const glm::quat q(jq.GetW(), jq.GetX(), jq.GetY(), jq.GetZ());
            const glm::vec3 worldUp(0.f, 1.f, 0.f);
            const glm::vec3 fwdW = glm::normalize(q * bal->localForward);
            const glm::vec3 upW = glm::normalize(q * worldUp);
            glm::vec3 linVel = from(mp->GetLinearVelocity());
            glm::vec3 angVel = from(mp->GetAngularVelocity());

            // Critically-damped implicit angular spring (mass & inertia independent).
            constexpr float kWn = 24.f;
            constexpr float kZeta = 1.05f;
            constexpr float kKp = kWn * kWn;
            constexpr float kKd = 2.f * kZeta * kWn;
            const float denom = 1.f + subDt * kKd + subDt * subDt * kKp;

            if (bal->balanceRoll) {
              glm::vec3 upPerp = worldUp - fwdW * glm::dot(worldUp, fwdW);
              const float upPerpLen = glm::length(upPerp);
              // Fade balance authority to zero near vertical pitch (gimbal
              // singularity) and when tipped onto side / upside down so the
              // balancer never twists or fights ground contacts during crashes.
              const float pitchFade =
                  std::clamp((upPerpLen - 0.17f) / 0.25f, 0.f, 1.f);
              const float uprightFade =
                  std::clamp((upW.y - 0.10f) / 0.25f, 0.f, 1.f);
              const float balGain = pitchFade * uprightFade;
              if (balGain > 1e-4f && upPerpLen > 1e-4f) {
                upPerp /= upPerpLen;
                // Right vector in right-handed +Y up space: Forward x Up = Right.
                const glm::vec3 rightW = glm::normalize(glm::cross(fwdW, upPerp));
                const float fwdSpeed = glm::dot(linVel, fwdW);
                const float omegaY = glm::dot(angVel, worldUp);
                float desiredLean = 0.f;
                const float speedBlend =
                    std::clamp((std::abs(fwdSpeed) - 0.35f) / 1.2f, 0.f, 1.f);
                if (speedBlend > 0.f && bal->maxLeanRad > 1e-4f) {
                  // Centripetal lean INTO the turn (positive = right when turning right).
                  const float rawLean =
                      std::atan(std::clamp(-fwdSpeed * omegaY / 9.81f, -0.55f, 0.55f));
                  desiredLean = std::clamp(rawLean * 0.65f * speedBlend,
                                           -bal->maxLeanRad, bal->maxLeanRad);
                }
                bal->smoothedLeanRad +=
                    (desiredLean - bal->smoothedLeanRad) *
                    (1.f - std::exp(-7.f * subDt));
                const glm::vec3 targetUp =
                    std::cos(bal->smoothedLeanRad) * upPerp +
                    std::sin(bal->smoothedLeanRad) * rightW;
                const float rollErr = std::atan2(
                    glm::dot(glm::cross(upW, targetUp), fwdW),
                    glm::dot(upW, targetUp));
                const float omegaRoll = glm::dot(angVel, fwdW);
                const float newOmegaRoll =
                    (omegaRoll + subDt * kKp * rollErr) / denom;
                angVel += fwdW * ((newOmegaRoll - omegaRoll) * balGain);
              } else {
                bal->smoothedLeanRad *= std::exp(-7.f * subDt);
              }
            }

            if (bal->balancePitch && !bal->stuntActive && upW.y > 0.1f) {
              glm::vec3 rightW = glm::cross(fwdW, worldUp);
              const float rLen = glm::length(rightW);
              if (rLen > 1e-4f) {
                rightW /= rLen;
                const float pitchErr = std::atan2(
                    glm::dot(glm::cross(upW, worldUp), rightW),
                    glm::dot(upW, worldUp));
                const float omegaPitch = glm::dot(angVel, rightW);
                const float newOmegaPitch =
                    (omegaPitch + subDt * kKp * pitchErr) / denom;
                angVel += rightW * (newOmegaPitch - omegaPitch);
              }
            }

            mp->SetAngularVelocityClamped(vec(angVel));
          });
    }
    system.AddConstraint(entry.constraint);
    system.AddStepListener(entry.constraint);
    vehicles[e] = std::move(entry);
  }
  void add(entt::registry &reg, entt::entity e) {
    if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
      return;
    auto *identity = reg.try_get<Identity>(e);
    auto *tr = reg.try_get<Transform>(e);
    if (!identity || !tr || !identity->enabled)
      return;
    if (auto *veh = reg.try_get<Vehicle>(e); veh && veh->enabled) {
      addVehicle(reg, e, *tr, *veh);
      return;
    }
    auto *pb = reg.try_get<PhysicsBody>(e);
    if (!pb || pb->type == Body::None)
      return;
    if (pb->type == Body::Character) {
      auto &ch = reg.get_or_emplace<Character>(e);
      float h = ch.height * tr->scale.y,
            r = ch.width * std::max(tr->scale.x, tr->scale.z);
      if (!(r > .001f && h > 2 * r))
        throw std::runtime_error("Capsule height must exceed diameter");
      JPH::CharacterVirtualSettings c;
      c.mShape = new JPH::CapsuleShape(h * .5f - r, r);
      c.mShapeOffset = {0, h * .5f, 0};
      c.mSupportingVolume = {JPH::Vec3::sAxisY(), -r};
      c.mMaxSlopeAngle = JPH::DegreesToRadians(48.f);
      JPH::Ref<JPH::CharacterVirtual> chVirt = new JPH::CharacterVirtual(
          &c, rvec(tr->position), JPH::Quat::sIdentity(), &system);
      chVirt->SetCharacterVsCharacterCollision(&charVsChar);
      charVsChar.Add(chVirt.GetPtr());
      charOwners[chVirt->GetID().GetValue()] = e;
      characters[e] = std::move(chVirt);
      return;
    }
    bool dynamic = pb->type == Body::Dynamic;
    if (!(std::isfinite(pb->mass) && pb->mass > 0.f))
      throw std::runtime_error("Invalid collider mass");
    auto q = glm::quat(glm::radians(tr->angles));
    JPH::ShapeRefC shape;
    switch (pb->collider) {
    case Collider::Mesh:
    case Collider::HeightField:
      if (dynamic)
        throw std::runtime_error(
            "Mesh and HeightField colliders are Static only");
      [[fallthrough]];
    case Collider::ConvexHull: {
      auto *asset = reg.try_get<AssetRef>(e);
      if (!asset)
        throw std::runtime_error("Missing collider glTF model");
      shape = modelShape(asset->source, pb->collider, tr->scale);
      break;
    }
    case Collider::Box:
    case Collider::Sphere:
    case Collider::Capsule:
    case Collider::Cylinder:
      shape = buildPrimitiveShape(pb->collider, pb->size, tr->scale);
      break;
    case Collider::Compound:
      shape = buildCompoundShape(pb->compoundShapes, tr->scale);
      break;
    default:
      throw std::runtime_error("Unknown collider shape");
    }
    JPH::BodyCreationSettings body(
        shape.GetPtr(),
        rvec(tr->position + glm::dvec3(q * (pb->offset * tr->scale))), quat(q),
        dynamic ? JPH::EMotionType::Dynamic : JPH::EMotionType::Static,
        dynamic ? 1 : 0);
    body.mIsSensor = pb->trigger;
    if (dynamic) {
      body.mOverrideMassProperties =
          JPH::EOverrideMassProperties::CalculateInertia;
      body.mMassPropertiesOverride.mMass = pb->mass;
      body.mMotionQuality = JPH::EMotionQuality::LinearCast;
    }
    auto id = system.GetBodyInterface().CreateAndAddBody(
        body,
        dynamic ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
    if (id.IsInvalid())
      throw std::runtime_error("Jolt body limit");
    bodies[e] = id;
    owners[id.GetIndexAndSequenceNumber()] = e;
    if (!dynamic) dirtyStatic(id);
  }
  ~Impl() { cleanup(); }
  void controller(JPH::CharacterVirtual &chVirt, float dt, entt::registry &reg,
                  entt::entity e, const Actions &a, float &yaw,
                  bool isPlayer,
                  const std::vector<std::tuple<entt::entity, const WaterSurface *, glm::dvec3>> &waters,
                  WaterSimState *waterState) {
    auto &tr = reg.get<Transform>(e);
    auto &ch = reg.get_or_emplace<Character>(e);
    auto &m = ensureMotion(reg, e);
    if (m.teleport) {
      reg.remove<RenderMotion>(e);
      chVirt.SetPosition(rvec(tr.position));
      if (isPlayer && ch.follow == 0) {
        chVirt.SetLinearVelocity(JPH::Vec3::sZero());
        m.grounded = false;
      }
      m.teleport = false;
    }
    auto gravity = system.GetGravity();
    // Only the selected player controller receives user keyboard/mouse input.
    glm::vec3 local = isPlayer ? glm::vec3(a.move.x, 0, -a.move.y) : glm::vec3(0);
    local *= ch.speed * ((isPlayer && a.sprint) ? 1.8f : 1.f);
    float jump = (isPlayer && a.jump && m.grounded) ? ch.jump : 0.f;
    bool hasInputMove = m.scriptedMove || (isPlayer && glm::dot(a.move, a.move) > 1e-6f);
    if (m.scriptedMove) {
      local = {m.drive.x, 0, -m.drive.z};
      jump = m.drive.y;
    }
    float &activeYaw = isPlayer ? yaw : tr.angles.y;
    if (m.hasRootYaw) {
      activeYaw = std::remainder(activeYaw + m.rootMotionYawDelta, 360.f);
      m.rootMotionYawDelta = 0.0f;
      m.hasRootYaw = false;
    }
    auto speed = vec(orientation(activeYaw, 0) * local);
    float rmVertVel = 0.0f;
    bool rmHasVert = false;
    if (m.hasRootMotion && dt > 1e-6f) {
      glm::vec3 rmVel = m.rootMotionDeltaWorld / dt;
      if (std::isfinite(rmVel.x) && std::isfinite(rmVel.y) && std::isfinite(rmVel.z)) {
        if (hasInputMove)
          speed += JPH::Vec3(rmVel.x, 0.0f, rmVel.z);
        else
          speed = JPH::Vec3(rmVel.x, 0.0f, rmVel.z);
        if (std::abs(rmVel.y) > 1e-5f) {
          rmVertVel = rmVel.y;
          rmHasVert = true;
        }
      }
      m.rootMotionDeltaWorld = {};
      m.hasRootMotion = false;
    }

    // Water buoyancy/drag check (zero cost when waters is empty).
    const bool prevInWater = m.inWater;
    m.inWater = false;
    m.submergedDepth = 0.f;
    const WaterSurface *hitWater = nullptr;
    entt::entity hitWaterEnt = entt::null;
    float charH = std::max(0.2f, ch.height * tr.scale.y);
    if (!waters.empty() && waterState) {
      double bestY = -1e30;
      for (const auto &[we, ws, wpos] : waters) {
        if (!pointInsideWater(*ws, wpos, tr.position.x, tr.position.z))
          continue;
        double wy = sampleWaterHeight(*ws, wpos, tr.position.x, tr.position.z,
                                      waterState->simTime)
                        .height;
        if (wy > bestY) {
          bestY = wy;
          hitWater = ws;
          hitWaterEnt = we;
        }
      }
      if (hitWater && bestY > tr.position.y) {
        m.submergedDepth = float(bestY - tr.position.y);
        m.inWater = m.submergedDepth > 0.08f;
      }
    }

    float vertical = chVirt.GetLinearVelocity().GetY();
    if (m.inWater && hitWater) {
      // Gentle horizontal drag without breaking dry-land feel.
      float hScale = 1.f - std::min(0.42f, m.submergedDepth * 0.24f);
      speed = JPH::Vec3(speed.GetX() * hScale, speed.GetY(), speed.GetZ() * hScale);
      // Add current flow velocity.
      float fl = glm::length(hitWater->flowDir);
      if (fl > 1e-5f && std::abs(hitWater->flowSpeed) > 1e-5f) {
        glm::vec2 fv = (hitWater->flowDir / fl) * hitWater->flowSpeed *
                       std::min(1.f, m.submergedDepth / charH);
        speed += JPH::Vec3(fv.x, 0.f, fv.y);
      }
      // Allow swimming upward when waist-deep and pressing jump.
      if (isPlayer && a.jump && m.submergedDepth > charH * 0.45f)
        jump = std::max(jump, ch.jump * 0.68f);
    }

    if (rmHasVert)
      speed += JPH::Vec3::sAxisY() * rmVertVel;
    else if (m.grounded && vertical <= .1f)
      speed += chVirt.GetGroundVelocity();
    else if (jump <= 0)
      speed += JPH::Vec3::sAxisY() * vertical;
    if (jump > 0)
      speed += JPH::Vec3::sAxisY() * jump;

    JPH::Vec3 effGravity = gravity;
    if (m.inWater && hitWater && m.submergedDepth > charH * 0.50f) {
      float subFrac = std::clamp(m.submergedDepth / charH, 0.f, 1.f);
      float buoy = subFrac * 1.45f * hitWater->buoyancy;
      effGravity = gravity * (1.f - buoy);
      // Damp vertical speed smoothly in deep water.
      float vy = speed.GetY() * std::exp(-hitWater->drag * 0.65f * dt);
      speed.SetY(vy);
    }
    chVirt.SetLinearVelocity(speed + effGravity * dt);
    chVirt.ExtendedUpdate(dt, effGravity, {},
                          system.GetDefaultBroadPhaseLayerFilter(1),
                          system.GetDefaultLayerFilter(1), {}, {}, arena);
    // CharacterVirtual clips displacement but keeps the requested velocity.
    // Stop carrying jump speed into a ceiling on subsequent fixed steps.
    auto velocity = chVirt.GetLinearVelocity();
    if (velocity.GetY() > 0.f) {
      for (const auto &contact : chVirt.GetActiveContacts()) {
        if (!contact.mHadCollision || contact.mWasDiscarded ||
            contact.mIsSensorB || contact.mContactNormal.GetY() > -.5f)
          continue;
        const float ceilingSpeed = std::max(0.f, contact.mLinearVelocity.GetY());
        velocity.SetY(std::min(velocity.GetY(), ceilingSpeed));
      }
      chVirt.SetLinearVelocity(velocity);
    }
    m.grounded =
        chVirt.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    tr.position = fromR(chVirt.GetPosition());
    tr.angles.y = activeYaw;
    m.velocity = from(chVirt.GetLinearVelocity());

    // Automatic wake/footstep ripple injection when character moves/splashes in water.
    if (m.inWater && hitWater && hitWater->ripplesEnabled && waterState) {
      m.wakeCooldown = std::max(0.f, m.wakeCooldown - dt);
      auto rit = waterState->ripples.find(hitWaterEnt);
      if (rit != waterState->ripples.end()) {
        float hSpeed = std::hypot(m.velocity.x, m.velocity.z);
        if (!prevInWater && m.velocity.y < -0.5f) {
          rit->second.splash(tr.position.x, tr.position.z,
                             std::clamp(-m.velocity.y * 0.14f, 0.15f, 0.65f),
                             0.95f);
          m.wakeCooldown = 0.08f;
        } else if (hSpeed > 0.25f && m.wakeCooldown <= 0.f) {
          rit->second.splash(tr.position.x, tr.position.z,
                             std::clamp(hSpeed * 0.045f, 0.05f, 0.24f), 0.65f);
          m.wakeCooldown = 0.09f;
        }
      }
    }
  }
};
Physics::Physics(Scene &scene) {
  static Registry registry;
  p = std::make_unique<Impl>(scene);
}
Physics::~Physics() = default;
void Physics::prepareCollider(const fs::path &source, Collider type,
                              glm::vec3 scale,
                              const std::vector<MeshData> &parts) {
  p->modelShape(source, type, scale, &parts);
}
bool Physics::hasRagdoll(entt::entity e) const { return p->dolls.contains(e); }
bool Physics::setRagdoll(entt::registry &reg, entt::entity e, bool enabled) {
  if (!reg.valid(e) || !reg.all_of<Identity, Transform>(e) ||
      reg.all_of<PendingDestroy>(e))
    return false;
  if (enabled == hasRagdoll(e))
    return true;
  if (!enabled) {
    glm::dvec3 pelvisPos{};
    bool hadPelvis = false;
    if (auto it = p->dolls.find(e); it != p->dolls.end() && it->second.body) {
      auto &bi = p->system.GetBodyInterface();
      pelvisPos = fromR(bi.GetPosition(it->second.body->GetBodyID(0)));
      hadPelvis = std::isfinite(pelvisPos.x) && std::isfinite(pelvisPos.y) &&
                  std::isfinite(pelvisPos.z);
    }
    p->removeBody(e);
    reg.remove<RenderMotion>(e);
    if (hadPelvis) {
      auto &tr = reg.get<Transform>(e);
      auto *pb = reg.try_get<PhysicsBody>(e);
      if (pb && pb->type == Body::Character) {
        // A rider can have been upside down when the crash started.
        tr.angles.x = tr.angles.z = 0.f;
        tr.position.x = pelvisPos.x;
        tr.position.z = pelvisPos.z;
        auto hit = rayFull(pelvisPos + glm::dvec3(0.0, 0.6, 0.0),
                           glm::vec3(0.f, -2.5f, 0.f), e);
        if (hit.hit)
          tr.position.y = hit.point.y + 0.01;
      }
    }
    ensureMotion(reg, e).velocity = {};
    p->add(reg, e);
    if (auto *rt = reg.try_get<AnimationRuntime>(e))
      rt->poseValid = false;
    return true;
  }
  if (!reg.get<Identity>(e).enabled || reg.all_of<Vehicle>(e))
    return false;
  auto *pb = reg.try_get<PhysicsBody>(e);
  if (pb && pb->type == Body::Static)
    return false;
  RagdollPose doll;
  if (!doll.create(p->system, reg, e))
    return false;
  auto &motion = ensureMotion(reg, e);
  const auto &tr = reg.get<Transform>(e);
  glm::vec3 initVel = motion.velocity, spin{};
  // RiderPose is a one-tick request. At crash time Lua has already released
  // the vehicle, but the rider still has the last chassis point velocity.
  const auto source = motion.ridingVehicle != entt::null ? motion.ridingVehicle : e;
  if (auto it = p->bodies.find(source); it != p->bodies.end()) {
    auto &bi = p->system.GetBodyInterface();
    if (!motion.velocityChanged)
      initVel = from(bi.GetPointVelocity(it->second, rvec(tr.position)));
    spin = from(bi.GetAngularVelocity(it->second));
  }
  p->removeBody(e);
  motion.ridingVehicle = entt::null;
  motion.velocityChanged = false;
  motion.rebuild = false;
  motion.grounded = false;
  motion.scriptedMove = false;
  motion.hasRootMotion = false;
  motion.hasRootYaw = false;
  reg.remove<RenderMotion>(e);
  doll.body->AddToPhysicsSystem(JPH::EActivation::Activate);
  doll.inheritMotion(p->system, tr, reg.get<AnimationRuntime>(e),
                     initVel, spin, p->lastStepDt);
  if (isFiniteVec3(motion.impulse) && motion.impulse != glm::vec3(0))
    p->system.GetBodyInterface().AddImpulse(doll.body->GetBodyID(0), vec(motion.impulse));
  motion.impulse = {};
  for (auto id : doll.body->GetBodyIDs())
    p->owners[id.GetIndexAndSequenceNumber()] = e;
  p->dolls.emplace(e, std::move(doll));
  return true;
}
bool Physics::applyRagdoll(entt::registry &reg, entt::entity e, float alpha) {
  auto it = p->dolls.find(e);
  if (it == p->dolls.end())
    return false;
  auto &rt = reg.get<AnimationRuntime>(e);
  if (rt.skin->rig != it->second.rig) {
    setRagdoll(reg, e, false);
    return false;
  }
  static const AnimationConfig empty{};
  auto *cfg = reg.try_get<AnimationConfig>(e);
  const auto &tr = reg.get<Transform>(e);
  auto &render = reg.get_or_emplace<RenderMotion>(e);
  render.previous = it->second.previousOrigin;
  render.position = glm::mix(render.previous, tr.position, double(alpha));
  render.rotation = render.previousRotation = glm::quat(glm::radians(tr.angles));
  it->second.apply(tr, rt, cfg ? *cfg : empty, alpha);
  return true;
}

bool Physics::buildNavMesh(float radius, float height, float climb, float slope,
                           float cell, int tileSizeCells) {
  p->clearNavigation();
  std::vector<float> triangles;
  glm::dvec3 origin{};
  if (!p->collectTriangles(origin, triangles))
    return false;
  return p->navigation.build(origin, triangles, radius, height, climb, slope,
                             cell, tileSizeCells);
}
void Physics::flushNavTiles() {
  if (p->dirtyTiles.empty())
    return;
  auto &nav = p->navigation;
  auto origin = nav.origin();
  std::vector<float> triangles;
  if (!p->collectTriangles(origin, triangles)) {
    p->clearNavigation();
    return;
  }
  nav.flushObstacles();
  for (auto [x, z] : p->dirtyTiles)
    nav.buildTileAt(x, z, triangles);
  p->dirtyTiles.clear();
}
void Physics::clearNavMesh() { p->clearNavigation(); }
NavStats Physics::navStats() const { return p->navigation.stats(); }
std::vector<glm::dvec3> Physics::findPath(glm::dvec3 start,
                                          glm::dvec3 goal) const {
  return p->navigation.path(start, goal);
}
uint32_t Physics::addNavObstacleCylinder(glm::dvec3 centerBottom, float radius,
                                         float height) {
  return p->navigation.addObstacleCylinder(centerBottom, radius, height);
}
uint32_t Physics::addNavObstacleBox(glm::dvec3 center, glm::vec3 halfExtents,
                                    float yawDeg) {
  return p->navigation.addObstacleBox(center, halfExtents, yawDeg);
}
bool Physics::removeNavObstacle(uint32_t handle) {
  return p->navigation.removeObstacle(handle);
}
void Physics::clearNavObstacles() {
  p->navigation.clearObstacles();
  p->obstacleBindings.clear();
}
void Physics::flushNavObstacles() { p->navigation.flushObstacles(); }
int Physics::addNavAgent(entt::entity e, glm::dvec3 pos, float radius,
                         float height, float maxSpeed, float maxAccel,
                         int avoidanceQuality) {
  if (e != entt::null) {
    if (auto it = p->crowdBindings.find(e); it != p->crowdBindings.end()) {
      const int oldId = it->second;
      p->navigation.removeAgent(oldId);
      p->crowdOwners.erase(oldId);
      p->crowdBindings.erase(it);
    }
  }
  const int id = p->navigation.addAgent(pos, radius, height, maxSpeed, maxAccel,
                                        avoidanceQuality);
  if (id >= 0 && e != entt::null) {
    p->crowdBindings[e] = id;
    p->crowdOwners[id] = e;
  }
  return id;
}
bool Physics::bindCrowdEntity(entt::entity e, int agentId) {
  if (e == entt::null || agentId < 0)
    return false;
  if (!p->navigation.agentState(agentId).active)
    return false;
  if (auto it = p->crowdBindings.find(e); it != p->crowdBindings.end()) {
    if (it->second == agentId)
      return true;
    p->crowdOwners.erase(it->second);
  }
  if (auto it = p->crowdOwners.find(agentId); it != p->crowdOwners.end())
    p->crowdBindings.erase(it->second);
  p->crowdBindings[e] = agentId;
  p->crowdOwners[agentId] = e;
  return true;
}
bool Physics::removeNavAgent(int agentId) {
  if (auto it = p->crowdOwners.find(agentId); it != p->crowdOwners.end()) {
    p->crowdBindings.erase(it->second);
    p->crowdOwners.erase(it);
  }
  return p->navigation.removeAgent(agentId);
}
bool Physics::setNavAgentTarget(int agentId, glm::dvec3 target) {
  return p->navigation.setAgentTarget(agentId, target);
}
bool Physics::stopNavAgent(int agentId) {
  return p->navigation.stopAgent(agentId);
}
bool Physics::setNavAgentParams(int agentId, float maxSpeed, float maxAccel) {
  return p->navigation.setAgentParams(agentId, maxSpeed, maxAccel);
}
CrowdAgentState Physics::navAgentState(int agentId) const {
  return p->navigation.agentState(agentId);
}
void Physics::clearNavAgents() {
  p->navigation.clearCrowd();
  p->crowdBindings.clear();
  p->crowdOwners.clear();
}
void Physics::stepNav(float dt) {
  p->navigation.updateObstacles(dt);
  p->navigation.stepCrowd(dt);
}
void Physics::remove(entt::entity e) { p->removeBody(e); }
BodySnapshot Physics::snapshot(const entt::registry &reg,
                               entt::entity e) const {
  BodySnapshot result;
  auto *m = reg.try_get<Motion>(e);
  if (m)
    result.linear = m->velocity;
  auto &bi = p->system.GetBodyInterface();
  auto it = p->bodies.find(e);
  if (it != p->bodies.end() &&
      bi.GetMotionType(it->second) == JPH::EMotionType::Dynamic) {
    auto id = it->second;
    if (!m || !m->velocityChanged) {
      result.sleeping = !bi.IsActive(id);
      result.linear = from(bi.GetLinearVelocity(id));
    }
    result.angular = from(bi.GetAngularVelocity(id));
  }
  return result;
}
void Physics::restore(entt::registry &reg, entt::entity e,
                      const BodySnapshot &state) {
  p->removeBody(e);
  reg.remove<RenderMotion, Motion>(e);
  p->add(reg, e);
  if (auto ch = p->characters.find(e); ch != p->characters.end()) {
    ch->second->SetLinearVelocity(vec(state.linear));
    ensureMotion(reg, e).velocity = state.linear;
  }
  auto it = p->bodies.find(e);
  auto &bi = p->system.GetBodyInterface();
  if (it == p->bodies.end() ||
      bi.GetMotionType(it->second) != JPH::EMotionType::Dynamic)
    return;
  bi.SetLinearAndAngularVelocity(it->second, vec(state.linear),
                                 vec(state.angular));
  if (state.sleeping)
    bi.DeactivateBody(it->second);
  ensureMotion(reg, e).velocity = state.linear;
}
std::pair<entt::entity, float> Physics::ray(glm::dvec3 origin, glm::vec3 delta,
                                            entt::entity ignore) const {
  JPH::RayCastResult result;
  Impl::RayFilter filter(*p, ignore);
  if (p->system.GetNarrowPhaseQuery().CastRay(
          JPH::RRayCast(rvec(origin), vec(delta)), result, {}, {}, filter)) {
    auto ownerIt = p->owners.find(result.mBodyID.GetIndexAndSequenceNumber());
    if (ownerIt != p->owners.end())
      return {ownerIt->second, result.mFraction};
  }
  return {entt::null, 1.f};
}
FootRaycastResult Physics::rayFull(glm::dvec3 origin, glm::vec3 delta,
                                   entt::entity ignore) const {
  FootRaycastResult out;
  float len = glm::length(delta);
  if (!(len > 1e-6f))
    return out;
  JPH::RayCastResult result;
  Impl::RayFilter filter(*p, ignore);
  JPH::RRayCast ray(rvec(origin), vec(delta));
  if (p->system.GetNarrowPhaseQuery().CastRay(ray, result, {}, {}, filter)) {
    JPH::RVec3 hitPos = ray.GetPointOnRay(result.mFraction);
    out.hit = true;
    out.point = fromR(hitPos);
    out.distance = len * result.mFraction;
    auto ownerIt = p->owners.find(result.mBodyID.GetIndexAndSequenceNumber());
    if (ownerIt != p->owners.end())
      out.hitEntity = static_cast<uint32_t>(entt::to_integral(ownerIt->second));
    JPH::BodyLockRead lock(p->system.GetBodyLockInterface(), result.mBodyID);
    if (lock.Succeeded()) {
      const JPH::Body &body = lock.GetBody();
      out.normal = from(body.GetWorldSpaceSurfaceNormal(result.mSubShapeID2, hitPos));
      out.pointVelocity = from(body.GetPointVelocity(hitPos));
    }
  }
  return out;
}
FluidWorldCollision Physics::collideSphere(glm::dvec3 center,
                                           float radius) const {
  FluidWorldCollision out;
  if (!p->unitSphere || !(radius > 1e-4f))
    return out;
  JPH::CollideShapeSettings settings;
  settings.mMaxSeparationDistance = 0.0f;
  JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
  p->system.GetNarrowPhaseQuery().CollideShape(
      p->unitSphere.GetPtr(), JPH::Vec3::sReplicate(radius),
      JPH::RMat44::sTranslation(rvec(center)), settings, JPH::RVec3::sZero(),
      collector);
  if (collector.mHits.empty())
    return out;
  glm::dvec3 push = center;
  glm::vec3 avgN(0.f);
  glm::vec3 bestVel(0.f);
  float maxPen = 0.f;
  bool anyHit = false;
  for (const auto &hit : collector.mHits) {
    if (hit.mPenetrationDepth <= 1e-5f)
      continue;
    JPH::BodyLockRead lock(p->system.GetBodyLockInterface(), hit.mBodyID2);
    if (!lock.Succeeded())
      continue;
    const JPH::Body &body = lock.GetBody();
    if (body.IsSensor())
      continue;
    float axisLen = hit.mPenetrationAxis.Length();
    if (axisLen <= 1e-6f)
      continue;
    glm::vec3 n = -from(hit.mPenetrationAxis / axisLen);
    push += glm::dvec3(n) * double(hit.mPenetrationDepth);
    avgN += n * hit.mPenetrationDepth;
    if (hit.mPenetrationDepth > maxPen) {
      maxPen = hit.mPenetrationDepth;
      bestVel = from(body.GetPointVelocity(JPH::RVec3(hit.mContactPointOn2)));
    }
    anyHit = true;
  }
  if (!anyHit)
    return out;
  out.hit = true;
  out.pushPos = push;
  float nLen = glm::length(avgN);
  out.normal = nLen > 1e-5f ? (avgN / nLen) : glm::vec3(0.f, 1.f, 0.f);
  out.velocity = bestVel;
  return out;
}
void Physics::step(float dt, Scene &scene, const Actions &a, float &yaw,
                   entt::entity playerEntity) {
  const auto physStart = std::chrono::steady_clock::now();
  auto &reg = scene.entities;
  auto &bi = p->system.GetBodyInterface();
  for (auto e : reg.view<Motion>())
    reg.get<Motion>(e).contacts.clear();

  std::vector<entt::entity> rebuilds;
  for (auto &[e, doll] : p->dolls) {
    auto *rt = reg.try_get<AnimationRuntime>(e);
    auto &m = ensureMotion(reg, e);
    if (!rt || !rt->skin || rt->skin->rig != doll.rig) {
      m.rebuild = true;
      continue;
    }
    // Apply external impulses once, at the pelvis. Jolt's Ragdoll::AddImpulse
    // would apply the full impulse separately to every limb.
    const auto pelvis = doll.body->GetBodyID(0);
    if (m.velocityChanged) {
      if (isFiniteVec3(m.velocity))
        doll.body->AddLinearVelocity(vec(m.velocity) - bi.GetLinearVelocity(pelvis));
      m.velocityChanged = false;
    }
    if (m.impulse != glm::vec3(0)) {
      if (isFiniteVec3(m.impulse))
        bi.AddImpulse(pelvis, vec(m.impulse));
      m.impulse = {};
    }
  }
  for (auto e : reg.view<Motion>())
    if (reg.get<Motion>(e).rebuild)
      rebuilds.push_back(e);
  for (auto e : rebuilds) {
    p->removeBody(e);
    p->add(reg, e);
    if (auto *m = reg.try_get<Motion>(e))
      m->rebuild = false;
  }

  // Sync dynamically added or removed Vehicle components.
  for (auto e : reg.view<Identity, Transform, Vehicle>(entt::exclude<PendingDestroy>)) {
    const bool want = reg.get<Identity>(e).enabled && reg.get<Vehicle>(e).enabled;
    const bool has = p->vehicles.contains(e);
    if (want && !has) {
      p->removeBody(e);
      p->add(reg, e);
    } else if (!want && has) {
      p->removeBody(e);
      p->add(reg, e);
    }
  }
  {
    std::vector<entt::entity> staleVeh;
    for (const auto &[e, _] : p->vehicles) {
      if (!reg.valid(e) || reg.all_of<PendingDestroy>(e) ||
          !reg.all_of<Vehicle>(e) || !reg.get<Vehicle>(e).enabled ||
          !reg.all_of<Identity>(e) || !reg.get<Identity>(e).enabled)
        staleVeh.push_back(e);
    }
    for (auto e : staleVeh)
      p->removeBody(e);
  }

  for (auto &[e, id] : p->bodies) {
    if (id.IsInvalid() || !reg.valid(e) || reg.all_of<PendingDestroy>(e))
      continue;
    auto *tr = reg.try_get<Transform>(e);
    auto *m = reg.try_get<Motion>(e);
    if (!tr || !m)
      continue;
    const bool isVehicle = p->vehicles.contains(e);
    auto *pb = reg.try_get<PhysicsBody>(e);
    if (!isVehicle && !pb)
      continue;
    if (m->teleport) {
      reg.remove<RenderMotion>(e);
      auto q = glm::quat(glm::radians(tr->angles));
      if (pb && pb->type == Body::Static) p->dirtyStatic(id);
      if (isVehicle) {
        bi.SetPositionAndRotation(id, rvec(tr->position), quat(q),
                                  JPH::EActivation::Activate);
      } else {
        bi.SetPositionAndRotation(
            id, rvec(tr->position + glm::dvec3(q * (pb->offset * tr->scale))),
            quat(q),
            pb->type == Body::Dynamic ? JPH::EActivation::Activate
                                      : JPH::EActivation::DontActivate);
      }
      if (pb && pb->type == Body::Static) p->dirtyStatic(id);
      m->teleport = false;
    }
    if (!isVehicle && pb->type != Body::Dynamic)
      continue;
    if (m->velocityChanged) {
      bi.SetLinearVelocity(id, vec(m->velocity));
      m->velocityChanged = false;
    }
    if (m->impulse != glm::vec3(0)) {
      bi.AddImpulse(id, vec(m->impulse));
      m->impulse = {};
    }
  }

  flushNavTiles();

  // Feed driver inputs & smooth steering into Jolt WheeledVehicleControllers.
  bool anyPlayerVehicle = false;
  VehicleSimState *vehState = reg.ctx().find<VehicleSimState>();
  if (!p->vehicles.empty() && !vehState)
    vehState = &reg.ctx().emplace<VehicleSimState>();
  if (vehState)
    vehState->syncedVisuals.clear();
  for (auto &[e, ve] : p->vehicles) {
    if (!ve.constraint || !reg.valid(e) || reg.all_of<PendingDestroy>(e))
      continue;
    auto *veh = reg.try_get<Vehicle>(e);
    auto *tr = reg.try_get<Transform>(e);
    auto bit = p->bodies.find(e);
    if (!veh || !tr || bit == p->bodies.end() || bit->second.IsInvalid())
      continue;
    const JPH::BodyID bid = bit->second;
    auto &in = vehState->inputs[e];
    if (veh->playerControlled)
      anyPlayerVehicle = true;

    // Flip overturned car back upright on request.
    if (in.flipRequested) {
      in.flipRequested = false;
      auto r = bi.GetRotation(bid);
      glm::quat curQ(r.GetW(), r.GetX(), r.GetY(), r.GetZ());
      glm::vec3 fwdW = curQ * ve.localForward;
      fwdW.y = 0.f;
      float targetYaw = (glm::length(fwdW) > 1e-4f)
                            ? std::atan2(fwdW.x, fwdW.z) -
                                  std::atan2(ve.localForward.x, ve.localForward.z)
                            : 0.f;
      glm::quat uprightQ = glm::angleAxis(targetYaw, glm::vec3(0.f, 1.f, 0.f));
      glm::dvec3 liftPos = fromR(bi.GetPosition(bid)) + glm::dvec3(0.0, 0.65, 0.0);
      bi.SetPositionAndRotation(bid, rvec(liftPos), quat(uprightQ),
                                JPH::EActivation::Activate);
      bi.SetAngularVelocity(bid, JPH::Vec3::sZero());
      reg.remove<RenderMotion>(e);
    }

    // Apply stunt mode pitch/roll limit changes directly without rebuilding.
    if (in.stuntDirty) {
      in.stuntDirty = false;
      if (ve.balance) {
        ve.balance->stuntActive = in.stuntActive;
        if (in.stuntActive) {
          const float clampedDeg =
              std::clamp(in.stuntMaxPitchRollDeg, 7.f, 180.f);
          const float targetRad = clampedDeg >= 179.9f
                                      ? JPH::JPH_PI
                                      : JPH::DegreesToRadians(clampedDeg);
          ve.balance->maxPitchRollRad = targetRad;
          ve.constraint->SetMaxPitchRollAngle(targetRad);
        } else {
          ve.balance->maxPitchRollRad = ve.balance->baseMaxPitchRollRad;
          ve.constraint->SetMaxPitchRollAngle(ve.balance->baseMaxPitchRollRad);
        }
      }
    }

    auto r = bi.GetRotation(bid);
    glm::quat bodyQ(r.GetW(), r.GetX(), r.GetY(), r.GetZ());

    // Apply queued world-space velocity impulse (bunny hops, ramps, explosions).
    if (glm::dot(in.pendingImpulse, in.pendingImpulse) > 1e-8f) {
      glm::vec3 imp = in.pendingImpulse;
      in.pendingImpulse = {};
      if (std::isfinite(imp.x) && std::isfinite(imp.y) &&
          std::isfinite(imp.z)) {
        const float mag = glm::length(imp);
        if (mag > 20.f)
          imp *= 20.f / mag;
        bi.AddLinearVelocity(bid, vec(imp));
        bi.ActivateBody(bid);
      }
    }

    // Apply queued local-axis torque (N*m) via genuine Jolt AddTorque.
    // Right-handed +Y-up, +Z-forward: localRight = cross(+Z, +Y) = -X.
    // +pitchNm pitches nose UP (wheelie / backflip), +yawNm turns LEFT (+Y),
    // +rollNm rolls around local forward axis.
    if (glm::dot(in.pendingTorque, in.pendingTorque) > 1e-8f) {
      glm::vec3 tq = in.pendingTorque;
      in.pendingTorque = {};
      if (std::isfinite(tq.x) && std::isfinite(tq.y) && std::isfinite(tq.z)) {
        tq = glm::clamp(tq, glm::vec3(-5000.f), glm::vec3(5000.f));
        const glm::vec3 worldUp(0.f, 1.f, 0.f);
        glm::vec3 localRight = glm::cross(ve.localForward, worldUp);
        const float lrLen = glm::length(localRight);
        localRight = (lrLen > 1e-4f) ? (localRight / lrLen) : glm::vec3(-1.f, 0.f, 0.f);
        const glm::vec3 pitchAxisW = glm::normalize(bodyQ * localRight);
        const glm::vec3 rollAxisW = glm::normalize(bodyQ * ve.localForward);
        const glm::vec3 torqueW =
            pitchAxisW * tq.x + worldUp * tq.y + rollAxisW * tq.z;
        bi.AddTorque(bid, vec(torqueW));
        bi.ActivateBody(bid);
      }
    }

    // Apply queued local pitch/roll & world-up yaw angular velocity target.
    // Right-handed +Y-up, +Z-forward: localRight = cross(+Z, +Y) = -X.
    // By right-hand rule, +omega around (-1,0,0) pitches +Z nose UP toward +Y.
    if (in.hasAirSpin) {
      const glm::vec3 spinDeg = in.airSpinDegPerSec;
      in.hasAirSpin = false;
      in.airSpinDegPerSec = {};
      if (std::isfinite(spinDeg.x) && std::isfinite(spinDeg.y) &&
          std::isfinite(spinDeg.z)) {
        const glm::vec3 worldUp(0.f, 1.f, 0.f);
        glm::vec3 localRight = glm::cross(ve.localForward, worldUp);
        const float lrLen = glm::length(localRight);
        localRight = (lrLen > 1e-4f) ? (localRight / lrLen) : glm::vec3(-1.f, 0.f, 0.f);
        const glm::vec3 pitchAxisW = glm::normalize(bodyQ * localRight);
        const glm::vec3 fwdW = glm::normalize(bodyQ * ve.localForward);
        const float pitchRad = glm::radians(std::clamp(spinDeg.x, -540.f, 540.f));
        const float yawRad = glm::radians(std::clamp(spinDeg.y, -540.f, 540.f));
        const float rollRad = glm::radians(std::clamp(spinDeg.z, -540.f, 540.f));
        glm::vec3 angW = from(bi.GetAngularVelocity(bid));
        // Accelerate smoothly toward the requested angular velocity (instead of
        // snapping instantly) so flips, wheelies, and spins keep physical weight
        // and carry real momentum while still overcoming gravity/damping.
        constexpr float kMaxSpinAccelRadS2 = 30.f;
        const float maxDelta = kMaxSpinAccelRadS2 * std::max(dt, 1e-4f);
        auto applyAxis = [&](const glm::vec3 &ax, float targetRad) {
          if (std::abs(targetRad) > 1e-4f) {
            const float diff = targetRad - glm::dot(angW, ax);
            angW += ax * std::clamp(diff, -maxDelta, maxDelta);
          }
        };
        applyAxis(pitchAxisW, pitchRad);
        applyAxis(worldUp, yawRad);
        applyAxis(fwdW, rollRad);
        bi.SetAngularVelocity(bid, vec(angW));
        bi.ActivateBody(bid);
      }
    }

    glm::vec3 linVel = from(bi.GetLinearVelocity(bid));
    glm::vec3 worldFwd = bodyQ * ve.localForward;
    const float forwardSpeed = glm::dot(linVel, worldFwd);

    float targetThrottle = 0.f;
    float targetSteer = 0.f;
    float targetBrake = 0.f;
    float targetHandBrake = 0.f;

    if (in.scripted) {
      targetThrottle = std::clamp(in.throttle, -1.f, 1.f);
      targetSteer = std::clamp(in.steer, -1.f, 1.f);
      targetBrake = std::clamp(in.brake, 0.f, 1.f);
      targetHandBrake = std::clamp(in.handBrake, 0.f, 1.f);
    } else if (veh->playerControlled) {
      const float moveY = std::clamp(a.move.y, -1.f, 1.f);
      targetSteer = std::clamp(a.move.x, -1.f, 1.f);
      targetHandBrake = a.jump ? 1.f : 0.f;
      if (moveY > 0.05f) {
        if (forwardSpeed < -0.75f)
          targetBrake = moveY;
        else
          targetThrottle = moveY;
      } else if (moveY < -0.05f) {
        if (forwardSpeed > 0.75f)
          targetBrake = -moveY;
        else
          targetThrottle = moveY;
      }
    } else {
      // Unoccupied parked vehicle gently holds brakes so it doesn't roll away.
      targetHandBrake = 0.25f;
    }

    // High-speed steering sensitivity reduction + smooth steering rate.
    const float speedAtten = 1.f / (1.f + std::abs(forwardSpeed) * 0.045f);
    const float steerLimit =
        glm::mix(std::clamp(veh->steeringHighSpeedFactor, 0.05f, 1.f), 1.f, speedAtten);
    const float desiredSteer = targetSteer * steerLimit;
    float &curSteer = vehState->smoothedSteer[e];
    const float rate = std::max(0.5f, veh->steeringSpeed) *
                       (std::abs(desiredSteer) < std::abs(curSteer) ? 1.6f : 1.f);
    const float maxDelta = rate * dt;
    curSteer = std::clamp(desiredSteer, curSteer - maxDelta, curSteer + maxDelta);

    auto *wvc = static_cast<JPH::WheeledVehicleController *>(
        ve.constraint->GetController());
    if (wvc) {
      wvc->SetDriverInput(targetThrottle, curSteer, targetBrake, targetHandBrake);
      if (!veh->automaticTransmission)
        wvc->GetTransmission().Set(in.manualGear, in.clutch);
    }
    if (veh->yawTorque > 0.f && std::abs(curSteer) > 1e-4f) {
      glm::vec3 upW = bodyQ * glm::vec3(0.f, 1.f, 0.f);
      bi.AddTorque(bid, vec(-upW * (curSteer * veh->yawTorque)));
    }
    if (std::abs(targetThrottle) > 0.01f || std::abs(targetSteer) > 0.01f ||
        targetBrake > 0.01f)
      bi.ActivateBody(bid);
  }
  // Collect active WaterSurface entities once per fixed step (early-out if empty).
  auto &waterState = reg.ctx().contains<WaterSimState>()
                         ? reg.ctx().get<WaterSimState>()
                         : reg.ctx().emplace<WaterSimState>();
  waterState.simTime += double(dt);
  std::vector<std::tuple<entt::entity, const WaterSurface *, glm::dvec3>> waters;
  for (auto e : reg.view<Identity, Transform, WaterSurface>(entt::exclude<PendingDestroy>)) {
    const auto &id = reg.get<Identity>(e);
    const auto &ws = reg.get<WaterSurface>(e);
    if (!id.enabled || !ws.enabled)
      continue;
    const auto &wtr = reg.get<Transform>(e);
    waters.emplace_back(e, &ws, wtr.position);
    if (ws.ripplesEnabled) {
      auto &grid = waterState.ripples[e];
      grid.setWorldSize(std::max(4.f, ws.rippleRadius * 2.f));
      glm::dvec2 focus{wtr.position.x, wtr.position.z};
      if (playerEntity != entt::null && reg.valid(playerEntity)) {
        if (auto *ptr = reg.try_get<Transform>(playerEntity))
          focus = {ptr->position.x, ptr->position.z};
      }
      grid.recenter(focus.x, focus.y);
    } else {
      waterState.ripples.erase(e);
    }
  }
  // Remove stale ripple grids for destroyed/disabled waters.
  if (!waterState.ripples.empty()) {
    for (auto it = waterState.ripples.begin(); it != waterState.ripples.end();) {
      bool alive = false;
      for (const auto &[we, ws, _] : waters)
        if (we == it->first && ws->ripplesEnabled) {
          alive = true;
          break;
        }
      if (!alive)
        it = waterState.ripples.erase(it);
      else
        ++it;
    }
  }

  // Apply Archimedes buoyancy, water drag, current flow & wake ripples to dynamic Rigidbodies.
  if (!waters.empty()) {
    const float gMag = std::abs(p->system.GetGravity().GetY());
    for (auto &[e, id] : p->bodies) {
      if (id.IsInvalid() || !reg.valid(e) || reg.all_of<PendingDestroy>(e))
        continue;
      auto *pb = reg.try_get<PhysicsBody>(e);
      auto *tr = reg.try_get<Transform>(e);
      if (!pb || !tr || pb->type != Body::Dynamic || pb->trigger)
        continue;
      auto &m = ensureMotion(reg, e);
      const bool prevInWater = m.inWater;
      m.inWater = false;
      m.submergedDepth = 0.f;
      auto posR = bi.GetPosition(id);
      auto rotQ = bi.GetRotation(id);
      glm::dvec3 center = fromR(posR);
      glm::quat q(rotQ.GetW(), rotQ.GetX(), rotQ.GetY(), rotQ.GetZ());
      glm::vec3 half = glm::max(pb->size * tr->scale * 0.5f, glm::vec3(0.05f));
      // Approximate rotated world vertical half-extent.
      glm::vec3 ax = q * glm::vec3(half.x, 0.f, 0.f);
      glm::vec3 ay = q * glm::vec3(0.f, half.y, 0.f);
      glm::vec3 az = q * glm::vec3(0.f, 0.f, half.z);
      float worldHalfY = std::abs(ax.y) + std::abs(ay.y) + std::abs(az.y);
      float bodyH = std::max(0.1f, worldHalfY * 2.f);

      const WaterSurface *bestWater = nullptr;
      entt::entity bestEnt = entt::null;
      glm::dvec3 bestOrigin{};
      double bestY = -1e30;
      for (const auto &[we, ws, wpos] : waters) {
        if (!pointInsideWater(*ws, wpos, center.x, center.z))
          continue;
        double wy = sampleWaterHeight(*ws, wpos, center.x, center.z, waterState.simTime).height;
        if (wy > bestY) {
          bestY = wy;
          bestWater = ws;
          bestEnt = we;
          bestOrigin = wpos;
        }
      }
      if (!bestWater)
        continue;

      // Sample center + 4 oriented horizontal box corners and apply per-corner
      // Archimedes force at world corner position so floating boxes stay level on waves!
      glm::vec3 cornerLocal[4] = {
          {-half.x * 0.78f, 0.f, -half.z * 0.78f},
          { half.x * 0.78f, 0.f, -half.z * 0.78f},
          {-half.x * 0.78f, 0.f,  half.z * 0.78f},
          { half.x * 0.78f, 0.f,  half.z * 0.78f}};
      double sumSub = 0.0;
      double maxSubDepth = 0.0;
      glm::vec3 avgN{0.f};
      float mass = std::max(0.01f, pb->mass);
      auto rit = waterState.ripples.find(bestEnt);
      // Center height check for quick early-out and ripple wake injection.
      WaterSample centerSample =
          sampleWaterHeight(*bestWater, bestOrigin, center.x, center.z, waterState.simTime);
      double centerWy = centerSample.height;
      if (rit != waterState.ripples.end())
        centerWy += double(rit->second.sample(center.x, center.z)) * 0.22 *
                    double(bestWater->rippleStrength);
      double centerSub = std::clamp((centerWy - (center.y - double(worldHalfY))) / double(bodyH), 0.0, 1.0);
      sumSub += centerSub;
      maxSubDepth = std::max(maxSubDepth, std::max(0.0, centerWy - (center.y - double(worldHalfY))));
      avgN += centerSample.normal;

      for (int i = 0; i < 4; ++i) {
        glm::vec3 offWS = q * cornerLocal[i];
        glm::dvec3 cp = center + glm::dvec3(offWS);
        WaterSample s = sampleWaterHeight(*bestWater, bestOrigin, cp.x, cp.z, waterState.simTime);
        double wy = s.height;
        if (rit != waterState.ripples.end())
          wy += double(rit->second.sample(cp.x, cp.z)) * 0.22 *
                double(bestWater->rippleStrength);
        // Compute corner vertical depth using actual rotated corner Y (true restoring torque!).
        double depth = wy - (cp.y - double(half.y));
        double frac = std::clamp(depth / double(std::max(0.1f, half.y * 2.f)), 0.0, 1.0);
        sumSub += frac;
        maxSubDepth = std::max(maxSubDepth, std::max(0.0, depth));
        avgN += s.normal;
        if (frac > 0.001) {
          // 4 corners carry 80% of buoyancy (plus 20% at center) with exact lever arm torque.
          glm::vec3 cForce(0.f, mass * gMag * float(frac) * (2.0f * bestWater->buoyancy) * 0.20f, 0.f);
          bi.AddForce(id, vec(cForce));
          bi.AddTorque(id, vec(glm::cross(offWS, cForce) * 1.45f));
        }
      }
      float subFrac = float(sumSub / 5.0);
      if (subFrac <= 0.001f)
        continue;

      m.inWater = true;
      m.submergedDepth = float(maxSubDepth);
      avgN = glm::length(avgN) > 1e-5f ? glm::normalize(avgN) : glm::vec3(0.f, 1.f, 0.f);
      // Remaining 20% central buoyancy + subtle wave-slope drift + current flow.
      glm::vec3 buoyForce(0.f, mass * gMag * float(centerSub) * (2.0f * bestWater->buoyancy) * 0.20f, 0.f);
      buoyForce += glm::vec3(avgN.x, 0.f, avgN.z) * (mass * gMag * 0.18f * subFrac);
      float fl = glm::length(bestWater->flowDir);
      if (fl > 1e-5f && std::abs(bestWater->flowSpeed) > 1e-5f) {
        glm::vec2 cur = (bestWater->flowDir / fl) * bestWater->flowSpeed;
        glm::vec3 linVel = from(bi.GetLinearVelocity(id));
        glm::vec3 relFlow{cur.x - linVel.x, 0.f, cur.y - linVel.z};
        buoyForce += relFlow * (mass * bestWater->drag * subFrac);
      }
      bi.AddForce(id, vec(buoyForce));

      // Gentle righting torque keeps flat floats level relative to wave normal (prevents nose-diving!).
      glm::vec3 upWS = q * glm::vec3(0.f, 1.f, 0.f);
      glm::vec3 tiltAxis = glm::cross(upWS, avgN);
      bi.AddTorque(id, vec(tiltAxis * (mass * gMag * 0.45f * subFrac)));
      bi.ActivateBody(id);

      // Exponentially damp linear & angular velocity so floats bob smoothly without jitter/flip.
      float linDamp = std::exp(-std::max(0.f, bestWater->drag) * subFrac * dt);
      float angDamp = std::exp(-std::max(0.f, bestWater->drag) * 2.4f * subFrac * dt);
      bi.SetLinearVelocity(id, bi.GetLinearVelocity(id) * linDamp);
      bi.SetAngularVelocity(id, bi.GetAngularVelocity(id) * angDamp);

      // Inject wake/splash ripples.
      if (bestWater->ripplesEnabled && rit != waterState.ripples.end()) {
        m.wakeCooldown = std::max(0.f, m.wakeCooldown - dt);
        glm::vec3 lv = from(bi.GetLinearVelocity(id));
        float hSpeed = std::hypot(lv.x, lv.z);
        if (!prevInWater && lv.y < -0.4f) {
          rit->second.splash(center.x, center.z,
                             std::clamp(-lv.y * 0.16f, 0.15f, 0.75f),
                             std::clamp(std::max(half.x, half.z) * 1.4f, 0.55f, 2.2f));
          m.wakeCooldown = 0.08f;
        } else if (hSpeed > 0.25f && m.wakeCooldown <= 0.f) {
          rit->second.splash(center.x, center.z,
                             std::clamp(hSpeed * 0.04f, 0.04f, 0.22f),
                             std::clamp(std::max(half.x, half.z) * 1.1f, 0.45f, 1.6f));
          m.wakeCooldown = 0.10f;
        }
      }
    }
  }

  // Update tiled navmesh obstacles (budgeted) and crowd steering (zero cost when empty).
  p->navigation.updateObstacles(dt);
  p->navigation.stepCrowd(dt);
  if (!p->crowdBindings.empty()) {
    for (const auto &[e, agentId] : p->crowdBindings) {
      if (e == playerEntity)
        continue;
      if (!reg.valid(e) || reg.all_of<PendingDestroy>(e) ||
          !reg.all_of<Identity, Transform>(e) || !reg.get<Identity>(e).enabled)
        continue;
      if (auto *ride = reg.try_get<RiderPose>(e);
          ride && p->vehicles.contains(ride->vehicle))
        continue;
      if (!p->characters.contains(e))
        continue;
      const CrowdAgentState st = p->navigation.agentState(agentId);
      if (!st.active)
        continue;
      const glm::vec3 worldVel(st.vel.x, 0.f, st.vel.z);
      if (!st.hasTarget && glm::dot(worldVel, worldVel) <= 1e-4f)
        continue;
      auto &tr = reg.get<Transform>(e);
      auto &m = ensureMotion(reg, e);
      const glm::vec3 localVel =
          glm::inverse(orientation(tr.angles.y, 0.f)) * worldVel;
      m.drive = {localVel.x, m.scriptedMove ? m.drive.y : 0.f, -localVel.z};
      m.scriptedMove = true;
    }
  }

  // Step every active CharacterVirtual controller (player + NPCs) in one Jolt world.
  for (auto &[e, chVirt] : p->characters) {
    if (!chVirt || !reg.valid(e) || reg.all_of<PendingDestroy>(e))
      continue;
    auto *id = reg.try_get<Identity>(e);
    if (!id || !id->enabled)
      continue;
    // A seated character must not push the chassis through its own
    // CharacterVirtual contact solver. Resolve its pose after Jolt instead.
    if (auto *ride = reg.try_get<RiderPose>(e); ride && p->vehicles.contains(ride->vehicle))
      continue;
    ensureMotion(reg, e).ridingVehicle = entt::null;
    p->controller(*chVirt, dt, reg, e, a, yaw,
                  e == playerEntity && !anyPlayerVehicle, waters, &waterState);
    if (auto bit = p->crowdBindings.find(e); bit != p->crowdBindings.end()) {
      if (e != playerEntity) {
        const CrowdAgentState st = p->navigation.agentState(bit->second);
        if (st.active) {
          const auto &pos = reg.get<Transform>(e).position;
          const double dx = pos.x - st.pos.x;
          const double dz = pos.z - st.pos.z;
          if (dx * dx + dz * dz > 0.75 * 0.75)
            p->navigation.syncAgentPosition(bit->second, pos);
        }
      }
    }
  }
  // Advance interactive ripple grids and lazy dye mixing grids.
  for (auto &[_, grid] : waterState.ripples)
    grid.step(dt);
  if (!waterState.dyes.empty()) {
    for (auto it = waterState.dyes.begin(); it != waterState.dyes.end();) {
      bool alive = false;
      glm::vec2 flowVel(0.f);
      float decay = 0.025f;
      for (const auto &[we, ws, _] : waters) {
        if (we == it->first) {
          alive = true;
          float fl = glm::length(ws->flowDir);
          if (fl > 1e-5f)
            flowVel = (ws->flowDir / fl) * ws->flowSpeed;
          decay = ws->dyeDecay;
          break;
        }
      }
      if (!alive) {
        it = waterState.dyes.erase(it);
      } else {
        it->second.step(dt, flowVel, decay);
        ++it;
      }
    }
  }
  // Step CPU multi-species PBF FluidSystem (zero cost when no emitters & no particles).
  auto *fluidState = reg.ctx().find<FluidSimState>();
  bool hasFluidEmitters = false;
  for (auto e : reg.view<Identity, Transform, FluidEmitter>(entt::exclude<PendingDestroy>)) {
    if (reg.get<Identity>(e).enabled && reg.get<FluidEmitter>(e).enabled) {
      hasFluidEmitters = true;
      break;
    }
  }
  if (hasFluidEmitters && !fluidState)
    fluidState = &reg.ctx().emplace<FluidSimState>();
  if (fluidState && (hasFluidEmitters || fluidState->system.activeCount() > 0)) {
    fluidState->feeds.clear();
    for (auto e : reg.view<Identity, Transform, FluidEmitter>(entt::exclude<PendingDestroy>)) {
      const auto &id = reg.get<Identity>(e);
      const auto &em = reg.get<FluidEmitter>(e);
      if (!id.enabled)
        continue;
      const auto &tr = reg.get<Transform>(e);
      FluidEmitterFeed feed{};
      feed.id = uint64_t(entt::to_integral(e)) + 0x9e3779b97f4a7c15ULL;
      feed.worldPos = tr.position;
      feed.worldRot = glm::quat(glm::radians(tr.angles));
      feed.emitter = em;
      fluidState->feeds.push_back(feed);
    }
    FluidCallbacks fcb{};
    fcb.collideSphere = [this](glm::dvec3 c, float r) {
      return collideSphere(c, r);
    };
    if (!waters.empty()) {
      fcb.queryWater = [&](double wx, double wz) -> FluidWaterQuery {
        FluidWaterQuery q{};
        double bestY = -1e30;
        for (const auto &[we, ws, wpos] : waters) {
          WaterSurface eff = *ws;
          const auto &wtr = reg.get<Transform>(we);
          eff.size *= glm::vec2(wtr.scale.x, wtr.scale.z);
          if (!pointInsideWater(eff, wpos, wx, wz))
            continue;
          double wy = sampleWaterHeight(eff, wpos, wx, wz, waterState.simTime).height;
          if (wy > bestY) {
            bestY = wy;
            q.inside = true;
            q.waterId = static_cast<uint64_t>(entt::to_integral(we));
            q.surfaceY = wy;
            float fl = glm::length(ws->flowDir);
            q.flowVel = fl > 1e-5f ? (ws->flowDir / fl) * ws->flowSpeed : glm::vec2(0.f);
            q.drag = ws->drag;
          }
        }
        return q;
      };
      fcb.splashWater = [&](uint64_t wid, double wx, double wz, float str, float rad) {
        auto we = static_cast<entt::entity>(static_cast<uint32_t>(wid));
        for (const auto &[e, ws, wpos] : waters) {
          if (e == we && ws->ripplesEnabled) {
            auto &grid = waterState.ripples[e];
            grid.setWorldSize(std::max(4.f, ws->rippleRadius * 2.f));
            grid.recenter(wx, wz);
            grid.splash(wx, wz, str, rad);
            break;
          }
        }
      };
      fcb.addWaterDye = [&](uint64_t wid, double wx, double wz, glm::vec3 col,
                            float str, float rad) {
        auto we = static_cast<entt::entity>(static_cast<uint32_t>(wid));
        for (const auto &[e, ws, wpos] : waters) {
          if (e == we) {
            auto &dye = waterState.dyes[e];
            const auto &wtr = reg.get<Transform>(e);
            float wsSize = std::max(ws->size.x * wtr.scale.x, ws->size.y * wtr.scale.z);
            dye.configure({wpos.x, wpos.z}, wsSize);
            dye.addDye(wx, wz, col, str, rad);
            break;
          }
        }
      };
    }
    fluidState->system.step(dt, fluidState->feeds, fcb);
  }
  // Step CPU general ParticleSystem V1 (zero cost when no emitters & no particles).
  auto *particleState = reg.ctx().find<ParticleSimState>();
  bool hasParticleEmitters = false;
  for (auto e : reg.view<Identity, Transform, ParticleEmitter>(entt::exclude<PendingDestroy>)) {
    if (reg.get<Identity>(e).enabled && reg.get<ParticleEmitter>(e).enabled) {
      hasParticleEmitters = true;
      break;
    }
  }
  if (hasParticleEmitters && !particleState)
    particleState = &reg.ctx().emplace<ParticleSimState>();
  if (particleState && (hasParticleEmitters || particleState->system.activeCount() > 0)) {
    particleState->feeds.clear();
    bool needsWorldCol = false;
    for (auto e : reg.view<Identity, Transform, ParticleEmitter>(entt::exclude<PendingDestroy>)) {
      const auto &id = reg.get<Identity>(e);
      const auto &em = reg.get<ParticleEmitter>(e);
      if (!id.enabled)
        continue;
      const auto &tr = reg.get<Transform>(e);
      ParticleEmitterFeed feed{};
      feed.id = uint64_t(entt::to_integral(e)) + 0xD6E8FEB86659FD93ULL;
      feed.worldPos = tr.position;
      feed.worldRot = glm::quat(glm::radians(tr.angles));
      feed.emitter = em;
      if (em.worldCollision)
        needsWorldCol = true;
      if (em.shape == ParticleShape::MeshSurface) {
        auto fnvMix = [](uint64_t h, const void *data, size_t n) {
          const auto *b = static_cast<const uint8_t *>(data);
          for (size_t i = 0; i < n; ++i) {
            h ^= b[i];
            h *= 1099511628211ULL;
          }
          return h;
        };
        auto loadCpuMeshes = [&](const fs::path &src)
            -> std::shared_ptr<const std::vector<MeshData>> {
          std::string key = utf(src);
          if (auto it = particleState->meshCpuCache.find(key);
              it != particleState->meshCpuCache.end())
            return it->second;
          std::shared_ptr<const std::vector<MeshData>> loaded;
          try {
            std::error_code ec;
            if (!src.empty() && fs::is_regular_file(src, ec))
              loaded = std::make_shared<const std::vector<MeshData>>(loadGltf(src));
          } catch (...) {
            loaded.reset();
          }
          particleState->meshCpuCache.emplace(std::move(key), loaded);
          return loaded;
        };
        auto makeWorldMat = [](const Transform &t) {
          glm::dmat4 m(1.0);
          m = glm::translate(m, t.position);
          m *= glm::mat4_cast(glm::dquat(glm::radians(glm::dvec3(t.angles))));
          m = glm::scale(m, glm::dvec3(t.scale));
          return m;
        };

        // Pick target AssetRef entity: explicit targetEntity GUID/name, else self, else auto-scan scene
        entt::entity explicitEnt = entt::null;
        if (!em.targetEntity.empty()) {
          for (auto cand : reg.view<Identity, Transform, AssetRef>(entt::exclude<PendingDestroy>)) {
            const auto &cid = reg.get<Identity>(cand);
            if (cid.guid == em.targetEntity || cid.name == em.targetEntity) {
              explicitEnt = cand;
              break;
            }
          }
        } else if (auto *selfAsset = reg.try_get<AssetRef>(e);
                   selfAsset && !selfAsset->source.empty()) {
          explicitEnt = e;
        }

        const glm::dvec3 boxCenter =
            tr.position + glm::dvec3(feed.worldRot * em.localOffset);
        uint64_t sig = 14695981039346656037ULL;
        sig = fnvMix(sig, em.targetEntity.data(), em.targetEntity.size());
        sig = fnvMix(sig, &em.surfaceFilter, sizeof(em.surfaceFilter));
        sig = fnvMix(sig, &em.shapeSize, sizeof(em.shapeSize));
        sig = fnvMix(sig, &em.localOffset, sizeof(em.localOffset));
        sig = fnvMix(sig, &tr.position, sizeof(tr.position));
        sig = fnvMix(sig, &tr.angles, sizeof(tr.angles));
        if (explicitEnt != entt::null) {
          const auto &atr = reg.get<Transform>(explicitEnt);
          const std::string srcKey = utf(reg.get<AssetRef>(explicitEnt).source);
          sig = fnvMix(sig, srcKey.data(), srcKey.size());
          sig = fnvMix(sig, &atr.position, sizeof(atr.position));
          sig = fnvMix(sig, &atr.angles, sizeof(atr.angles));
          sig = fnvMix(sig, &atr.scale, sizeof(atr.scale));
        }

        if (!particleState->system.hasSurfaceCache(feed.id, sig)) {
          std::vector<ParticleSurfaceSample> samples;
          if (explicitEnt != entt::null) {
            const auto &asset = reg.get<AssetRef>(explicitEnt);
            const auto &atr = reg.get<Transform>(explicitEnt);
            if (auto meshes = loadCpuMeshes(asset.source)) {
              samples = sampleMeshSurface(*meshes, makeWorldMat(atr), boxCenter,
                                          tr.position, em.shapeSize,
                                          em.surfaceFilter, 4096);
            }
          } else {
            // Auto-scan enabled AssetRef entities until one has triangles inside the emitter box
            for (auto cand : reg.view<Identity, Transform, AssetRef>(entt::exclude<PendingDestroy>)) {
              if (!reg.get<Identity>(cand).enabled)
                continue;
              const auto &asset = reg.get<AssetRef>(cand);
              if (asset.source.empty())
                continue;
              const auto &atr = reg.get<Transform>(cand);
              if (auto meshes = loadCpuMeshes(asset.source)) {
                samples = sampleMeshSurface(*meshes, makeWorldMat(atr), boxCenter,
                                            tr.position, em.shapeSize,
                                            em.surfaceFilter, 4096);
                if (!samples.empty())
                  break;
              }
            }
          }
          particleState->system.setSurfaceSamples(feed.id, sig, std::move(samples));
        }
      }
      particleState->feeds.push_back(std::move(feed));
    }
    ParticleCallbacks pcb{};
    if (needsWorldCol) {
      pcb.collideSphere = [this](glm::dvec3 c, float r) -> ParticleWorldCollision {
        auto h = collideSphere(c, r);
        return {h.hit, h.pushPos, h.normal, h.velocity};
      };
    }
    particleState->system.step(dt, particleState->feeds, pcb);
  }
  // Short suspension travel and fast limb contacts need smaller time steps.
  const bool activeDoll = std::any_of(p->dolls.begin(), p->dolls.end(),
      [](const auto &item) { return item.second.body->IsActive(); });
  const int substeps = (activeDoll || !reg.view<RiderPose>().empty()) &&
                       dt > 1.f / 100.f ? 2 : 1;
  p->lastStepDt = dt;
  if (p->system.Update(dt, substeps, &p->arena, &p->jobs) !=
      JPH::EPhysicsUpdateError::None)
    throw std::runtime_error("Jolt simulation capacity exceeded");
  for (auto &[e,doll]:p->dolls) {
    doll.sync(p->system,reg.get<Transform>(e));
    ensureMotion(reg,e).velocity=from(bi.GetLinearVelocity(doll.body->GetBodyID(0)));
  }
  p->stepCount++;
  const float totalMs = std::chrono::duration<float, std::milli>(
                            std::chrono::steady_clock::now() - physStart)
                            .count();
  const float fMs = fluidState ? fluidState->system.stats().stepMs : 0.f;
  const float ptMs = particleState ? particleState->system.stats().stepMs : 0.f;
  p->lastStepMs = std::max(0.f, totalMs - fMs - ptMs);

  auto isSensor = [&](entt::entity e) {
    auto *pb = reg.try_get<PhysicsBody>(e);
    return pb && pb->trigger;
  };
  auto contact = [&](entt::entity a, entt::entity b) {
    if (a == b || !reg.valid(a) || !reg.valid(b))
      return;
    bool sensor = isSensor(a) || isSensor(b);
    ensureMotion(reg, a).contacts[b] = sensor;
    ensureMotion(reg, b).contacts[a] = sensor;
  };
  {
    std::lock_guard lock(p->contacts.guard);
    for (auto &[a, b] : p->contacts.pairs) {
      auto ia = p->owners.find(a), ib = p->owners.find(b);
      if (ia != p->owners.end() && ib != p->owners.end())
        contact(ia->second, ib->second);
    }
  }
  for (auto &[chEnt, chVirt] : p->characters) {
    if (!chVirt || !reg.valid(chEnt) || reg.all_of<PendingDestroy>(chEnt))
      continue;
    if (auto *ride = reg.try_get<RiderPose>(chEnt); ride && p->vehicles.contains(ride->vehicle))
      continue;
    for (auto &c : chVirt->GetActiveContacts()) {
      if (!(c.mHadCollision || (c.mIsSensorB && c.mDistance <= 0)))
        continue;
      if (!c.mBodyB.IsInvalid()) {
        auto ib = p->owners.find(c.mBodyB.GetIndexAndSequenceNumber());
        if (ib != p->owners.end())
          contact(chEnt, ib->second);
      } else if (!c.mCharacterIDB.IsInvalid()) {
        auto ic = p->charOwners.find(c.mCharacterIDB.GetValue());
        if (ic != p->charOwners.end() && ic->second != chEnt)
          contact(chEnt, ic->second);
      }
    }
  }
  for (auto &[e, id] : p->bodies) {
    if (id.IsInvalid() || !reg.valid(e) || reg.all_of<PendingDestroy>(e))
      continue;
    auto *tr = reg.try_get<Transform>(e);
    if (!tr)
      continue;
    if (p->vehicles.contains(e)) {
      auto r = bi.GetRotation(id);
      glm::quat q(r.GetW(), r.GetX(), r.GetY(), r.GetZ());
      tr->position = fromR(bi.GetPosition(id));
      tr->angles = glm::degrees(glm::eulerAngles(q));
      ensureMotion(reg, e).velocity = from(bi.GetLinearVelocity(id));
      continue;
    }
    auto *pb = reg.try_get<PhysicsBody>(e);
    if (!pb || pb->type != Body::Dynamic)
      continue;
    auto r = bi.GetRotation(id);
    glm::quat q(r.GetW(), r.GetX(), r.GetY(), r.GetZ());
    tr->position =
        fromR(bi.GetPosition(id)) - glm::dvec3(q * (pb->offset * tr->scale));
    tr->angles = glm::degrees(glm::eulerAngles(q));
    ensureMotion(reg, e).velocity = from(bi.GetLinearVelocity(id));
  }

  // Use the same two simulation samples for the rider and vehicle.
  // Mount/dismount can supply an animated world-space pose instead.
  for (auto e : reg.view<RiderPose, Transform, Identity>(entt::exclude<PendingDestroy>)) {
    const auto &ride = reg.get<RiderPose>(e);
    auto vehicle = p->vehicles.find(ride.vehicle);
    auto character = p->characters.find(e);
    if (vehicle == p->vehicles.end() || character == p->characters.end() ||
        !reg.get<Identity>(e).enabled)
      continue;
    const auto id = p->bodies.at(ride.vehicle);
    const auto r = bi.GetRotation(id);
    const glm::quat q(r.GetW(), r.GetX(), r.GetY(), r.GetZ());
    auto &tr = reg.get<Transform>(e);
    const auto dir = q * vehicle->second.localForward;
    const float headingYaw = glm::degrees(std::atan2(dir.x, dir.z));
    tr.position = ride.worldSpace ? ride.position :
        fromR(bi.GetPosition(id)) + glm::dquat(q) * ride.position;
    if (ride.worldSpace) {
      tr.angles = {0.f, ride.yaw, 0.f};
    } else {
      const glm::vec3 &lf = vehicle->second.localForward;
      const float fwdYaw = std::atan2(lf.x, lf.z);
      const glm::quat riderQ =
          q * glm::angleAxis(fwdYaw, glm::vec3(0.f, 1.f, 0.f));
      tr.angles = glm::degrees(glm::eulerAngles(riderQ));
    }
    if (e == playerEntity)
      yaw = ride.worldSpace ? ride.yaw : headingYaw;
    auto &motion = ensureMotion(reg, e);
    motion.velocity = ride.worldSpace ? glm::vec3(0.f) : from(bi.GetLinearVelocity(id));
    motion.ridingVehicle = ride.worldSpace ? entt::null : ride.vehicle;
    motion.grounded = motion.inWater = motion.teleport = motion.scriptedMove = false;
    motion.hasRootMotion = motion.hasRootYaw = false;
    motion.rootMotionDeltaWorld = {};
    motion.rootMotionYawDelta = motion.submergedDepth = 0.f;
    character->second->SetPosition(rvec(tr.position));
    character->second->SetLinearVelocity(JPH::Vec3::sZero());
  }
  reg.clear<RiderPose>();

  // Update VehicleTelemetry, sync visual wheel entities, and inject water wakes.
  if (vehState) {
    for (auto &[e, ve] : p->vehicles) {
      if (!ve.constraint || !reg.valid(e) || reg.all_of<PendingDestroy>(e))
        continue;
      auto *veh = reg.try_get<Vehicle>(e);
      auto *tr = reg.try_get<Transform>(e);
      auto bit = p->bodies.find(e);
      if (!veh || !tr || bit == p->bodies.end() || bit->second.IsInvalid())
        continue;
      const JPH::BodyID bid = bit->second;
      auto r = bi.GetRotation(bid);
      const glm::quat bodyQ(r.GetW(), r.GetX(), r.GetY(), r.GetZ());
      const glm::dvec3 bodyPos = tr->position;
      const glm::vec3 linVel = from(bi.GetLinearVelocity(bid));
      const glm::vec3 worldFwd = bodyQ * ve.localForward;
      const glm::vec3 scl = glm::max(tr->scale, glm::vec3(0.01f));
      const glm::vec3 rollAxis =
          glm::normalize(glm::cross(glm::vec3(0.f, 1.f, 0.f), ve.localForward));

      auto *wvc = static_cast<JPH::WheeledVehicleController *>(
          ve.constraint->GetController());
      VehicleTelemetry &tel = vehState->telemetry[e];
      tel.active = true;
      tel.speed = glm::length(linVel);
      tel.speedKmh = tel.speed * 3.6f;
      tel.forwardSpeed = glm::dot(linVel, worldFwd);
      tel.rpm = wvc ? wvc->GetEngine().GetCurrentRPM() : 0.f;
      tel.gear = wvc ? wvc->GetTransmission().GetCurrentGear() : 0;
      tel.throttle = wvc ? wvc->GetForwardInput() : 0.f;
      tel.steer = wvc ? wvc->GetRightInput() : 0.f;
      tel.brake = wvc ? wvc->GetBrakeInput() : 0.f;
      tel.handBrake = wvc ? wvc->GetHandBrakeInput() : 0.f;
      {
        const glm::vec3 worldUp(0.f, 1.f, 0.f);
        const glm::vec3 fwdUnit = glm::length(worldFwd) > 1e-5f
                                      ? glm::normalize(worldFwd)
                                      : glm::vec3(0.f, 0.f, 1.f);
        const glm::vec3 upW = bodyQ * worldUp;
        glm::vec3 localRight = glm::cross(ve.localForward, worldUp);
        const float lrLen = glm::length(localRight);
        localRight = (lrLen > 1e-4f) ? (localRight / lrLen) : glm::vec3(-1.f, 0.f, 0.f);
        glm::vec3 rightHoriz = glm::cross(fwdUnit, worldUp);
        if (glm::length(rightHoriz) > 1e-4f)
          rightHoriz = glm::normalize(rightHoriz);
        else
          rightHoriz = glm::normalize(bodyQ * localRight);
        glm::vec3 upPerp = worldUp - fwdUnit * glm::dot(worldUp, fwdUnit);
        if (glm::length(upPerp) > 1e-4f)
          upPerp = glm::normalize(upPerp);
        else
          upPerp = upW;
        tel.pitch = glm::degrees(std::asin(std::clamp(fwdUnit.y, -1.f, 1.f)));
        tel.roll = glm::degrees(
            std::atan2(glm::dot(upW, rightHoriz), glm::dot(upW, upPerp)));
        tel.yaw = glm::degrees(std::atan2(fwdUnit.x, fwdUnit.z));
      }
      tel.groundedWheels = 0;

      const auto &jWheels = ve.constraint->GetWheels();
      tel.wheels.resize(jWheels.size());
      for (size_t wi = 0; wi < jWheels.size(); ++wi) {
        const auto *w = static_cast<const JPH::WheelWV *>(jWheels[wi]);
        const auto *ws = w->GetSettings();
        auto &wt = tel.wheels[wi];
        wt.grounded = w->HasContact();
        if (wt.grounded)
          tel.groundedWheels++;
        wt.suspensionLength = w->GetSuspensionLength();
        const float span =
            std::max(0.001f, ws->mSuspensionMaxLength - ws->mSuspensionMinLength);
        wt.compression = std::clamp(
            (ws->mSuspensionMaxLength - wt.suspensionLength) / span, 0.f, 1.f);
        wt.steerAngleDeg = glm::degrees(w->GetSteerAngle());
        wt.rotationAngleDeg = glm::degrees(w->GetRotationAngle());
        wt.angularVelocity = w->GetAngularVelocity();
        wt.longitudinalSlip = w->mLongitudinalSlip;
        wt.lateralSlip = w->mLateralSlip;

        glm::vec3 localWheelPos =
            from(ws->mPosition) +
            from(ws->mSuspensionDirection) * wt.suspensionLength;
        wt.worldPosition = bodyPos + glm::dvec3(bodyQ * localWheelPos);
        glm::quat steerQ = glm::angleAxis(w->GetSteerAngle(), glm::vec3(0.f, 1.f, 0.f));
        glm::quat spinQ = glm::angleAxis(w->GetRotationAngle(), rollAxis);
        glm::quat visOff = (wi < ve.wheelVisOffsets.size())
                               ? glm::quat(glm::radians(ve.wheelVisOffsets[wi]))
                               : glm::quat(1.f, 0.f, 0.f, 0.f);
        wt.worldRotation = bodyQ * steerQ * spinQ * visOff;
        if (wt.grounded) {
          wt.contactPosition = fromR(w->GetContactPosition());
          wt.contactNormal = from(w->GetContactNormal());
        } else {
          wt.contactPosition = wt.worldPosition -
                               glm::dvec3(bodyQ * glm::vec3(0.f, ws->mRadius, 0.f));
          wt.contactNormal = {0.f, 1.f, 0.f};
        }

        // Sync optional visual wheel entity transform automatically.
        if (wi < ve.wheelVisuals.size()) {
          entt::entity visE = ve.wheelVisuals[wi];
          if ((visE == entt::null || !reg.valid(visE)) && wi < veh->wheels.size() &&
              !veh->wheels[wi].visualEntity.empty()) {
            visE = p->resolveVisualEntity(reg, veh->wheels[wi].visualEntity, e);
            ve.wheelVisuals[wi] = visE;
          }
          if (visE != entt::null && reg.valid(visE) &&
              !reg.all_of<PendingDestroy>(visE)) {
            if (auto *vtr = reg.try_get<Transform>(visE)) {
              vtr->position = wt.worldPosition;
              vtr->angles = glm::degrees(glm::eulerAngles(wt.worldRotation));
              vehState->syncedVisuals.insert(visE);
            }
          }
        }
      }

      // Optional WaterSurface splash & drag when driving through water.
      if (!waters.empty()) {
        for (const auto &[we, ws, wpos] : waters) {
          if (!pointInsideWater(*ws, wpos, bodyPos.x, bodyPos.z))
            continue;
          double wy =
              sampleWaterHeight(*ws, wpos, bodyPos.x, bodyPos.z, waterState.simTime)
                  .height;
          if (wy > bodyPos.y) {
            float sub = std::clamp(
                float((wy - bodyPos.y) / std::max(0.4f, veh->chassisSize.y * scl.y)),
                0.f, 1.f);
            float damp = std::exp(-ws->drag * 0.45f * sub * dt);
            bi.SetLinearVelocity(bid, bi.GetLinearVelocity(bid) * damp);
            if (ws->ripplesEnabled && tel.speed > 0.5f) {
              auto rit = waterState.ripples.find(we);
              if (rit != waterState.ripples.end()) {
                auto &m = ensureMotion(reg, e);
                m.wakeCooldown = std::max(0.f, m.wakeCooldown - dt);
                if (m.wakeCooldown <= 0.f) {
                  rit->second.splash(bodyPos.x, bodyPos.z,
                                     std::clamp(tel.speed * 0.045f, 0.08f, 0.45f),
                                     std::clamp(veh->chassisSize.x * 0.7f, 0.7f, 2.0f));
                  m.wakeCooldown = 0.08f;
                }
              }
            }
            break;
          }
        }
      }
    }
  }
}
PhysicsStats Physics::stats() const {
  PhysicsStats s;
  s.characters = p->characters.size();
  for (auto &[_,doll]:p->dolls) s.dynamicBodies+=doll.body->GetBodyCount();
  s.steps = p->stepCount;
  s.stepMs = p->lastStepMs;
  auto &bi = p->system.GetBodyInterface();
  for (const auto &[e, id] : p->bodies) {
    if (id.IsInvalid())
      continue;
    if (bi.GetMotionType(id) == JPH::EMotionType::Dynamic)
      s.dynamicBodies++;
    else
      s.staticBodies++;
  }
  std::lock_guard lock(p->contacts.guard);
  s.activeContacts = p->contacts.pairs.size();
  return s;
}
bool Physics::bakeProbeVolume(ProbeVolumeData &outData,
                              ProbeVolumeStats &outStats,
                              const glm::vec3 &sunDir,
                              const glm::vec3 &sunColor, float cellSize,
                              int raysPerProbe) const {
  outData = {};
  outStats = {};
  const auto t0 = std::chrono::steady_clock::now();

  glm::dvec3 bmin(1e30), bmax(-1e30);
  bool hasBounds = false;
  for (const auto &[e, id] : p->bodies) {
    if (id.IsInvalid())
      continue;
    JPH::BodyLockRead lock(p->system.GetBodyLockInterface(), id);
    if (!lock.Succeeded())
      continue;
    const JPH::Body &body = lock.GetBody();
    if (!body.IsStatic() || body.IsSensor())
      continue;
    const JPH::AABox box = body.GetWorldSpaceBounds();
    const glm::dvec3 lo(box.mMin.GetX(), box.mMin.GetY(), box.mMin.GetZ());
    const glm::dvec3 hi(box.mMax.GetX(), box.mMax.GetY(), box.mMax.GetZ());
    const glm::dvec3 ext = hi - lo;
    // Skip giant flat ground colliders when framing the probe grid so probe
    // density focuses on buildings, rooms, and arches (ground still blocks rays).
    if (std::max(ext.x, ext.z) > 120.0)
      continue;
    if (!std::isfinite(lo.x) || !std::isfinite(lo.y) || !std::isfinite(lo.z) ||
        !std::isfinite(hi.x) || !std::isfinite(hi.y) || !std::isfinite(hi.z))
      continue;
    bmin = glm::min(bmin, lo);
    bmax = glm::max(bmax, hi);
    hasBounds = true;
  }
  if (!hasBounds)
    return false;

  const float step =
      std::clamp(std::isfinite(cellSize) ? cellSize : 1.6f, 0.5f, 8.f);
  const double padXZ = std::max(double(step) * 1.25, 2.0);
  const double padYLo = std::max(double(step), 1.5);
  bmin.x -= padXZ;
  bmax.x += padXZ;
  bmin.z -= padXZ;
  bmax.z += padXZ;
  bmin.y -= padYLo;
  bmax.y += 2.5;

  glm::dvec3 size = glm::max(bmax - bmin, glm::dvec3(step));
  const glm::dvec3 rawCenter = (bmin + bmax) * 0.5;
  if (size.x > 96.0) {
    size.x = 96.0;
    bmin.x = rawCenter.x - 48.0;
  }
  if (size.z > 96.0) {
    size.z = 96.0;
    bmin.z = rawCenter.z - 48.0;
  }
  if (size.y > 22.0) {
    size.y = 22.0;
  }
  const glm::dvec3 center = bmin + 0.5 * size;
  const glm::ivec3 dims(
      std::clamp(int(std::ceil(size.x / double(step))), 1, 64),
      std::clamp(int(std::ceil(size.y / double(step))), 1, 32),
      std::clamp(int(std::ceil(size.z / double(step))), 1, 64));
  const glm::dvec3 cell = size / glm::dvec3(dims);
  const size_t total =
      size_t(dims.x) * size_t(dims.y) * size_t(dims.z);
  const int rayCount = std::clamp(raysPerProbe, 16, 128);

  std::vector<glm::vec3> dirs(static_cast<size_t>(rayCount));
  constexpr float kGoldenAngle = 2.39996322972865332f;
  for (int r = 0; r < rayCount; ++r) {
    const float y = 1.f - (2.f * (float(r) + 0.5f) / float(rayCount));
    const float rad = std::sqrt(std::max(0.f, 1.f - y * y));
    const float theta = kGoldenAngle * float(r);
    dirs[size_t(r)] = {std::cos(theta) * rad, y, std::sin(theta) * rad};
  }

  struct StaticRayFilter : JPH::BodyFilter {
    const JPH::BodyInterface &bi;
    explicit StaticRayFilter(const JPH::BodyInterface &b) : bi(b) {}
    bool ShouldCollide(const JPH::BodyID &id) const override {
      return bi.GetMotionType(id) == JPH::EMotionType::Static;
    }
    bool ShouldCollideLocked(const JPH::Body &body) const override {
      return body.IsStatic() && !body.IsSensor();
    }
  };
  StaticRayFilter filter(p->system.GetBodyInterfaceNoLock());
  const auto &narrow = p->system.GetNarrowPhaseQuery();

  const float sunLen = glm::length(sunDir);
  const glm::vec3 nSunDir =
      (std::isfinite(sunLen) && sunLen > 1e-5f) ? sunDir / sunLen
                                                : glm::vec3(0.f, 1.f, 0.f);
  const glm::vec3 safeSunColor = glm::max(
      glm::vec3(std::isfinite(sunColor.x) ? sunColor.x : 0.f,
                std::isfinite(sunColor.y) ? sunColor.y : 0.f,
                std::isfinite(sunColor.z) ? sunColor.z : 0.f),
      glm::vec3(0.f));
  const bool hasSun =
      safeSunColor.r > 1e-4f || safeSunColor.g > 1e-4f || safeSunColor.b > 1e-4f;
  constexpr float kMaxDist = 40.f;
  // Chebyshev is only queried within the probe's adjacent cell, so clamp
  // depth moments tightly to ~1.15 cell diagonals (max 6 m) to prevent grazing
  // sky misses from inflating variance and blinding thin-wall occlusion.
  const float cellDiag = float(glm::length(cell));
  const float kDepthMaxDist = std::clamp(cellDiag * 1.15f, 1.5f, 6.0f);
  constexpr float kSunDist = 60.f;
  const int kOctRes =
      (dims.x * 10 <= 16384 && dims.y * dims.z * 10 <= 16384) ? 8 : 4;
  constexpr int kMaxOctBins = 64;
  const int octBins = kOctRes * kOctRes;
  constexpr glm::vec3 kBounceAlbedo(0.45f, 0.42f, 0.38f);
  const float bounceScale = 0.40f / float(rayCount);

  auto octEncode = [](const glm::vec3 &d) -> glm::vec2 {
    const float s = std::abs(d.x) + std::abs(d.y) + std::abs(d.z);
    glm::vec2 p = s > 1e-6f ? glm::vec2(d.x, d.y) / s : glm::vec2(0.f);
    if (d.z < 0.f) {
      const float sx = p.x >= 0.f ? 1.f : -1.f;
      const float sy = p.y >= 0.f ? 1.f : -1.f;
      const float nx = (1.f - std::abs(p.y)) * sx;
      const float ny = (1.f - std::abs(p.x)) * sy;
      p = {nx, ny};
    }
    return p * 0.5f + 0.5f;
  };
  auto octDecode = [](const glm::vec2 &uv) -> glm::vec3 {
    const glm::vec2 p = uv * 2.f - 1.f;
    glm::vec3 d(p.x, p.y, 1.f - std::abs(p.x) - std::abs(p.y));
    if (d.z < 0.f) {
      const float sx = d.x >= 0.f ? 1.f : -1.f;
      const float sy = d.y >= 0.f ? 1.f : -1.f;
      const float nx = (1.f - std::abs(d.y)) * sx;
      const float ny = (1.f - std::abs(d.x)) * sy;
      d.x = nx;
      d.y = ny;
    }
    return glm::normalize(d);
  };
  std::array<std::array<glm::vec3, 4>, kMaxOctBins> octSubDirs{};
  std::array<glm::vec3, kMaxOctBins> octCenterDirs{};
  for (int oy = 0; oy < kOctRes; ++oy) {
    for (int ox = 0; ox < kOctRes; ++ox) {
      const size_t bi = size_t(oy * kOctRes + ox);
      octCenterDirs[bi] = octDecode(
          {(float(ox) + 0.5f) / float(kOctRes),
           (float(oy) + 0.5f) / float(kOctRes)});
      static constexpr float kSubOff[4][2] = {
          {0.25f, 0.25f}, {0.75f, 0.25f}, {0.25f, 0.75f}, {0.75f, 0.75f}};
      for (int s = 0; s < 4; ++s) {
        octSubDirs[bi][size_t(s)] = octDecode(
            {(float(ox) + kSubOff[s][0]) / float(kOctRes),
             (float(oy) + kSubOff[s][1]) / float(kOctRes)});
      }
    }
  }

  std::vector<glm::vec4> texels(total, glm::vec4(0.f, 0.f, 0.f, 0.f));
  std::vector<glm::vec2> depthMoments(total * size_t(octBins),
                                      glm::vec2(-1.f, 0.f));
  std::vector<uint8_t> valid(total, 0);

  auto bakeRange = [&](size_t beginIdx, size_t endIdx) {
    for (size_t idx = beginIdx; idx < endIdx; ++idx) {
      const int ix = int(idx % size_t(dims.x));
      const int iy = int((idx / size_t(dims.x)) % size_t(dims.y));
      const int iz = int(idx / (size_t(dims.x) * size_t(dims.y)));
      const glm::dvec3 pos =
          bmin + (glm::dvec3(ix, iy, iz) + 0.5) * cell;
      const JPH::RVec3 origin = rvec(pos);

      int skyCandidates = 0;
      int skyHits = 0;
      int veryCloseHits = 0;
      float minHitDist = kMaxDist;
      glm::vec3 bounceSum(0.f);

      for (int r = 0; r < rayCount; ++r) {
        const glm::vec3 &dir = dirs[size_t(r)];
        const bool isUpper = (dir.y > 0.f);
        if (isUpper)
          ++skyCandidates;

        JPH::RRayCast ray(origin, vec(dir * kMaxDist));
        JPH::RayCastResult hit;
        if (narrow.CastRay(ray, hit, {}, {}, filter)) {
          const float hitDist = kMaxDist * hit.mFraction;
          minHitDist = std::min(minHitDist, hitDist);
          if (hitDist < 0.08f)
            ++veryCloseHits;
          if (hasSun && hitDist >= 0.05f) {
            const JPH::RVec3 hitPos = ray.GetPointOnRay(hit.mFraction);
            glm::vec3 hitN(0.f, 1.f, 0.f);
            bool locked = false;
            {
              JPH::BodyLockRead lock(p->system.GetBodyLockInterface(),
                                     hit.mBodyID);
              if (lock.Succeeded()) {
                hitN = from(lock.GetBody().GetWorldSpaceSurfaceNormal(
                    hit.mSubShapeID2, hitPos));
                locked = true;
              }
            }
            if (locked) {
              const float nLen2 = glm::dot(hitN, hitN);
              if (nLen2 > 1e-8f) {
                hitN *= 1.f / std::sqrt(nLen2);
                // Handle back-facing triangle mesh colliders cleanly.
                if (glm::dot(hitN, -dir) < 0.f)
                  hitN = -hitN;
                const float ndl = glm::dot(hitN, nSunDir);
                if (ndl > 0.02f) {
                  JPH::RRayCast sunRay(
                      hitPos + JPH::RVec3(double(hitN.x) * 0.08,
                                          double(hitN.y) * 0.08,
                                          double(hitN.z) * 0.08),
                      vec(nSunDir * kSunDist));
                  JPH::RayCastResult sunHit;
                  if (!narrow.CastRay(sunRay, sunHit, {}, {}, filter)) {
                    bounceSum += safeSunColor * ndl * kBounceAlbedo;
                  }
                }
              }
            }
          }
        } else if (isUpper) {
          ++skyHits;
        }
      }

      const bool isValid = (veryCloseHits < (rayCount * 3) / 4);
      if (!isValid) {
        // Leave embedded solid probes invalid (meanDist = -1) so the shader's
        // 8-corner DDGI gather skips them instead of bleeding light across walls.
        texels[idx] = glm::vec4(0.f, 0.f, 0.f, 0.f);
        valid[idx] = 0u;
        continue;
      }

      // Adaptive 2x2 sub-rays: probes near geometry always get 2x2 sub-rays
      // per octahedral bin; open-sky probes shoot 1 center ray and only refine
      // a bin to 2x2 sub-rays if that ray unexpectedly hits within kDepthMaxDist.
      const bool probeNearGeo = (minHitDist < kDepthMaxDist * 1.35f);
      const size_t momentBase = idx * size_t(octBins);
      auto fillSubRays = [&](int b) {
        float sumD = 0.f, sumD2 = 0.f;
        float minD = kDepthMaxDist, maxD = 0.f;
        for (int s = 0; s < 4; ++s) {
          JPH::RRayCast sRay(
              origin, vec(octSubDirs[size_t(b)][size_t(s)] * kDepthMaxDist));
          JPH::RayCastResult sHit;
          const float d = narrow.CastRay(sRay, sHit, {}, {}, filter)
                              ? (kDepthMaxDist * sHit.mFraction)
                              : kDepthMaxDist;
          sumD += d;
          sumD2 += d * d;
          minD = std::min(minD, d);
          maxD = std::max(maxD, d);
        }
        float meanD = sumD * 0.25f;
        float meanD2 = sumD2 * 0.25f;
        // Conservative thin-corner guard: when a bin straddles a close wall
        // edge and open space behind it, bias moments toward the occluder so
        // one sky-missing sub-ray cannot blind Chebyshev.
        if (maxD - minD > cellDiag * 0.5f && minD < cellDiag * 0.65f) {
          meanD = minD * 0.75f + meanD * 0.25f;
          const float spread = std::min((meanD - minD) * 0.5f, 0.25f);
          meanD2 = meanD * meanD + spread * spread;
        }
        depthMoments[momentBase + size_t(b)] = {meanD, meanD2};
      };
      for (int b = 0; b < octBins; ++b) {
        if (probeNearGeo) {
          fillSubRays(b);
          continue;
        }
        JPH::RRayCast bRay(origin, vec(octCenterDirs[size_t(b)] * kDepthMaxDist));
        JPH::RayCastResult bHit;
        const bool hitClose = narrow.CastRay(bRay, bHit, {}, {}, filter);
        if (hitClose) {
          fillSubRays(b);
        } else {
          depthMoments[momentBase + size_t(b)] = {
              kDepthMaxDist, kDepthMaxDist * kDepthMaxDist};
        }
      }

      const float skyVis =
          skyCandidates > 0 ? float(skyHits) / float(skyCandidates) : 1.f;
      const glm::vec3 bounce = glm::clamp(bounceSum * bounceScale,
                                          glm::vec3(0.f), glm::vec3(16.f));
      texels[idx] = {bounce, std::clamp(skyVis, 0.f, 1.f)};
      valid[idx] = 1u;
    }
  };

  // Cap CPU usage to at most 2 threads total (calling thread + 1 worker).
  if (total >= 64) {
    const size_t mid = total / 2;
    std::thread worker([&] { bakeRange(mid, total); });
    bakeRange(0, mid);
    worker.join();
  } else {
    bakeRange(0, total);
  }

  int validCount = 0;
  for (uint8_t v : valid)
    validCount += v;

  // Cap depth-moment atlas resolution (including 1-px gutter border per tile)
  // to stay well within GPU 2D texture limits.
  const int tilePitch = kOctRes + 2;
  const int finalOctRes = (dims.y * dims.z * tilePitch <= 16384) ? kOctRes : 4;
  outData.enabled = true;
  outData.center = center;
  outData.size = glm::vec3(size);
  outData.dims = dims;
  outData.bounceStrength = 1.f;
  outData.texels = std::move(texels);
  if (finalOctRes == kOctRes) {
    outData.depthOctRes = kOctRes;
    outData.depthMoments = std::move(depthMoments);
  } else {
    // Downsample 8x8 -> 4x4 conservatively (minimum distance keeps thin walls solid).
    const size_t dstBins = size_t(finalOctRes * finalOctRes);
    std::vector<glm::vec2> ds(total * dstBins, glm::vec2(-1.f, 0.f));
    for (size_t i = 0; i < total; ++i) {
      for (int dy = 0; dy < finalOctRes; ++dy) {
        for (int dx = 0; dx < finalOctRes; ++dx) {
          float minMean = 1e9f;
          float minM2 = 0.f;
          bool anyValid = false;
          for (int sy = 0; sy < 2; ++sy) {
            for (int sx = 0; sx < 2; ++sx) {
              const glm::vec2 &m =
                  depthMoments[i * size_t(octBins) +
                               size_t((dy * 2 + sy) * kOctRes + (dx * 2 + sx))];
              if (m.x < 0.f)
                continue;
              if (!anyValid || m.x < minMean) {
                minMean = m.x;
                minM2 = m.y;
                anyValid = true;
              }
            }
          }
          if (anyValid)
            ds[i * dstBins + size_t(dy * finalOctRes + dx)] = {minMean, minM2};
        }
      }
    }
    outData.depthOctRes = finalOctRes;
    outData.depthMoments = std::move(ds);
  }

  const float ms =
      std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() -
                                               t0)
          .count();
  outStats.valid = true;
  outStats.dims = dims;
  outStats.center = center;
  outStats.size = glm::vec3(size);
  outStats.validProbes = validCount;
  outStats.bakeMs = ms;
  return true;
}
} // namespace fr
