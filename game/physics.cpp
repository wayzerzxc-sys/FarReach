#include "internal.hpp"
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
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include "navigation.hpp"
#include "ragdoll.hpp"
#include <chrono>
#include <mutex>
#include <unordered_map>
namespace fr {
namespace {
JPH::Vec3 vec(glm::vec3 v);
JPH::ShapeRefC staticShape(const AssetRef *asset, glm::vec3 scale,
                           Collider collider) {
  if (!asset || asset->source.empty())
    throw std::runtime_error("Mesh/HeightField collider requires a glTF model");
  auto parts = loadGltf(asset->source);
  auto checked = [](JPH::ShapeSettings::ShapeResult result) -> JPH::ShapeRefC {
    if (result.HasError())
      throw std::runtime_error(result.GetError().c_str());
    return result.Get();
  };
  if (collider == Collider::Mesh) {
    JPH::TriangleList tris;
    for (const auto &part : parts) {
      auto point = [&](size_t i) {
        return vec(part.vertices.at(part.indices.at(i)).position * scale);
      };
      for (size_t i = 0; i < part.indices.size(); i += 3)
        tris.emplace_back(point(i), point(i + 1), point(i + 2));
    }
    return checked(JPH::MeshShapeSettings(tris).Create());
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
  return checked(settings.Create());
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
    for (auto e : scene.entities.view<Identity, Transform, PhysicsBody>())
      add(scene.entities, e);
    system.OptimizeBroadPhase();
  }
  void removeBody(entt::entity e) {
    if (auto it=dolls.find(e);it!=dolls.end()) {
      for (auto id:it->second.body->GetBodyIDs()) owners.erase(id.GetIndexAndSequenceNumber());
      it->second.body->RemoveFromPhysicsSystem();
      dolls.erase(it);
    }
    auto cit = characters.find(e);
    if (cit != characters.end()) {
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
    if (system.GetBodyInterface().GetMotionType(id) == JPH::EMotionType::Static) navigation.clear();
    owners.erase(id.GetIndexAndSequenceNumber());
    bodies.erase(it);
    if (!id.IsInvalid()) {
      auto &bi = system.GetBodyInterface();
      bi.RemoveBody(id);
      bi.DestroyBody(id);
    }
  }
  void add(entt::registry &reg, entt::entity e) {
    if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
      return;
    auto *identity = reg.try_get<Identity>(e);
    auto *tr = reg.try_get<Transform>(e);
    auto *pb = reg.try_get<PhysicsBody>(e);
    if (!identity || !tr || !pb || !identity->enabled || pb->type == Body::None)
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
    auto q = glm::quat(glm::radians(tr->angles));
    auto half = pb->size * tr->scale * .5f;
    if (!(glm::all(glm::greaterThan(half, glm::vec3(.0001f))) && pb->mass > 0))
      throw std::runtime_error("Invalid collider dimensions or mass");
    JPH::ShapeRefC shape;
    if (!dynamic && pb->collider != Collider::Box)
      shape = staticShape(reg.try_get<AssetRef>(e), tr->scale, pb->collider);
    else
      shape = new JPH::BoxShape(vec(half), 0);
    if (!dynamic) navigation.clear();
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
  }
  ~Impl() {
    system.SetContactListener(nullptr);
    while (!dolls.empty()) removeBody(dolls.begin()->first);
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
  }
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
bool Physics::hasRagdoll(entt::entity e) const { return p->dolls.contains(e); }
bool Physics::setRagdoll(entt::registry &reg, entt::entity e, bool enabled) {
  if (!reg.valid(e) || !reg.all_of<Identity, Transform>(e) ||
      reg.all_of<PendingDestroy>(e))
    return false;
  if (enabled == hasRagdoll(e))
    return true;
  if (!enabled) {
    p->removeBody(e);
    p->add(reg, e);
    if (auto *rt = reg.try_get<AnimationRuntime>(e))
      rt->poseValid = false;
    return true;
  }
  if (!reg.get<Identity>(e).enabled)
    return false;
  auto *pb = reg.try_get<PhysicsBody>(e);
  if (pb && pb->type == Body::Static)
    return false;
  RagdollPose doll;
  if (!doll.create(p->system, reg, e))
    return false;
  p->removeBody(e);
  auto &motion = ensureMotion(reg, e);
  motion.rebuild = false;
  motion.grounded = false;
  motion.scriptedMove = false;
  motion.hasRootMotion = false;
  motion.hasRootYaw = false;
  reg.remove<RenderMotion>(e);
  doll.body->AddToPhysicsSystem(JPH::EActivation::Activate);
  doll.body->SetLinearVelocity(vec(motion.velocity));
  for (auto id : doll.body->GetBodyIDs())
    p->owners[id.GetIndexAndSequenceNumber()] = e;
  p->dolls.emplace(e, std::move(doll));
  return true;
}
bool Physics::applyRagdoll(entt::registry &reg, entt::entity e) {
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
  it->second.apply(reg.get<Transform>(e), rt, cfg ? *cfg : empty);
  return true;
}

bool Physics::buildNavMesh(float radius, float height, float climb, float slope,
                           float cell) {
  p->navigation.clear();
  std::vector<float> triangles;
  glm::dvec3 origin{};
  for (auto &[entity, id] : p->bodies) {
    JPH::BodyLockRead lock(p->system.GetBodyLockInterface(), id);
    if (!lock.Succeeded())
      continue;
    const auto &body = lock.GetBody();
    if (!body.IsStatic() || body.IsSensor())
      continue;
    auto center = fromR(body.GetCenterOfMassPosition());
    if (triangles.empty())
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
  return p->navigation.build(origin, triangles, radius, height, climb, slope,
                             cell);
}
std::vector<glm::dvec3> Physics::findPath(glm::dvec3 start,
                                          glm::dvec3 goal) const {
  return p->navigation.path(start, goal);
}
void Physics::remove(entt::entity e) { p->removeBody(e); }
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
    if (!rt || !rt->skin || rt->skin->rig != doll.rig)
      ensureMotion(reg,e).rebuild = true;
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

  for (auto &[e, id] : p->bodies) {
    if (id.IsInvalid() || !reg.valid(e) || reg.all_of<PendingDestroy>(e))
      continue;
    auto *tr = reg.try_get<Transform>(e);
    auto *pb = reg.try_get<PhysicsBody>(e);
    auto *m = reg.try_get<Motion>(e);
    if (!tr || !pb || !m)
      continue;
    if (m->teleport) {
      if (pb->type == Body::Static) p->navigation.clear();
      reg.remove<RenderMotion>(e);
      auto q = glm::quat(glm::radians(tr->angles));
      bi.SetPositionAndRotation(
          id, rvec(tr->position + glm::dvec3(q * (pb->offset * tr->scale))),
          quat(q),
          pb->type == Body::Dynamic ? JPH::EActivation::Activate
                                    : JPH::EActivation::DontActivate);
      m->teleport = false;
    }
    if (pb->type != Body::Dynamic)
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

  // Step every active CharacterVirtual controller (player + NPCs) in one Jolt world.
  for (auto &[e, chVirt] : p->characters) {
    if (!chVirt || !reg.valid(e) || reg.all_of<PendingDestroy>(e))
      continue;
    auto *id = reg.try_get<Identity>(e);
    if (!id || !id->enabled)
      continue;
    p->controller(*chVirt, dt, reg, e, a, yaw, e == playerEntity, waters,
                  &waterState);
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
  if (p->system.Update(dt, 1, &p->arena, &p->jobs) !=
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
    auto *pb = reg.try_get<PhysicsBody>(e);
    auto *tr = reg.try_get<Transform>(e);
    if (!pb || !tr || pb->type != Body::Dynamic)
      continue;
    auto r = bi.GetRotation(id);
    glm::quat q(r.GetW(), r.GetX(), r.GetY(), r.GetZ());
    tr->position =
        fromR(bi.GetPosition(id)) - glm::dvec3(q * (pb->offset * tr->scale));
    tr->angles = glm::degrees(glm::eulerAngles(q));
    ensureMotion(reg, e).velocity = from(bi.GetLinearVelocity(id));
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
} // namespace fr
