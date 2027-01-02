#pragma once
#include "ui_context.hpp"
#include "Fluid.hpp"
#include "Particles.hpp"
#include "Water.hpp"
#include <Game.hpp>
#include <deque>
#include <set>
#include <unordered_map>
struct lua_State;
namespace fr {
class AudioEngine;
struct CameraControl {
  glm::vec3 offset{};
  float roll = 0.f;
  float fov = 0.f; // 0 = use baseFov
  float nearPlane = 0.f; // 0 = use baseNearPlane
  float shakeIntensity = 0.f, shakeDuration = 0.f, shakeTime = 0.f;
  bool overrideActive = false;
  glm::dvec3 overridePos{};
  float overrideYaw = 0.f, overridePitch = 0.f, overrideRoll = 0.f;
  glm::dvec3 viewPosition{};
  float viewYaw = 0.f, viewPitch = 0.f, viewRoll = 0.f;
  glm::quat viewRotation{1, 0, 0, 0};
  float baseFov = 65.f;
  float baseNearPlane = 0.02f;
  void syncRotation() {
    if (overrideActive)
      viewRotation = orientation(overrideYaw, overridePitch, overrideRoll);
    else
      viewRotation = orientation(viewYaw, viewPitch, viewRoll);
  }
};
struct ChoiceEvent {
  entt::entity owner = entt::null;
  int index = 0; // 1-based for Lua
  std::string label;
};
struct SharedState {
  StoryMap story;
  CameraControl camera;
  HudState hud;
  UIContext ui;
  entt::entity choiceOwner = entt::null;
  std::deque<ChoiceEvent> choiceQueue;
  std::string pendingSceneLoad;
  std::string pendingAsyncSceneLoad;
  AsyncLoadStatus asyncStatus;
  std::vector<VideoMode> videoModes;
  std::vector<std::string> graphicsPresets;
  GameSettings settings;
  bool settingsDirty = false;
  bool paused = false;
  float timeScale = 1.f;
  float unscaledDt = 1.f / 60.f;
  bool quitRequested = false;
  bool restartRequested = false;
  std::optional<bool> cursorVisibleOverride;
  std::optional<bool> cursorLockedOverride;
  float mouseSensitivity = 1.f;
  std::string lastKeyPressed;
  std::function<void(const GameSettings &)> onApplyEnv;
  std::function<void(const EnvState &)> onApplyFullEnv;
  EnvState envState;
  const Engine *engine = nullptr;
  float lastLuaMs = 0.f;
  float accumLuaMs = 0.f;
  std::function<void(entt::entity)> onEntitySpawned;
  entt::entity activePlayer = entt::null;
  bool playerChanged = false;
  fs::path projectRoot;
  fs::path storage;
  AudioEngine *audio = nullptr;
  Logger log;
  std::deque<RuntimeError> errors;
  double runtimeClock = 0.0;
  uint64_t sessionId = 0;
  bool allowUnsafeLua = false;
  void pushError(const std::string &category, const std::string &source,
                 const std::string &message, int line = 0) {
    errors.push_back({category, source, message, line, runtimeClock});
    while (errors.size() > 256)
      errors.pop_front();
  }
};
bool saveSettingsFile(const fs::path &storage, const GameSettings &s);
bool loadSettingsFile(const fs::path &storage, GameSettings &s,
                      const Logger &log);
// Presentation only. Physics and gameplay always read the authoritative Transform.
struct RenderMotion {
  glm::dvec3 previous{}, position{};
  glm::quat previousRotation{}, rotation{};
};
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
  glm::vec3 rootMotionDeltaWorld{};
  float rootMotionYawDelta = 0.0f;
  bool hasRootMotion = false;
  bool hasRootYaw = false;
  bool inWater = false;
  float submergedDepth = 0.f;
  float wakeCooldown = 0.f;
};
// Stored in Scene::entities.ctx() so Physics, Lua, and submitWorld share
// the exact deterministic simulation clock, ripple heightfields, and lazy dye grids.
struct WaterSimState {
  double simTime = 0.0;
  std::unordered_map<entt::entity, WaterRippleGrid> ripples;
  std::unordered_map<entt::entity, WaterDyeGrid> dyes;
  void clear() {
    simTime = 0.0;
    ripples.clear();
    dyes.clear();
  }
};
// Stored in Scene::entities.ctx() for Play Mode & Game.exe fluid particles.
struct FluidSimState {
  FluidSystem system;
  std::vector<FluidEmitterFeed> feeds;
  void clear() {
    system.clear();
    feeds.clear();
  }
};
// Stored in Scene::entities.ctx() for Play Mode & Game.exe general particles.
struct ParticleSimState {
  ParticleSystem system;
  std::vector<ParticleEmitterFeed> feeds;
  mutable std::unordered_map<std::string, Texture> textureCache;
  mutable std::vector<Texture> resolvedTextures;
  std::unordered_map<std::string, std::shared_ptr<const std::vector<MeshData>>>
      meshCpuCache;
  void clear() {
    system.clear();
    feeds.clear();
  }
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
  FootRaycastResult rayFull(glm::dvec3 origin, glm::vec3 delta,
                            entt::entity ignore) const;
  FluidWorldCollision collideSphere(glm::dvec3 center, float radius) const;
  void remove(entt::entity);
  void step(float, Scene &, const Actions &, float &yaw, entt::entity playerEntity);
  PhysicsStats stats() const;
  bool buildNavMesh(float radius, float height, float climb, float slope, float cell);
  std::vector<glm::dvec3> findPath(glm::dvec3, glm::dvec3) const;
  bool setRagdoll(entt::registry &, entt::entity, bool);
  bool hasRagdoll(entt::entity) const;
  bool applyRagdoll(entt::registry &, entt::entity);
};
struct ScriptContext {
  Scene &scene;
  Physics &physics;
  entt::entity id = entt::null;
  fs::path storage;
  SharedState &shared;
  uint64_t scriptEpoch = 0;
};
void bindWorld(lua_State *, ScriptContext &);
void bindAnimationApis(lua_State *, ScriptContext &);
void bindStoryApis(lua_State *, ScriptContext &);
void bindUiAndGameApis(lua_State *, ScriptContext &);
void bindWaterApis(lua_State *, ScriptContext &);
void bindFluidApis(lua_State *, ScriptContext &);
void bindParticlesApis(lua_State *, ScriptContext &);
void bindPerfApis(lua_State *, ScriptContext &);
void bindSystemApis(lua_State *, ScriptContext &);
void bindEnvApis(lua_State *, ScriptContext &);
int uiCreateTextFromTable(lua_State *, ScriptContext &);
class Scripts {
  struct Impl;
  std::unique_ptr<Impl> p;

public:
  Scripts(Scene &, Logger, Physics &, fs::path, SharedState &,
          bool hotReload = true);
  ~Scripts();
  void update(float, const Actions &);
  void fixed(float, const Actions &);
  void late(float, const Actions &);
  void dispatchTick(const char *, float, const Actions &);
  void dispatchUiEvents();
  void dispatchAnimationEvent(entt::entity, const FiredAnimationEvent &);
  void detach(entt::entity);
  void reloadAll();
  void reloadEntity(entt::entity);
  std::vector<std::string> loadedModules() const;
  bool readState(entt::entity, ReflectMap &out) const;
  static bool validateSyntax(std::string_view code, std::string_view chunkName,
                             std::string &outError, int &outLine);
};
} // namespace fr
