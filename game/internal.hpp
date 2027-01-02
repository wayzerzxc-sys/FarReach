#pragma once
#include "save_store.hpp"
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
struct SplinePoint {
  glm::dvec3 pos{};
  bool hasYaw = false, hasPitch = false, hasRoll = false, hasFov = false;
  float yaw = 0.f, pitch = 0.f, roll = 0.f, fov = 0.f;
  bool hasLookAt = false;
  glm::dvec3 lookAt{};
};
struct CameraSplinePlayback {
  bool active = false;
  bool paused = false;
  bool loop = false;
  bool smoothEase = true;
  bool autoRelease = true;
  bool hasLookAt = false;
  glm::dvec3 lookAt{};
  entt::entity lookAtEntity = entt::null;
  float duration = 1.f;
  float elapsed = 0.f;
  float t = 0.f;
  std::vector<SplinePoint> points;
};
struct SplitScreenViewSpec {
  Camera camera;
  glm::vec4 rect{0.f, 0.f, 1.f, 1.f}; // normalized x, y, w, h in [0..1]
};
struct QueuedTargetRender {
  uint64_t handle = 0;
  Camera camera;
};
struct CameraControl {
  glm::vec3 offset{};
  float roll = 0.f;
  float fov = 0.f; // 0 = use baseFov
  float nearPlane = 0.f; // 0 = use baseNearPlane
  bool orthographic = false;
  float orthoSize = 10.f;
  float shakeIntensity = 0.f, shakeDuration = 0.f, shakeTime = 0.f;
  bool overrideActive = false;
  glm::dvec3 overridePos{};
  float overrideYaw = 0.f, overridePitch = 0.f, overrideRoll = 0.f;
  glm::dvec3 viewPosition{};
  float viewYaw = 0.f, viewPitch = 0.f, viewRoll = 0.f;
  glm::quat viewRotation{1, 0, 0, 0};
  float baseFov = 65.f;
  float baseNearPlane = 0.02f;
  float aspect = 16.f / 9.f;
  // DoF & Autofocus
  bool autofocusEnabled = false;
  float autofocusMaxDist = 60.f;
  float autofocusSpeed = 8.f;
  // Cutscene spline / rail camera
  CameraSplinePlayback spline;
  // Split-screen views (empty = normal single camera)
  std::vector<SplitScreenViewSpec> splitViews;
  // Offscreen render targets owned by Lua & queued renders for this frame
  std::vector<RenderTargetHandle> ownedTargets;
  std::unordered_map<uint64_t, uint64_t> targetUiTex;
  std::vector<QueuedTargetRender> pendingTargetRenders;
  Camera currentCamera() const {
    Camera cam;
    cam.position = viewPosition;
    cam.rotation = viewRotation;
    cam.verticalFov = fov > 0.f ? fov : baseFov;
    cam.nearPlane = nearPlane > 0.f ? nearPlane : baseNearPlane;
    cam.orthographic = orthographic;
    cam.orthoSize = orthoSize;
    return cam;
  }
  void syncRotation() {
    if (overrideActive)
      viewRotation = orientation(overrideYaw, overridePitch, overrideRoll);
    else
      viewRotation = orientation(viewYaw, viewPitch, viewRoll);
  }
};
struct EvaluatedSplineSample {
  glm::dvec3 pos{};
  float yaw = 0.f, pitch = 0.f, roll = 0.f, fov = 65.f;
  bool hasYaw = false, hasPitch = false, hasRoll = false, hasFov = false;
  bool hasLookAt = false;
  glm::dvec3 lookAt{};
};
EvaluatedSplineSample evaluateCameraSpline(const std::vector<SplinePoint> &pts,
                                           double t, bool loop);
struct ChoiceEvent {
  entt::entity owner = entt::null;
  int index = 0; // 1-based for Lua
  std::string label;
};
struct ChunkRequest {
  WorldChunk config;
  ChunkStatus status = ChunkStatus::Unloaded;
  bool remove = false;
};
struct WorldControl {
  std::map<std::string, ChunkRequest> chunks;
  std::optional<glm::dvec3> focus;
  std::string slot;
  bool loading = false;
  std::string result;
  bool add(WorldChunk config);
  bool remove(std::string_view path);
  ChunkStatus status(std::string_view path) const;
};
// Runtime clones inherit their source's scope and authored prefab.
struct WorldMember {
  std::string scope, prefab;
};
struct SharedState {
  WorldControl worldControl;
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
  Engine *mutableEngine = nullptr;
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
  double autosaveInterval = 0.0;
  int autosaveMaxSlots = kDefaultMaxBackups;
  double autosaveTimer = 0.0;
  int autosaveIndex = 0;
  std::function<std::string()> onTriggerAutosave;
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
bool saveStoryFile(const fs::path &storage, const StoryMap &story,
                   const Logger &log = {});
bool loadStoryFile(const fs::path &storage, StoryMap &story,
                   const Logger &log = {});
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
  // Last completed simulation step, retained until the next controller tick.
  entt::entity ridingVehicle = entt::null;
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
// Stored in Scene::entities.ctx() for Jolt wheeled vehicle simulation.
struct VehicleSimState {
  std::unordered_map<entt::entity, VehicleInput> inputs;
  std::unordered_map<entt::entity, VehicleTelemetry> telemetry;
  std::unordered_map<entt::entity, float> smoothedSteer;
  std::set<entt::entity> syncedVisuals;
  void clear() {
    inputs.clear();
    telemetry.clear();
    smoothedSteer.clear();
    syncedVisuals.clear();
  }
};
inline Motion &ensureMotion(entt::registry &reg, entt::entity e) {
  return reg.get_or_emplace<Motion>(e);
}
struct BodySnapshot {
  glm::vec3 linear{}, angular{};
  bool sleeping = false;
};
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
  BodySnapshot snapshot(const entt::registry &, entt::entity) const;
  void restore(entt::registry &, entt::entity, const BodySnapshot &);
  void flushNavTiles();
  // Worker-side cooking shares the same CPU decode as the GPU upload.
  void prepareCollider(const fs::path &, Collider, glm::vec3,
                       const std::vector<MeshData> &);
  void step(float, Scene &, const Actions &, float &yaw, entt::entity playerEntity);
  PhysicsStats stats() const;
  bool buildNavMesh(float radius, float height, float climb, float slope,
                    float cell, int tileSizeCells = 48);
  void clearNavMesh();
  NavStats navStats() const;
  bool bakeProbeVolume(ProbeVolumeData &outData, ProbeVolumeStats &outStats,
                       const glm::vec3 &sunDir, const glm::vec3 &sunColor,
                       float cellSize = 1.6f, int raysPerProbe = 32) const;
  std::vector<glm::dvec3> findPath(glm::dvec3, glm::dvec3) const;
  uint32_t addNavObstacleCylinder(glm::dvec3 centerBottom, float radius,
                                  float height);
  uint32_t addNavObstacleBox(glm::dvec3 center, glm::vec3 halfExtents,
                             float yawDeg = 0.f);
  bool removeNavObstacle(uint32_t handle);
  void clearNavObstacles();
  void flushNavObstacles();
  int addNavAgent(entt::entity e, glm::dvec3 pos, float radius, float height,
                  float maxSpeed, float maxAccel, int avoidanceQuality = 2);
  bool bindCrowdEntity(entt::entity e, int agentId);
  bool removeNavAgent(int agentId);
  bool setNavAgentTarget(int agentId, glm::dvec3 target);
  bool stopNavAgent(int agentId);
  bool setNavAgentParams(int agentId, float maxSpeed, float maxAccel);
  CrowdAgentState navAgentState(int agentId) const;
  void clearNavAgents();
  void stepNav(float dt);
  bool setRagdoll(entt::registry &, entt::entity, bool);
  bool hasRagdoll(entt::entity) const;
  bool applyRagdoll(entt::registry &, entt::entity, float alpha);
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
void bindNavApis(lua_State *, ScriptContext &);
void bindAnimationApis(lua_State *, ScriptContext &);
void bindDeformApis(lua_State *, ScriptContext &);
void bindStoryApis(lua_State *, ScriptContext &);
void bindUiAndGameApis(lua_State *, ScriptContext &);
void bindWaterApis(lua_State *, ScriptContext &);
void bindFluidApis(lua_State *, ScriptContext &);
void bindParticlesApis(lua_State *, ScriptContext &);
void bindVehicleApis(lua_State *, ScriptContext &);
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
  void dispatchAutosave(const std::string &slotKey);
  void detach(entt::entity);
  void restoreState(entt::entity, const ReflectMap &);
  void attachPending();
  void reloadAll();
  void reloadEntity(entt::entity);
  std::vector<std::string> loadedModules() const;
  bool readState(entt::entity, ReflectMap &out, bool persistent = false) const;
  static bool validateSyntax(std::string_view code, std::string_view chunkName,
                             std::string &outError, int &outLine);
};
} // namespace fr
