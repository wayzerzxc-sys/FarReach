#include <IK.hpp>
#include <algorithm>
#include <cmath>

namespace fr {
namespace ik {

bool isFiniteVec(glm::vec3 v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool isFiniteQuat(glm::quat q) {
  return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) &&
         std::isfinite(q.w) && glm::dot(q, q) > 1e-12f;
}

glm::quat safeQuat(glm::quat q) {
  float d = glm::dot(q, q);
  if (!(d > 1e-12f) || !std::isfinite(d))
    return glm::quat(1, 0, 0, 0);
  return glm::normalize(q);
}

glm::vec3 safeNormalize(glm::vec3 v, glm::vec3 fallback) {
  if (!isFiniteVec(v))
    return fallback;
  float len2 = glm::dot(v, v);
  if (!(len2 > 1e-12f))
    return fallback;
  return v / std::sqrt(len2);
}

glm::quat fromToRotation(glm::vec3 fromDir, glm::vec3 toDir) {
  glm::vec3 a = safeNormalize(fromDir, {0, 0, 1});
  glm::vec3 b = safeNormalize(toDir, a);
  float dot = std::clamp(glm::dot(a, b), -1.0f, 1.0f);
  if (dot > 0.99999f)
    return glm::quat(1, 0, 0, 0);
  if (dot < -0.99999f) {
    glm::vec3 ortho = std::abs(a.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    glm::vec3 axis = safeNormalize(glm::cross(a, ortho), {1, 0, 0});
    return glm::angleAxis(3.14159265359f, axis);
  }
  glm::vec3 axis = glm::cross(a, b);
  return safeQuat(glm::quat(1.0f + dot, axis.x, axis.y, axis.z));
}

glm::quat extractRotation(const glm::mat4 &m) {
  glm::vec3 c0(m[0]), c1(m[1]), c2(m[2]);
  float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);
  if (!(l0 > 1e-6f && l1 > 1e-6f && l2 > 1e-6f))
    return glm::quat(1, 0, 0, 0);
  glm::mat3 r(c0 / l0, c1 / l1, c2 / l2);
  return safeQuat(glm::quat_cast(r));
}

glm::vec3 extractPosition(const glm::mat4 &m) {
  glm::vec3 p(m[3]);
  return isFiniteVec(p) ? p : glm::vec3(0);
}

glm::mat4 parentFrame(const Rig &rig, int nodeIdx,
                      const std::vector<glm::mat4> &globalPoses) {
  const auto &node = rig.nodes[nodeIdx];
  if (node.parent >= 0 && size_t(node.parent) < globalPoses.size())
    return globalPoses[node.parent] * node.matrix;
  return node.matrix;
}

void updateNodeGlobal(const Rig &rig, int nodeIdx,
                      const std::vector<JointPose> &localPoses,
                      std::vector<glm::mat4> &globalPoses) {
  const auto &node = rig.nodes[nodeIdx];
  const auto &p = localPoses[nodeIdx];
  glm::mat4 local = glm::scale(glm::mat4_cast(safeQuat(p.rotation)), p.scale);
  local[3] = glm::vec4(isFiniteVec(p.translation) ? p.translation : glm::vec3(0), 1.0f);
  glm::mat4 pf =
      (node.parent < 0 ? node.matrix : globalPoses[node.parent] * node.matrix);
  globalPoses[nodeIdx] = pf * local;
}

void propagateSubtree(const Rig &rig, int rootNodeIdx,
                      const std::vector<JointPose> &localPoses,
                      std::vector<glm::mat4> &globalPoses,
                      std::vector<int> &scratchStack) {
  if (rootNodeIdx < 0 || size_t(rootNodeIdx) >= rig.nodes.size())
    return;
  scratchStack.clear();
  scratchStack.push_back(rootNodeIdx);
  while (!scratchStack.empty()) {
    int cur = scratchStack.back();
    scratchStack.pop_back();
    updateNodeGlobal(rig, cur, localPoses, globalPoses);
    for (int child : rig.nodes[cur].children)
      if (child >= 0 && size_t(child) < rig.nodes.size())
        scratchStack.push_back(child);
  }
}

void setBoneModelRotation(const Rig &rig, int nodeIdx,
                          const glm::quat &modelRot,
                          std::vector<JointPose> &localPoses,
                          std::vector<glm::mat4> &globalPoses,
                          std::vector<int> &scratchStack) {
  if (nodeIdx < 0 || size_t(nodeIdx) >= rig.nodes.size())
    return;
  glm::mat4 pf = parentFrame(rig, nodeIdx, globalPoses);
  glm::quat parentRot = extractRotation(pf);
  glm::quat target = safeQuat(modelRot);
  localPoses[nodeIdx].rotation = safeQuat(glm::inverse(parentRot) * target);
  propagateSubtree(rig, nodeIdx, localPoses, globalPoses, scratchStack);
}

void setBoneModelPosition(const Rig &rig, int nodeIdx,
                          const glm::vec3 &modelPos,
                          std::vector<JointPose> &localPoses,
                          std::vector<glm::mat4> &globalPoses,
                          std::vector<int> &scratchStack) {
  if (nodeIdx < 0 || size_t(nodeIdx) >= rig.nodes.size() || !isFiniteVec(modelPos))
    return;
  glm::mat4 pf = parentFrame(rig, nodeIdx, globalPoses);
  float det = glm::determinant(glm::mat3(pf));
  if (std::abs(det) < 1e-8f || !std::isfinite(det))
    return;
  glm::vec3 lp = glm::vec3(glm::inverse(pf) * glm::vec4(modelPos, 1.0f));
  if (isFiniteVec(lp))
    localPoses[nodeIdx].translation = lp;
  propagateSubtree(rig, nodeIdx, localPoses, globalPoses, scratchStack);
}

glm::vec3 worldToModelPoint(const glm::dvec3 &worldPos,
                            const glm::dvec3 &entityPos,
                            const glm::quat &entityRot, float entityScale) {
  float sc = (std::isfinite(entityScale) && entityScale > 1e-5f) ? entityScale : 1.0f;
  glm::dquat invRot = glm::conjugate(glm::dquat(safeQuat(entityRot)));
  glm::dvec3 local = (invRot * (worldPos - entityPos)) / double(sc);
  glm::vec3 out(local);
  return isFiniteVec(out) ? out : glm::vec3(0);
}

glm::dvec3 modelToWorldPoint(const glm::vec3 &modelPos,
                             const glm::dvec3 &entityPos,
                             const glm::quat &entityRot, float entityScale) {
  float sc = (std::isfinite(entityScale) && entityScale > 1e-5f) ? entityScale : 1.0f;
  glm::quat q = safeQuat(entityRot);
  return entityPos + glm::dvec3(q * (modelPos * sc));
}

glm::quat worldToModelRotation(const glm::quat &worldRot,
                               const glm::quat &entityRot) {
  return safeQuat(glm::conjugate(safeQuat(entityRot)) * safeQuat(worldRot));
}

glm::quat modelToWorldRotation(const glm::quat &modelRot,
                               const glm::quat &entityRot) {
  return safeQuat(safeQuat(entityRot) * safeQuat(modelRot));
}

float smoothWeight(float current, float target, float speed, float dt) {
  target = std::clamp(std::isfinite(target) ? target : 0.f, 0.f, 1.f);
  if (!(speed > 0.f) || !(dt > 0.f) || !std::isfinite(dt))
    return target;
  float alpha = 1.0f - std::exp(-speed * dt);
  return std::clamp(glm::mix(current, target, alpha), 0.f, 1.f);
}

} // namespace ik

void solveTwoBoneIK(const Rig &rig, int rootIdx, int midIdx, int tipIdx,
                    const glm::vec3 &targetModel,
                    const glm::vec3 &poleDirModel, bool usePole,
                    bool useTargetRot, const glm::quat &targetRotModel,
                    float weight, bool allowStretch, float maxStretch,
                    std::vector<JointPose> &localPoses,
                    std::vector<glm::mat4> &globalPoses,
                    std::vector<int> &scratchStack) {
  const size_t n = rig.nodes.size();
  weight = std::clamp(std::isfinite(weight) ? weight : 0.f, 0.f, 1.f);
  if (weight <= 1e-5f || rootIdx < 0 || midIdx < 0 || tipIdx < 0 ||
      size_t(rootIdx) >= n || size_t(midIdx) >= n || size_t(tipIdx) >= n ||
      !ik::isFiniteVec(targetModel))
    return;

  glm::vec3 posA = ik::extractPosition(globalPoses[rootIdx]);
  glm::vec3 posB = ik::extractPosition(globalPoses[midIdx]);
  glm::vec3 posC = ik::extractPosition(globalPoses[tipIdx]);

  float lenAB = glm::length(posB - posA);
  float lenBC = glm::length(posC - posB);
  if (!(lenAB > 1e-5f && lenBC > 1e-5f))
    return;

  glm::vec3 toTarget = targetModel - posA;
  float rawDist = glm::length(toTarget);
  glm::vec3 dirAT =
      rawDist > 1e-5f ? (toTarget / rawDist) : ik::safeNormalize(posC - posA, {0, -1, 0});

  const float restTotal = lenAB + lenBC;
  const float minDist = std::max(std::abs(lenAB - lenBC) + 1e-4f, 1e-4f);
  float maxDist = std::max(minDist, restTotal - 1e-4f);
  float solveLenAB = lenAB;
  float solveLenBC = lenBC;

  if (allowStretch && rawDist > maxDist && restTotal > 1e-5f) {
    float stretchCap = std::max(1.0f, std::isfinite(maxStretch) ? maxStretch : 1.0f);
    float factor = std::min(rawDist / restTotal, stretchCap);
    solveLenAB = lenAB * factor;
    solveLenBC = lenBC * factor;
    maxDist = solveLenAB + solveLenBC - 1e-4f;
  }

  float dist = std::clamp(rawDist, minDist, maxDist);

  // Law of cosines for root bend angle (angle between AB and AT).
  float cosAlpha = (solveLenAB * solveLenAB + dist * dist - solveLenBC * solveLenBC) /
                   (2.0f * solveLenAB * dist);
  cosAlpha = std::clamp(cosAlpha, -1.0f, 1.0f);
  float sinAlpha = std::sqrt(std::max(0.0f, 1.0f - cosAlpha * cosAlpha));

  // Build bend plane perpendicular to dirAT using pole hint (or current knee/elbow bend).
  glm::vec3 curBend = (posB - posA) - dirAT * glm::dot(posB - posA, dirAT);
  glm::vec3 poleProj{};
  if (usePole && ik::isFiniteVec(poleDirModel) && glm::dot(poleDirModel, poleDirModel) > 1e-8f)
    poleProj = poleDirModel - dirAT * glm::dot(poleDirModel, dirAT);
  glm::vec3 bendDir;
  if (glm::dot(poleProj, poleProj) > 1e-8f)
    bendDir = glm::normalize(poleProj);
  else if (glm::dot(curBend, curBend) > 1e-8f)
    bendDir = glm::normalize(curBend);
  else {
    glm::vec3 fallback = std::abs(dirAT.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    bendDir = ik::safeNormalize(glm::cross(fallback, dirAT), {1, 0, 0});
  }

  glm::vec3 desiredB = posA + (dirAT * cosAlpha + bendDir * sinAlpha) * solveLenAB;
  glm::vec3 desiredC = posA + dirAT * dist;

  // 1. Rotate root bone toward desiredB (blended by weight).
  glm::quat curRootRot = ik::extractRotation(globalPoses[rootIdx]);
  glm::quat deltaRoot = ik::fromToRotation(posB - posA, desiredB - posA);
  glm::quat targetRootRot = ik::safeQuat(deltaRoot * curRootRot);
  glm::quat blendedRootRot = glm::slerp(curRootRot, targetRootRot, weight);
  ik::setBoneModelRotation(rig, rootIdx, blendedRootRot, localPoses, globalPoses,
                           scratchStack);

  // 2. Rotate mid bone toward desiredC (or full target blended by weight).
  glm::vec3 newPosB = ik::extractPosition(globalPoses[midIdx]);
  glm::vec3 newPosC = ik::extractPosition(globalPoses[tipIdx]);
  glm::vec3 midGoal = glm::mix(newPosC, desiredC, weight);
  glm::quat curMidRot = ik::extractRotation(globalPoses[midIdx]);
  glm::quat deltaMid = ik::fromToRotation(newPosC - newPosB, midGoal - newPosB);
  glm::quat targetMidRot = ik::safeQuat(deltaMid * curMidRot);
  ik::setBoneModelRotation(rig, midIdx, targetMidRot, localPoses, globalPoses,
                           scratchStack);

  // 3. Optional tip target rotation (e.g. Hand IK / Foot alignment).
  if (useTargetRot && ik::isFiniteQuat(targetRotModel)) {
    glm::quat curTipRot = ik::extractRotation(globalPoses[tipIdx]);
    glm::quat finalTipRot = glm::slerp(curTipRot, ik::safeQuat(targetRotModel), weight);
    ik::setBoneModelRotation(rig, tipIdx, finalTipRot, localPoses, globalPoses,
                             scratchStack);
  }
}

} // namespace fr
