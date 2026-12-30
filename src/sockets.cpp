#include <Sockets.hpp>
#include <cmath>

namespace fr {
namespace {
glm::quat safeQuat(const glm::mat3 &m) {
  glm::vec3 c0 = m[0], c1 = m[1], c2 = m[2];
  float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);
  if (!(l0 > 1e-6f && l1 > 1e-6f && l2 > 1e-6f))
    return glm::quat(1, 0, 0, 0);
  glm::mat3 r(c0 / l0, c1 / l1, c2 / l2);
  glm::quat q = glm::quat_cast(r);
  float d = glm::dot(q, q);
  return (d > 1e-12f && std::isfinite(d)) ? glm::normalize(q)
                                          : glm::quat(1, 0, 0, 0);
}
} // namespace

int SocketConfig::resolveBone(const Rig &rig) const {
  if (cachedRig == &rig && cachedBone == boneName && boneIndex >= -1)
    return boneIndex;
  cachedRig = &rig;
  cachedBone = boneName;
  boneIndex = rig.findNode(boneName);
  return boneIndex;
}

void evaluateSockets(const Rig &rig, const std::vector<glm::mat4> &globalPoses,
                     const glm::dvec3 &entityPos, const glm::quat &entityRot,
                     float entityScale, const std::vector<SocketConfig> &configs,
                     std::vector<SocketWorldPose> &outPoses) {
  outPoses.resize(configs.size());
  glm::quat normRot =
      glm::dot(entityRot, entityRot) > 1e-12f ? glm::normalize(entityRot)
                                              : glm::quat(1, 0, 0, 0);
  float sc = (std::isfinite(entityScale) && entityScale > 0.f) ? entityScale : 1.f;
  for (size_t i = 0; i < configs.size(); ++i) {
    const auto &cfg = configs[i];
    auto &out = outPoses[i];
    out.name = cfg.name;
    int bi = cfg.resolveBone(rig);
    out.boneIndex = bi;
    if (bi < 0 || size_t(bi) >= globalPoses.size()) {
      out.valid = false;
      continue;
    }
    const glm::mat4 &gm = globalPoses[bi];
    glm::vec3 boneModelPos(gm[3]);
    glm::quat boneModelRot = safeQuat(glm::mat3(gm));
    glm::quat localRot(glm::radians(cfg.localRotationDeg));

    glm::vec3 modelPos = boneModelPos + boneModelRot * cfg.localOffset;
    glm::quat modelRot = glm::normalize(boneModelRot * localRot);

    out.position = entityPos + glm::dvec3(normRot * (modelPos * sc));
    out.rotation = glm::normalize(normRot * modelRot);
    out.scale = sc * cfg.localScale;
    out.valid = std::isfinite(out.position.x) && std::isfinite(out.position.y) &&
                std::isfinite(out.position.z);
  }
}

} // namespace fr
