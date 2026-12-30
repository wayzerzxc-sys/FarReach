#pragma once
#include "Animation.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

namespace fr {

struct SocketConfig {
  std::string name;
  std::string boneName;
  glm::vec3 localOffset{};
  glm::vec3 localRotationDeg{};
  float localScale = 1.0f;

  // Cached bone lookup (not serialized).
  mutable const Rig *cachedRig = nullptr;
  mutable std::string cachedBone;
  mutable int boneIndex = -1;

  bool operator==(const SocketConfig &o) const {
    return name == o.name && boneName == o.boneName &&
           localOffset == o.localOffset &&
           localRotationDeg == o.localRotationDeg &&
           localScale == o.localScale;
  }

  int resolveBone(const Rig &rig) const;
};

struct SocketWorldPose {
  std::string name;
  glm::dvec3 position{};
  glm::quat rotation{1, 0, 0, 0};
  float scale = 1.0f;
  int boneIndex = -1;
  bool valid = false;
};

// Computes world-space transforms (double precision) for all sockets on an entity
// from final post-IK model-space bone matrices.
void evaluateSockets(const Rig &rig, const std::vector<glm::mat4> &globalPoses,
                     const glm::dvec3 &entityPos, const glm::quat &entityRot,
                     float entityScale, const std::vector<SocketConfig> &configs,
                     std::vector<SocketWorldPose> &outPoses);

} // namespace fr
