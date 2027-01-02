#include <Game.hpp>
#include "ragdoll.hpp"
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

using namespace fr;

namespace {
void expect(bool ok, const char *msg) {
  if (!ok)
    throw std::runtime_error(msg);
}

struct JoltEnv {
  JPH::BroadPhaseLayerInterfaceTable layers{2, 2};
  JPH::ObjectLayerPairFilterTable pairs{2};
  std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterTable> broad;
  JPH::TempAllocatorImplWithMallocFallback arena{16 * 1024 * 1024};
  JPH::JobSystemThreadPool jobs{JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, 2};
  JPH::PhysicsSystem system;

  JoltEnv() {
    if (!JPH::Factory::sInstance) {
      JPH::RegisterDefaultAllocator();
      JPH::Factory::sInstance = new JPH::Factory;
      JPH::RegisterTypes();
    }
    layers.MapObjectToBroadPhaseLayer(0, JPH::BroadPhaseLayer(0));
    layers.MapObjectToBroadPhaseLayer(1, JPH::BroadPhaseLayer(1));
    pairs.EnableCollision(0, 1);
    pairs.EnableCollision(1, 1);
    broad = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(layers, 2, pairs, 2);
    system.Init(4096, 0, 8192, 4096, layers, *broad, pairs);
    auto &bi = system.GetBodyInterface();
    JPH::BodyCreationSettings floor(new JPH::BoxShape({50.f, 0.5f, 50.f}),
                                    {0.0, -0.5, 0.0}, JPH::Quat::sIdentity(),
                                    JPH::EMotionType::Static, 0);
    floor.mFriction = 0.7f;
    bi.CreateAndAddBody(floor, JPH::EActivation::DontActivate);
  }
  ~JoltEnv() = default;
};

// Build a synthetic CC4/CC5-style split-pelvis humanoid rig (Y-up, +Z forward,
// Left = +X, Right = -X, A-pose arms) including twist bones and toe bones.
std::shared_ptr<Skin> makeSplitPelvisHumanoid() {
  auto rig = std::make_shared<Rig>();
  auto add = [&](const char *name, int parent, glm::vec3 t) {
    int idx = int(rig->nodes.size());
    Rig::Node n;
    n.name = name;
    n.parent = parent;
    n.rest.translation = t;
    rig->nodes.push_back(std::move(n));
    rig->order.push_back(idx);
    return idx;
  };

  int root = add("CC_Base_BoneRoot", -1, {0, 0, 0});
  int hip = add("CC_Base_Hip", root, {0, 0.96f, 0});
  int pelvis = add("CC_Base_Pelvis", hip, {0, 0, 0});
  int waist = add("CC_Base_Waist", hip, {0, 0.07f, 0.01f});
  int spine1 = add("CC_Base_Spine01", waist, {0, 0.05f, 0});
  int spine2 = add("CC_Base_Spine02", spine1, {0, 0.14f, 0});
  int neck1 = add("CC_Base_NeckTwist01", spine2, {0, 0.25f, 0});
  int neck2 = add("CC_Base_NeckTwist02", neck1, {0, 0.04f, 0});
  add("CC_Base_Head", neck2, {0, 0.04f, 0});

  // Arms (A-pose, Left=+X, Right=-X) + Twist decoys
  int lClav = add("CC_Base_L_Clavicle", spine2, {0.05f, 0.20f, 0});
  int lUp = add("CC_Base_L_Upperarm", lClav, {0.11f, 0, 0});
  add("CC_Base_L_UpperarmTwist01", lUp, {0.05f, -0.05f, 0});
  int lLow = add("CC_Base_L_Forearm", lUp, {0.20f, -0.19f, 0});
  add("CC_Base_L_ForearmTwist01", lLow, {0.05f, -0.05f, 0});
  add("CC_Base_L_Hand", lLow, {0.17f, -0.17f, 0});

  int rClav = add("CC_Base_R_Clavicle", spine2, {-0.05f, 0.20f, 0});
  int rUp = add("CC_Base_R_Upperarm", rClav, {-0.11f, 0, 0});
  add("CC_Base_R_UpperarmTwist01", rUp, {-0.05f, -0.05f, 0});
  int rLow = add("CC_Base_R_Forearm", rUp, {-0.20f, -0.19f, 0});
  add("CC_Base_R_ForearmTwist01", rLow, {-0.05f, -0.05f, 0});
  add("CC_Base_R_Hand", rLow, {-0.17f, -0.17f, 0});

  // Legs + Twist decoys + Toes
  int lThigh = add("CC_Base_L_Thigh", pelvis, {0.09f, -0.02f, 0});
  add("CC_Base_L_ThighTwist01", lThigh, {0, -0.15f, 0});
  int lCalf = add("CC_Base_L_Calf", lThigh, {0, -0.43f, 0});
  add("CC_Base_L_CalfTwist01", lCalf, {0, -0.15f, 0});
  int lFoot = add("CC_Base_L_Foot", lCalf, {0, -0.43f, 0});
  add("CC_Base_L_ToeBase", lFoot, {0, 0, 0.14f});

  int rThigh = add("CC_Base_R_Thigh", pelvis, {-0.09f, -0.02f, 0});
  add("CC_Base_R_ThighTwist01", rThigh, {0, -0.15f, 0});
  int rCalf = add("CC_Base_R_Calf", rThigh, {0, -0.43f, 0});
  add("CC_Base_R_CalfTwist01", rCalf, {0, -0.15f, 0});
  int rFoot = add("CC_Base_R_Foot", rCalf, {0, -0.43f, 0});
  add("CC_Base_R_ToeBase", rFoot, {0, 0, 0.14f});

  // Decoy jaw root (must NOT be picked as HumanoidBone::Root!)
  add("CC_Base_JawRoot", neck2, {0, 0.03f, 0.05f});

  rig->buildIndices();
  auto skin = std::make_shared<Skin>();
  skin->rig = rig;
  for (int i = 0; i < int(rig->nodes.size()); ++i) {
    skin->joints.push_back(i);
    skin->inverseBind.emplace_back(1.f);
  }
  return skin;
}

float deg(float rad) { return rad * 180.f / glm::pi<float>(); }

void runDropTest(const char *label, std::shared_ptr<Skin> skin,
                 glm::dvec3 startPos, glm::vec3 startImpulse) {
  JoltEnv env;
  entt::registry reg;
  auto e = reg.create();
  reg.emplace<Identity>(e).name = label;
  auto &tr = reg.emplace<Transform>(e);
  tr.position = startPos;
  reg.emplace<PhysicsBody>(e).type = Body::Character;
  auto &rt = reg.emplace<AnimationRuntime>(e);
  rt.bindSkin(skin);
  auto &anim = reg.emplace<Animator>(e);
  rt.sampler.evaluate(*skin->rig, anim);

  BoneMapping bm;
  bm.autoMap(*skin->rig, false);
  expect(bm.resolve(*skin->rig, HumanoidBone::Root) !=
             skin->rig->findNode("CC_Base_JawRoot"),
         "Root must not map to JawRoot");
  if (skin->rig->findNode("CC_Base_NeckTwist01") >= 0) {
    expect(bm.resolve(*skin->rig, HumanoidBone::Neck) ==
               skin->rig->findNode("CC_Base_NeckTwist01"),
           "Neck prefers shallower NeckTwist01");
  }
  if (skin->rig->findNode("CC_Base_L_ToeBase") >= 0) {
    expect(bm.resolve(*skin->rig, HumanoidBone::LeftToes) ==
               skin->rig->findNode("CC_Base_L_ToeBase"),
           "LeftToes maps CC_Base_L_ToeBase");
  }

  RagdollPose doll;
  expect(doll.create(env.system, reg, e), "RagdollPose::create failed");
  const size_t bodyCount = doll.body->GetBodyCount();
  expect(bodyCount >= 14, "Humanoid ragdoll must have >= 14 bodies");

  doll.body->AddToPhysicsSystem(JPH::EActivation::Activate);
  doll.body->SetLinearVelocity({startImpulse.x, startImpulse.y, startImpulse.z});

  const auto &bi = env.system.GetBodyInterface();
  int hingeCount = 0;
  int swingTwistCount = 0;
  int headBodyIdx = -1;
  std::vector<std::pair<std::string, int>> hinges;

  for (size_t i = 0; i < bodyCount; ++i) {
    std::string nm = skin->rig->nodes[std::distance(
        doll.part.begin(), std::find(doll.part.begin(), doll.part.end(), int(i)))].name;
    // Find exact part index for Head.
    if (nm.find("Head") != std::string::npos || nm.find("head") != std::string::npos)
      headBodyIdx = int(i);
  }
  // Use exact BoneMapping index for head.
  if (int hn = bm.resolve(*skin->rig, HumanoidBone::Head); hn >= 0)
    headBodyIdx = doll.part[hn];

  for (size_t ci = 0; ci < doll.body->GetConstraintCount(); ++ci) {
    auto *c = doll.body->GetConstraint(int(ci));
    if (!c)
      continue;
    if (c->GetSubType() == JPH::EConstraintSubType::Hinge) {
      ++hingeCount;
      auto *hc = static_cast<JPH::HingeConstraint *>(c);
      int b2Idx = -1;
      for (size_t biIdx = 0; biIdx < bodyCount; ++biIdx)
        if (doll.body->GetBodyID(int(biIdx)) == hc->GetBody2()->GetID())
          b2Idx = int(biIdx);
      std::string bname = "hinge_" + std::to_string(ci);
      if (b2Idx >= 0) {
        for (int n = 0; n < int(doll.part.size()); ++n) {
          if (doll.part[n] == b2Idx &&
              (n == bm.resolve(*skin->rig, HumanoidBone::LeftLowerLeg) ||
               n == bm.resolve(*skin->rig, HumanoidBone::RightLowerLeg) ||
               n == bm.resolve(*skin->rig, HumanoidBone::LeftLowerArm) ||
               n == bm.resolve(*skin->rig, HumanoidBone::RightLowerArm))) {
            bname = skin->rig->nodes[n].name;
            break;
          }
        }
      }
      hinges.emplace_back(bname, int(ci));
    } else if (c->GetSubType() == JPH::EConstraintSubType::SwingTwist) {
      ++swingTwistCount;
    }
  }
  expect(hingeCount == 4, "Humanoid ragdoll must have 4 hinge constraints (knees + elbows)");

  double minHeadY = 1e9;
  float minHingeDeg = 1e9f;
  float maxHingeDeg = -1e9f;

  constexpr float dt = 1.f / 60.f;
  for (int step = 0; step < 300; ++step) {
    expect(env.system.Update(dt, 1, &env.arena, &env.jobs) ==
               JPH::EPhysicsUpdateError::None,
           "Jolt update error");
    for (size_t i = 0; i < bodyCount; ++i) {
      auto p = bi.GetPosition(doll.body->GetBodyID(int(i)));
      auto r = bi.GetRotation(doll.body->GetBodyID(int(i)));
      expect(std::isfinite(p.GetX()) && std::isfinite(p.GetY()) &&
                 std::isfinite(p.GetZ()) && std::isfinite(r.GetW()),
             "Non-finite ragdoll body transform");
    }
    if (headBodyIdx >= 0)
      minHeadY = std::min(minHeadY, bi.GetPosition(doll.body->GetBodyID(headBodyIdx)).GetY());
    for (const auto &[hname, ci] : hinges) {
      auto *hc = static_cast<JPH::HingeConstraint *>(doll.body->GetConstraint(ci));
      float ang = deg(hc->GetCurrentAngle());
      minHingeDeg = std::min(minHingeDeg, ang);
      maxHingeDeg = std::max(maxHingeDeg, ang);
      if (!(ang >= -10.f && ang <= 145.f)) {
        fprintf(stderr, "HINGE VIOLATION %s step=%d angle=%.2f deg\n",
                hname.c_str(), step, ang);
        expect(false, "Anatomical knee/elbow hinge angle out of [-10, +145] deg");
      }
    }
    if (step == 59 || step == 119 || step == 179 || step == 239 || step == 299) {
      auto pp = bi.GetPosition(doll.body->GetBodyID(0));
      auto pv = bi.GetLinearVelocity(doll.body->GetBodyID(0));
      double hy = headBodyIdx >= 0 ? bi.GetPosition(doll.body->GetBodyID(headBodyIdx)).GetY() : 0.0;
      printf("   t=%.1fs pelvis=(%.2f, %.2f, %.2f) headY=%.2f speed=%.3f\n",
             (step + 1) * dt, pp.GetX(), pp.GetY(), pp.GetZ(), hy, pv.Length());
    }
  }

  auto pelvisPos = bi.GetPosition(doll.body->GetBodyID(0));
  auto pelvisVel = bi.GetLinearVelocity(doll.body->GetBodyID(0));
  float finalSpeed = pelvisVel.Length();
  printf("[%s] bodies=%zu hinges=%d swingTwist=%d pelvisY=%.3f speed=%.3f minHeadY=%.3f hingeRange=[%.1f, %.1f] deg\n",
         label, bodyCount, hingeCount, swingTwistCount, pelvisPos.GetY(),
         finalSpeed, minHeadY, minHingeDeg, maxHingeDeg);
  for (const auto &[hname, ci] : hinges) {
    auto *hc = static_cast<JPH::HingeConstraint *>(doll.body->GetConstraint(ci));
    printf("   hinge %-24s final=%.1f deg (limits=[%.1f, %.1f])\n",
           hname.c_str(), deg(hc->GetCurrentAngle()),
           deg(hc->GetLimitsMin()), deg(hc->GetLimitsMax()));
  }

  expect(pelvisPos.GetY() < 0.35 && pelvisPos.GetY() > -0.05,
         "Pelvis must settle onto floor");
  expect(finalSpeed < 0.5f, "Ragdoll must settle smoothly");
  expect(minHeadY > -0.08, "Head must not sink into floor");

  doll.sync(env.system, tr);
  doll.apply(tr, rt, {});
  expect(rt.skinPalette.size() == skin->joints.size(), "Skin palette updated");
  doll.body->RemoveFromPhysicsSystem();
}

void testMotionHandoff() {
  JoltEnv env;
  entt::registry reg;
  auto skin = makeSplitPelvisHumanoid();
  auto e = reg.create();
  reg.emplace<Identity>(e);
  auto &tr = reg.emplace<Transform>(e);
  tr.position = {0, 4, 0};
  auto &rt = reg.emplace<AnimationRuntime>(e);
  rt.bindSkin(skin);
  const auto &rig = *skin->rig;
  for (const auto &node : rig.nodes)
    rt.previousPose.push_back(node.rest);
  rt.currentPose = rt.previousPose;
  rt.poseValid = true;
  auto pose = [&] { rt.sampler.computeGlobal(rig, rt.currentPose); };
  pose();
  const int head = rig.findNode("CC_Base_Head");
  const int arm = rig.findNode("CC_Base_L_Forearm");
  const int hand = rig.findNode("CC_Base_L_Hand");
  auto &bi = env.system.GetBodyInterface();
  auto headSize = [&](const RagdollPose &d) {
    return bi.GetShape(d.body->GetBodyID(d.part[head]))->GetLocalBounds().GetSize().GetY();
  };
  RagdollPose standing;
  expect(standing.create(env.system, reg, e), "standing ragdoll");
  const float height = headSize(standing);
  for (auto side : {"L", "R"}) {
    const std::string prefix = std::string("CC_Base_") + side;
    rt.currentPose[rig.findNode(prefix + "_Thigh")].rotation =
        glm::angleAxis(-glm::half_pi<float>(), glm::vec3(1,0,0));
    rt.currentPose[rig.findNode(prefix + "_Calf")].rotation =
        glm::angleAxis(glm::half_pi<float>(), glm::vec3(1,0,0));
  }
  rt.previousPose = rt.currentPose;
  rt.currentPose[arm].rotation = glm::angleAxis(0.06f, glm::vec3(1,0,0));
  pose();
  RagdollPose seated;
  expect(seated.create(env.system, reg, e), "seated ragdoll");
  expect(std::abs(height - headSize(seated)) < 1e-5f, "posture changed skull size");
  seated.body->AddToPhysicsSystem(JPH::EActivation::Activate);
  constexpr float dt = 1.f / 60.f;
  seated.inheritMotion(env.system, tr, rt, {0,0,6}, {2,0,0}, dt);
  auto headId = seated.body->GetBodyID(seated.part[head]);
  auto armId = seated.body->GetBodyID(seated.part[arm]);
  expect(std::abs(bi.GetLinearVelocity(headId).GetZ() -
                  (6.f + 2.f * seated.world[seated.part[head]][3].y)) < .001f,
         "rider lost chassis point velocity");
  expect(std::abs(bi.GetAngularVelocity(armId).GetX() - 5.6f) < .001f,
         "animated forearm lost angular velocity");
  rt.previousPose.clear();
  seated.inheritMotion(env.system, tr, rt, {0,0,6}, {}, dt);
  expect(bi.GetAngularVelocity(armId).Length() < 1.e-5f, "seek introduced spin");
  const float forearmLength = glm::distance(glm::vec3(rt.sampler.global[arm][3]),
                                            glm::vec3(rt.sampler.global[hand][3]));
  for (int tick = 0; tick < 180; ++tick) {
    expect(env.system.Update(dt, 2, &env.arena, &env.jobs) ==
           JPH::EPhysicsUpdateError::None, "rider fall");
    seated.sync(env.system, tr);
    seated.apply(tr, rt, {}, .5f);
    const float length = glm::distance(glm::vec3(rt.sampler.global[arm][3]),
                                       glm::vec3(rt.sampler.global[hand][3]));
    expect(std::abs(length - forearmLength) < .0001f, "interpolated limb stretched");
  }
  expect(bi.GetPosition(headId).GetY() > 0.06, "rider head went through floor");
  seated.body->RemoveFromPhysicsSystem();
  puts("PASS: seated pose, rider momentum, animation velocity and limb interpolation");
}

void testGameToggleAndRecovery() {
  Object floor;
  floor.body = Body::Static;
  floor.pos = {0, -0.5, 0};
  floor.size = {20, 1, 20};
  Object npc;
  npc.body = Body::Character;
  npc.pos = {0, 0, 0};
  Game game({floor, npc}, {}, [](auto) {});
  auto id = game.findByGuid(npc.guid);
  auto skin = makeSplitPelvisHumanoid();
  game.bindSkin(id, skin);

  expect(game.setRagdoll(id, true), "Game::setRagdoll(true)");
  for (int i = 0; i < 180; ++i)
    game.tickFixed(1.f / 60.f, {});
  expect(game.setRagdoll(id, false), "Game::setRagdoll(false)");
  auto tr = game.registry().get<Transform>(id);
  expect(std::isfinite(tr.position.x) && std::isfinite(tr.position.y) &&
             std::isfinite(tr.position.z) && tr.position.y >= -0.05,
         "Character recovered cleanly above ground");
  printf("[GameToggle] restored pos=(%.3f, %.3f, %.3f)\n",
         tr.position.x, tr.position.y, tr.position.z);
  auto &actor = game.mutableRegistry().get<Transform>(id);
  actor.position = {0, 4, 0};
  actor.angles = {35, 40, 100};
  expect(game.setRagdoll(id, true), "tipped rider release");
  game.tickFixed(1.f / 60.f, {});
  const auto start = actor.position;
  game.applyImpulse(id, {130, 0, 0});
  for (int i = 0; i < 15; ++i)
    game.tickFixed(1.f / 60.f, {});
  const auto dx = actor.position.x - start.x;
  expect(dx > .15 && dx < 1.5, "ragdoll ignored or multiplied an external impulse");
  for (int i = 0; i < 200; ++i)
    game.tickFixed(1.f / 60.f, {});
  expect(game.setRagdoll(id, false), "tipped rider recovery");
  expect(std::abs(actor.angles.x) < .001f && std::abs(actor.angles.z) < .001f &&
         std::abs(actor.position.y - .01) < .02, "recovered tilted or off ground");
  printf("[RiderRecovery] impulse dx=%.3f restored Y=%.3f\n", dx, actor.position.y);
}

void testAltyshkaIfPresent() {
  const std::filesystem::path glb =
      R"(C:\Users\wayzer\Documents\FarReachProjects\Vetrodolsk_Test\Assets\Altyshka_Optimized.glb)";
  std::error_code ec;
  if (!std::filesystem::is_regular_file(glb, ec)) {
    puts("[Altyshka] skipped (asset not present)");
    return;
  }
  auto meshes = loadGltf(glb);
  std::shared_ptr<const Skin> skin;
  for (const auto &m : meshes) {
    if (m.skin && m.skin->rig) {
      skin = m.skin;
      break;
    }
  }
  expect(skin != nullptr, "Altyshka GLB has skinned rig");
  BoneMapping bm;
  bm.autoMap(*skin->rig, false);
  puts("[Altyshka] mapped bones:");
  for (int i = 0; i < int(HumanoidBone::Count); ++i) {
    int n = bm.resolve(*skin->rig, HumanoidBone(i));
    printf("   %-16s -> %s\n", humanoidBoneKey(HumanoidBone(i)),
           n >= 0 ? skin->rig->nodes[n].name.c_str() : "(none)");
  }
  // Drop forward and also sideways to stress knees/elbows/head/pelvis!
  runDropTest("Altyshka_Fwd", std::const_pointer_cast<Skin>(skin), {0, 0.2, 0},
              {0, 0, 1.5f});
  runDropTest("Altyshka_Side", std::const_pointer_cast<Skin>(skin), {0, 0.2, 0},
              {2.0f, 0, -0.5f});
}

} // namespace

int main() try {
  setvbuf(stdout, nullptr, _IONBF, 0);
  // Let Game's static Jolt Registry own global Jolt lifetime cleanly.
  testGameToggleAndRecovery();
  testMotionHandoff();
  auto skin = makeSplitPelvisHumanoid();
  runDropTest("Synthetic_Fwd", skin, {0, 0.2, 0}, {0, 0, 1.5f});
  runDropTest("Synthetic_Back", skin, {0, 0.2, 0}, {0, 0, -2.0f});
  testAltyshkaIfPresent();
  puts("RagdollTest OK");
  return 0;
} catch (const std::exception &e) {
  fprintf(stderr, "FAIL: %s\n", e.what());
  return 1;
}
