#include <AnimationSystem.hpp>
#include <algorithm>
#include <cmath>

namespace fr {

void AnimationRuntime::bindSkin(std::shared_ptr<const Skin> s) {
  if (skin == s && skins.size() == (s ? 1u : 0u))
    return;
  bool rigChanged = (!skin || !s || skin->rig != s->rig);
  skin = std::move(s);
  skins.clear();
  meshToSkinSlot.clear();
  if (skin) {
    SkinPaletteEntry entry;
    entry.skin = skin;
    entry.palette.reserve(skin->joints.size());
    skins.push_back(std::move(entry));
  }
  if (rigChanged)
    reset();
}

void AnimationRuntime::setSkins(
    const std::vector<std::pair<uint64_t, std::shared_ptr<const Skin>>> &bindings) {
  std::vector<SkinPaletteEntry> nextSkins;
  std::unordered_map<uint64_t, size_t> nextMap;
  nextMap.reserve(bindings.size());

  for (const auto &[meshId, sk] : bindings) {
    if (!sk || !sk->rig)
      continue;
    size_t slot = nextSkins.size();
    for (size_t i = 0; i < nextSkins.size(); ++i) {
      // Exact Skin pointer identity — never match by joint count alone!
      if (nextSkins[i].skin.get() == sk.get()) {
        slot = i;
        break;
      }
    }
    if (slot == nextSkins.size()) {
      SkinPaletteEntry entry;
      entry.skin = sk;
      // Preserve existing palette capacity if this exact Skin was already bound.
      bool reused = false;
      for (auto &old : skins) {
        if (old.skin.get() == sk.get()) {
          entry.palette = std::move(old.palette);
          reused = true;
          break;
        }
      }
      if (!reused)
        entry.palette.reserve(sk->joints.size());
      nextSkins.push_back(std::move(entry));
    }
    nextMap[meshId] = slot;
  }

  std::shared_ptr<const Skin> nextPrimary =
      nextSkins.empty() ? nullptr : nextSkins.front().skin;
  const bool rigChanged =
      (!skin || !nextPrimary || skin->rig.get() != nextPrimary->rig.get());

  skin = std::move(nextPrimary);
  skins = std::move(nextSkins);
  meshToSkinSlot = std::move(nextMap);

  if (rigChanged)
    reset();
}

std::span<const glm::mat4>
AnimationRuntime::paletteForMesh(uint64_t meshId,
                                 const Skin **outSkin) const {
  auto it = meshToSkinSlot.find(meshId);
  if (it != meshToSkinSlot.end() && it->second < skins.size()) {
    const auto &entry = skins[it->second];
    if (outSkin)
      *outSkin = entry.skin.get();
    return entry.palette;
  }
  // Fallback only for direct bindSkin() callers without per-mesh mappings.
  if (meshToSkinSlot.empty() && skins.size() == 1 && skins[0].skin) {
    if (outSkin)
      *outSkin = skins[0].skin.get();
    return skins[0].palette;
  }
  if (outSkin)
    *outSkin = nullptr;
  return {};
}

void AnimationRuntime::reset() {
  rootMotion.reset();
  footPlacement.reset();
  eventState.reset();
  ikCaches.clear();
  socketPoses.clear();
  skinPalette.clear();
  poseValid = false;
  previousPose.clear();
  currentPose.clear();
  if (skin && skin->rig) {
    const size_t n = skin->rig->nodes.size();
    sampler.pose.reserve(n);
    sampler.previous.reserve(n);
    sampler.blended.reserve(n);
    sampler.global.reserve(n);
    skinPalette.reserve(skin->joints.size());
    scratchStack.reserve(std::min<size_t>(n, 128));
  }
}

RootMotionDelta AnimationSystem::updatePoseAndRootMotion(
    Animator &anim, AnimationRuntime &rt, const RootMotionConfig &rmCfg,
    const std::vector<AnimationEvent> &events, float dt, float modelScale,
    bool advanceClock) {
  if (advanceClock && dt > 0.f)
    anim.advance(dt);
  if (!rt.skin || !rt.skin->rig)
    return {};
  const Rig &rig = *rt.skin->rig;
  if (rig.nodes.empty())
    return {};

  // Evaluate animation events on the clock interval (suppresses seek/reload bursts).
  evaluateAnimationEvents(rig, anim, events, rt.eventState);

  // Sample and blend local TRS pose into reusable scratch buffers.
  rt.sampler.sampleLocal(rig, anim);
  rt.sampler.blendLocal(rig, anim);

  // Extract root motion delta and strip applied axes from blended visual local pose.
  RootMotionDelta delta = extractRootMotion(
      rig, anim, rmCfg, rt.rootMotion, dt, modelScale, rt.sampler.blended);
  rt.previousPose.swap(rt.currentPose);
  if (!rt.poseValid || anim.seekSerial != rt.sampledSeek)
    rt.previousPose.clear();
  rt.sampledSeek = anim.seekSerial;
  rt.currentPose = rt.sampler.blended;
  rt.poseValid = true;
  return delta;
}

void AnimationSystem::finalizePoseAndIK(
    const Animator &anim, AnimationRuntime &rt, const BoneMapping &mapping,
    const std::vector<IKConstraintDesc> &ikConstraints,
    const FootPlacementConfig &footCfg,
    const std::vector<SocketConfig> &sockets,
    const AnimationLodConfig &lodCfg, double cameraDistance,
    const glm::dvec3 &entityPos, const glm::quat &entityRot, float entityScale,
    bool grounded, float dt, const FootRaycastCallback &raycast,
    const IKEntityTransformResolver &entityResolver, float alpha) {
  if (!rt.skin || !rt.skin->rig)
    return;
  const Rig &rig = *rt.skin->rig;
  if (rig.nodes.empty())
    return;

  ++rt.frameCounter;

  // Ensure pose buffer is populated even if updatePoseAndRootMotion wasn't called yet.
  if (!rt.poseValid || rt.sampler.blended.size() != rig.nodes.size()) {
    rt.sampler.sampleLocal(rig, anim);
    rt.sampler.blendLocal(rig, anim);
    rt.previousPose.clear();
    rt.currentPose = rt.sampler.blended;
    rt.sampledSeek = anim.seekSerial;
    rt.poseValid = true;
  }

  // Animation LOD: throttle expensive visual pose/IK updates for distant NPCs.
  // Root Motion is NOT throttled because it runs in updatePoseAndRootMotion.
  bool runIK = true;
  if (lodCfg.enabled && rt.skinPalette.size() == rt.skin->joints.size()) {
    if (cameraDistance > double(lodCfg.poseThrottleDistance) &&
        (rt.frameCounter & 3u) != 0u) {
      return; // Reuse previous frame's palette cleanly.
    }
    if (cameraDistance > double(lodCfg.ikDisableDistance)) {
      runIK = false;
    } else if (cameraDistance > double(lodCfg.ikHalfRateDistance) &&
               (rt.frameCounter & 1u) != 0u) {
      runIK = false;
    }
  }

  // Always rebuild from clean samples. Never solve IK on the prior frame's IK result.
  if (rt.previousPose.size() == rt.currentPose.size() && alpha < 1.f) {
    for (size_t i = 0; i < rt.currentPose.size(); ++i) {
      const auto &a = rt.previousPose[i], &b = rt.currentPose[i];
      auto &out = rt.sampler.blended[i];
      out.translation = glm::mix(a.translation, b.translation, alpha);
      out.rotation = glm::slerp(a.rotation, b.rotation, alpha);
      out.scale = glm::mix(a.scale, b.scale, alpha);
    }
  } else {
    rt.sampler.blended = rt.currentPose;
  }

  // Compute model-space transforms from blended local pose.
  rt.sampler.computeGlobalFromBlended(rig);

  // Sync per-chain IK cache vector without reallocating in steady state.
  if (rt.ikCaches.size() != ikConstraints.size())
    rt.ikCaches.resize(ikConstraints.size());

  auto resolveCache = [&](size_t i, const IKConstraintDesc &desc) -> IKChainCache & {
    auto &c = rt.ikCaches[i];
    if (c.rig != &rig || c.nodeCount != rig.nodes.size()) {
      c.rig = &rig;
      c.nodeCount = rig.nodes.size();
      c.rootIdx = c.midIdx = c.tipIdx = -1;
      c.chainIdx.clear();
    }
    if (desc.type == IKChainType::TwoBone || desc.type == IKChainType::Hand) {
      if (c.rootIdx < 0 && !desc.rootBone.empty())
        c.rootIdx = rig.findNode(desc.rootBone);
      if (c.midIdx < 0 && !desc.midBone.empty())
        c.midIdx = rig.findNode(desc.midBone);
      if (c.tipIdx < 0 && !desc.tipBone.empty())
        c.tipIdx = rig.findNode(desc.tipBone);
    } else {
      if (c.chainIdx.size() != desc.bones.size()) {
        c.chainIdx.resize(desc.bones.size(), -1);
        for (size_t k = 0; k < desc.bones.size(); ++k)
          c.chainIdx[k] = rig.findNode(desc.bones[k]);
      }
    }
    return c;
  };

  auto resolveTarget = [&](const IKConstraintDesc &desc,
                           glm::vec3 &outTargetModel,
                           glm::quat &outTargetRotModel) -> bool {
    glm::dvec3 tPos = desc.targetPos;
    glm::quat tRot(glm::radians(desc.targetRotDeg));
    IKSpace effectiveSpace = desc.space;
    if (entityResolver && (!desc.targetEntityGuid.empty() || desc.hasTargetEntityRaw)) {
      glm::dvec3 ePos{};
      glm::quat eRot{1, 0, 0, 0};
      if (entityResolver(desc, ePos, eRot)) {
        tPos = ePos + glm::dvec3(eRot * desc.targetLocalOffset);
        tRot = ik::safeQuat(eRot * glm::quat(glm::radians(desc.targetLocalRotDeg)));
        effectiveSpace = IKSpace::World;
      }
    }
    if (effectiveSpace == IKSpace::World) {
      outTargetModel =
          ik::worldToModelPoint(tPos, entityPos, entityRot, entityScale);
      outTargetRotModel = ik::worldToModelRotation(tRot, entityRot);
    } else {
      outTargetModel = glm::vec3(tPos);
      outTargetRotModel = ik::safeQuat(tRot);
    }
    return ik::isFiniteVec(outTargetModel);
  };

  if (runIK) {
    // Deterministic IK pass order:
    //   1. Foot Placement IK (shifts pelvis + solves leg IK)
    //   2. Two-Bone IK & Hand IK
    //   3. FABRIK chains
    //   4. Look-At IK (runs last so head/neck aim cleanly after posture adjustments)
    solveFootPlacement(rig, anim, footCfg, mapping, rt.footPlacement, raycast,
                       entityPos, entityRot, entityScale, grounded, dt,
                       rt.sampler.blended, rt.sampler.global, rt.scratchStack);

    // Pass 2: TwoBone & Hand IK
    for (size_t i = 0; i < ikConstraints.size(); ++i) {
      const auto &desc = ikConstraints[i];
      if (desc.type != IKChainType::TwoBone && desc.type != IKChainType::Hand)
        continue;
      auto &cache = resolveCache(i, desc);
      float targetW = desc.enabled ? desc.weight : 0.0f;
      if (!cache.weightInitialized) {
        cache.currentWeight = targetW;
        cache.weightInitialized = true;
      } else {
        cache.currentWeight =
            ik::smoothWeight(cache.currentWeight, targetW, desc.smoothSpeed, dt);
      }
      if (cache.currentWeight <= 1e-4f)
        continue;
      glm::vec3 targetModel{};
      glm::quat targetRotModel{1, 0, 0, 0};
      if (!resolveTarget(desc, targetModel, targetRotModel))
        continue;
      glm::vec3 poleModel = desc.poleVector;
      if (desc.poleWorldSpace)
        poleModel = glm::conjugate(ik::safeQuat(entityRot)) * desc.poleVector;
      cache.lastSolvedTargetModel = targetModel;
      cache.lastSolvedPoleModel = poleModel;
      cache.debugValid = true;
      solveTwoBoneIK(rig, cache.rootIdx, cache.midIdx, cache.tipIdx, targetModel,
                     poleModel, desc.usePole, desc.useTargetRotation,
                     targetRotModel, cache.currentWeight, desc.allowStretch,
                     desc.maxStretch, rt.sampler.blended, rt.sampler.global,
                     rt.scratchStack);
    }

    // Pass 3: FABRIK chains
    for (size_t i = 0; i < ikConstraints.size(); ++i) {
      const auto &desc = ikConstraints[i];
      if (desc.type != IKChainType::Fabrik)
        continue;
      auto &cache = resolveCache(i, desc);
      float targetW = desc.enabled ? desc.weight : 0.0f;
      if (!cache.weightInitialized) {
        cache.currentWeight = targetW;
        cache.weightInitialized = true;
      } else {
        cache.currentWeight =
            ik::smoothWeight(cache.currentWeight, targetW, desc.smoothSpeed, dt);
      }
      if (cache.currentWeight <= 1e-4f)
        continue;
      glm::vec3 targetModel{};
      glm::quat targetRotModel{1, 0, 0, 0};
      if (!resolveTarget(desc, targetModel, targetRotModel))
        continue;
      cache.lastSolvedTargetModel = targetModel;
      cache.debugValid = true;
      solveFabrikIK(rig, cache.chainIdx, targetModel, desc.useTargetRotation,
                    targetRotModel, cache.currentWeight, desc.tolerance,
                    desc.maxIterations, desc.jointLimits, rt.sampler.blended,
                    rt.sampler.global, rt.scratchStack);
    }

    // Pass 4: Look-At IK
    for (size_t i = 0; i < ikConstraints.size(); ++i) {
      const auto &desc = ikConstraints[i];
      if (desc.type != IKChainType::LookAt)
        continue;
      auto &cache = resolveCache(i, desc);
      float targetW = desc.enabled ? desc.weight : 0.0f;
      if (!cache.weightInitialized) {
        cache.currentWeight = targetW;
        cache.weightInitialized = true;
      } else {
        cache.currentWeight =
            ik::smoothWeight(cache.currentWeight, targetW, desc.smoothSpeed, dt);
      }
      if (cache.currentWeight <= 1e-4f)
        continue;
      glm::vec3 targetModel{};
      glm::quat targetRotModel{1, 0, 0, 0};
      if (!resolveTarget(desc, targetModel, targetRotModel))
        continue;
      cache.lastSolvedTargetModel = targetModel;
      cache.debugValid = true;
      solveLookAtIK(rig, cache.chainIdx, desc.boneWeights, targetModel,
                    desc.maxYawDeg, desc.maxPitchDeg, desc.localForward,
                    desc.localUp, cache.currentWeight, rt.sampler.blended,
                    rt.sampler.global, rt.scratchStack);
    }
  }

  // Evaluate post-IK Sockets in double precision.
  if (!sockets.empty())
    evaluateSockets(rig, rt.sampler.global, entityPos, entityRot, entityScale,
                    sockets, rt.socketPoses);
  else
    rt.socketPoses.clear();

  // Build final GPU skinning palettes for every unique Skin bound to this entity.
  // Meshes sharing the same Rig reuse the single evaluated & IK-solved pose!
  for (auto &entry : rt.skins) {
    if (!entry.skin || !entry.skin->rig) {
      entry.palette.clear();
      continue;
    }
    const auto &sk = *entry.skin;
    const std::vector<glm::mat4> *globalSrc = &rt.sampler.global;
    if (sk.rig.get() != rt.skin->rig.get()) {
      // Secondary Skin belonging to a separate Rig: evaluate once per Skin.
      entry.secondarySampler.evaluate(*sk.rig, anim);
      globalSrc = &entry.secondarySampler.global;
    }
    entry.palette.resize(sk.joints.size());
    for (size_t j = 0; j < sk.joints.size(); ++j) {
      int node = sk.joints[j];
      if (node >= 0 && size_t(node) < globalSrc->size())
        entry.palette[j] = (*globalSrc)[size_t(node)] * sk.inverseBind[j];
      else
        entry.palette[j] = glm::mat4(1.0f);
    }
  }
  // Keep primary skinPalette mirror updated for legacy callers.
  if (!rt.skins.empty())
    rt.skinPalette = rt.skins.front().palette;
  else
    rt.skinPalette.clear();
}

bool AnimationSystem::getBoneWorldTransform(const AnimationRuntime &rt,
                                            const std::string &boneName,
                                            const glm::dvec3 &entityPos,
                                            const glm::quat &entityRot,
                                            float entityScale,
                                            glm::dvec3 &outPos,
                                            glm::quat &outRot) {
  if (!rt.skin || !rt.skin->rig)
    return false;
  int idx = rt.skin->rig->findNode(boneName);
  if (idx < 0 || size_t(idx) >= rt.sampler.global.size())
    return false;
  const glm::mat4 &gm = rt.sampler.global[idx];
  outPos = ik::modelToWorldPoint(ik::extractPosition(gm), entityPos, entityRot,
                                 entityScale);
  outRot = ik::modelToWorldRotation(ik::extractRotation(gm), entityRot);
  return true;
}

std::vector<std::string> AnimationSystem::listBones(const Rig &rig) {
  std::vector<std::string> names;
  names.reserve(rig.nodes.size());
  for (const auto &n : rig.nodes)
    names.push_back(n.name);
  return names;
}

std::vector<std::string> AnimationSystem::listClips(const Rig &rig) {
  std::vector<std::string> names;
  names.reserve(rig.clips.size());
  for (const auto &c : rig.clips)
    names.push_back(c.name);
  return names;
}

} // namespace fr
