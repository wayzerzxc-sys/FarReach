#pragma once
#include <entt/entity/entity.hpp>
#include <glm/glm.hpp>

namespace fr {
// One fixed-step request. A missing request resumes the normal controller.
struct RiderPose {
  entt::entity vehicle;
  glm::dvec3 position;
  bool worldSpace;
  float yaw;
};
} // namespace fr
