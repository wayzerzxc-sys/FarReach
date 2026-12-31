#include <IK.hpp>
#include <algorithm>
#include <cmath>

namespace fr {
namespace {

bool isInContactPhase(const Animator &anim, const Rig &rig,
                      const std::vector<FootContactPhase> &phases, bool isLeft,
                      bool &outDefined) {
  outDefined = false;
  if (phases.empty() || anim.current.clip.empty())
    return false;
  const Rig::Clip *clip = rig.findClip(anim.current.clip);
  if (!clip || !(clip->length > 0.f))
    return false;
  double t = anim.current.time;
  if (anim.current.loop) {
    t = std::fmod(t, clip->length);
    if (t < 0)
      t += clip->length;
  } else {
    t = std::clamp(t, 0.0, double(clip->length));
  }
  float normT = float(t / clip->length);
  for (const auto &ph : phases) {
    if (ph.clip != anim.current.clip || ph.left != isLeft)
      continue;
    outDefined = true;
    if (ph.startNorm <= ph.endNorm) {
      if (normT >= ph.startNorm && normT <= ph.endNorm)
        return true;
    } else {
      // Wrapped contact phase (e.g. 0.85 -> 0.15).
      if (normT >= ph.startNorm || normT <= ph.endNorm)
        return true;
    }
  }
  return false;
}

glm::quat clampTilt(glm::quat q, glm::vec3 up, float maxTiltDeg) {
  glm::vec3 rotated = q * up;
  float dot = std::clamp(glm::dot(up, rotated), -1.0f, 1.0f);
  float angle = std::acos(dot);
  float maxRad = glm::radians(std::clamp(maxTiltDeg, 0.0f, 85.0f));
  if (angle <= maxRad || angle < 1e-5f)
    return q;
  return glm::slerp(glm::quat(1, 0, 0, 0), q, maxRad / angle);
}

} // namespace

void FootPlacementState::reset() {
  currentWeight = 0.0f;
  pelvisOffsetY = 0.0f;
  for (auto &l : legs) {
    l.footOffsetY = 0.0f;
    l.footAlign = glm::quat(1, 0, 0, 0);
    l.locked = false;
    l.lockedPos = {};
    l.lockedEntity = 0;
    l.debugRay = {};
  }
}

bool FootPlacementState::resolveBones(const Rig &rig,
                                      const FootPlacementConfig &cfg,
                                      const BoneMapping &mapping) {
  std::string key = cfg.pelvisBone + "|" + cfg.leftUpperLeg + "|" +
                    cfg.leftLowerLeg + "|" + cfg.leftFoot + "|" +
                    cfg.rightUpperLeg + "|" + cfg.rightLowerLeg + "|" +
                    cfg.rightFoot;
  if (cachedRig == &rig && cachedNodeCount == rig.nodes.size() &&
      cacheKey == key && pelvis >= 0 && left[0] >= 0 && left[1] >= 0 &&
      left[2] >= 0 && right[0] >= 0 && right[1] >= 0 && right[2] >= 0)
    return true;

  cachedRig = &rig;
  cachedNodeCount = rig.nodes.size();
  cacheKey = std::move(key);

  auto findOrMap = [&](const std::string &explicitName, HumanoidBone hb) {
    if (!explicitName.empty()) {
      int idx = rig.findNode(explicitName);
      if (idx >= 0)
        return idx;
    }
    return mapping.resolve(rig, hb);
  };

  pelvis = findOrMap(cfg.pelvisBone, HumanoidBone::Hips);
  left[0] = findOrMap(cfg.leftUpperLeg, HumanoidBone::LeftUpperLeg);
  left[1] = findOrMap(cfg.leftLowerLeg, HumanoidBone::LeftLowerLeg);
  left[2] = findOrMap(cfg.leftFoot, HumanoidBone::LeftFoot);
  right[0] = findOrMap(cfg.rightUpperLeg, HumanoidBone::RightUpperLeg);
  right[1] = findOrMap(cfg.rightLowerLeg, HumanoidBone::RightLowerLeg);
  right[2] = findOrMap(cfg.rightFoot, HumanoidBone::RightFoot);

  return pelvis >= 0 && left[0] >= 0 && left[1] >= 0 && left[2] >= 0 &&
         right[0] >= 0 && right[1] >= 0 && right[2] >= 0;
}

void solveFootPlacement(const Rig &rig, const Animator &anim,
                        const FootPlacementConfig &cfg,
                        const BoneMapping &mapping, FootPlacementState &state,
                        const FootRaycastCallback &raycast,
                        const glm::dvec3 &entityPos, const glm::quat &entityRot,
                        float entityScale, bool grounded, float dt,
                        std::vector<JointPose> &localPoses,
                        std::vector<glm::mat4> &globalPoses,
                        std::vector<int> &scratchStack) {
  if (!cfg.enabled || !raycast) {
    state.currentWeight = ik::smoothWeight(state.currentWeight, 0.f, cfg.smoothing, dt);
    return;
  }
  if (!state.resolveBones(rig, cfg, mapping))
    return;

  // Smoothly disable Foot Placement when jumping or falling.
  const float desiredWeight = grounded ? std::clamp(cfg.weight, 0.0f, 1.0f) : 0.0f;
  state.currentWeight = ik::smoothWeight(state.currentWeight, desiredWeight,
                                         cfg.smoothing, dt);
  if (state.currentWeight <= 1e-4f) {
    state.pelvisOffsetY = 0.0f;
    for (auto &l : state.legs) {
      l.locked = false;
      l.footOffsetY = 0.0f;
      l.footAlign = glm::quat(1, 0, 0, 0);
      l.debugRay = {};
    }
    return;
  }

  const float sc = (std::isfinite(entityScale) && entityScale > 1e-5f) ? entityScale : 1.0f;
  const glm::vec3 worldUp(0, 1, 0);
  const float rayAbove = std::max(0.1f, cfg.rayHeightAbove) * sc;
  const float rayLen = std::max(0.1f, cfg.rayLength) * sc;
  const float totalRay = rayAbove + rayLen;
  const float footOff = cfg.footOffset * sc;
  // Reject hits on tall walls, ledges, or pool rims above realistic step height.
  const float maxStepUp = std::clamp(cfg.maxPelvisDrop * 0.85f, 0.25f, 0.42f) * sc;
  const float maxStepDown = std::max(0.45f, cfg.maxPelvisDrop * 1.25f) * sc;
  const float smoothAlpha =
      (cfg.smoothing > 0.f && dt > 0.f) ? (1.0f - std::exp(-cfg.smoothing * dt)) : 1.0f;

  // 1. Cast rays under both feet (using unshifted animated foot positions).
  glm::dvec3 footWorldPos[2];
  glm::dvec3 desiredFootWorld[2];
  float rawFootDeltaY[2] = {0.f, 0.f};
  glm::quat rawFootAlign[2] = {{1, 0, 0, 0}, {1, 0, 0, 0}};
  bool legHit[2] = {false, false};

  for (int side = 0; side < 2; ++side) {
    const int footIdx = (side == 0) ? state.left[2] : state.right[2];
    glm::vec3 footModel = ik::extractPosition(globalPoses[footIdx]);
    footWorldPos[side] = ik::modelToWorldPoint(footModel, entityPos, entityRot, sc);
    desiredFootWorld[side] = footWorldPos[side];

    glm::dvec3 origin = footWorldPos[side] + glm::dvec3(0.0, double(rayAbove), 0.0);
    glm::vec3 dir(0, -1, 0);
    FootRaycastResult res = raycast(origin, dir, totalRay);

    auto &ls = state.legs[side];
    ls.debugRay.origin = origin;
    ls.debugRay.end = origin + glm::dvec3(dir * totalRay);
    ls.debugRay.hit = res.hit;
    ls.debugRay.hitPoint = res.point;
    ls.debugRay.hitNormal = ik::safeNormalize(res.normal, worldUp);

    bool contactDefined = false;
    bool contact = isInContactPhase(anim, rig, cfg.contactPhases, side == 0,
                                    contactDefined);
    if (state.hasContactOverride) {
      contactDefined = true;
      contact = (side == 0) ? state.leftContactOverride : state.rightContactOverride;
    }

    const glm::vec3 nrm = ik::safeNormalize(res.normal, worldUp);
    const float hitRelY = float(res.point.y - entityPos.y);
    const bool walkableHit = res.hit && nrm.y >= 0.55f &&
                             hitRelY <= maxStepUp && hitRelY >= -maxStepDown;
    ls.debugRay.hit = walkableHit;

    if (walkableHit) {
      legHit[side] = true;
      double clearance = double(footOff);
      if (!contact)
        clearance = std::max(clearance, footWorldPos[side].y - entityPos.y);
      // On elevated steps (>= floor plane), keep swing clearance from doubling above the step.
      double targetY = res.point.y + clearance;
      if (!contact && res.point.y > entityPos.y)
        targetY = std::max(res.point.y + double(footOff), footWorldPos[side].y);
      glm::dvec3 groundTarget(res.point.x, targetY, res.point.z);
      rawFootAlign[side] = clampTilt(ik::fromToRotation(worldUp, nrm), worldUp,
                                     cfg.maxFootTiltDeg);

      if (cfg.footLocking && grounded && contactDefined && contact) {
        if (!ls.locked || ls.lockedEntity != res.hitEntity) {
          ls.locked = true;
          ls.lockedPos = groundTarget;
          ls.lockedEntity = res.hitEntity;
        } else {
          // Track moving platforms using Jolt hit point velocity!
          if (dt > 0.f && ik::isFiniteVec(res.pointVelocity))
            ls.lockedPos += glm::dvec3(res.pointVelocity) * double(dt);
          // Match surface height if terrain slopes/moves vertically.
          ls.lockedPos.y = groundTarget.y;
          double drift = glm::length(footWorldPos[side] - ls.lockedPos);
          if (drift > double(cfg.lockBreakDistance * sc)) {
            ls.locked = false;
          }
        }
      } else {
        ls.locked = false;
      }
      ls.debugRay.locked = ls.locked;

      desiredFootWorld[side] = ls.locked ? ls.lockedPos : groundTarget;
      rawFootDeltaY[side] = std::clamp(
          float(desiredFootWorld[side].y - footWorldPos[side].y),
          -maxStepDown, maxStepUp);
    } else {
      ls.locked = false;
      ls.debugRay.locked = false;
    }

    ls.footOffsetY = glm::mix(ls.footOffsetY, rawFootDeltaY[side], smoothAlpha);
    ls.footAlign = glm::slerp(ls.footAlign, rawFootAlign[side], smoothAlpha);
  }

  // 2. Adjust pelvis height smoothly so lower foot can reach without over-extending.
  float targetPelvisOffset = 0.0f;
  if (legHit[0] && legHit[1])
    targetPelvisOffset = std::min(rawFootDeltaY[0], rawFootDeltaY[1]);
  else if (legHit[0])
    targetPelvisOffset = std::min(0.0f, rawFootDeltaY[0]);
  else if (legHit[1])
    targetPelvisOffset = std::min(0.0f, rawFootDeltaY[1]);

  targetPelvisOffset =
      std::clamp(targetPelvisOffset, -cfg.maxPelvisDrop * sc, cfg.maxPelvisLift * sc);
  state.pelvisOffsetY = glm::mix(state.pelvisOffsetY, targetPelvisOffset, smoothAlpha);

  const float appliedPelvisY = (state.pelvisOffsetY / sc) * state.currentWeight;
  if (std::abs(appliedPelvisY) > 1e-5f) {
    glm::vec3 pelvisModel = ik::extractPosition(globalPoses[state.pelvis]);
    pelvisModel.y += appliedPelvisY;
    ik::setBoneModelPosition(rig, state.pelvis, pelvisModel, localPoses,
                             globalPoses, scratchStack);
  }

  // 3. Solve Two-Bone IK + foot orientation for each leg.
  glm::vec3 poleDirModel = ik::safeNormalize(cfg.kneePoleDir, {0, 0, 1});
  for (int side = 0; side < 2; ++side) {
    auto &ls = state.legs[side];
    if (!legHit[side] && std::abs(ls.footOffsetY) < 1e-4f)
      continue;
    const int *leg = (side == 0) ? state.left : state.right;
    glm::dvec3 targetWorld = footWorldPos[side];
    if (ls.locked)
      targetWorld = ls.lockedPos;
    else
      targetWorld.y += double(ls.footOffsetY);

    glm::vec3 targetModel =
        ik::worldToModelPoint(targetWorld, entityPos, entityRot, sc);
    glm::quat curFootModelRot = ik::extractRotation(globalPoses[leg[2]]);
    glm::quat curFootWorldRot = ik::modelToWorldRotation(curFootModelRot, entityRot);
    glm::quat alignedWorldRot = ik::safeQuat(ls.footAlign * curFootWorldRot);
    glm::quat alignedModelRot = ik::worldToModelRotation(alignedWorldRot, entityRot);

    // Preserve the authored knee bend when neither height nor slope changed.
    if (!ls.locked && std::abs(ls.footOffsetY) < 1e-5f &&
        std::abs(appliedPelvisY) < 1e-5f && std::abs(ls.footAlign.w) > .999999f)
      continue;
    solveTwoBoneIK(rig, leg[0], leg[1], leg[2], targetModel, poleDirModel, true,
                   true, alignedModelRot, state.currentWeight, false, 1.0f,
                   localPoses, globalPoses, scratchStack);
  }
}

} // namespace fr
