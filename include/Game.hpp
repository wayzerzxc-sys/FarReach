#pragma once
#include "AnimationSystem.hpp"
#include "Reflection.hpp"
#include "Runtime.hpp"
#include "Vehicle.hpp"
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
enum class Collider {
  Box,
  Mesh,
  HeightField,
  Sphere,
  Capsule,
  Cylinder,
  ConvexHull,
  Compound
};
inline constexpr int kColliderCount = 8;
inline constexpr float kMinColliderDimension = 0.01f;
inline bool isStaticOnlyCollider(Collider c) {
  return c == Collider::Mesh || c == Collider::HeightField;
}
inline bool isCompoundAllowedCollider(Collider c) {
  return c == Collider::Box || c == Collider::Sphere ||
         c == Collider::Capsule || c == Collider::Cylinder;
}
inline const char *colliderToString(Collider c) {
  switch (c) {
  case Collider::Box: return "box";
  case Collider::Mesh: return "mesh";
  case Collider::HeightField: return "heightfield";
  case Collider::Sphere: return "sphere";
  case Collider::Capsule: return "capsule";
  case Collider::Cylinder: return "cylinder";
  case Collider::ConvexHull: return "convex";
  case Collider::Compound: return "compound";
  }
  return "box";
}
inline const char *colliderLabel(Collider c) {
  switch (c) {
  case Collider::Box: return "Box";
  case Collider::Mesh: return "Mesh";
  case Collider::HeightField: return "HeightField";
  case Collider::Sphere: return "Sphere";
  case Collider::Capsule: return "Capsule";
  case Collider::Cylinder: return "Cylinder";
  case Collider::ConvexHull: return "ConvexHull";
  case Collider::Compound: return "Compound";
  }
  return "Box";
}
inline std::optional<Collider> parseCollider(std::string_view raw) {
  std::string s;
  s.reserve(raw.size());
  for (unsigned char ch : raw)
    s.push_back(char(ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch));
  if (s == "box") return Collider::Box;
  if (s == "mesh") return Collider::Mesh;
  if (s == "heightfield") return Collider::HeightField;
  if (s == "sphere") return Collider::Sphere;
  if (s == "capsule") return Collider::Capsule;
  if (s == "cylinder") return Collider::Cylinder;
  if (s == "convex" || s == "convexhull" || s == "convex_hull")
    return Collider::ConvexHull;
  if (s == "compound") return Collider::Compound;
  return std::nullopt;
}
struct CompoundPart {
  Collider shape = Collider::Box; // Box, Sphere, Capsule, or Cylinder only
  glm::vec3 size{1.f};
  glm::vec3 offset{};
  glm::vec3 rotation{}; // degrees XYZ
  bool operator==(const CompoundPart &o) const {
    return shape == o.shape && size == o.size && offset == o.offset &&
           rotation == o.rotation;
  }
};
enum class Body { None, Static, Dynamic, Character };

// Logical ECS components stored inside Scene::entities (entt::registry).
struct Identity {
  std::string name, tag, guid = newGuid();
  bool enabled = true;
};
struct Transform {
  glm::dvec3 position{};
  glm::vec3 angles{};
  glm::vec3 scale{1.f};
  float spin = 0;
};
struct AssetRef {
  fs::path source;
  std::vector<Mesh> meshes;
};
struct Light {
  glm::vec3 color{1, .85, .66};
  float power = 10, radius = 12;
  LightType type = LightType::Point;
  float innerCone = 25.f, outerCone = 40.f;
  bool castShadows = false;
};
struct PhysicsBody {
  Body type = Body::None;
  glm::vec3 size{1}, offset{};
  float mass = 1;
  bool trigger = false;
  Collider collider = Collider::Box;
  std::vector<CompoundPart> compoundShapes;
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
// Runtime-transient GPU procedural mesh deformer + damped spring state for any entity.
struct DeformState {
  ProceduralDeform deform;
  glm::vec3 jellyPos{};
  glm::vec3 jellyVel{};
  float stiffness = 90.f;
  float damping = 7.5f;
  float waveSpeed = 1.f;
  float wobbleDecay = 3.5f;
  void step(float dt) {
    if (dt <= 0.f || !std::isfinite(dt) || !deform.enabled)
      return;
    const float clampedDt = std::min(dt, 0.1f);
    const int substeps = std::max(1, int(std::ceil(clampedDt / (1.f / 120.f))));
    const float h = clampedDt / float(substeps);
    const float k = std::clamp(stiffness, 1.f, 2000.f);
    const float c = std::clamp(damping, 0.1f, 200.f);
    for (int i = 0; i < substeps; ++i) {
      glm::vec3 acc = -k * jellyPos - c * jellyVel;
      jellyVel += acc * h;
      jellyPos += jellyVel * h;
    }
    if (!std::isfinite(jellyPos.x) || !std::isfinite(jellyPos.y) ||
        !std::isfinite(jellyPos.z) || !std::isfinite(jellyVel.x) ||
        !std::isfinite(jellyVel.y) || !std::isfinite(jellyVel.z)) {
      jellyPos = {};
      jellyVel = {};
    }
    if (glm::dot(jellyPos, jellyPos) < 1e-8f &&
        glm::dot(jellyVel, jellyVel) < 1e-6f) {
      jellyPos = {};
      jellyVel = {};
    }
    deform.jelly = jellyPos;
    if (std::abs(deform.jellyWobble) > 1e-5f) {
      deform.jellyPhase += clampedDt * deform.jellyFreq;
      deform.jellyWobble *= std::exp(-std::max(0.f, wobbleDecay) * clampedDt);
      if (std::abs(deform.jellyWobble) < 1e-4f)
        deform.jellyWobble = 0.f;
    }
    if (std::abs(deform.waveAmp) > 1e-5f)
      deform.wavePhase += clampedDt * waveSpeed;
  }
  void impulse(glm::vec3 vel, float wobbleBump = 0.f) {
    if (!std::isfinite(vel.x) || !std::isfinite(vel.y) || !std::isfinite(vel.z))
      return;
    jellyVel += vel;
    if (wobbleBump > 0.f && std::isfinite(wobbleBump))
      deform.jellyWobble = std::min(deform.jellyWobble + wobbleBump, 3.f);
    deform.enabled = true;
  }
};
struct PendingDestroy {};

// Plain serialization / editor transfer representation.
struct Object {
  Animator animation;
  AnimationConfig animConfig;
  std::string name, tag, guid = newGuid(), parentGuid;
  std::map<std::string, double> parameters;
  bool trigger = false;
  Collider collider = Collider::Box;
  std::vector<CompoundPart> compoundShapes;
  fs::path source, script;
  glm::dvec3 pos{};
  glm::vec3 angles{};
  glm::vec3 scale{1.f};
  float spin = 0;
  bool enabled = true, light = false;
  glm::vec3 color{1, .85, .66};
  float power = 10, radius = 12;
  LightType lightType = LightType::Point;
  float innerCone = 25.f, outerCone = 40.f;
  bool castShadows = false;
  std::vector<Mesh> meshes;
  Body body = Body::None;
  glm::vec3 size{1}, offset{};
  float mass = 1, speed = 5, jump = 5, height = 1.8f, width = .35f, follow = 4;
  // Dynamic storage for custom components registered via ReflectionRegistry.
  ReflectMap extensions;
};

entt::entity spawnObject(entt::registry &, const Object &);
Object exportObject(const entt::registry &, entt::entity);
void populateScene(Scene &, const std::vector<Object> &);
std::vector<Object> exportScene(const Scene &);
bool readMaterialOverride(const Object &, MaterialOverride &out);
void writeMaterialOverride(Object &, const MaterialOverride &);
void removeMaterialOverride(Object &);
bool readDecal(const Object &, Decal &out);
void writeDecal(Object &, const Decal &);
void removeDecal(Object &);
bool readWaterSurface(const Object &, WaterSurface &out);
void writeWaterSurface(Object &, const WaterSurface &);
void removeWaterSurface(Object &);
bool readFluidEmitter(const Object &, FluidEmitter &out);
void writeFluidEmitter(Object &, const FluidEmitter &);
void removeFluidEmitter(Object &);
bool readParticleEmitter(const Object &, ParticleEmitter &out);
void writeParticleEmitter(Object &, const ParticleEmitter &);
void removeParticleEmitter(Object &);
bool readVehicle(const Object &, Vehicle &out);
void writeVehicle(Object &, const Vehicle &);
void removeVehicle(Object &);
void registerEngineExtensionComponents();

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
void ensureProjectLayout(const fs::path &projectDir);
fs::path assetCategoryDir(const fs::path &projectDir, const fs::path &source);
fs::path projectAutosavePath(const fs::path &projectFile);
fs::path legacyProjectAutosavePath(const fs::path &projectFile);
fs::path findProjectAutosave(const fs::path &projectFile);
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
struct PhysicsStats {
  size_t staticBodies = 0;
  size_t dynamicBodies = 0;
  size_t characters = 0;
  size_t activeContacts = 0;
  uint64_t steps = 0;
  float stepMs = 0.f;
};
struct NavStats {
  bool built = false;
  int tiles = 0;
  int obstacles = 0;
  int agents = 0;
  float cellSize = 0.f;
  int tileSizeCells = 0;
  glm::dvec3 origin{};
};
struct ProbeVolumeStats {
  bool valid = false;
  glm::ivec3 dims{0};
  glm::dvec3 center{};
  glm::vec3 size{1.f};
  int validProbes = 0;
  float bakeMs = 0.f;
};
struct CrowdAgentState {
  bool active = false;
  glm::dvec3 pos{};
  glm::vec3 vel{};
  glm::dvec3 target{};
  bool hasTarget = false;
};
struct CameraAutofocusState {
  bool enabled = false;
  float maxDist = 60.f;
  float speed = 8.f;
  float focus = 18.f;
};
struct EnvState {
  Environment env{};
  float azimuth = 36.f;
  float elevation = 45.f;
  float strength = 4.5f;
  float exposure = 1.f;
  bool shadows = false;
  bool dirty = false;
};
struct RuntimeError {
  std::string category;
  std::string source;
  std::string message;
  int line = 0;
  double time = 0.0;
};
// A secondary .frproj in world coordinates. Distances are measured in XZ.
struct WorldChunk {
  std::string path;
  double x = 0, z = 0, loadRadius = 100, unloadRadius = 130;
};
enum class ChunkStatus { Unloaded, Loading, Loaded, Failed };

class Game {
  struct Impl;
  std::unique_ptr<Impl> p;

public:
  Game(std::vector<Object>, Camera, Logger, fs::path storage = {},
       bool hotReload = true, fs::path projectRoot = {},
       StoryMap initialStory = {}, bool allowUnsafeLua = false);
  bool allowUnsafeLua() const;
  ~Game();
  bool saveWorld(std::string_view slot);
  bool loadWorld(std::string_view slot);
  bool registerChunk(WorldChunk chunk);
  bool unregisterChunk(std::string_view path);
  ChunkStatus chunkStatus(std::string_view path) const;
  void setStreamingFocus(std::optional<glm::dvec3> position);
  bool isSleeping(entt::entity) const;
  void tick(float, const Actions &);
  void tickFixed(float, const Actions &);
  uint64_t fixedStepCount() const;
  uint64_t sessionId() const;
  const Scene &scene() const;
  entt::registry &mutableRegistry();
  const entt::registry &registry() const;
  const Camera &camera() const;
  entt::entity playerEntity() const;
  void setPlayerEntity(entt::entity e);
  entt::entity findByGuid(const std::string &guid) const;
  void setSkinResolver(SkinResolver resolver);
  void registerSkin(Mesh mesh, std::shared_ptr<const Skin> skin);
  void bindEngine(const Engine &engine);
  void bindRenderEngine(Engine &engine);
  void bindSkins(const Engine &engine);
  void bindSkin(entt::entity e, std::shared_ptr<const Skin> skin);
  void flushPendingAssets();
  const AnimationRuntime *animationRuntime(entt::entity e) const;
  RootMotionDelta rootMotionDelta(entt::entity e) const;
  bool grounded(entt::entity) const;
  bool firstPerson() const;
  // Physics queries & control (Play Mode).
  std::pair<entt::entity, float> raycast(glm::dvec3 origin, glm::vec3 delta,
                                         entt::entity ignore = entt::null) const;
  FootRaycastResult raycastFull(glm::dvec3 origin, glm::vec3 delta,
                                entt::entity ignore = entt::null) const;
  bool buildNavMesh(float radius = .35f, float height = 1.8f,
                    float climb = .4f, float slope = 45.f, float cell = .2f,
                    int tileSizeCells = 48);
  void clearNavMesh();
  NavStats navStats() const;
  bool bakeProbeVolume(float cellSize = 1.6f, int raysPerProbe = 32);
  void clearProbeVolume();
  ProbeVolumeStats probeVolumeStats() const;
  const ProbeVolumeData &probeVolumeData() const;
  void syncProbeVolume(Engine &engine) const;
  std::vector<glm::dvec3> findPath(glm::dvec3 start, glm::dvec3 goal) const;
  uint32_t addNavObstacleCylinder(glm::dvec3 centerBottom, float radius,
                                  float height);
  uint32_t addNavObstacleBox(glm::dvec3 center, glm::vec3 halfExtents,
                             float yawDeg = 0.f);
  bool removeNavObstacle(uint32_t handle);
  void clearNavObstacles();
  void flushNavObstacles();
  int addNavAgent(entt::entity e, float maxSpeed = 3.5f, float maxAccel = 8.f,
                  float radius = .35f, float height = 1.8f,
                  int avoidanceQuality = 2);
  int addNavAgentAt(glm::dvec3 position, entt::entity e = entt::null,
                    float maxSpeed = 3.5f, float maxAccel = 8.f,
                    float radius = .35f, float height = 1.8f,
                    int avoidanceQuality = 2);
  bool removeNavAgent(int agentId);
  bool setNavAgentTarget(int agentId, glm::dvec3 target);
  bool stopNavAgent(int agentId);
  bool setNavAgentParams(int agentId, float maxSpeed, float maxAccel);
  CrowdAgentState navAgentState(int agentId) const;
  void clearNavAgents();
  void stepNav(float dt);
  bool hasRagdoll(entt::entity) const;
  bool setRagdoll(entt::entity, bool enabled);
  std::vector<std::string> morphNames(entt::entity e) const;
  // Water queries & control (Play Mode).
  std::optional<double> waterHeightAt(double x, double z) const;
  std::pair<bool, float> isSubmerged(entt::entity e) const;
  void splashWater(double x, double z, float strength = 0.35f,
                   float radius = 0.9f);
  std::vector<entt::entity> waterEntities() const;
  WaterSurface *waterSurface(entt::entity e);
  double waterTime() const;
  void addWaterDye(entt::entity e, double x, double z, glm::vec3 color,
                   float strength = 0.5f, float radius = 0.5f);
  void clearWaterDye(entt::entity e);
  // Fluid particle emitter queries & control (Play Mode).
  uint32_t burstFluid(entt::entity e, int count);
  uint32_t spawnFluid(glm::dvec3 pos, glm::vec3 vel, glm::vec3 color,
                      int count = 1, float density = 1000.f,
                      float viscosity = 0.08f, float radius = 0.065f,
                      float lifetime = 6.f, float spread = 0.f,
                      float dyeStrength = 0.65f, float splashStrength = 0.65f);
  void clearFluid(entt::entity e);
  void clearAllFluids();
  uint32_t fluidCount() const;
  uint32_t fluidEmitterCount() const;
  float fluidStepMs() const;
  std::vector<glm::dvec3> fluidWorldPositions() const;
  // General ParticleSystem V1 queries & control (Play Mode).
  uint32_t particleCount() const;
  uint32_t particleEmitterCount() const;
  float particleStepMs() const;
  uint32_t burstParticles(entt::entity e, int count = -1);
  uint32_t spawnParticleEffect(std::string_view name, glm::dvec3 pos,
                               float scale = 1.f,
                               glm::vec3 dir = {0.f, 1.f, 0.f});
  void clearParticles(entt::entity e);
  void clearAllParticles();
  // Vehicle queries & control (Play Mode).
  VehicleTelemetry vehicleTelemetry(entt::entity e) const;
  void setVehicleInput(entt::entity e, float throttle, float steer, float brake,
                       float handBrake = 0.f);
  void setVehicleGear(entt::entity e, int gear, float clutch = 1.f);
  void flipVehicle(entt::entity e);
  void setVehicleStunt(entt::entity e, bool enabled,
                       float maxPitchRollDeg = 180.f);
  void applyVehicleImpulse(entt::entity e, glm::vec3 deltaVel);
  void addVehicleTorque(entt::entity e, glm::vec3 torqueNm);
  void setVehicleAirSpin(entt::entity e, float pitchRateDeg, float yawRateDeg,
                         float rollRateDeg);
  std::vector<entt::entity> vehicleEntities() const;
  Vehicle *vehicleComponent(entt::entity e);
  std::vector<std::pair<entt::entity, bool>> contacts(entt::entity e) const;
  glm::vec3 velocity(entt::entity e) const;
  void setVelocity(entt::entity e, glm::vec3 v);
  void applyImpulse(entt::entity e, glm::vec3 imp);
  void moveCharacter(entt::entity e, glm::vec3 drive);
  void setCharacterLook(entt::entity e, glm::vec2 look);
  void markPhysicsRebuild(entt::entity e);
  void markTeleport(entt::entity e);
  PhysicsStats physicsStats() const;
  // Story / HUD / Camera control.
  std::string consumeSceneLoad();
  std::string consumeAsyncSceneLoad();
  const StoryMap &story() const;
  void setStoryValue(const std::string &key, const StoryValue &val);
  void eraseStoryValue(const std::string &key);
  void clearStory();
  bool saveStory();
  bool loadStory();
  const HudState &hud() const;
  void setSubtitle(const std::string &text, const std::string &speaker = {},
                   float duration = 0.f);
  void setPrompt(const std::string &text);
  void openChoice(const std::string &title,
                  const std::vector<std::string> &options,
                  entt::entity owner = entt::null);
  void setCameraOverride(glm::dvec3 pos, float yaw, float pitch,
                         float roll = 0.f);
  void releaseCameraOverride();
  void cameraLookAt(glm::dvec3 target);
  void cameraShake(float intensity, float duration = 0.3f);
  void cameraFov(float deg);
  void cameraOffset(glm::vec3 off);
  void cameraRoll(float deg);
  void cameraOrtho(bool enabled, float size = 10.f);
  std::pair<float, float> cameraDof() const;
  void setCameraDof(std::optional<float> focus, std::optional<float> blur);
  CameraAutofocusState cameraAutofocus() const;
  void setCameraAutofocus(std::optional<bool> enabled,
                          std::optional<float> maxDist = std::nullopt,
                          std::optional<float> speed = std::nullopt);
  std::vector<CameraView> resolvedSplitViews(uint32_t fbW, uint32_t fbH,
                                             int vx = 0, int vy = 0) const;
  bool hasSplitScreen() const;
  void flushRenderTargets(Engine &engine, std::span<const Draw> draws);
  // Scripts & diagnostics.
  std::vector<RuntimeError> runtimeErrors() const;
  void clearRuntimeErrors();
  void reloadAllScripts();
  void reloadScriptForEntity(entt::entity e);
  std::vector<std::string> loadedScriptModules() const;
  bool readScriptState(entt::entity e, ReflectMap &out) const;
  void setScriptParam(entt::entity e, const std::string &key, double value);
  static bool validateLuaSyntax(std::string_view code,
                                std::string_view chunkName,
                                std::string &outError, int &outLine);
  // Audio control.
  uint32_t audioPlay(const fs::path &path, float volume = 1.f,
                     bool loop = false);
  uint32_t audioPlay3D(const fs::path &path, glm::dvec3 pos,
                       float volume = 1.f, float maxDist = 25.f,
                       bool loop = false);
  void audioStop(uint32_t handle);
  void audioStopAll();
  float audioVolume() const;
  void setAudioVolume(float v);
  // UI introspection & simulated interaction.
  bool injectUiEvent(const std::string &widgetId, const std::string &action,
                     const ReflectValue &value, std::string &outError);
  void dispatchPendingUiEvents();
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
  void toggleFullscreen();
  void setSettingsVideoModes(const std::vector<VideoMode> &modes);
  void setGraphicsPresets(const std::vector<std::string> &presets);
  void setAsyncLoadStatus(const AsyncLoadStatus &status);
  const AsyncLoadStatus &asyncLoadStatus() const;
  const fs::path &projectRoot() const;
  std::string consumeLastKeyPressed();
  void setEnvironmentCallback(std::function<void(const GameSettings &)> cb);
  void setEnvState(const Environment &env, float azimuth, float elevation,
                   float strength, float exposure, bool shadows);
  const EnvState &envState() const;
  void setFullEnvironmentCallback(std::function<void(const EnvState &)> cb);
  bool consumeEnvDirty();
  float lastLuaMs() const;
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
