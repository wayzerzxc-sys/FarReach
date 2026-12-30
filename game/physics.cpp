#include "internal.hpp"
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <mutex>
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
glm::vec3 from(JPH::Vec3 v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
JPH::Quat quat(glm::quat q) { return {q.x, q.y, q.z, q.w}; }
} // namespace
struct Contacts final : JPH::ContactListener {
  std::mutex guard;
  std::set<std::pair<JPH::BodyID, JPH::BodyID>> pairs;
  void OnContactAdded(const JPH::Body &a, const JPH::Body &b,
                      const JPH::ContactManifold &,
                      JPH::ContactSettings &) override {
    std::lock_guard lock(guard);
    pairs.insert(std::minmax(a.GetID(), b.GetID()));
  }
  void OnContactRemoved(const JPH::SubShapeIDPair &pair) override {
    std::lock_guard lock(guard);
    pairs.erase(std::minmax(pair.GetBody1ID(), pair.GetBody2ID()));
  }
};
struct Physics::Impl {
  Contacts contacts;
  std::map<JPH::BodyID, size_t> owners;

  JPH::BroadPhaseLayerInterfaceTable layers{2, 2};
  JPH::ObjectLayerPairFilterTable pairs{2};
  std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterTable> broad;
  JPH::TempAllocatorImplWithMallocFallback arena{16 * 1024 * 1024};
  JPH::JobSystemThreadPool jobs{JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers,
                                2};
  JPH::PhysicsSystem system;
  std::vector<JPH::BodyID> ids;
  JPH::Ref<JPH::CharacterVirtual> player;
  size_t index = 0;

  explicit Impl(const std::vector<Object> &items) : ids(items.size()) {
    layers.MapObjectToBroadPhaseLayer(0, JPH::BroadPhaseLayer(0));
    layers.MapObjectToBroadPhaseLayer(1, JPH::BroadPhaseLayer(1));
    pairs.EnableCollision(0, 1);
    pairs.EnableCollision(1, 1);
    broad = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(layers, 2,
                                                                      pairs, 2);
    system.Init(32768, 0, 65536, 32768, layers, *broad, pairs);
    system.SetContactListener(&contacts);
    for (size_t i = 0; i < items.size(); i++)
      add(i, items[i]);
    system.OptimizeBroadPhase();
  }
  void add(size_t i, const Object &o) {
    if (!o.enabled || o.body == Body::None)
      return;
    if (o.body == Body::Character) {
      if (player)
        throw std::runtime_error(
            "Only one active Character Controller is supported");
      float h = o.height * o.scale, r = o.width * o.scale;
      if (!(r > .001f && h > 2 * r))
        throw std::runtime_error("Capsule height must exceed diameter");
      JPH::CharacterVirtualSettings c;
      c.mShape = new JPH::CapsuleShape(h * .5f - r, r);
      c.mShapeOffset = {0, h * .5f, 0};
      c.mSupportingVolume = {JPH::Vec3::sAxisY(), -r};
      c.mMaxSlopeAngle = JPH::DegreesToRadians(48.f);
      player = new JPH::CharacterVirtual(&c, vec(o.pos), JPH::Quat::sIdentity(),
                                         &system);
      index = i;
      return;
    }
    bool dynamic = o.body == Body::Dynamic;
    auto q = glm::quat(glm::radians(o.angles));
    auto half = o.size * o.scale * .5f;
    if (!(glm::all(glm::greaterThan(half, glm::vec3(.0001f))) && o.mass > 0))
      throw std::runtime_error("Invalid collider dimensions or mass");
    JPH::BodyCreationSettings body(
        new JPH::BoxShape(vec(half), 0), vec(o.pos + q * (o.offset * o.scale)),
        quat(q), dynamic ? JPH::EMotionType::Dynamic : JPH::EMotionType::Static,
        dynamic ? 1 : 0);
    body.mIsSensor = o.trigger;
    if (dynamic) {
      body.mOverrideMassProperties =
          JPH::EOverrideMassProperties::CalculateInertia;
      body.mMassPropertiesOverride.mMass = o.mass;
      body.mMotionQuality = JPH::EMotionQuality::LinearCast;
    }
    ids[i] = system.GetBodyInterface().CreateAndAddBody(
        body,
        dynamic ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
    if (ids[i].IsInvalid())
      throw std::runtime_error("Jolt body limit");
    owners[ids[i]] = i;
  }
  ~Impl() {
    system.SetContactListener(nullptr);
    player = nullptr;
    auto &bi = system.GetBodyInterface();
    for (auto id : ids)
      if (!id.IsInvalid()) {
        bi.RemoveBody(id);
        bi.DestroyBody(id);
      }
  }
  void controller(float dt, Object &o, Motion &m, const Actions &a, float yaw) {
    if (m.teleport) {
      player->SetPosition(vec(o.pos));
      if (o.follow == 0) {
        player->SetLinearVelocity(JPH::Vec3::sZero());
        m.grounded = false;
      }
      m.teleport = false;
    }
    auto gravity = system.GetGravity();
    glm::vec3 local(a.move.x, 0, -a.move.y);
    local *= o.speed * (a.sprint ? 1.8f : 1.f);
    float jump = a.jump && m.grounded ? o.jump : 0.f;
    if (m.scriptedMove) {
      local = {m.drive.x, 0, -m.drive.z};
      jump = m.drive.y;
    }
    auto speed = vec(orientation(yaw, 0) * local);
    float vertical = player->GetLinearVelocity().GetY();
    if (m.grounded && vertical <= .1f)
      speed += player->GetGroundVelocity();
    else if (jump <= 0)
      speed += JPH::Vec3::sAxisY() * vertical;
    if (jump > 0)
      speed += JPH::Vec3::sAxisY() * jump;
    player->SetLinearVelocity(speed + gravity * dt);
    player->ExtendedUpdate(dt, gravity, {},
                           system.GetDefaultBroadPhaseLayerFilter(1),
                           system.GetDefaultLayerFilter(1), {}, {}, arena);
    m.grounded =
        player->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    o.pos = from(player->GetPosition());
    o.angles.y = yaw;
    m.velocity = from(player->GetLinearVelocity());
  }
};
Physics::Physics(const std::vector<Object> &items) {
  static Registry registry;
  p = std::make_unique<Impl>(items);
}
Physics::~Physics() = default;
std::pair<int, float> Physics::ray(glm::vec3 origin, glm::vec3 delta,
                                   size_t ignore) const {
  JPH::RayCastResult result;
  JPH::IgnoreSingleBodyFilter filter(ignore < p->ids.size() ? p->ids[ignore]
                                                            : JPH::BodyID());
  if (p->system.GetNarrowPhaseQuery().CastRay(
          JPH::RRayCast(vec(origin), vec(delta)), result, {}, {}, filter))
    return {int(p->owners.at(result.mBodyID)), result.mFraction};
  return {-1, 1.f};
}
void Physics::step(float dt, std::vector<Object> &items,
                   std::vector<Motion> &states, const Actions &a, float yaw) {
  auto &bi = p->system.GetBodyInterface();
  p->ids.resize(items.size());
  for (size_t i = 0; i < items.size(); i++) {
    auto &m = states[i];
    m.contacts.clear();
    if (!m.rebuild)
      continue;
    auto &id = p->ids[i];
    if (!id.IsInvalid()) {
      p->owners.erase(id);
      bi.RemoveBody(id);
      bi.DestroyBody(id);
      id = JPH::BodyID();
    }
    p->add(i, items[i]);
    m.rebuild = false;
  }
  for (size_t i = 0; i < items.size(); i++) {
    auto id = p->ids[i];
    if (id.IsInvalid())
      continue;
    auto &o = items[i];
    auto &m = states[i];
    if (m.teleport) {
      auto q = glm::quat(glm::radians(o.angles));
      bi.SetPositionAndRotation(
          id, vec(o.pos + q * (o.offset * o.scale)), quat(q),
          o.body == Body::Dynamic ? JPH::EActivation::Activate
                                  : JPH::EActivation::DontActivate);
      m.teleport = false;
    }
    if (o.body != Body::Dynamic)
      continue;
    if (m.velocityChanged) {
      bi.SetLinearVelocity(id, vec(m.velocity));
      m.velocityChanged = false;
    }
    if (m.impulse != glm::vec3(0)) {
      bi.AddImpulse(id, vec(m.impulse));
      m.impulse = {};
    }
  }
  if (p->player)
    p->controller(dt, items[p->index], states[p->index], a, yaw);
  if (p->system.Update(dt, 1, &p->arena, &p->jobs) !=
      JPH::EPhysicsUpdateError::None)
    throw std::runtime_error("Jolt simulation capacity exceeded");
  auto contact = [&](size_t a, size_t b) {
    bool sensor = items[a].trigger || items[b].trigger;
    states[a].contacts[b] = sensor;
    states[b].contacts[a] = sensor;
  };
  for (auto &[a, b] : p->contacts.pairs)
    if (p->owners.contains(a) && p->owners.contains(b))
      contact(p->owners.at(a), p->owners.at(b));
  if (p->player)
    for (auto &c : p->player->GetActiveContacts())
      if ((c.mHadCollision || (c.mIsSensorB && c.mDistance <= 0)) &&
          p->owners.contains(c.mBodyB))
        contact(p->index, p->owners.at(c.mBodyB));
  for (size_t i = 0; i < items.size(); i++) {
    auto id = p->ids[i];
    auto &o = items[i];
    if (id.IsInvalid() || o.body != Body::Dynamic)
      continue;
    auto r = bi.GetRotation(id);
    glm::quat q(r.GetW(), r.GetX(), r.GetY(), r.GetZ());
    o.pos = from(bi.GetPosition(id)) - q * (o.offset * o.scale);
    o.angles = glm::degrees(glm::eulerAngles(q));
    states[i].velocity = from(bi.GetLinearVelocity(id));
  }
}
} // namespace fr
