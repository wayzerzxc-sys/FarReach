#include <AnimationSystem.hpp>
#include <cmath>
#include <cstdio>
#include <stdexcept>

using namespace fr;

static void expect(bool ok, const char *msg) {
  if (!ok)
    throw std::runtime_error(msg);
}

static bool near(float a, float b, float eps = 1e-3f) {
  return std::isfinite(a) && std::abs(a - b) <= eps;
}

static bool nearV(glm::vec3 a, glm::vec3 b, float eps = 1e-2f) {
  return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z) &&
         glm::length(a - b) <= eps;
}

// Build a synthetic humanoid test rig with Root, Hips, Spine, Neck, Head,
// Left/Right Legs, Right Arm, and an arbitrary 4-bone tail chain.
static std::shared_ptr<Skin> makeTestSkin() {
  auto rig = std::make_shared<Rig>();
  auto addNode = [&](const char *name, int parent, glm::vec3 pos) {
    int idx = int(rig->nodes.size());
    Rig::Node n;
    n.name = name;
    n.parent = parent;
    n.rest.translation = pos;
    rig->nodes.push_back(std::move(n));
    rig->order.push_back(idx);
    return idx;
  };

  int root = addNode("Root", -1, {0, 0, 0});
  int hips = addNode("mixamorig:Hips", root, {0, 1.0f, 0});
  int spine = addNode("mixamorig:Spine", hips, {0, 0.25f, 0});
  int neck = addNode("mixamorig:Neck", spine, {0, 0.35f, 0});
  addNode("mixamorig:Head", neck, {0, 0.15f, 0});

  int armR = addNode("mixamorig:RightArm", spine, {0.2f, 0.2f, 0});
  int foreR = addNode("mixamorig:RightForeArm", armR, {0.3f, 0, 0});
  addNode("mixamorig:RightHand", foreR, {0.3f, 0, 0});

  int lUp = addNode("mixamorig:LeftUpLeg", hips, {-0.1f, 0, 0});
  int lLow = addNode("mixamorig:LeftLeg", lUp, {0, -0.45f, 0});
  addNode("mixamorig:LeftFoot", lLow, {0, -0.45f, 0});

  int rUp = addNode("mixamorig:RightUpLeg", hips, {0.1f, 0, 0});
  int rLow = addNode("mixamorig:RightLeg", rUp, {0, -0.45f, 0});
  addNode("mixamorig:RightFoot", rLow, {0, -0.45f, 0});

  // 4-bone FABRIK chain
  int t0 = addNode("Chain0", root, {0, 1.0f, -0.2f});
  int t1 = addNode("Chain1", t0, {0, 0.3f, 0});
  int t2 = addNode("Chain2", t1, {0, 0.3f, 0});
  addNode("Chain3", t2, {0, 0.3f, 0});

  // Walk clip: Root moves +2m along Z, bounces +0.2m on Y, rotates +90deg yaw over 1s.
  Rig::Clip walk;
  walk.name = "Walk";
  walk.length = 1.0f;
  Rig::Track wt;
  wt.path = Rig::Track::Translation;
  wt.mode = Rig::Track::Linear;
  wt.node = root;
  wt.times = {0.f, 0.5f, 1.0f};
  wt.values = {{0, 0, 0, 0}, {0, 0.2f, 1.0f, 0}, {0, 0, 2.0f, 0}};
  walk.tracks.push_back(wt);

  Rig::Track wr;
  wr.path = Rig::Track::Rotation;
  wr.mode = Rig::Track::Linear;
  wr.node = root;
  glm::quat q0(1, 0, 0, 0);
  glm::quat q1 = glm::angleAxis(glm::radians(90.f), glm::vec3(0, 1, 0));
  wr.times = {0.f, 1.0f};
  wr.values = {{q0.x, q0.y, q0.z, q0.w}, {q1.x, q1.y, q1.z, q1.w}};
  walk.tracks.push_back(wr);
  rig->clips.push_back(walk);

  // Idle (in-place) clip: no root translation.
  Rig::Clip idle;
  idle.name = "Idle";
  idle.length = 1.0f;
  Rig::Track it;
  it.path = Rig::Track::Translation;
  it.mode = Rig::Track::Linear;
  it.node = hips;
  it.times = {0.f, 0.5f, 1.0f};
  it.values = {{0, 1.0f, 0, 0}, {0, 1.02f, 0, 0}, {0, 1.0f, 0, 0}};
  idle.tracks.push_back(it);
  rig->clips.push_back(idle);

  rig->buildIndices();

  auto skin = std::make_shared<Skin>();
  skin->rig = rig;
  for (int i = 0; i < int(rig->nodes.size()); ++i) {
    skin->joints.push_back(i);
    skin->inverseBind.emplace_back(1.0f);
  }
  return skin;
}

int main() try {
  auto skin = makeTestSkin();
  const Rig &rig = *skin->rig;

  // 1. Bone Mapping auto-detection (Mixamo prefixes).
  BoneMapping bm;
  bm.autoMap(rig);
  expect(bm.resolve(rig, HumanoidBone::Root) == rig.findNode("Root"), "AutoMap Root");
  expect(bm.resolve(rig, HumanoidBone::Hips) == rig.findNode("mixamorig:Hips"), "AutoMap Hips");
  expect(bm.resolve(rig, HumanoidBone::Head) == rig.findNode("mixamorig:Head"), "AutoMap Head");
  expect(bm.resolve(rig, HumanoidBone::RightHand) == rig.findNode("mixamorig:RightHand"), "AutoMap RightHand");
  expect(bm.resolve(rig, HumanoidBone::LeftFoot) == rig.findNode("mixamorig:LeftFoot"), "AutoMap LeftFoot");
  expect(bm.resolve(rig, HumanoidBone::RightFoot) == rig.findNode("mixamorig:RightFoot"), "AutoMap RightFoot");
  expect(findRootBone(rig) == rig.findNode("Root"), "Auto root bone detection");
  expect(findRootBone(rig, "mixamorig:Hips") == rig.findNode("mixamorig:Hips"), "Manual root bone");

  // 2. Root Motion: forward, loop wrap, axis masking, scaling, visual stripping.
  {
    Animator anim;
    anim.play("Walk", true, 0.f);
    RootMotionConfig rm;
    rm.enabled = true;
    rm.mode = RootMotionMode::ExtractOnly;
    rm.extractX = true;
    rm.extractY = false; // keep vertical bounce visual!
    rm.extractZ = true;
    rm.extractRotation = true;
    rm.weight = 1.0f;

    AnimationRuntime rt;
    rt.bindSkin(skin);

    float totalZ = 0.f;
    float totalYaw = 0.f;
    const float dt = 1.f / 60.f;
    // Run 1.5 loops (90 frames) at scale 2.0 -> should travel 2.0 * 1.5 * 2.0 = 6.0m on Z!
    for (int i = 0; i < 90; ++i) {
      auto d = AnimationSystem::updatePoseAndRootMotion(anim, rt, rm, {}, dt, 2.0f, true);
      expect(std::isfinite(d.translation.z) && std::abs(d.translation.y) < 1e-5f, "RM axis masking & finite");
      totalZ += d.translation.z;
      totalYaw += d.yawDegrees;
      // Visual root bone Z must stay stripped at rest (0) to prevent double movement!
      expect(std::abs(rt.sampler.blended[0].translation.z) < 1e-4f, "RM stripped visual Z");
    }
    // 1st frame initializes anchor, so ~89/90 * 6.0m = ~5.93m
    expect(totalZ > 5.7f && totalZ < 6.1f, "RM loop wrap forward scaled Z");
    expect(totalYaw > 125.f && totalYaw < 145.f, "RM loop wrap forward yaw");

    // 3. Negative playback speed across clip boundary.
    anim.speed = -1.0f;
    float backZ = 0.f;
    for (int i = 0; i < 60; ++i) {
      auto d = AnimationSystem::updatePoseAndRootMotion(anim, rt, rm, {}, dt, 1.0f, true);
      backZ += d.translation.z;
    }
    expect(backZ < -1.8f && backZ > -2.1f, "RM negative speed loop wrap");

    // 4. Teleport protection on seek and pause.
    anim.seek(0.9);
    auto seekD = AnimationSystem::updatePoseAndRootMotion(anim, rt, rm, {}, dt, 1.0f, false);
    expect(glm::length(seekD.translation) < 1e-5f, "RM seek teleport protection");
    anim.paused = true;
    auto pauseD = AnimationSystem::updatePoseAndRootMotion(anim, rt, rm, {}, dt, 1.0f, true);
    expect(glm::length(pauseD.translation) < 1e-5f, "RM pause zero delta");

    // 5. Crossfade blending & in-place clip.
    anim.paused = false;
    anim.speed = 1.0f;
    anim.play("Idle", true, 0.2f);
    float fadeZ = 0.f;
    for (int i = 0; i < 12; ++i) {
      auto d = AnimationSystem::updatePoseAndRootMotion(anim, rt, rm, {}, dt, 1.0f, true);
      fadeZ += d.translation.z;
    }
    expect(std::isfinite(fadeZ) && fadeZ >= 0.f && fadeZ < 0.45f, "RM crossfade blend into idle");
    // After crossfade completes on in-place Idle, delta must be ~0.
    for (int i = 0; i < 10; ++i) {
      auto d = AnimationSystem::updatePoseAndRootMotion(anim, rt, rm, {}, dt, 1.0f, true);
      expect(glm::length(d.translation) < 1e-4f, "RM in-place zero delta");
    }
  }

  // 6. Two-Bone IK (reachable accuracy + pole vector + unreachable clamp without stretch).
  {
    PoseSampler s;
    Animator rest;
    s.evaluate(rig, rest);
    std::vector<int> scratch;
    int r = rig.findNode("mixamorig:RightArm");
    int m = rig.findNode("mixamorig:RightForeArm");
    int t = rig.findNode("mixamorig:RightHand");
    float restLenAB = glm::length(ik::extractPosition(s.global[m]) - ik::extractPosition(s.global[r]));
    float restLenBC = glm::length(ik::extractPosition(s.global[t]) - ik::extractPosition(s.global[m]));

    glm::vec3 target{0.45f, 1.25f, 0.25f};
    solveTwoBoneIK(rig, r, m, t, target, {0, 1, 0}, true, false, {}, 1.0f,
                   false, 1.0f, s.blended, s.global, scratch);
    glm::vec3 solvedTip = ik::extractPosition(s.global[t]);
    expect(nearV(solvedTip, target, 0.02f), "TwoBone IK reaches target");
    float solvedLenAB = glm::length(ik::extractPosition(s.global[m]) - ik::extractPosition(s.global[r]));
    float solvedLenBC = glm::length(ik::extractPosition(s.global[t]) - ik::extractPosition(s.global[m]));
    expect(near(solvedLenAB, restLenAB, 1e-3f) && near(solvedLenBC, restLenBC, 1e-3f),
           "TwoBone IK preserves bone lengths (no stretch)");

    // Unreachable target: must clamp cleanly with zero NaN and no stretching.
    glm::vec3 farTarget{100.f, 1.45f, 0.f};
    solveTwoBoneIK(rig, r, m, t, farTarget, {0, 0, -1}, true, false, {}, 1.0f,
                   false, 1.0f, s.blended, s.global, scratch);
    float tipDist = glm::length(ik::extractPosition(s.global[t]) - ik::extractPosition(s.global[r]));
    expect(std::isfinite(tipDist) && tipDist <= restLenAB + restLenBC + 1e-3f,
           "TwoBone IK unreachable clamp");
  }

  // 7. FABRIK IK (reachable convergence, joint constraints, unreachable target).
  {
    PoseSampler s;
    Animator rest;
    s.evaluate(rig, rest);
    std::vector<int> scratch;
    std::vector<int> chain = {rig.findNode("Chain0"), rig.findNode("Chain1"),
                              rig.findNode("Chain2"), rig.findNode("Chain3")};
    glm::vec3 target{0.35f, 1.55f, 0.1f};
    solveFabrikIK(rig, chain, target, false, {}, 1.0f, 0.002f, 20, {},
                  s.blended, s.global, scratch);
    expect(nearV(ik::extractPosition(s.global[chain.back()]), target, 0.02f),
           "FABRIK reaches target");

    // Unreachable target with NaN guard.
    solveFabrikIK(rig, chain, {50.f, 2.f, 0.f}, false, {}, 1.0f, 0.002f, 12,
                  {{45.f}, {45.f}, {45.f}}, s.blended, s.global, scratch);
    expect(ik::isFiniteVec(ik::extractPosition(s.global[chain.back()])),
           "FABRIK unreachable + constrained finite");
  }

  // 8. Look-At IK (yaw/pitch limits + multi-bone distribution).
  {
    PoseSampler s;
    Animator rest;
    s.evaluate(rig, rest);
    std::vector<int> scratch;
    std::vector<int> bones = {rig.findNode("mixamorig:Neck"),
                              rig.findNode("mixamorig:Head")};
    // Target directly behind character (+100 deg) must be clamped by maxYaw=60.
    solveLookAtIK(rig, bones, {0.35f, 0.65f}, {2.0f, 1.75f, -0.5f}, 60.f, 40.f,
                  {0, 0, 1}, {0, 1, 0}, 1.0f, s.blended, s.global, scratch);
    glm::quat headRot = ik::extractRotation(s.global[bones.back()]);
    glm::vec3 headFwd = headRot * glm::vec3(0, 0, 1);
    float yawDeg = glm::degrees(std::atan2(headFwd.x, headFwd.z));
    expect(std::isfinite(yawDeg) && std::abs(yawDeg) <= 65.f && yawDeg > 15.f,
           "LookAt IK yaw clamp");
  }

  // 9. Foot Placement IK (uneven surface + moving platform lock + airborne disable).
  {
    FootPlacementConfig fp;
    fp.enabled = true;
    fp.footOffset = 0.08f;
    fp.smoothing = 0.f; // instant for deterministic check
    fp.footLocking = true;
    FootPlacementState fps;
    Animator anim;
    anim.play("Idle", true, 0.f);
    PoseSampler s;
    s.evaluate(rig, anim);
    std::vector<int> scratch;

    // A swinging foot must not drag the pelvis down on level ground.
    {
      FootPlacementState flat;
      auto pose = s;
      pose.global[rig.findNode("mixamorig:LeftFoot")][3].y = fp.footOffset + .2f;
      pose.global[rig.findNode("mixamorig:RightFoot")][3].y = fp.footOffset;
      auto floor = [](const glm::dvec3 &origin, const glm::vec3 &, float) {
        FootRaycastResult hit;
        hit.hit = true;
        hit.point = {origin.x, 0, origin.z};
        hit.normal = {0, 1, 0};
        return hit;
      };
      solveFootPlacement(rig, anim, fp, bm, flat, floor, {0, 0, 0},
                         {1, 0, 0, 0}, 1.f, true, 1.f / 60.f, pose.blended,
                         pose.global, scratch);
      expect(near(flat.pelvisOffsetY, 0), "Swing foot preserves pelvis height");
    }
    // Left terrain higher (+0.2m), right lower (-0.15m) on a moving platform (+1 m/s X).
    auto uneven = [](const glm::dvec3 &origin, const glm::vec3 &dir,
                     float len) -> FootRaycastResult {
      (void)dir;
      (void)len;
      FootRaycastResult res;
      res.hit = true;
      double groundY = (origin.x < 0.0) ? 0.2 : -0.15;
      res.point = {origin.x, groundY, origin.z};
      res.normal = glm::normalize(glm::vec3(0.1f, 1.0f, 0.0f));
      res.pointVelocity = {1.0f, 0.0f, 0.0f};
      res.hitEntity = 42;
      return res;
    };
    fps.hasContactOverride = true;
    fps.leftContactOverride = true;
    fps.rightContactOverride = false;
    solveFootPlacement(rig, anim, fp, bm, fps, uneven, {0, 0, 0}, {1, 0, 0, 0},
                       1.0f, true, 1.f / 60.f, s.blended, s.global, scratch);
    expect(fps.pelvisOffsetY < -0.05f, "FootPlacement drops pelvis for lower foot");
    expect(fps.legs[0].locked && !fps.legs[1].locked, "FootPlacement foot locking");
    double lockX0 = fps.legs[0].lockedPos.x;
    solveFootPlacement(rig, anim, fp, bm, fps, uneven, {0, 0, 0}, {1, 0, 0, 0},
                       1.0f, true, 0.1f, s.blended, s.global, scratch);
    expect(fps.legs[0].lockedPos.x > lockX0 + 0.05, "FootPlacement moving platform follow");

    // Airborne disables correction.
    solveFootPlacement(rig, anim, fp, bm, fps, uneven, {0, 0, 0}, {1, 0, 0, 0},
                       1.0f, false, 1.f / 60.f, s.blended, s.global, scratch);
    expect(fps.currentWeight == 0.f && !fps.legs[0].locked, "FootPlacement airborne disable");
  }

  // 10. Animation Events (forward, loop wrap, negative speed, seek suppression).
  {
    Animator anim;
    anim.play("Walk", true, 0.f);
    std::vector<AnimationEvent> events = {{"Walk", 0.5f, "step", "left"}};
    AnimationEventState es;
    evaluateAnimationEvents(rig, anim, events, es); // init
    anim.advance(0.6f);
    evaluateAnimationEvents(rig, anim, events, es);
    expect(es.fired.size() == 1 && es.fired[0].name == "step", "AnimEvent forward fire");
    anim.seek(0.1);
    evaluateAnimationEvents(rig, anim, events, es);
    expect(es.fired.empty(), "AnimEvent seek suppressed");
    anim.speed = -1.f;
    anim.advance(0.7f); // 0.1 -> -0.6 (wraps backward across 0.5)
    evaluateAnimationEvents(rig, anim, events, es);
    expect(es.fired.size() == 1 && es.fired[0].name == "step", "AnimEvent backward wrap");
  }

  // 11. Sockets double-precision world transform at large coordinates.
  {
    PoseSampler s;
    Animator rest;
    s.evaluate(rig, rest);
    std::vector<SocketConfig> sockets = {{"weapon", "mixamorig:RightHand", {0, 0.1f, 0}, {}}};
    std::vector<SocketWorldPose> poses;
    glm::dvec3 hugeOrigin{1000000.0, 2.0, -500000.0};
    evaluateSockets(rig, s.global, hugeOrigin, {1, 0, 0, 0}, 1.0f, sockets, poses);
    expect(poses.size() == 1 && poses[0].valid, "Socket evaluated");
    expect(std::abs(poses[0].position.x - (1000000.0 + 0.8)) < 0.01 &&
               std::abs(poses[0].position.y - (2.0 + 1.55)) < 0.01,
           "Socket double precision world transform");
  }

  // A render frame between steps starts with interpolated, unmodified joint data.
  {
    AnimationRuntime rt;
    rt.bindSkin(skin);
    Animator anim;
    anim.play("Walk", true, 0.f);
    for (int i = 0; i < 2; ++i)
      AnimationSystem::updatePoseAndRootMotion(anim, rt, {}, {}, 1.f/60, 1.f);
    for (float alpha : {0.25f, 0.75f}) {
      rt.sampler.blended[0].translation.z = 100.f;
      AnimationSystem::finalizePoseAndIK(anim, rt, bm, {}, {}, {}, {}, 0.0,
          {}, {1, 0, 0, 0}, 1.f, true, 1.f/120, {}, {}, alpha);
      expect(std::abs(rt.sampler.blended[0].translation.z -
                      (1.f + alpha) * 2.f/60) < 1e-5f,
             "Interpolate clean joint poses without accumulating visual IK");
    }
  }

  // 12. Multiple independent Skins sharing one Rig (same joint count, different order/IBM).
  {
    auto bodySkin = std::make_shared<Skin>();
    bodySkin->rig = skin->rig;
    bodySkin->joints = {0, 1};
    bodySkin->inverseBind = {glm::mat4(1.0f), glm::mat4(1.0f)};

    auto clothSkin = std::make_shared<Skin>();
    clothSkin->rig = skin->rig;
    clothSkin->joints = {1, 0}; // Reversed order, SAME joint count (2)!
    glm::mat4 ibmOffset(1.0f);
    ibmOffset[3] = glm::vec4(0, 5.0f, 0, 1);
    clothSkin->inverseBind = {ibmOffset, glm::mat4(1.0f)};

    AnimationRuntime rt;
    constexpr uint64_t bodyMesh = 1001, clothMesh = 1002, hairMesh = 1003;
    rt.setSkins({{bodyMesh, bodySkin}, {clothMesh, clothSkin}, {hairMesh, clothSkin}});
    expect(rt.skins.size() == 2, "Multi-skin deduplicated by exact Skin* pointer");

    Animator anim;
    anim.play("Walk", true, 0.f);
    RootMotionConfig rm;
    rm.enabled = true;
    rm.mode = RootMotionMode::ExtractOnly;
    AnimationSystem::updatePoseAndRootMotion(anim, rt, rm, {}, 1.f / 60.f, 1.f, true);
    AnimationSystem::finalizePoseAndIK(anim, rt, bm, {}, {}, {}, {}, 0.0,
                                       {}, {1, 0, 0, 0}, 1.f, true, 1.f / 60.f, {}, {});

    const Skin *outBodySkin = nullptr, *outClothSkin = nullptr, *outHairSkin = nullptr;
    auto pBody = rt.paletteForMesh(bodyMesh, &outBodySkin);
    auto pCloth = rt.paletteForMesh(clothMesh, &outClothSkin);
    auto pHair = rt.paletteForMesh(hairMesh, &outHairSkin);
    expect(outBodySkin == bodySkin.get() && outClothSkin == clothSkin.get() &&
               outHairSkin == clothSkin.get(),
           "Multi-skin exact Mesh->Skin identity");
    expect(pBody.size() == 2 && pCloth.size() == 2 && pBody.data() != pCloth.data() &&
               pCloth.data() == pHair.data(),
           "Multi-skin independent palettes + shared dedup");
    // Hips is at y=1.0; clothSkin[0] uses node 1 with ibmOffset y=+5.0 -> y=6.0.
    // bodySkin[1] uses node 1 with identity ibm -> y=1.0.
    expect(near(pBody[1][3].y, 1.0f, 1e-2f) && near(pCloth[0][3].y, 6.0f, 1e-2f),
           "Multi-skin independent inverseBind and joint order");

    // Rebinding with same Rig must NOT reset Root Motion state!
    rt.rootMotion.lastDelta.translation = {0, 0, 0.25f};
    rt.setSkins({{bodyMesh, bodySkin}, {clothMesh, clothSkin}});
    expect(rt.rootMotion.initialized &&
               near(rt.rootMotion.lastDelta.translation.z, 0.25f, 1e-4f),
           "setSkins preserves RM state on same Rig");
  }

  puts("AnimationTest OK (RootMotion, BoneMapping, TwoBoneIK, FABRIK, LookAt, FootPlacement, Events, Sockets, MultiSkin)");
  return 0;
} catch (const std::exception &e) {
  fprintf(stderr, "FAIL: %s\n", e.what());
  return 1;
}
