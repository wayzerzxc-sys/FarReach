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
  std::vector<glm::mat4> local, world;
  glm::vec3 rootOffset{};
  bool create(JPH::PhysicsSystem &, entt::registry &, entt::entity);
  void sync(JPH::PhysicsSystem &, Transform &);
  void apply(const Transform &, AnimationRuntime &, const AnimationConfig &);
};
} // namespace fr
