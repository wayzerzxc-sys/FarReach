#include <BoneMapping.hpp>
#include <RootMotion.hpp>
#include <algorithm>
#include <cmath>

namespace fr {
namespace {

bool isFiniteVec(glm::vec3 v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool isFiniteQuat(glm::quat q) {
  return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) &&
         std::isfinite(q.w) && glm::dot(q, q) > 1e-12f;
}

glm::quat safeNorm(glm::quat q) {
  float d = glm::dot(q, q);
  if (!(d > 1e-12f) || !std::isfinite(d))
    return glm::quat(1, 0, 0, 0);
  return glm::normalize(q);
}

double wrapTime(double t, double length) {
  if (!(length > 0.0))
    return 0.0;
  double w = std::fmod(t, length);
  if (w < 0.0)
    w += length;
  return w;
}

float extractYawDeg(glm::quat q) {
  q = safeNorm(q);
  glm::vec3 fwd = q * glm::vec3(0, 0, 1);
  if (std::abs(fwd.x) < 1e-6f && std::abs(fwd.z) < 1e-6f)
    return 0.0f;
  return glm::degrees(std::atan2(fwd.x, fwd.z));
}

JointPose sampleNodeAt(const Rig &rig, const Rig::Clip *clip, int nodeIdx,
                       double time, bool loop) {
  JointPose p = rig.nodes[nodeIdx].rest;
  if (!clip || nodeIdx < 0 || size_t(nodeIdx) >= rig.nodes.size())
    return p;
  double t = time;
  if (clip->length > 0.0f) {
    if (loop)
      t = wrapTime(t, clip->length);
    else
      t = std::clamp(t, 0.0, double(clip->length));
  } else {
    t = 0.0;
  }
  for (const auto &tr : clip->tracks) {
    if (tr.node != nodeIdx)
      continue;
    auto v = tr.sample(float(t));
    if (tr.path == Rig::Track::Translation && isFiniteVec(glm::vec3(v)))
      p.translation = glm::vec3(v);
    else if (tr.path == Rig::Track::Rotation)
      p.rotation = safeNorm(glm::quat(v.w, v.x, v.y, v.z));
    else if (tr.path == Rig::Track::Scale && isFiniteVec(glm::vec3(v)))
      p.scale = glm::vec3(v);
  }
  return p;
}

struct RawDelta {
  glm::vec3 translation{};
  glm::quat rotation{1, 0, 0, 0};
  bool valid = false;
};

RawDelta computeClipDelta(const Rig &rig, const std::string &clipName,
                          int nodeIdx, double prevTime, double curTime,
                          bool loop) {
  RawDelta out;
  if (clipName.empty() || nodeIdx < 0 || !std::isfinite(prevTime) ||
      !std::isfinite(curTime))
    return out;
  const Rig::Clip *clip = rig.findClip(clipName);
  if (!clip || !(clip->length > 0.0f))
    return out;
  double rawDt = curTime - prevTime;
  if (std::abs(rawDt) < 1e-9) {
    out.valid = true;
    return out;
  }

  const double L = double(clip->length);
  if (!loop) {
    double t0 = std::clamp(prevTime, 0.0, L);
    double t1 = std::clamp(curTime, 0.0, L);
    auto p0 = sampleNodeAt(rig, clip, nodeIdx, t0, false);
    auto p1 = sampleNodeAt(rig, clip, nodeIdx, t1, false);
    out.translation = p1.translation - p0.translation;
    out.rotation = safeNorm(p1.rotation * glm::inverse(p0.rotation));
    out.valid = true;
    return out;
  }

  auto pStart = sampleNodeAt(rig, clip, nodeIdx, 0.0, false);
  auto pEnd = sampleNodeAt(rig, clip, nodeIdx, L, false);
  glm::vec3 cycleT = pEnd.translation - pStart.translation;
  glm::quat cycleR = safeNorm(pEnd.rotation * glm::inverse(pStart.rotation));

  double t0 = wrapTime(prevTime, L);
  double t1 = wrapTime(curTime, L);
  auto p0 = sampleNodeAt(rig, clip, nodeIdx, t0, false);
  auto p1 = sampleNodeAt(rig, clip, nodeIdx, t1, false);

  if (rawDt > 0.0) {
    double fullCycles = std::floor(rawDt / L);
    double rem = rawDt - fullCycles * L;
    // Clamp absurd cycle counts (defensive teleport guard).
    int cycles = int(std::min(fullCycles, 16.0));
    glm::vec3 dtT{};
    glm::quat dtR{1, 0, 0, 0};
    for (int i = 0; i < cycles; ++i) {
      dtT += cycleT;
      dtR = safeNorm(cycleR * dtR);
    }
    if (t1 < t0) {
      // Wrapped forward across end -> 0.
      dtT += (pEnd.translation - p0.translation) + (p1.translation - pStart.translation);
      glm::quat r1 = safeNorm(pEnd.rotation * glm::inverse(p0.rotation));
      glm::quat r2 = safeNorm(p1.rotation * glm::inverse(pStart.rotation));
      dtR = safeNorm(r2 * r1 * dtR);
    } else {
      dtT += (p1.translation - p0.translation);
      glm::quat r1 = safeNorm(p1.rotation * glm::inverse(p0.rotation));
      dtR = safeNorm(r1 * dtR);
    }
    out.translation = dtT;
    out.rotation = dtR;
  } else {
    // Negative playback speed: rawDt < 0.
    double absDt = -rawDt;
    double fullCycles = std::floor(absDt / L);
    double rem = absDt - fullCycles * L;
    int cycles = int(std::min(fullCycles, 16.0));
    glm::vec3 invCycleT = -cycleT;
    glm::quat invCycleR = safeNorm(glm::inverse(cycleR));
    glm::vec3 dtT{};
    glm::quat dtR{1, 0, 0, 0};
    for (int i = 0; i < cycles; ++i) {
      dtT += invCycleT;
      dtR = safeNorm(invCycleR * dtR);
    }
    if (t1 > t0) {
      // Wrapped backward across 0 -> end.
      dtT += (pStart.translation - p0.translation) + (p1.translation - pEnd.translation);
      glm::quat r1 = safeNorm(pStart.rotation * glm::inverse(p0.rotation));
      glm::quat r2 = safeNorm(p1.rotation * glm::inverse(pEnd.rotation));
      dtR = safeNorm(r2 * r1 * dtR);
    } else {
      dtT += (p1.translation - p0.translation);
      glm::quat r1 = safeNorm(p1.rotation * glm::inverse(p0.rotation));
      dtR = safeNorm(r1 * dtR);
    }
    out.translation = dtT;
    out.rotation = dtR;
  }
  out.valid = true;
  return out;
}

glm::mat4 rootParentMatrix(const Rig &rig, int nodeIdx,
                           const std::vector<glm::mat4> *parentGlobals) {
  glm::mat4 m = rig.nodes[nodeIdx].matrix;
  int parent = rig.nodes[nodeIdx].parent;
  if (parent < 0)
    return m;
  if (parentGlobals && size_t(parent) < parentGlobals->size())
    return (*parentGlobals)[parent] * m;
  // Walk up rest hierarchy to convert root-bone space -> model space.
  glm::mat4 chain(1.0f);
  int cur = parent;
  int guard = 0;
  while (cur >= 0 && size_t(cur) < rig.nodes.size() && guard++ < 512) {
    const auto &n = rig.nodes[cur];
    glm::mat4 local = glm::scale(glm::mat4_cast(n.rest.rotation), n.rest.scale);
    local[3] = glm::vec4(n.rest.translation, 1.0f);
    chain = n.matrix * local * chain;
    cur = n.parent;
  }
  return chain * m;
}

} // namespace

void RootMotionState::reset() {
  current = {};
  previous = {};
  initialized = false;
  wasPaused = false;
  lastDelta = {};
}

int RootMotionState::resolveRootBone(const Rig &rig,
                                     const RootMotionConfig &cfg) {
  if (cachedRig == &rig && cachedBoneName == cfg.boneName && rootNode >= 0 &&
      size_t(rootNode) < rig.nodes.size())
    return rootNode;
  cachedRig = &rig;
  cachedBoneName = cfg.boneName;
  rootNode = findRootBone(rig, cfg.boneName);
  return rootNode;
}

RootMotionDelta extractRootMotion(const Rig &rig, const Animator &anim,
                                  const RootMotionConfig &cfg,
                                  RootMotionState &state, float dt,
                                  float modelScale,
                                  std::vector<JointPose> &localPose,
                                  const std::vector<glm::mat4> *parentGlobals) {
  RootMotionDelta result;
  if (!cfg.enabled || cfg.mode == RootMotionMode::Disabled) {
    state.lastDelta = result;
    return result;
  }
  const int nodeIdx = state.resolveRootBone(rig, cfg);
  if (nodeIdx < 0 || size_t(nodeIdx) >= rig.nodes.size()) {
    state.lastDelta = result;
    return result;
  }

  const float weight = std::clamp(std::isfinite(cfg.weight) ? cfg.weight : 0.f, 0.f, 1.f);
  const float scale = (std::isfinite(modelScale) && modelScale > 0.f) ? modelScale : 1.f;

  // Strip applied motion from visual local pose FIRST so even on seek/pause
  // frames the rendered bone does not teleport away from rest!
  if (size_t(nodeIdx) < localPose.size() && weight > 0.f) {
    const JointPose &rest = rig.nodes[nodeIdx].rest;
    JointPose &lp = localPose[nodeIdx];
    if (cfg.extractX)
      lp.translation.x = glm::mix(lp.translation.x, rest.translation.x, weight);
    if (cfg.extractY)
      lp.translation.y = glm::mix(lp.translation.y, rest.translation.y, weight);
    if (cfg.extractZ)
      lp.translation.z = glm::mix(lp.translation.z, rest.translation.z, weight);
    if (cfg.extractRotation) {
      // Extract only yaw around +Y if vertical axis is kept, or full rotation.
      if (!cfg.extractY && (cfg.extractX || cfg.extractZ)) {
        float curYaw = extractYawDeg(lp.rotation);
        float restYaw = extractYawDeg(rest.rotation);
        float stripYaw = (curYaw - restYaw) * weight;
        glm::quat undo = glm::angleAxis(glm::radians(-stripYaw), glm::vec3(0, 1, 0));
        lp.rotation = safeNorm(undo * lp.rotation);
      } else {
        lp.rotation = glm::slerp(lp.rotation, rest.rotation, weight);
      }
    }
  }

  // Handle initialization, seek, pause, invalid dt, and play transitions.
  const bool seekChanged = state.lastSeekSerial != anim.seekSerial;
  const bool playChanged = state.lastPlaySerial != anim.playSerial;
  const bool badDt = !(dt > 0.f) || !std::isfinite(dt);
  const bool pauseEdge = anim.paused || state.wasPaused;

  if (!state.initialized || seekChanged || state.cachedRig != &rig) {
    state.current = {anim.current.clip, anim.current.time, anim.current.loop, true};
    state.previous = {anim.previous.clip, anim.previous.time, anim.previous.loop,
                      anim.blend > 0.f};
    state.lastPlaySerial = anim.playSerial;
    state.lastSeekSerial = anim.seekSerial;
    state.initialized = true;
    state.wasPaused = anim.paused;
    state.lastDelta = result;
    return result;
  }

  if (playChanged) {
    // Carry over previous anchor seamlessly during crossfade!
    if (anim.blend > 0.f && anim.duration > 0.f &&
        anim.previous.clip == state.current.clip) {
      state.previous = state.current;
    } else {
      state.previous = {anim.previous.clip, anim.previous.time,
                        anim.previous.loop, anim.blend > 0.f};
    }
    state.current = {anim.current.clip, 0.0, anim.current.loop, true};
    state.lastPlaySerial = anim.playSerial;
  }

  if (pauseEdge || badDt) {
    state.current = {anim.current.clip, anim.current.time, anim.current.loop, true};
    state.previous = {anim.previous.clip, anim.previous.time,
                      anim.previous.loop, anim.blend > 0.f};
    state.wasPaused = anim.paused;
    state.lastDelta = result;
    return result;
  }
  state.wasPaused = false;

  // Teleport guard: if clip time jumped implausibly far relative to dt * speed,
  // re-anchor without emitting a giant displacement spike.
  const double expectedStep = std::abs(double(dt) * double(anim.speed));
  const double maxAllowedJump = std::max(0.75, expectedStep * 8.0 + 0.25);
  const double curJump = std::abs(anim.current.time - state.current.time);
  if (state.current.clip != anim.current.clip || curJump > maxAllowedJump) {
    state.current = {anim.current.clip, anim.current.time, anim.current.loop, true};
    state.previous = {anim.previous.clip, anim.previous.time,
                      anim.previous.loop, anim.blend > 0.f};
    state.lastDelta = result;
    return result;
  }

  // Extract raw deltas for current and optional previous crossfade clip.
  RawDelta curD = computeClipDelta(rig, anim.current.clip, nodeIdx,
                                   state.current.time, anim.current.time,
                                   anim.current.loop);
  glm::vec3 rawT = curD.valid ? curD.translation : glm::vec3(0);
  glm::quat rawR = curD.valid ? curD.rotation : glm::quat(1, 0, 0, 0);

  if (anim.blend > 0.f && anim.duration > 0.f && !anim.previous.clip.empty() &&
      state.previous.valid && state.previous.clip == anim.previous.clip) {
    double prevJump = std::abs(anim.previous.time - state.previous.time);
    if (prevJump <= maxAllowedJump) {
      RawDelta prevD = computeClipDelta(rig, anim.previous.clip, nodeIdx,
                                        state.previous.time, anim.previous.time,
                                        anim.previous.loop);
      if (prevD.valid) {
        float u = std::clamp(anim.blend / anim.duration, 0.f, 1.f);
        rawT = glm::mix(rawT, prevD.translation, u);
        rawR = glm::slerp(rawR, prevD.rotation, u);
      }
    }
  }

  // Update anchors.
  state.current = {anim.current.clip, anim.current.time, anim.current.loop, true};
  state.previous = {anim.previous.clip, anim.previous.time, anim.previous.loop,
                    anim.blend > 0.f};

  // Transform root-bone delta into model space (handles Armature rotation/scale).
  glm::mat4 pMat = rootParentMatrix(rig, nodeIdx, parentGlobals);
  glm::vec3 modelT = glm::vec3(pMat * glm::vec4(rawT, 0.0f));
  if (!isFiniteVec(modelT))
    modelT = {};
  rawR = safeNorm(rawR);
  float yawDeg = extractYawDeg(rawR);

  // Apply axis masking, weight, and model scale.
  if (!cfg.extractX)
    modelT.x = 0.f;
  if (!cfg.extractY)
    modelT.y = 0.f;
  if (!cfg.extractZ)
    modelT.z = 0.f;

  result.translation = modelT * (scale * weight);
  if (cfg.extractRotation && weight > 0.f) {
    if (!cfg.extractY && (cfg.extractX || cfg.extractZ)) {
      float weightedYaw = yawDeg * weight;
      result.rotation = glm::angleAxis(glm::radians(weightedYaw), glm::vec3(0, 1, 0));
      result.yawDegrees = weightedYaw;
    } else {
      result.rotation = glm::slerp(glm::quat(1, 0, 0, 0), rawR, weight);
      result.yawDegrees = extractYawDeg(result.rotation);
    }
  }
  result.velocity = result.translation / dt;
  result.yawVelocityDeg = result.yawDegrees / dt;
  result.valid = isFiniteVec(result.translation) && isFiniteQuat(result.rotation) &&
                 std::isfinite(result.yawDegrees);
  if (!result.valid)
    result = {};
  state.lastDelta = result;
  return result;
}

void sampleRootMotionTrajectory(const Rig &rig, const std::string &clipName,
                                const RootMotionConfig &cfg,
                                std::vector<glm::vec3> &outPoints,
                                int samples) {
  outPoints.clear();
  if (clipName.empty() || samples < 2)
    return;
  const Rig::Clip *clip = rig.findClip(clipName);
  if (!clip || !(clip->length > 0.f))
    return;
  int nodeIdx = findRootBone(rig, cfg.boneName);
  if (nodeIdx < 0)
    return;
  glm::mat4 pMat = rootParentMatrix(rig, nodeIdx, nullptr);
  JointPose p0 = sampleNodeAt(rig, clip, nodeIdx, 0.0, false);
  outPoints.reserve(size_t(samples));
  for (int i = 0; i < samples; ++i) {
    float t = clip->length * (float(i) / float(samples - 1));
    JointPose pi = sampleNodeAt(rig, clip, nodeIdx, t, false);
    glm::vec3 rel = pi.translation - p0.translation;
    glm::vec3 m = glm::vec3(pMat * glm::vec4(rel, 0.0f));
    if (!cfg.extractX)
      m.x = 0.f;
    if (!cfg.extractY)
      m.y = 0.f;
    if (!cfg.extractZ)
      m.z = 0.f;
    if (isFiniteVec(m))
      outPoints.push_back(m);
  }
}

} // namespace fr
