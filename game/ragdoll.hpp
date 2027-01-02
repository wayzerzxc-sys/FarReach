#pragma once
#include <Game.hpp>
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Ragdoll/Ragdoll.h>

namespace fr {
// One body per major joint. Unmapped bones follow their nearest simulated
// ancestor.
struct RagdollPose {
  JPH::Ref<JPH::Ragdoll> body;
  std::shared_ptr<const Rig> rig;
  std::vector<int> part;
  std::vector<glm::mat4> local, world, previousWorld;
  std::vector<int> joints;
  std::vector<glm::vec3> parentAnchors;
  std::vector<glm::mat4> renderParts;
  glm::dvec3 previousOrigin{};
  glm::vec3 rootOffset{};
  bool create(JPH::PhysicsSystem &, entt::registry &, entt::entity);
  void inheritMotion(JPH::PhysicsSystem &, const Transform &, const AnimationRuntime &,
                     glm::vec3 velocity, glm::vec3 angularVelocity, float step);
  void sync(JPH::PhysicsSystem &, Transform &);
  void apply(const Transform &, AnimationRuntime &, const AnimationConfig &,
             float alpha = 1.f);
};
} // namespace fr
