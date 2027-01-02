#include "ragdoll.hpp"
#include <set>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>

namespace fr {
namespace {
JPH::RVec3 position(glm::dvec3 v) { return {v.x, v.y, v.z}; }
glm::dvec3 point(JPH::RVec3 v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
glm::mat4 matrix(glm::vec3 t, glm::quat r) {
  auto m = glm::mat4_cast(r);
  m[3] = glm::vec4(t, 1);
  return m;
}
} // namespace
bool RagdollPose::create(JPH::PhysicsSystem &system, entt::registry &reg,
                         entt::entity e) {
  auto *rt = reg.try_get<AnimationRuntime>(e);
  if (!rt || !rt->skin || !rt->skin->rig)
    return false;
  rig = rt->skin->rig;
  auto &tr = reg.get<Transform>(e);
  if (tr.scale.x <= 0 || tr.scale.x != tr.scale.y || tr.scale.x != tr.scale.z)
    return false;
  auto &pose = rt->sampler;
  if (pose.global.size() != rig->nodes.size())
    pose.evaluate(*rig, reg.get_or_emplace<Animator>(e));
  BoneMapping map;
  if (auto *cfg = reg.try_get<AnimationConfig>(e))
    map = cfg->boneMapping;
  map.autoMap(*rig, false);
  std::set<int> selected;
  for (int i = 1; i < int(HumanoidBone::Count); ++i) {
    auto node = map.resolve(*rig, HumanoidBone(i));
    if (node >= 0)
      selected.insert(node);
  }
  if (selected.size() < 3)
    selected = std::set<int>(rt->skin->joints.begin(), rt->skin->joints.end());
  if (selected.size() < 2 || selected.size() > 128)
    return false;
  JPH::Ref<JPH::RagdollSettings> settings = new JPH::RagdollSettings;
  settings->mSkeleton = new JPH::Skeleton;
  glm::mat4 model =
      glm::scale(glm::mat4_cast(glm::quat(glm::radians(tr.angles))), tr.scale);
  auto joint = [&](int i) { return glm::vec3(model * pose.global[i][3]); };
  part.resize(rig->nodes.size(), -1);
  std::vector<int> joints;
  for (int i : rig->order) {
    int parent = rig->nodes[i].parent;
    int up = parent < 0 ? -1 : part[parent];
    part[i] = up;
    if (!selected.contains(i))
      continue;
    if (up < 0 && !joints.empty())
      return false;
    if (up >= 0 && glm::distance(joint(joints[up]), joint(i)) < .015f)
      continue;
    part[i] = int(joints.size());
    joints.push_back(i);
    settings->mSkeleton->AddJoint(rig->nodes[i].name.c_str(), up);
  }
  if (joints.size() < 2)
    return false;
  const auto &bones = settings->mSkeleton->GetJoints();
  for (size_t i = 0; i < joints.size(); ++i) {
    auto start = joint(joints[i]);
    glm::vec3 delta{};
    int children = 0;
    for (size_t j = i + 1; j < joints.size(); ++j)
      if (bones[j].mParentJointIndex == int(i)) {
        delta += joint(joints[j]) - start;
        ++children;
      }
    if (children)
      delta /= float(children);
    float len = glm::length(delta);
    if (!std::isfinite(len) || len > 100.f)
      return false;
    auto center = start + delta * .5f;
    glm::quat rotation(1, 0, 0, 0);
    auto &b = settings->mParts.emplace_back();
    if (len > .06f) {
      float radius = std::clamp(len * .22f, .012f, .14f);
      rotation = glm::normalize(glm::quat(glm::vec3(0, 1, 0), delta / len));
      b.SetShape(new JPH::CapsuleShape(len * .5f - radius, radius));
    } else {
      b.SetShape(new JPH::SphereShape(.055f));
    }
    b.mPosition = position(tr.position + glm::dvec3(center));
    b.mRotation = {rotation.x, rotation.y, rotation.z, rotation.w};
    b.mMotionType = JPH::EMotionType::Dynamic;
    b.mObjectLayer = 1;
    b.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    b.mMassPropertiesOverride.mMass = 70.f / float(joints.size());
    if (i) {
      auto *link = new JPH::SwingTwistConstraintSettings;
      link->mPosition1 = link->mPosition2 =
          position(tr.position + glm::dvec3(start));
      link->mTwistAxis1 = link->mTwistAxis2 = b.mRotation * JPH::Vec3::sAxisY();
      link->mPlaneAxis1 = link->mPlaneAxis2 = b.mRotation * JPH::Vec3::sAxisX();
      link->mNormalHalfConeAngle = link->mPlaneHalfConeAngle = 1.1f;
      link->mTwistMinAngle = -.55f;
      link->mTwistMaxAngle = .55f;
      link->mMaxFrictionTorque = 1.f;
      b.mToParent = link;
    } else
      rootOffset = center;
    world.push_back(matrix(center, rotation));
  }
  local.resize(part.size());
  for (int i : rig->order)
    local[i] =
        glm::inverse(world[std::max(part[i], 0)]) * model * pose.global[i];
  settings->Stabilize();
  settings->DisableParentChildCollisions();
  settings->CalculateBodyIndexToConstraintIndex();
  settings->CalculateConstraintIndexToBodyIdxPair();
  body = settings->CreateRagdoll(entt::to_integral(e), entt::to_integral(e),
                                 &system);
  return body != nullptr;
}
void RagdollPose::sync(JPH::PhysicsSystem &system, Transform &tr) {
  auto &bi = system.GetBodyInterface();
  tr.position =
      point(bi.GetPosition(body->GetBodyID(0))) - glm::dvec3(rootOffset);
  for (int i = 0; i < int(world.size()); ++i) {
    auto id = body->GetBodyID(i);
    auto r = bi.GetRotation(id);
    world[i] = matrix(glm::vec3(point(bi.GetPosition(id)) - tr.position),
                      {r.GetW(), r.GetX(), r.GetY(), r.GetZ()});
  }
}
void RagdollPose::apply(const Transform &tr, AnimationRuntime &rt,
                        const AnimationConfig &cfg) {
  auto rot = glm::quat(glm::radians(tr.angles));
  auto inv = glm::inverse(glm::scale(glm::mat4_cast(rot), tr.scale));
  auto &global = rt.sampler.global;
  global.resize(part.size());
  for (int i : rig->order)
    global[i] = inv * world[std::max(part[i], 0)] * local[i];
  evaluateSockets(*rig, global, tr.position, rot, tr.scale.y, cfg.sockets,
                  rt.socketPoses);
  for (auto &entry : rt.skins) {
    if (!entry.skin || entry.skin->rig != rig)
      continue;
    auto &skin = *entry.skin;
    entry.palette.resize(skin.joints.size());
    for (size_t j = 0; j < skin.joints.size(); ++j)
      entry.palette[j] = global[skin.joints[j]] * skin.inverseBind[j];
  }
  if (!rt.skins.empty())
    rt.skinPalette = rt.skins.front().palette;
}
} // namespace fr
