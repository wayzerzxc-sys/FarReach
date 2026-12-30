#pragma once
#include "Runtime.hpp"
#include <array>
#include <functional>
#include <map>
namespace fr {
namespace fs = std::filesystem;
inline std::string utf(const fs::path &p) {
  auto u = p.u8string();
  return {u.begin(), u.end()};
}
std::string newGuid();
enum class Body { None, Static, Dynamic, Character };

// Logical ECS components stored inside Scene::entities (entt::registry).
struct Identity {
  std::string name, tag, guid = newGuid();
  bool enabled = true;
};
struct Transform {
  glm::dvec3 position{};
  glm::vec3 angles{};
  float scale = 1, spin = 0;
};
struct AssetRef {
  fs::path source;
  std::vector<Mesh> meshes;
};
struct Light {
  glm::vec3 color{1, .85, .66};
  float power = 10, radius = 12;
};
struct PhysicsBody {
  Body type = Body::None;
  glm::vec3 size{1}, offset{};
  float mass = 1;
  bool trigger = false;
};
struct Character {
  float speed = 5, jump = 5, height = 1.8f, width = .35f, follow = 4;
};
struct Script {
  fs::path path;
  std::map<std::string, double> parameters;
};
struct PendingDestroy {};

// Plain serialization / editor transfer representation.
struct Object {
  std::string name, tag, guid = newGuid();
  std::map<std::string, double> parameters;
  bool trigger = false;
  fs::path source, script;
  glm::dvec3 pos{};
  glm::vec3 angles{};
  float scale = 1, spin = 0;
  bool enabled = true, light = false;
  glm::vec3 color{1, .85, .66};
  float power = 10, radius = 12;
  std::vector<Mesh> meshes;
  Body body = Body::None;
  glm::vec3 size{1}, offset{};
  float mass = 1, speed = 5, jump = 5, height = 1.8f, width = .35f, follow = 4;
};

entt::entity spawnObject(entt::registry &, const Object &);
Object exportObject(const entt::registry &, entt::entity);
void populateScene(Scene &, const std::vector<Object> &);
std::vector<Object> exportScene(const Scene &);

struct Project {
  std::vector<Object> objects;
  Camera camera;
  float yaw = 32, pitch = -25, azimuth = 36, elevation = 45, strength = 4.5,
        exposure = 1;
  bool shadows = false, runtimeGrid = false;
  std::string preset = "Чистый день";
  Environment env{};
  std::string guid = newGuid(), title = "FarReach Game";
  int width = 1280, height = 720;
  bool vsync = true;
  int autosave = 60;
};
struct StylePreset {
  std::string name;
  float azimuth, elevation, strength, exposure;
  bool shadows;
  Environment env;
};
const std::vector<StylePreset> &stylePresets();
std::vector<StylePreset> loadStylePresets(const fs::path &directory);
const StylePreset *findStylePreset(const std::string &name);
void saveUserPreset(const fs::path &file, const Project &);
void loadUserPreset(const fs::path &file, Project &);
fs::path localAsset(const fs::path &directory, const fs::path &source);
Project readProject(const fs::path &);
void writeProject(const fs::path &, const Project &);
void exportGame(const fs::path &player, const fs::path &directory,
                const Project &);
void submitWorld(Engine &, const Scene &, Lighting &, std::vector<Draw> &);
void submitWorld(Engine &, const std::vector<Object> &, Lighting &,
                 std::vector<Draw> &);
glm::quat orientation(float yaw, float pitch);
void sunlight(Lighting &, float azimuth, float elevation, float strength,
              bool shadows, glm::vec3 sunColor = {1.f, .94f, .85f});
struct Actions {
  glm::vec2 move{}, look{};
  bool jump = false, sprint = false, fire = false;
};
class Input {
  glm::dvec2 last{};
  bool tracking = false, held = false;

public:
  Actions poll(Engine &, float dt, bool active = true, bool freeLook = false);
  void title(Engine &, const char *);
};
using Logger = std::function<void(std::string)>;
class Game {
  struct Impl;
  std::unique_ptr<Impl> p;

public:
  Game(std::vector<Object>, Camera, Logger, fs::path storage = {},
       bool hotReload = true);
  ~Game();
  void tick(float, const Actions &);
  const Scene &scene() const;
  const Camera &camera() const;
  entt::entity playerEntity() const;
  entt::entity findByGuid(const std::string &guid) const;
  bool grounded(entt::entity) const;
  bool firstPerson() const;
};
} // namespace fr
