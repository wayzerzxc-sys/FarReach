#include <IK.hpp>
#include <algorithm>
#include <cmath>

namespace fr {
namespace {

glm::vec3 clampCone(glm::vec3 dir, glm::vec3 refDir, float maxAngleDeg) {
  if (maxAngleDeg >= 179.9f)
    return dir;
  maxAngleDeg = std::max(0.0f, maxAngleDeg);
  float maxRad = glm::radians(maxAngleDeg);
  dir = ik::safeNormalize(dir, refDir);
  refDir = ik::safeNormalize(refDir, dir);
  float dot = std::clamp(glm::dot(refDir, dir), -1.0f, 1.0f);
  float angle = std::acos(dot);
  if (angle <= maxRad || angle < 1e-5f)
    return dir;
  glm::vec3 axis = glm::cross(refDir, dir);
  if (glm::dot(axis, axis) < 1e-10f)
    axis = std::abs(refDir.y) < 0.9f ? glm::cross(refDir, glm::vec3(0, 1, 0))
                                     : glm::cross(refDir, glm::vec3(1, 0, 0));
  axis = ik::safeNormalize(axis, {0, 1, 0});
  return ik::safeNormalize(glm::angleAxis(maxRad, axis) * refDir, refDir);
}

} // namespace

void solveFabrikIK(const Rig &rig, const std::vector<int> &chainIdx,
                   const glm::vec3 &targetModel, bool useTargetRot,
                   const glm::quat &targetRotModel, float weight,
                   float tolerance, int maxIterations,
                   const std::vector<IKJointLimit> &jointLimits,
                   std::vector<JointPose> &localPoses,
                   std::vector<glm::mat4> &globalPoses,
                   std::vector<int> &scratchStack) {
  weight = std::clamp(std::isfinite(weight) ? weight : 0.f, 0.f, 1.f);
  const size_t count = chainIdx.size();
  if (weight <= 1e-5f || count < 2 || !ik::isFiniteVec(targetModel))
    return;
  for (int idx : chainIdx)
    if (idx < 0 || size_t(idx) >= rig.nodes.size())
      return;

  // Stack-friendly small buffers (no heap allocations for typical chains <= 16? use thread_local scratch).
  thread_local std::vector<glm::vec3> positions, origPositions, refDirs;
  thread_local std::vector<float> lengths;
  positions.resize(count);
  origPositions.resize(count);
  refDirs.resize(count - 1);
  lengths.resize(count - 1);

  float totalLen = 0.0f;
  for (size_t i = 0; i < count; ++i) {
    positions[i] = ik::extractPosition(globalPoses[chainIdx[i]]);
    origPositions[i] = positions[i];
  }
  for (size_t i = 0; i + 1 < count; ++i) {
    glm::vec3 seg = positions[i + 1] - positions[i];
    float len = glm::length(seg);
    lengths[i] = len;
    refDirs[i] = len > 1e-6f ? (seg / len) : glm::vec3(0, 1, 0);
    totalLen += len;
  }
  if (!(totalLen > 1e-5f))
    return;

  const glm::vec3 origin = positions[0];
  const float distToTarget = glm::length(targetModel - origin);
  const float tol = std::max(1e-5f, std::isfinite(tolerance) ? tolerance : 0.005f);
  const int maxIters = std::clamp(maxIterations, 1, 64);

  auto limitOf = [&](size_t joint) -> float {
    if (joint < jointLimits.size())
      return std::clamp(jointLimits[joint].maxAngleDeg, 0.0f, 180.0f);
    return 180.0f;
  };

  if (distToTarget >= totalLen - 1e-5f) {
    // Unreachable target: smoothly straighten chain toward target respecting limits.
    glm::vec3 targetDir = ik::safeNormalize(targetModel - origin, refDirs[0]);
    positions[0] = origin;
    for (size_t i = 0; i + 1 < count; ++i) {
      glm::vec3 prevRef = (i == 0) ? refDirs[0]
                                   : ik::safeNormalize(positions[i] - positions[i - 1], refDirs[i]);
      glm::vec3 d = clampCone(targetDir, prevRef, limitOf(i));
      positions[i + 1] = positions[i] + d * lengths[i];
    }
  } else {
    for (int iter = 0; iter < maxIters; ++iter) {
      if (glm::length(positions[count - 1] - targetModel) <= tol)
        break;
      // Backward reaching (tip -> root).
      positions[count - 1] = targetModel;
      for (int i = int(count) - 2; i >= 0; --i) {
        glm::vec3 d = ik::safeNormalize(positions[i] - positions[i + 1], -refDirs[size_t(i)]);
        positions[size_t(i)] = positions[size_t(i + 1)] + d * lengths[size_t(i)];
      }
      // Forward reaching (root -> tip) with optional joint angle limits.
      positions[0] = origin;
      for (size_t i = 0; i + 1 < count; ++i) {
        glm::vec3 d = ik::safeNormalize(positions[i + 1] - positions[i], refDirs[i]);
        glm::vec3 prevRef =
            (i == 0) ? refDirs[0]
                     : ik::safeNormalize(positions[i] - positions[i - 1], refDirs[i]);
        d = clampCone(d, prevRef, limitOf(i));
        positions[i + 1] = positions[i] + d * lengths[i];
      }
    }
  }

  // Apply solved joint orientations back to the rig (blended by weight).
  for (size_t i = 0; i + 1 < count; ++i) {
    int node = chainIdx[i];
    int next = chainIdx[i + 1];
    glm::vec3 curP = ik::extractPosition(globalPoses[node]);
    glm::vec3 curNextP = ik::extractPosition(globalPoses[next]);
    glm::vec3 curDir = curNextP - curP;
    glm::vec3 solvedDir = positions[i + 1] - positions[i];
    if (glm::dot(curDir, curDir) < 1e-10f || glm::dot(solvedDir, solvedDir) < 1e-10f)
      continue;
    glm::quat curRot = ik::extractRotation(globalPoses[node]);
    glm::quat delta = ik::fromToRotation(curDir, solvedDir);
    glm::quat desiredRot = ik::safeQuat(delta * curRot);
    glm::quat finalRot = glm::slerp(curRot, desiredRot, weight);
    ik::setBoneModelRotation(rig, node, finalRot, localPoses, globalPoses,
                             scratchStack);
  }

  if (useTargetRot && ik::isFiniteQuat(targetRotModel)) {
    int tip = chainIdx.back();
    glm::quat curTipRot = ik::extractRotation(globalPoses[tip]);
    glm::quat finalTipRot =
        glm::slerp(curTipRot, ik::safeQuat(targetRotModel), weight);
    ik::setBoneModelRotation(rig, tip, finalTipRot, localPoses, globalPoses,
                             scratchStack);
  }
}

} // namespace fr
