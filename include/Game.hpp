#pragma once
#include "AnimationSystem.hpp"
#include "Runtime.hpp"
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string_view>
#include <variant>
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
// Serializable animation configuration (Root Motion, Bone Mapping, IK, Foot Placement, Sockets, Events, LOD).
struct AnimationConfig {
  RootMotionConfig rootMotion;
  BoneMapping boneMapping;
  std::vector<IKConstraintDesc> ikConstraints;
  FootPlacementConfig footPlacement;
  std::vector<SocketConfig> sockets;
  std::vector<AnimationEvent> events;
  AnimationLodConfig lod;
  std::string attachTargetGuid;
  std::string attachSocketName;
  bool isDefault() const {
    return !rootMotion.enabled && rootMotion.mode == RootMotionMode::Disabled &&
           rootMotion.boneName.empty() && !boneMapping.hasAny() &&
           ikConstraints.empty() && !footPlacement.enabled && sockets.empty() &&
           events.empty() && attachTargetGuid.empty() &&
           attachSocketName.empty();
  }
  bool operator==(const AnimationConfig &o) const {
    return rootMotion == o.rootMotion && boneMapping == o.boneMapping &&
           ikConstraints == o.ikConstraints &&
           footPlacement == o.footPlacement && sockets == o.sockets &&
           events == o.events && lod == o.lod &&
           attachTargetGuid == o.attachTargetGuid &&
           attachSocketName == o.attachSocketName;
  }
};
struct SocketAttachment {
  entt::entity target = entt::null;
  std::string targetGuid;
  std::string socketName;
};
struct PendingDestroy {};

// Plain serialization / editor transfer representation.
struct Object {
  Animator animation;
  AnimationConfig animConfig;
  std::string name, tag, guid = newGuid(), parentGuid;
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
                const Project &, const fs::path &projectRoot = {});
void submitWorld(Engine &, const Scene &, Lighting &, std::vector<Draw> &);
void submitWorld(Engine &, const std::vector<Object> &, Lighting &,
                 std::vector<Draw> &);
glm::quat orientation(float yaw, float pitch, float roll = 0.f);
void sunlight(Lighting &, float azimuth, float elevation, float strength,
              bool shadows, glm::vec3 sunColor = {1.f, .94f, .85f});
int keyBit(std::string_view name);
class UIContext;
struct GameSettings;
struct AsyncLoadStatus;
struct Actions {
  glm::vec2 move{}, look{};
  bool jump = false, sprint = false, fire = false;
  uint64_t keysDown = 0, keysPressed = 0;
  std::string lastKeyPressed;
};
class Input {
  glm::dvec2 last{};
  uint64_t prevKeys = 0;
  bool tracking = false, held = false;
  bool cursorHidden = false;

public:
  Actions poll(Engine &, float dt, bool active = true, bool freeLook = false,
               float sensitivity = 1.f,
               const std::map<std::string, std::string> *bindings = nullptr,
               std::optional<bool> cursorVisibleOverride = std::nullopt,
               std::optional<bool> cursorLockedOverride = std::nullopt);
  void title(Engine &, const char *);
};
using StoryValue = std::variant<bool, double, std::string>;
using StoryMap = std::map<std::string, StoryValue>;
struct HudCrosshair {
  bool enabled = false;
  float size = 8.f, gap = 4.f;
  glm::vec4 color{1.f, 1.f, 1.f, 0.9f};
};
struct HudSubtitle {
  std::string speaker, text;
  float remaining = 0.f, duration = 0.f;
};
struct HudText {
  std::string id, text;
  float x = 0.f, y = 0.f, size = 18.f;
  glm::vec4 color{1.f, 1.f, 1.f, 1.f};
};
struct HudBar {
  std::string id;
  float x = 0.f, y = 0.f, w = 0.2f, h = 0.02f, value = 1.f;
  glm::vec4 color{0.32f, 0.89f, 0.75f, 1.f};
};
struct HudChoice {
  bool active = false;
  std::string title;
  std::vector<std::string> options;
  int highlighted = 0;
};
struct HudState {
  HudCrosshair crosshair;
  HudSubtitle subtitle;
  std::string prompt;
  std::map<std::string, HudText> texts;
  std::map<std::string, HudBar> bars;
  HudChoice choice;
  void clear() { *this = {}; }
};
fs::path resolveProjectPath(const fs::path &root, const fs::path &baseDir,
                            std::string_view raw);
using Logger = std::function<void(std::string)>;
using SkinResolver = std::function<std::shared_ptr<const Skin>(Mesh)>;
class Game {
  struct Impl;
  std::unique_ptr<Impl> p;

public:
  Game(std::vector<Object>, Camera, Logger, fs::path storage = {},
       bool hotReload = true, fs::path projectRoot = {},
       StoryMap initialStory = {});
  ~Game();
  void tick(float, const Actions &);
  const Scene &scene() const;
  const Camera &camera() const;
  entt::entity playerEntity() const;
  void setPlayerEntity(entt::entity e);
  entt::entity findByGuid(const std::string &guid) const;
  void setSkinResolver(SkinResolver resolver);
  void registerSkin(Mesh mesh, std::shared_ptr<const Skin> skin);
  void bindEngine(const Engine &engine);
  void bindSkins(const Engine &engine);
  void bindSkin(entt::entity e, std::shared_ptr<const Skin> skin);
  void flushPendingAssets();
  const AnimationRuntime *animationRuntime(entt::entity e) const;
  RootMotionDelta rootMotionDelta(entt::entity e) const;
  bool grounded(entt::entity) const;
  bool firstPerson() const;
  std::string consumeSceneLoad();
  std::string consumeAsyncSceneLoad();
  const StoryMap &story() const;
  const HudState &hud() const;
  UIContext &ui();
  const UIContext &ui() const;
  bool isPaused() const;
  void setPaused(bool paused);
  float timeScale() const;
  void setTimeScale(float scale);
  bool consumeQuit();
  bool consumeRestart();
  std::optional<bool> cursorVisibleOverride() const;
  std::optional<bool> cursorLockedOverride() const;
  float mouseSensitivity() const;
  const std::map<std::string, std::string> &keyBindings() const;
  const GameSettings &settings() const;
  bool consumeSettingsDirty();
  void setSettingsVideoModes(const std::vector<VideoMode> &modes);
  void setGraphicsPresets(const std::vector<std::string> &presets);
  void setAsyncLoadStatus(const AsyncLoadStatus &status);
  const AsyncLoadStatus &asyncLoadStatus() const;
  const fs::path &projectRoot() const;
  std::string consumeLastKeyPressed();
  void setEnvironmentCallback(std::function<void(const GameSettings &)> cb);
  void copyPersistentStateFrom(const Game &prev);
  void selectChoice(int indexOneBased);
  friend bool pollAsyncSceneLoad(Engine &, std::unique_ptr<Game> &,
                                 std::vector<Mesh> &, Input &,
                                 const fs::path &, const fs::path &, bool,
                                 const Logger &, Project &, fs::path &);
};
void applyEnvSettings(const GameSettings &s, Environment &env, float &exposure,
                      bool &shadows);
bool applyGameSettings(Engine &engine, Game &game, bool allowWindowChanges,
                       int *outFpsLimit);
bool switchScene(Engine &engine, std::unique_ptr<Game> &game,
                 std::vector<Mesh> &ownedMeshes, Input &input,
                 const fs::path &projectDir, const fs::path &storage,
                 bool hotReload, const Logger &logger, Project &outProject,
                 fs::path &outResolved);
bool pollAsyncSceneLoad(Engine &engine, std::unique_ptr<Game> &game,
                        std::vector<Mesh> &ownedMeshes, Input &input,
                        const fs::path &projectDir, const fs::path &storage,
                        bool hotReload, const Logger &logger,
                        Project &outProject, fs::path &outResolved);
} // namespace fr
