#include <Runtime.hpp>
namespace fr {
std::span<const Draw> Scene::extract(const Camera &camera) {
  draws.clear();
  auto far = [&](entt::entity id) {
    auto *cluster = entities.try_get<Cluster>(id);
    if (!cluster || !entities.all_of<Pose, Model>(id))
      return false;
    auto delta = entities.get<Pose>(id).position - camera.position;
    return glm::dot(delta, delta) >= cluster->distance * cluster->distance;
  };
  entities.view<Pose, Model>().each(
      [&](entt::entity id, const Pose &pose, const Model &model) {
        if (entities.all_of<Cluster>(id) && !far(id))
          return;
        if (auto *member = entities.try_get<Member>(id);
            member && entities.valid(member->parent) && far(member->parent))
          return;
        draws.push_back({model.mesh, pose.position, pose.rotation, pose.scale,
                         model.lods, model.occluder, entities.try_get<Animator>(id)});
      });
  return draws;
}
} // namespace fr
