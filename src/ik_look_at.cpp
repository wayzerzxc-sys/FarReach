#include <IK.hpp>
#include <algorithm>
#include <cmath>

namespace fr {

void solveLookAtIK(const Rig &rig, const std::vector<int> &chainIdx,
                   const std::vector<float> &boneWeights,
                   const glm::vec3 &targetModel, float maxYawDeg,
                   float maxPitchDeg, const glm::vec3 &localForward,
                   const glm::vec3 &localUp, float weight,
                   std::vector<JointPose> &localPoses,
                   std::vector<glm::mat4> &globalPoses,
                   std::vector<int> &scratchStack) {
  weight = std::clamp(std::isfinite(weight) ? weight : 0.f, 0.f, 1.f);
  if (weight <= 1e-5f || chainIdx.empty() || !ik::isFiniteVec(targetModel))
    return;

  const glm::vec3 fwdLocal = ik::safeNormalize(localForward, {0, 0, 1});
  glm::vec3 upLocal = ik::safeNormalize(localUp, {0, 1, 0});
  if (std::abs(glm::dot(fwdLocal, upLocal)) > 0.99f)
    upLocal = std::abs(fwdLocal.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
  const glm::vec3 rightLocal = ik::safeNormalize(glm::cross(upLocal, fwdLocal), {1, 0, 0});
  upLocal = ik::safeNormalize(glm::cross(fwdLocal, rightLocal), {0, 1, 0});

  const float maxYawRad = glm::radians(std::clamp(maxYawDeg, 0.0f, 180.0f));
  const float maxPitchRad = glm::radians(std::clamp(maxPitchDeg, 0.0f, 89.0f));

  // Normalize per-bone distribution weights.
  const size_t n = chainIdx.size();
  float sumW = 0.0f;
  int refNode = -1;
  for (size_t i = 0; i < n; ++i) {
    int node = chainIdx[i];
    if (node < 0 || size_t(node) >= rig.nodes.size())
      continue;
    if (refNode < 0)
      refNode = node;
    float bw = (i < boneWeights.size()) ? std::max(0.0f, boneWeights[i])
                                        : float(i + 1);
    sumW += bw;
  }
  if (!(sumW > 1e-6f) || refNode < 0)
    return;

  // Measure target yaw & pitch once in the pre-IK reference frame (tip position -> target)
  // so the combined rotation across all bones strictly obeys maxYaw / maxPitch.
  int tipNode = -1;
  for (int i = int(n) - 1; i >= 0; --i) {
    if (chainIdx[size_t(i)] >= 0 && size_t(chainIdx[size_t(i)]) < rig.nodes.size()) {
      tipNode = chainIdx[size_t(i)];
      break;
    }
  }
  if (tipNode < 0)
    return;

  glm::vec3 refOrigin = ik::extractPosition(globalPoses[tipNode]);
  glm::vec3 toTarget = targetModel - refOrigin;
  if (glm::dot(toTarget, toTarget) < 1e-8f)
    return;
  glm::vec3 desiredDirModel = glm::normalize(toTarget);

  glm::quat refRot = ik::extractRotation(globalPoses[tipNode]);
  glm::vec3 localDir = ik::safeNormalize(glm::conjugate(refRot) * desiredDirModel, fwdLocal);

  float x = glm::dot(localDir, rightLocal);
  float y = glm::dot(localDir, upLocal);
  float z = glm::dot(localDir, fwdLocal);
  float totalYaw = std::clamp(std::atan2(x, z), -maxYawRad, maxYawRad) * weight;
  float horiz = std::sqrt(x * x + z * z);
  float totalPitch = std::clamp(std::atan2(y, horiz), -maxPitchRad, maxPitchRad) * weight;

  // Express rotation axes in model space from the reference frame.
  glm::vec3 worldUpAxis = ik::safeNormalize(refRot * upLocal, {0, 1, 0});
  glm::vec3 worldRightAxis = ik::safeNormalize(refRot * rightLocal, {1, 0, 0});

  for (size_t i = 0; i < n; ++i) {
    int node = chainIdx[i];
    if (node < 0 || size_t(node) >= rig.nodes.size())
      continue;
    float bw = (i < boneWeights.size()) ? std::max(0.0f, boneWeights[i])
                                        : float(i + 1);
    float share = bw / sumW;
    if (share <= 1e-5f)
      continue;

    glm::quat curRot = ik::extractRotation(globalPoses[node]);
    glm::quat qYaw = glm::angleAxis(totalYaw * share, worldUpAxis);
    glm::quat qPitch = glm::angleAxis(-totalPitch * share, worldRightAxis);
    glm::quat newModelRot = ik::safeQuat(qYaw * qPitch * curRot);
    ik::setBoneModelRotation(rig, node, newModelRot, localPoses, globalPoses,
                             scratchStack);
  }
}

} // namespace fr
