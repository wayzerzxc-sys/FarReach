#include "ragdoll.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>

namespace fr {
namespace {
constexpr float kDeg = glm::pi<float>() / 180.f;

JPH::RVec3 toRVec(glm::dvec3 v) { return {v.x, v.y, v.z}; }
JPH::Vec3 toVec(glm::vec3 v) { return {v.x, v.y, v.z}; }
JPH::Quat toQuat(glm::quat q) { return {q.x, q.y, q.z, q.w}; }
glm::dvec3 fromRVec(JPH::RVec3 v) { return {v.GetX(), v.GetY(), v.GetZ()}; }

glm::mat4 composeMatrix(glm::vec3 t, glm::quat r) {
  auto m = glm::mat4_cast(r);
  m[3] = glm::vec4(t, 1.f);
  return m;
}

glm::vec3 safeNormalize(glm::vec3 v, glm::vec3 fallback) {
  float l = glm::length(v);
  if (!std::isfinite(l) || l < 1e-5f)
    return fallback;
  return v / l;
}

glm::vec3 projectPerp(glm::vec3 v, glm::vec3 n) {
  return v - n * glm::dot(v, n);
}

glm::quat alignY(glm::vec3 dir) {
  glm::vec3 d = safeNormalize(dir, {0.f, 1.f, 0.f});
  float dotY = glm::dot(glm::vec3(0.f, 1.f, 0.f), d);
  if (dotY > 0.9999f)
    return {1.f, 0.f, 0.f, 0.f};
  if (dotY < -0.9999f)
    return glm::angleAxis(glm::pi<float>(), glm::vec3(1.f, 0.f, 0.f));
  return glm::normalize(glm::quat(glm::vec3(0.f, 1.f, 0.f), d));
}

glm::quat basisQuat(glm::vec3 xAxis, glm::vec3 yAxis, glm::vec3 zAxis) {
  glm::mat3 m(xAxis, yAxis, zAxis);
  return glm::normalize(glm::quat_cast(m));
}

glm::quat boneRotation(const glm::mat4 &m) {
  const auto x = safeNormalize(glm::vec3(m[0]), {1, 0, 0});
  const auto z = safeNormalize(glm::cross(x, glm::vec3(m[1])), {0, 0, 1});
  return basisQuat(x, glm::cross(z, x), z);
}

bool isFiniteVec(glm::vec3 v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

float anatomicalMassShare(HumanoidBone role) {
  using HB = HumanoidBone;
  switch (role) {
  case HB::Hips:
    return 0.160f;
  case HB::Spine:
    return 0.140f;
  case HB::Chest:
    return 0.120f;
  case HB::UpperChest:
    return 0.080f;
  case HB::Neck:
    return 0.028f;
  case HB::Head:
    return 0.075f;
  case HB::LeftUpperArm:
  case HB::RightUpperArm:
    return 0.032f;
  case HB::LeftLowerArm:
  case HB::RightLowerArm:
    return 0.017f;
  case HB::LeftHand:
  case HB::RightHand:
    return 0.008f;
  case HB::LeftUpperLeg:
  case HB::RightUpperLeg:
    return 0.095f;
  case HB::LeftLowerLeg:
  case HB::RightLowerLeg:
    return 0.045f;
  case HB::LeftFoot:
  case HB::RightFoot:
    return 0.016f;
  default:
    return 0.050f;
  }
}

void applyCommonBodySettings(JPH::RagdollSettings::Part &b) {
  b.mMotionType = JPH::EMotionType::Dynamic;
  b.mObjectLayer = 1;
  b.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
  // Use contact and joint friction for energy loss instead of braking in air.
  b.mLinearDamping = 0.025f;
  b.mAngularDamping = 0.18f;
  b.mFriction = 0.55f;
  b.mRestitution = 0.015f;
  b.mMotionQuality = JPH::EMotionQuality::LinearCast;
  b.mNumVelocityStepsOverride = 16;
  b.mNumPositionStepsOverride = 5;
  b.mMaxLinearVelocity = 30.f;
  b.mMaxAngularVelocity = 15.f;
}

bool isTorsoRole(HumanoidBone r) {
  using HB = HumanoidBone;
  return r == HB::Hips || r == HB::Spine || r == HB::Chest ||
         r == HB::UpperChest || r == HB::Neck || r == HB::Head;
}

bool isUpperTorsoRole(HumanoidBone r) {
  using HB = HumanoidBone;
  return r == HB::Spine || r == HB::Chest || r == HB::UpperChest;
}

bool isArmRole(HumanoidBone r) {
  using HB = HumanoidBone;
  return r == HB::LeftUpperArm || r == HB::RightUpperArm;
}

int findLowestCommonAncestor(const Rig &rig, const std::set<int> &selected) {
  std::vector<int> roots;
  for (int i : selected) {
    bool hasSelectedAncestor = false;
    for (int p = rig.nodes[i].parent; p >= 0; p = rig.nodes[p].parent) {
      if (selected.contains(p)) {
        hasSelectedAncestor = true;
        break;
      }
    }
    if (!hasSelectedAncestor)
      roots.push_back(i);
  }
  if (roots.size() <= 1)
    return -1;
  auto depthOf = [&](int n) {
    int d = 0;
    for (int p = rig.nodes[n].parent; p >= 0; p = rig.nodes[p].parent)
      ++d;
    return d;
  };
  int lca = roots[0];
  for (size_t ri = 1; ri < roots.size() && lca >= 0; ++ri) {
    int a = lca, b = roots[ri];
    int da = depthOf(a), db = depthOf(b);
    while (da > db) {
      a = rig.nodes[a].parent;
      --da;
    }
    while (db > da) {
      b = rig.nodes[b].parent;
      --db;
    }
    while (a != b && a >= 0 && b >= 0) {
      a = rig.nodes[a].parent;
      b = rig.nodes[b].parent;
    }
    lca = (a == b) ? a : -1;
  }
  return lca;
}

JPH::SwingTwistConstraintSettings *
makeSwingTwist(glm::dvec3 worldPivot, glm::vec3 twist1, glm::vec3 plane1,
               glm::vec3 twist2, glm::vec3 plane2, float normalHalfDeg,
               float planeHalfDeg, float twistMinDeg, float twistMaxDeg,
               float friction) {
  twist1 = safeNormalize(twist1, {0.f, 1.f, 0.f});
  twist2 = safeNormalize(twist2, twist1);
  plane1 = safeNormalize(projectPerp(plane1, twist1),
                         std::abs(twist1.x) < 0.9f ? glm::vec3(1, 0, 0)
                                                   : glm::vec3(0, 0, 1));
  plane1 = safeNormalize(projectPerp(plane1, twist1), {1.f, 0.f, 0.f});
  plane2 = safeNormalize(projectPerp(plane2, twist2),
                         std::abs(twist2.x) < 0.9f ? glm::vec3(1, 0, 0)
                                                   : glm::vec3(0, 0, 1));
  plane2 = safeNormalize(projectPerp(plane2, twist2), plane1);

  auto *st = new JPH::SwingTwistConstraintSettings;
  st->mSpace = JPH::EConstraintSpace::WorldSpace;
  st->mPosition1 = st->mPosition2 = toRVec(worldPivot);
  st->mTwistAxis1 = toVec(twist1);
  st->mPlaneAxis1 = toVec(plane1);
  st->mTwistAxis2 = toVec(twist2);
  st->mPlaneAxis2 = toVec(plane2);
  st->mNormalHalfConeAngle = std::clamp(normalHalfDeg * kDeg, 0.01f, 3.0f);
  st->mPlaneHalfConeAngle = std::clamp(planeHalfDeg * kDeg, 0.01f, 3.0f);
  st->mTwistMinAngle = std::clamp(twistMinDeg * kDeg, -3.0f, 0.f);
  st->mTwistMaxAngle = std::clamp(twistMaxDeg * kDeg, 0.f, 3.0f);
  st->mMaxFrictionTorque = std::max(0.f, friction);
  return st;
}

JPH::HingeConstraintSettings *
makeAnatomicalHinge(glm::dvec3 worldPivot, glm::vec3 dParent, glm::vec3 dChild,
                    glm::vec3 anatomBendDir, glm::vec3 fallbackForward,
                    glm::vec3 fallbackRight, float maxFlexDeg,
                    float hyperExtDeg, float friction) {
  dParent = safeNormalize(dParent, {0.f, -1.f, 0.f});
  dChild = safeNormalize(dChild, dParent);
  glm::vec3 bend = projectPerp(anatomBendDir, dParent);
  if (glm::length(bend) < 1e-3f)
    bend = projectPerp(fallbackForward, dParent);
  if (glm::length(bend) < 1e-3f)
    bend = projectPerp(fallbackRight, dParent);
  bend = safeNormalize(bend, {0.f, 0.f, 1.f});

  // Right-hand rule: rotating dParent by +theta around cross(dParent, bend)
  // swings the child limb toward `bend`.
  glm::vec3 axis = safeNormalize(glm::cross(dParent, bend), fallbackRight);
  float currentFlex = 0.f;
  glm::vec3 crossPC = glm::cross(dParent, dChild);
  float crossLen = glm::length(crossPC);
  // In a seated or tucked pose the bend plane rotates with the upper limb.
  // Near extension the anatomical hint is more reliable than a noisy cross.
  if (crossLen > 0.08f && (glm::dot(crossPC, axis) > 0.f ||
                            glm::dot(dParent, dChild) < 0.85f)) {
    axis = crossPC / crossLen;
    currentFlex = std::atan2(crossLen, glm::dot(dParent, dChild));
  }
  glm::vec3 normal = safeNormalize(projectPerp(dParent, axis), bend);

  float limMin =
      std::clamp(-(currentFlex + hyperExtDeg * kDeg), -glm::pi<float>(), 0.f);
  float limMax =
      std::clamp(maxFlexDeg * kDeg - currentFlex, 0.f, glm::pi<float>());
  if (limMax - limMin < 0.02f)
    limMax = std::min(glm::pi<float>(), limMin + 0.02f);

  auto *h = new JPH::HingeConstraintSettings;
  h->mSpace = JPH::EConstraintSpace::WorldSpace;
  h->mPoint1 = h->mPoint2 = toRVec(worldPivot);
  h->mHingeAxis1 = h->mHingeAxis2 = toVec(axis);
  h->mNormalAxis1 = h->mNormalAxis2 = toVec(normal);
  h->mLimitsMin = limMin;
  h->mLimitsMax = limMax;
  h->mMaxFrictionTorque = std::max(0.f, friction);
  return h;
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
  if (!rt->poseValid || pose.global.size() != rig->nodes.size())
    pose.evaluate(*rig, reg.get_or_emplace<Animator>(e));

  BoneMapping map;
  if (auto *cfg = reg.try_get<AnimationConfig>(e))
    map = cfg->boneMapping;
  map.autoMap(*rig, false);

  using HB = HumanoidBone;
  std::array<int, size_t(HB::Count)> nodeOfBone;
  nodeOfBone.fill(-1);
  std::vector<HB> boneOfNode(rig->nodes.size(), HB::Count);
  std::set<int> selected;

  for (int i = 1; i < int(HB::Count); ++i) {
    auto hb = HB(i);
    int node = map.resolve(*rig, hb);
    nodeOfBone[i] = node;
    if (node < 0)
      continue;
    // Fold toes into the Foot body so feet don't get floppy mini-bodies.
    if (hb == HB::LeftToes || hb == HB::RightToes)
      continue;
    selected.insert(node);
    if (boneOfNode[node] == HB::Count)
      boneOfNode[node] = hb;
  }

  const bool humanoid = selected.size() >= 4;
  if (!humanoid) {
    selected = std::set<int>(rt->skin->joints.begin(), rt->skin->joints.end());
  }
  if (selected.size() < 2 || selected.size() > 128)
    return false;

  // Promote the lowest common ancestor if mapped bones sit on split root branches
  // (e.g. Character Creator rigs where Pelvis and Spine branch under Hip).
  if (int lca = findLowestCommonAncestor(*rig, selected); lca >= 0)
    selected.insert(lca);

  JPH::Ref<JPH::RagdollSettings> settings = new JPH::RagdollSettings;
  settings->mSkeleton = new JPH::Skeleton;

  const glm::quat entityRot = glm::quat(glm::radians(tr.angles));
  const glm::mat4 model = glm::scale(glm::mat4_cast(entityRot), tr.scale);
  auto jointPos = [&](int i) { return glm::vec3(model * pose.global[i][3]); };

  part.assign(rig->nodes.size(), -1);
  joints.clear();
  previousOrigin = tr.position;
  previousWorld.clear();
  parentAnchors.clear();
  std::vector<HB> jointRole;
  std::array<int, size_t(HB::Count)> partOfBone;
  partOfBone.fill(-1);

  for (int i : rig->order) {
    int parent = rig->nodes[i].parent;
    int up = parent < 0 ? -1 : part[parent];
    part[i] = up;
    if (!selected.contains(i))
      continue;
    if (up < 0 && !joints.empty())
      return false;
    if (up >= 0 && glm::distance(jointPos(joints[up]), jointPos(i)) < 0.015f) {
      // Inherit semantic role onto the merged parent (e.g. Pelvis folded into Hip).
      if (humanoid && boneOfNode[i] != HB::Count &&
          jointRole[up] == HB::Count) {
        jointRole[up] = boneOfNode[i];
        partOfBone[size_t(boneOfNode[i])] = up;
      }
      continue;
    }
    int idx = int(joints.size());
    part[i] = idx;
    joints.push_back(i);
    HB role = humanoid ? boneOfNode[i] : HB::Count;
    jointRole.push_back(role);
    if (role != HB::Count)
      partOfBone[size_t(role)] = idx;
    settings->mSkeleton->AddJoint(rig->nodes[i].name.c_str(), up);
  }
  if (joints.size() < 2)
    return false;
  if (humanoid && jointRole[0] == HB::Count) {
    jointRole[0] = HB::Hips;
    partOfBone[size_t(HB::Hips)] = 0;
  }

  world.clear();
  world.reserve(joints.size());
  const auto &skelJoints = settings->mSkeleton->GetJoints();

  if (!humanoid) {
    // Generic hierarchy fallback for non-humanoid rigs/chains/tests.
    for (size_t i = 0; i < joints.size(); ++i) {
      auto start = jointPos(joints[i]);
      glm::vec3 delta{};
      int children = 0;
      for (size_t j = i + 1; j < joints.size(); ++j)
        if (skelJoints[j].mParentJointIndex == int(i)) {
          delta += jointPos(joints[j]) - start;
          ++children;
        }
      if (children)
        delta /= float(children);
      float len = glm::length(delta);
      if (!std::isfinite(len) || len > 100.f)
        return false;
      auto center = start + delta * 0.5f;
      glm::quat rotation(1, 0, 0, 0);
      auto &b = settings->mParts.emplace_back();
      if (len > 0.06f) {
        float radius = std::clamp(len * 0.22f, 0.015f, 0.14f);
        float half = std::max(0.005f, len * 0.5f - radius);
        rotation = alignY(delta / len);
        b.SetShape(new JPH::CapsuleShape(half, radius));
      } else {
        b.SetShape(new JPH::SphereShape(0.055f));
      }
      b.mPosition = toRVec(tr.position + glm::dvec3(center));
      b.mRotation = toQuat(rotation);
      applyCommonBodySettings(b);
      b.mMassPropertiesOverride.mMass = 70.f / float(joints.size());
      if (i) {
        glm::vec3 axisY = rotation * glm::vec3(0, 1, 0);
        glm::vec3 axisX = rotation * glm::vec3(1, 0, 0);
        b.mToParent = makeSwingTwist(tr.position + glm::dvec3(start), axisY,
                                     axisX, axisY, axisX, 55.f, 55.f, -30.f,
                                     30.f, 2.f);
      } else {
        rootOffset = center;
      }
      world.push_back(composeMatrix(center, rotation));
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

  // --- Humanoid Anatomical Ragdoll Builder ---
  auto hasBone = [&](HB hb) { return partOfBone[size_t(hb)] >= 0; };
  auto bonePos = [&](HB hb) { return jointPos(joints[partOfBone[size_t(hb)]]); };
  auto nodePos = [&](HB hb) { return jointPos(nodeOfBone[size_t(hb)]); };

  // 1. Compute anatomical character frame (charUp, charRight, charForward).
  glm::vec3 fallbackUp = safeNormalize(entityRot * glm::vec3(0, 1, 0), {0, 1, 0});
  glm::vec3 fallbackFwd = safeNormalize(entityRot * glm::vec3(0, 0, 1), {0, 0, 1});
  glm::vec3 fallbackRight =
      safeNormalize(glm::cross(fallbackFwd, fallbackUp), {-1, 0, 0});

  glm::vec3 hipsP = jointPos(joints[0]);
  glm::vec3 charUp = fallbackUp;
  if (hasBone(HB::Head))
    charUp = safeNormalize(bonePos(HB::Head) - hipsP, fallbackUp);
  else if (hasBone(HB::Neck))
    charUp = safeNormalize(bonePos(HB::Neck) - hipsP, fallbackUp);
  else if (hasBone(HB::Chest))
    charUp = safeNormalize(bonePos(HB::Chest) - hipsP, fallbackUp);

  glm::vec3 rightMinusLeft = fallbackRight;
  bool hasLR = false;
  if (hasBone(HB::LeftUpperArm) && hasBone(HB::RightUpperArm)) {
    rightMinusLeft = bonePos(HB::RightUpperArm) - bonePos(HB::LeftUpperArm);
    hasLR = true;
  } else if (hasBone(HB::LeftUpperLeg) && hasBone(HB::RightUpperLeg)) {
    rightMinusLeft = bonePos(HB::RightUpperLeg) - bonePos(HB::LeftUpperLeg);
    hasLR = true;
  } else if (hasBone(HB::LeftFoot) && hasBone(HB::RightFoot)) {
    rightMinusLeft = bonePos(HB::RightFoot) - bonePos(HB::LeftFoot);
    hasLR = true;
  }
  glm::vec3 charRight =
      safeNormalize(projectPerp(rightMinusLeft, charUp), fallbackRight);
  // Right-handed Y-up convention: up=(0,1,0), right=(-1,0,0) => cross(up, right)=(0,0,1)=forward.
  glm::vec3 charForward =
      safeNormalize(glm::cross(charUp, charRight), fallbackFwd);

  // Cross-check forward direction against Toe vectors when available.
  glm::vec3 toeHint(0.f);
  int toeCount = 0;
  if (hasBone(HB::LeftFoot) && nodeOfBone[size_t(HB::LeftToes)] >= 0) {
    toeHint += projectPerp(nodePos(HB::LeftToes) - bonePos(HB::LeftFoot), charUp);
    ++toeCount;
  }
  if (hasBone(HB::RightFoot) && nodeOfBone[size_t(HB::RightToes)] >= 0) {
    toeHint += projectPerp(nodePos(HB::RightToes) - bonePos(HB::RightFoot), charUp);
    ++toeCount;
  }
  if (toeCount > 0 && glm::length(toeHint) > 0.02f) {
    glm::vec3 toeDir = glm::normalize(toeHint);
    if (glm::dot(charForward, toeDir) < -0.25f) {
      charForward = -charForward;
      charRight = -charRight;
    }
  } else if (!hasLR && glm::dot(charForward, fallbackFwd) < 0.f) {
    charForward = -charForward;
    charRight = -charRight;
  }

  // Measure stature once in bind pose. A rider's bent legs and a runner's
  // stride must not change mass, collider thickness, or joint friction.
  PoseSampler rest;
  std::vector<JointPose> bindPose;
  bindPose.reserve(rig->nodes.size());
  for (const auto &node : rig->nodes)
    bindPose.push_back(node.rest);
  rest.computeGlobal(*rig, bindPose);
  auto restPos = [&](int node) {
    return glm::vec3(model * rest.global[node][3]);
  };
  glm::vec3 restUp = fallbackUp;
  if (hasBone(HB::Head))
    restUp = safeNormalize(restPos(nodeOfBone[size_t(HB::Head)]) -
                           restPos(joints.front()), fallbackUp);
  auto posedUp = [&](int node) {
    const glm::quat delta = boneRotation(model * pose.global[node]) *
                            glm::conjugate(boneRotation(model * rest.global[node]));
    return safeNormalize(delta * restUp, charUp);
  };
  float charHeight = 1.70f;
  {
    float minU = 1e9f, maxU = -1e9f;
    for (int jn : joints) {
      float u = glm::dot(restPos(jn), restUp);
      minU = std::min(minU, u);
      maxU = std::max(maxU, u);
    }
    if (maxU - minU > 0.2f) {
      // Head joint is at base of skull (~87% of standing height).
      charHeight = std::clamp((maxU - minU) / 0.87f, 0.4f, 4.0f);
    }
  }
  const float hs = charHeight / 1.70f;
  const float hipWidth =
      (hasBone(HB::LeftUpperLeg) && hasBone(HB::RightUpperLeg))
          ? std::clamp(glm::length(projectPerp(
                           restPos(nodeOfBone[size_t(HB::RightUpperLeg)]) -
                           restPos(nodeOfBone[size_t(HB::LeftUpperLeg)]), restUp)),
                       0.08f * hs, 0.45f * hs)
          : 0.20f * hs;
  const float shoulderWidth =
      (hasBone(HB::LeftUpperArm) && hasBone(HB::RightUpperArm))
          ? std::clamp(glm::length(projectPerp(
                           restPos(nodeOfBone[size_t(HB::RightUpperArm)]) -
                           restPos(nodeOfBone[size_t(HB::LeftUpperArm)]), restUp)),
                       0.16f * hs, 0.70f * hs)
          : 0.36f * hs;

  // Target total mass (honor custom PhysicsBody::mass if > 10 kg).
  float totalMass = 65.f * std::clamp(hs * hs * hs, 0.25f, 3.0f);
  if (auto *pb = reg.try_get<PhysicsBody>(e);
      pb && std::isfinite(pb->mass) && pb->mass > 10.f) {
    totalMass = std::clamp(pb->mass, 15.f, 400.f);
  }
  float massShareSum = 0.f;
  for (HB r : jointRole)
    massShareSum += anatomicalMassShare(r);
  if (massShareSum < 1e-4f)
    massShareSum = 1.f;

  auto firstExisting = [&](std::initializer_list<HB> cands) -> int {
    for (HB c : cands)
      if (partOfBone[size_t(c)] >= 0)
        return partOfBone[size_t(c)];
    return -1;
  };
  auto firstChildPart = [&](int pIdx) -> int {
    for (size_t j = pIdx + 1; j < joints.size(); ++j)
      if (skelJoints[j].mParentJointIndex == pIdx)
        return int(j);
    return -1;
  };

  // Store anatomical primary direction of each part (used by Hinge/SwingTwist).
  std::vector<glm::vec3> partDir(joints.size(), charUp);
  std::vector<float> partRadius(joints.size(), 0.05f * hs);

  auto makeCapsuleSpan = [&](glm::vec3 start, glm::vec3 end, float radius,
                             float minLenScale, glm::vec3 &outCenter,
                             glm::quat &outRot,
                             glm::vec3 &outDir) -> JPH::ShapeRefC {
    glm::vec3 delta = end - start;
    float len = glm::length(delta);
    outDir = safeNormalize(delta, charUp);
    if (!std::isfinite(len) || len < 0.01f) {
      outCenter = start;
      outRot = alignY(outDir);
      return new JPH::SphereShape(std::max(0.015f, radius));
    }
    radius = std::clamp(radius, 0.015f, 0.25f);
    float half = std::max(0.005f, len * 0.5f - radius * minLenScale);
    outCenter = start + outDir * (len * 0.5f);
    outRot = alignY(outDir);
    return new JPH::CapsuleShape(half, radius);
  };

  // 2. Build anatomical per-bone shapes.
  for (size_t i = 0; i < joints.size(); ++i) {
    const HB role = jointRole[i];
    const glm::vec3 start = jointPos(joints[i]);
    if (!isFiniteVec(start))
      return false;

    glm::vec3 center = start;
    glm::quat rotation(1.f, 0.f, 0.f, 0.f);
    glm::vec3 dir = charUp;
    float radius = 0.05f * hs;
    JPH::ShapeRefC shape;

    switch (role) {
    case HB::Hips: {
      radius = std::clamp(0.088f * hs, 0.055f, 0.16f);
      float totalLen = std::max(hipWidth + 0.08f * hs, 2.f * radius + 0.02f);
      float halfCyl = std::max(0.005f, totalLen * 0.5f - radius);
      if (hasBone(HB::LeftUpperLeg) && hasBone(HB::RightUpperLeg)) {
        glm::vec3 midHip =
            0.5f * (bonePos(HB::LeftUpperLeg) + bonePos(HB::RightUpperLeg));
        center = midHip + charUp * (0.040f * hs);
      } else {
        center = start + charUp * (0.040f * hs);
      }
      rotation = alignY(charRight);
      dir = charUp;
      shape = new JPH::CapsuleShape(halfCyl, radius);
      break;
    }
    case HB::Spine: {
      int next = firstExisting({HB::Chest, HB::UpperChest, HB::Neck, HB::Head});
      glm::vec3 end = next >= 0 ? jointPos(joints[next]) : start + charUp * (0.18f * hs);
      radius = std::clamp(shoulderWidth * 0.28f, 0.065f, 0.17f);
      shape = makeCapsuleSpan(start, end, radius, 0.70f, center, rotation, dir);
      break;
    }
    case HB::Chest:
    case HB::UpperChest: {
      // The rib cage is wider than it is deep. A rounded box lets the
      // shoulder take a sideways landing instead of rolling on the spine.
      int next = role == HB::Chest ? firstExisting({HB::UpperChest, HB::Neck, HB::Head})
                                   : firstExisting({HB::Neck, HB::Head});
      const auto end = next >= 0 ? jointPos(joints[next]) : start + charUp * (0.18f * hs);
      dir = safeNormalize(end - start, charUp);
      const auto left = safeNormalize(projectPerp(-charRight, dir), -charRight);
      rotation = basisQuat(left, dir, glm::cross(left, dir));
      center = (start + end) * .5f;
      radius = std::clamp(shoulderWidth * .28f, .07f * hs, .12f * hs);
      const glm::vec3 half(shoulderWidth * .41f,
                           std::max(.055f * hs, glm::distance(start, end) * .49f),
                           radius);
      shape = new JPH::BoxShape(toVec(half), std::min(.045f * hs, half.y * .75f));
      break;
    }
    case HB::Neck: {
      int next = firstExisting({HB::Head});
      glm::vec3 end = next >= 0 ? jointPos(joints[next]) : start + charUp * (0.09f * hs);
      radius = std::clamp(0.052f * hs, 0.032f, 0.09f);
      shape = makeCapsuleSpan(start, end, radius, 0.55f, center, rotation, dir);
      break;
    }
    case HB::Head: {
      radius = std::clamp(0.102f * hs, 0.065f, 0.17f);
      float halfCyl = std::max(0.005f, 0.022f * hs);
      dir = posedUp(joints[i]);
      rotation = alignY(dir);
      // Offset upward from the throat/atlanto-occipital joint to the cranium center.
      center = start + dir * (radius + 0.005f * hs);
      shape = new JPH::CapsuleShape(halfCyl, radius);
      break;
    }
    case HB::LeftUpperArm:
    case HB::RightUpperArm: {
      HB nextRole =
          (role == HB::LeftUpperArm) ? HB::LeftLowerArm : HB::RightLowerArm;
      int next = hasBone(nextRole) ? partOfBone[size_t(nextRole)]
                                   : firstChildPart(int(i));
      glm::vec3 outDir =
          (role == HB::LeftUpperArm) ? -charRight : charRight;
      glm::vec3 end = next >= 0
                          ? jointPos(joints[next])
                          : start + outDir * (0.27f * hs);
      glm::vec3 armVec = end - start;
      float segLen = glm::length(armVec);
      glm::vec3 armUnit = segLen > 1e-4f ? armVec / segLen : outDir;
      // Slightly inset the start away from the shoulder socket so the capsule
      // clears the ribcage and real self-collision works without spawn overlap.
      glm::vec3 capStart = start + armUnit * std::min(0.035f * hs, segLen * 0.2f);
      radius = std::clamp(0.044f * hs, 0.024f, std::max(0.026f, segLen * 0.32f));
      shape = makeCapsuleSpan(capStart, end, radius, 1.0f, center, rotation, dir);
      break;
    }
    case HB::LeftLowerArm:
    case HB::RightLowerArm: {
      HB nextRole = (role == HB::LeftLowerArm) ? HB::LeftHand : HB::RightHand;
      int next = hasBone(nextRole) ? partOfBone[size_t(nextRole)]
                                   : firstChildPart(int(i));
      glm::vec3 fallbackDir = (skelJoints[i].mParentJointIndex >= 0)
                                  ? partDir[skelJoints[i].mParentJointIndex]
                                  : -charUp;
      glm::vec3 end = next >= 0 ? jointPos(joints[next])
                                : start + fallbackDir * (0.24f * hs);
      float segLen = glm::length(end - start);
      radius = std::clamp(0.039f * hs, 0.022f, std::max(0.024f, segLen * 0.32f));
      shape = makeCapsuleSpan(start, end, radius, 1.0f, center, rotation, dir);
      break;
    }
    case HB::LeftHand:
    case HB::RightHand: {
      glm::vec3 handDir = (skelJoints[i].mParentJointIndex >= 0)
                              ? partDir[skelJoints[i].mParentJointIndex]
                              : -charUp;
      float len = 0.12f * hs;
      radius = std::clamp(0.032f * hs, 0.018f, 0.055f);
      float halfCyl = std::max(0.005f, len * 0.5f - radius);
      center = start + handDir * (len * 0.45f);
      rotation = alignY(handDir);
      dir = handDir;
      shape = new JPH::CapsuleShape(halfCyl, radius);
      break;
    }
    case HB::LeftUpperLeg:
    case HB::RightUpperLeg: {
      HB nextRole =
          (role == HB::LeftUpperLeg) ? HB::LeftLowerLeg : HB::RightLowerLeg;
      int next = hasBone(nextRole) ? partOfBone[size_t(nextRole)]
                                   : firstChildPart(int(i));
      glm::vec3 end =
          next >= 0 ? jointPos(joints[next]) : start - charUp * (0.42f * hs);
      float segLen = glm::length(end - start);
      radius = std::clamp(0.072f * hs, 0.040f, std::max(0.045f, segLen * 0.32f));
      shape = makeCapsuleSpan(start, end, radius, 1.0f, center, rotation, dir);
      break;
    }
    case HB::LeftLowerLeg:
    case HB::RightLowerLeg: {
      HB nextRole = (role == HB::LeftLowerLeg) ? HB::LeftFoot : HB::RightFoot;
      int next = hasBone(nextRole) ? partOfBone[size_t(nextRole)]
                                   : firstChildPart(int(i));
      glm::vec3 end =
          next >= 0 ? jointPos(joints[next]) : start - charUp * (0.42f * hs);
      float segLen = glm::length(end - start);
      radius = std::clamp(0.055f * hs, 0.032f, std::max(0.035f, segLen * 0.28f));
      shape = makeCapsuleSpan(start, end, radius, 1.0f, center, rotation, dir);
      break;
    }
    case HB::LeftFoot:
    case HB::RightFoot: {
      HB toeRole = (role == HB::LeftFoot) ? HB::LeftToes : HB::RightToes;
      const glm::vec3 footUp = posedUp(joints[i]);
      glm::vec3 footFwd = safeNormalize(projectPerp(charForward, footUp),
                                       glm::cross(footUp, charRight));
      float toeDist = 0.f;
      if (nodeOfBone[size_t(toeRole)] >= 0) {
        glm::vec3 toeDelta = projectPerp(nodePos(toeRole) - start, footUp);
        toeDist = glm::length(toeDelta);
        if (toeDist > 0.03f)
          footFwd = toeDelta / toeDist;
      }
      glm::vec3 footRight =
          safeNormalize(glm::cross(footFwd, footUp), charRight);
      float footLen =
          std::clamp(toeDist > 0.05f ? toeDist * 1.45f : 0.22f * hs, 0.12f, 0.36f);
      float footWidth = std::clamp(0.088f * hs, 0.050f, 0.14f);
      float soleHalfH = std::clamp(0.038f * hs, 0.024f, 0.065f);
      float convexR = std::min({soleHalfH * 0.35f, footWidth * 0.25f, 0.012f});
      // Right-handed basis: X = left = cross(up, fwd), Y = up, Z = fwd.
      glm::vec3 footLeft = -footRight;
      rotation = basisQuat(footLeft, footUp, footFwd);
      dir = footFwd;
      radius = soleHalfH;
      center = start + footFwd * (footLen * 0.22f) - footUp * (soleHalfH * 0.40f);
      shape = new JPH::BoxShape(
          toVec({footWidth * 0.5f, soleHalfH, footLen * 0.5f}), convexR);
      break;
    }
    default: {
      int next = firstChildPart(int(i));
      glm::vec3 end = next >= 0 ? jointPos(joints[next]) : start + charUp * (0.10f * hs);
      radius = std::clamp(0.05f * hs, 0.02f, 0.12f);
      shape = makeCapsuleSpan(start, end, radius, 1.0f, center, rotation, dir);
      break;
    }
    }

    partDir[i] = dir;
    partRadius[i] = radius;

    auto &b = settings->mParts.emplace_back();
    b.SetShape(shape.GetPtr());
    b.mPosition = toRVec(tr.position + glm::dvec3(center));
    b.mRotation = toQuat(rotation);
    applyCommonBodySettings(b);
    if (role == HB::LeftFoot || role == HB::RightFoot)
      b.mFriction = 0.92f;
    else if (role == HB::LeftHand || role == HB::RightHand)
      b.mFriction = 0.74f;
    b.mMassPropertiesOverride.mMass =
        std::max(0.25f, totalMass * (anatomicalMassShare(role) / massShareSum));
    if (i == 0)
      rootOffset = center;
    world.push_back(composeMatrix(center, rotation));
  }

  // 3. Configure anatomical joint constraints in WorldSpace.
  const float frictionScale = std::clamp(totalMass / 65.f * hs, 0.1f, 6.f);
  for (size_t i = 1; i < joints.size(); ++i) {
    const int pIdx = skelJoints[i].mParentJointIndex;
    const HB role = jointRole[i];
    const glm::dvec3 worldPivot = tr.position + glm::dvec3(jointPos(joints[i]));
    const glm::vec3 dChild = partDir[i];
    const glm::vec3 dParent = pIdx >= 0 ? partDir[pIdx] : charUp;
    auto &b = settings->mParts[i];

    switch (role) {
    case HB::LeftLowerLeg:
    case HB::RightLowerLeg: {
      // True 1-DOF hinge: calf bends backward only (0 deg .. +135 deg).
      b.mToParent = makeAnatomicalHinge(worldPivot, dParent, dChild, -charForward,
                                        charForward, charRight, 135.f, 0.f,
                                        1.1f * frictionScale);
      break;
    }
    case HB::LeftLowerArm:
    case HB::RightLowerArm: {
      // True 1-DOF hinge: forearm bends forward only (0 deg .. +135 deg).
      b.mToParent = makeAnatomicalHinge(worldPivot, dParent, dChild, charForward,
                                        charForward, charRight, 135.f, 0.f,
                                        0.55f * frictionScale);
      break;
    }
    case HB::Spine:
      b.mToParent = makeSwingTwist(worldPivot, dChild, charRight, dChild,
                                   charRight, 22.f, 18.f, -18.f, 18.f,
                                   4.0f * frictionScale);
      break;
    case HB::Chest:
    case HB::UpperChest:
      b.mToParent = makeSwingTwist(worldPivot, dChild, charRight, dChild,
                                   charRight, 20.f, 16.f, -18.f, 18.f,
                                   3.5f * frictionScale);
      break;
    case HB::Neck:
      b.mToParent = makeSwingTwist(worldPivot, dChild, charRight, dChild,
                                   charRight, 32.f, 28.f, -38.f, 38.f,
                                   0.85f * frictionScale);
      break;
    case HB::Head:
      b.mToParent = makeSwingTwist(worldPivot, dChild, charRight, dChild,
                                   charRight, 32.f, 28.f, -40.f, 40.f,
                                   0.65f * frictionScale);
      break;
    case HB::LeftUpperLeg:
    case HB::RightUpperLeg: {
      // Reference the torso, not the current thigh. Even a seated rider must
      // be able to straighten the legs and must not fold through the chest.
      const float sideSign = (role == HB::LeftUpperLeg) ? -1.f : 1.f;
      glm::vec3 hipCenter = safeNormalize(
          -charUp * std::cos(42.f * kDeg) +
              charForward * std::sin(42.f * kDeg) +
              charRight * (sideSign * std::sin(10.f * kDeg)),
          dChild);
      b.mToParent = makeSwingTwist(worldPivot, hipCenter, charRight, dChild,
                                   charRight, 68.f, 36.f, -28.f, 28.f,
                                   2.5f * frictionScale);
      break;
    }
    case HB::LeftUpperArm:
    case HB::RightUpperArm: {
      // Bias the shoulder cone outward and slightly forward so arms sweep
      // naturally around the body instead of folding backwards through the spine.
      const glm::vec3 outDir =
          (role == HB::LeftUpperArm) ? -charRight : charRight;
      const glm::vec3 twistBias =
          safeNormalize(dChild + charForward * 0.42f + outDir * 0.35f, dChild);
      b.mToParent = makeSwingTwist(worldPivot, twistBias, charForward, dChild,
                                   charForward, 62.f, 58.f, -40.f, 40.f,
                                   2.0f * frictionScale);
      break;
    }
    case HB::LeftHand:
    case HB::RightHand:
      b.mToParent = makeSwingTwist(worldPivot, dChild, charRight, dChild,
                                   charRight, 35.f, 28.f, -20.f, 20.f,
                                   0.18f * frictionScale);
      break;
    case HB::LeftFoot:
    case HB::RightFoot: {
      // Foot twist axis points down/forward; plane axis lateral => normal limits
      // plantar/dorsiflexion (~26 deg), plane limits inversion/eversion (~18 deg).
      glm::vec3 ankleAxis = safeNormalize(dParent, -charUp);
      b.mToParent = makeSwingTwist(worldPivot, ankleAxis, charRight, ankleAxis,
                                   charRight, 26.f, 18.f, -12.f, 12.f,
                                   1.0f * frictionScale);
      break;
    }
    default:
      b.mToParent = makeSwingTwist(worldPivot, dChild, charRight, dChild,
                                   charRight, 35.f, 35.f, -20.f, 20.f,
                                   1.0f * frictionScale);
      break;
    }
  }

  local.resize(part.size());
  for (int i : rig->order)
    local[i] =
        glm::inverse(world[std::max(part[i], 0)]) * model * pose.global[i];

  // Store each joint pivot in its parent body's coordinates for rendering.
  parentAnchors.resize(joints.size());
  for (size_t i = 1; i < joints.size(); ++i) {
    const int parent = skelJoints[i].mParentJointIndex;
    parentAnchors[i] = glm::vec3(glm::inverse(world[parent]) *
                                 glm::vec4(jointPos(joints[i]), 1.f));
  }

  // Disable parent-child collisions, plus noisy overlapping neighbor pairs
  // while keeping limbs-vs-torso and floor collisions active.
  settings->DisableParentChildCollisions();
  if (!settings->mParts.empty()) {
    auto *table = const_cast<JPH::GroupFilterTable *>(
        static_cast<const JPH::GroupFilterTable *>(
            settings->mParts[0].mCollisionGroup.GetGroupFilter()));
    if (table) {
      for (int i = 0; i < int(joints.size()); ++i) {
        for (int j = i + 1; j < int(joints.size()); ++j) {
          const HB ri = jointRole[i], rj = jointRole[j];
          bool disable = false;
          // Only disable genuinely overlapping adjacent torso/neck pairs so
          // arms, forearms, hands, head, and legs actually collide with the body!
          if ((ri == HB::Hips && isUpperTorsoRole(rj)) ||
              (rj == HB::Hips && isUpperTorsoRole(ri)))
            disable = true;
          else if (isUpperTorsoRole(ri) && isUpperTorsoRole(rj))
            disable = true;
          else if ((ri == HB::Neck && (rj == HB::Chest || rj == HB::UpperChest)) ||
                   (rj == HB::Neck && (ri == HB::Chest || ri == HB::UpperChest)))
            disable = true;
          else if ((ri == HB::LeftUpperLeg && rj == HB::RightUpperLeg) ||
                   (ri == HB::RightUpperLeg && rj == HB::LeftUpperLeg)) {
            float d = glm::distance(jointPos(joints[i]), jointPos(joints[j]));
            if (d < partRadius[i] + partRadius[j] + 0.004f * hs)
              disable = true;
          }
          if (disable)
            table->DisableCollision(JPH::CollisionGroup::SubGroupID(i),
                                    JPH::CollisionGroup::SubGroupID(j));
        }
      }
    }
  }

  settings->CalculateBodyIndexToConstraintIndex();
  settings->CalculateConstraintIndexToBodyIdxPair();
  body = settings->CreateRagdoll(entt::to_integral(e), entt::to_integral(e),
                                 &system);
  return body != nullptr;
}

void RagdollPose::inheritMotion(JPH::PhysicsSystem &system, const Transform &tr,
                                const AnimationRuntime &rt, glm::vec3 velocity,
                                glm::vec3 angularVelocity, float step) {
  auto limited = [](glm::vec3 v, float maximum) {
    const float speed = glm::length(v);
    if (!std::isfinite(speed))
      return glm::vec3(0.f);
    return speed > maximum ? v * (maximum / speed) : v;
  };
  velocity = limited(velocity, 30.f);
  angularVelocity = limited(angularVelocity, 15.f);
  // Use two fixed-step samples, never differences between interpolated renders.
  // A seek or the first frame has no continuous motion history.
  const bool animated = rt.poseValid && step > 1e-5f &&
      rt.previousPose.size() == part.size() && rt.currentPose.size() == part.size();
  PoseSampler before, after;
  if (animated) {
    before.computeGlobal(*rig, rt.previousPose);
    after.computeGlobal(*rig, rt.currentPose);
  }
  const glm::quat rotation(glm::radians(tr.angles));
  auto &bi = system.GetBodyInterface();
  for (size_t i = 0; i < joints.size(); ++i) {
    const glm::vec3 center(world[i][3]);
    glm::vec3 linear = velocity + glm::cross(angularVelocity, center);
    glm::vec3 spin = angularVelocity;
    if (animated) {
      const int j = joints[i];
      auto orientation = [&](const glm::mat4 &m) {
        return rotation * boneRotation(m);
      };
      auto delta = orientation(after.global[j]) * glm::conjugate(orientation(before.global[j]));
      if (delta.w < 0.f)
        delta = -delta;
      const glm::vec3 v(delta.x, delta.y, delta.z);
      const float len = glm::length(v);
      const glm::vec3 omega = len > 1e-6f
          ? limited(v * (2.f * std::atan2(len, delta.w) / (step * len)), 15.f)
          : glm::vec3(0.f);
      const glm::vec3 pivotVelocity = rotation *
          (glm::vec3(after.global[j][3] - before.global[j][3]) * tr.scale / step);
      const glm::vec3 pivot(world[i] * local[j][3]);
      linear += limited(pivotVelocity + glm::cross(omega, center - pivot), 9.f);
      spin += omega;
    }
    bi.SetLinearAndAngularVelocity(body->GetBodyID(int(i)),
                                   toVec(limited(linear, 30.f)), toVec(limited(spin, 15.f)));
  }
}

void RagdollPose::sync(JPH::PhysicsSystem &system, Transform &tr) {
  auto &bi = system.GetBodyInterface();
  previousOrigin = tr.position;
  previousWorld = world;
  tr.position =
      fromRVec(bi.GetPosition(body->GetBodyID(0))) - glm::dvec3(rootOffset);
  for (int i = 0; i < int(world.size()); ++i) {
    auto id = body->GetBodyID(i);
    auto r = bi.GetRotation(id);
    world[i] = composeMatrix(
        glm::vec3(fromRVec(bi.GetPosition(id)) - tr.position),
        {r.GetW(), r.GetX(), r.GetY(), r.GetZ()});
  }
}

void RagdollPose::apply(const Transform &tr, AnimationRuntime &rt,
                        const AnimationConfig &cfg, float alpha) {
  auto rot = glm::quat(glm::radians(tr.angles));
  auto inv = glm::inverse(glm::scale(glm::mat4_cast(rot), tr.scale));
  auto &global = rt.sampler.global;
  global.resize(part.size());
  renderParts.resize(world.size());
  for (size_t i = 0; i < world.size(); ++i) {
    auto &m = renderParts[i];
    m = world[i];
    if (alpha < 1.f && previousWorld.size() == world.size()) {
      const auto &prev = previousWorld[i];
      m = composeMatrix(glm::mix(glm::vec3(prev[3]), glm::vec3(m[3]), alpha),
                        glm::slerp(glm::quat_cast(prev), glm::quat_cast(m), alpha));
    }
    // Keep limbs joined even when the solver leaves a small error after
    // impact or the two bodies have rotated through different angles.
    if (i && !parentAnchors.empty()) {
      const int parent = part[rig->nodes[joints[i]].parent];
      const auto anchor = renderParts[parent] * glm::vec4(parentAnchors[i], 1.f);
      m[3] += anchor - m * local[joints[i]][3];
    }
  }
  for (int i : rig->order)
    global[i] = inv * renderParts[std::max(part[i], 0)] * local[i];
  evaluateSockets(*rig, global, glm::mix(previousOrigin, tr.position, double(alpha)),
                  rot, tr.scale.y, cfg.sockets,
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
