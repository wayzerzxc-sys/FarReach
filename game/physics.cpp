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
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>
#include <mutex>
#include <unordered_map>
namespace fr {
namespace {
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
  uint64_t stepCount = 0;

  explicit Impl(Scene &scene) {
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
    JPH::BodyCreationSettings body(
        new JPH::BoxShape(vec(half), 0),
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
                  bool isPlayer) {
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
    float vertical = chVirt.GetLinearVelocity().GetY();
    if (rmHasVert)
      speed += JPH::Vec3::sAxisY() * rmVertVel;
    else if (m.grounded && vertical <= .1f)
      speed += chVirt.GetGroundVelocity();
    else if (jump <= 0)
      speed += JPH::Vec3::sAxisY() * vertical;
    if (jump > 0)
      speed += JPH::Vec3::sAxisY() * jump;
    chVirt.SetLinearVelocity(speed + gravity * dt);
    chVirt.ExtendedUpdate(dt, gravity, {},
                          system.GetDefaultBroadPhaseLayerFilter(1),
                          system.GetDefaultLayerFilter(1), {}, {}, arena);
    m.grounded =
        chVirt.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    tr.position = fromR(chVirt.GetPosition());
    tr.angles.y = activeYaw;
    m.velocity = from(chVirt.GetLinearVelocity());
  }
};
Physics::Physics(Scene &scene) {
  static Registry registry;
  p = std::make_unique<Impl>(scene);
}
Physics::~Physics() = default;
void Physics::remove(entt::entity e) { p->removeBody(e); }
std::pair<entt::entity, float> Physics::ray(glm::dvec3 origin, glm::vec3 delta,
                                            entt::entity ignore) const {
  JPH::RayCastResult result;
  auto it = p->bodies.find(ignore);
  JPH::IgnoreSingleBodyFilter filter(it != p->bodies.end() ? it->second
                                                           : JPH::BodyID());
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
  auto it = p->bodies.find(ignore);
  JPH::IgnoreSingleBodyFilter filter(it != p->bodies.end() ? it->second
                                                           : JPH::BodyID());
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
void Physics::step(float dt, Scene &scene, const Actions &a, float &yaw,
                   entt::entity playerEntity) {
  auto &reg = scene.entities;
  auto &bi = p->system.GetBodyInterface();
  for (auto e : reg.view<Motion>())
    reg.get<Motion>(e).contacts.clear();

  std::vector<entt::entity> rebuilds;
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
  // Step every active CharacterVirtual controller (player + NPCs) in one Jolt world.
  for (auto &[e, chVirt] : p->characters) {
    if (!chVirt || !reg.valid(e) || reg.all_of<PendingDestroy>(e))
      continue;
    auto *id = reg.try_get<Identity>(e);
    if (!id || !id->enabled)
      continue;
    p->controller(*chVirt, dt, reg, e, a, yaw, e == playerEntity);
  }
  if (p->system.Update(dt, 1, &p->arena, &p->jobs) !=
      JPH::EPhysicsUpdateError::None)
    throw std::runtime_error("Jolt simulation capacity exceeded");
  p->stepCount++;

  auto isSensor = [&](entt::entity e) {
    auto *pb = reg.try_get<PhysicsBody>(e);
    return pb && pb->trigger;
  };
  auto contact = [&](entt::entity a, entt::entity b) {
    if (!reg.valid(a) || !reg.valid(b))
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
  s.steps = p->stepCount;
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
