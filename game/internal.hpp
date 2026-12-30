#pragma once
#include <Game.hpp>
#include <deque>
#include <set>
struct lua_State;
namespace fr {
struct Motion {
  glm::vec2 look{};
  glm::vec3 drive{};
  bool scriptedLook = false, scriptedMove = false;
  glm::vec3 velocity{}, impulse{};
  bool rebuild = false;
  std::map<entt::entity, bool> contacts;
  struct Message {
    entt::entity from = entt::null;
    std::string topic, payload;
  };
  std::deque<Message> mail;
  bool teleport = false, velocityChanged = false, grounded = false;
};
inline Motion &ensureMotion(entt::registry &reg, entt::entity e) {
  return reg.get_or_emplace<Motion>(e);
}
class Physics {
  struct Impl;
  std::unique_ptr<Impl> p;

public:
  explicit Physics(Scene &);
  ~Physics();
  std::pair<entt::entity, float> ray(glm::dvec3, glm::vec3, entt::entity) const;
  void remove(entt::entity);
  void step(float, Scene &, const Actions &, float);
};
struct ScriptContext {
  Scene &scene;
  Physics &physics;
  entt::entity id = entt::null;
  fs::path storage;
};
void bindWorld(lua_State *, ScriptContext &);
class Scripts {
  struct Impl;
  std::unique_ptr<Impl> p;

public:
  Scripts(Scene &, Logger, Physics &, fs::path, bool hotReload = true);
  ~Scripts();
  void update(float, const Actions &);
  void fixed(float, const Actions &);
  void detach(entt::entity);
};
} // namespace fr
