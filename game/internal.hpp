#pragma once
#include <Game.hpp>
#include <set>
#include <deque>
struct lua_State;
namespace fr {
struct Motion {
  glm::vec2 look{};
  glm::vec3 drive{};
  bool scriptedLook = false, scriptedMove = false;
  glm::vec3 velocity{}, impulse{};
  bool rebuild = false, deleted = false;
  std::map<size_t, bool> contacts;
  struct Message {
    size_t from;
    std::string topic, payload;
  };
  std::deque<Message> mail;
  bool teleport = false, velocityChanged = false, grounded = false;
};
class Physics {
  struct Impl;
  std::unique_ptr<Impl> p;

public:
  explicit Physics(const std::vector<Object> &);
  ~Physics();
  std::pair<int, float> ray(glm::vec3, glm::vec3, size_t) const;
  void step(float, std::vector<Object> &, std::vector<Motion> &,
            const Actions &, float);
};
struct ScriptContext {
  std::vector<Object> &items;
  std::vector<Motion> &states;
  Physics &physics;
  size_t id;
  fs::path storage;
};
void bindWorld(lua_State *, ScriptContext &);
class Scripts {
  struct Impl;
  std::unique_ptr<Impl> p;

public:
  Scripts(std::vector<Object> &, std::vector<Motion> &, Logger, Physics &,
          fs::path);
  ~Scripts();
  void update(float, const Actions &);
  void fixed(float, const Actions &);
};
} // namespace fr
