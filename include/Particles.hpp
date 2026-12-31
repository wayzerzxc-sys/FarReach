#pragma once
#include "FarReach.hpp"
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace fr {

struct ParticlePresetInfo {
  const char *id;
  const char *label;
  const char *category;
};

// Returns all built-in realistic particle presets (shared by Editor, Lua, tests).
std::span<const ParticlePresetInfo> particlePresets();
// Applies a preset by name ("fire", "smoke", "explosion", ...). Returns false if unknown.
bool applyParticlePreset(ParticleEmitter &out, std::string_view name);

struct ParticleSurfaceSample {
  glm::vec3 localPos{0.f};    // Relative to emitter worldPos (float)
  glm::vec3 normal{0, 1, 0};  // Unit world normal
  float distFromOrigin = 0.f; // Distance from sampling box center (m)
  uint8_t flags = 0;          // bit0 = alphaMask (leaf/foliage), bit1 = opaque (wood/solid)
};

// Area-weighted triangle surface sampling inside world-space box [boxCenter ± boxHalfExtents].
// Transforms vertices/normals by meshWorld in double precision and filters by AlphaMode.
std::vector<ParticleSurfaceSample> sampleMeshSurface(
    const std::vector<MeshData> &meshes, const glm::dmat4 &meshWorld,
    const glm::dvec3 &boxCenterWorld, const glm::dvec3 &emitterWorldPos,
    const glm::vec3 &boxHalfExtents, int surfaceFilter = 0,
    uint32_t maxSamples = 4096, uint32_t seed = 0x51F7A32Bu);

struct Particle {
  glm::vec3 pos{0.f}; // Relative to ParticleSystem::anchor()
  glm::vec3 vel{0.f}; // World velocity (m/s)
  glm::vec3 origin{0.f}; // Emitter origin relative to anchor (for radial force & local space)
  float age = 0.f;
  float lifetime = 1.f;
  float rot = 0.f;      // rad
  float rotSpeed = 0.f; // rad/s
  float gravityScale = 0.f;
  float drag = 0.5f;
  glm::vec3 wind{0.f};
  float turbStrength = 0.f;
  float turbFreq = 0.6f;
  float turbSpeed = 0.8f;
  float radialForce = 0.f;
  float bounce = 0.35f;
  float friction = 0.3f;
  float floorY = 0.f; // Relative to anchor
  bool floorCollision = false;
  bool killOnHit = false;
  bool worldCollision = false;
  bool worldSpace = true;

  // Visuals baked from emitter/spawn options so one-shot FX live independently
  glm::vec3 colorStart{1.f};
  glm::vec3 colorMid{0.8f};
  glm::vec3 colorEnd{0.4f};
  float colorMidTime = 0.5f;
  float alpha = 0.85f;
  float fadeIn = 0.12f;
  float fadeOut = 0.35f;
  float sizeStart = 0.3f;
  float sizeMid = 0.6f;
  float sizeEnd = 0.9f;
  float sizeMidTime = 0.5f;
  float softness = 0.35f;
  float receiveLighting = 0.85f;
  float stretchFactor = 0.4f;
  float hdrIntensity = 1.0f;
  float distortionStrength = 0.015f;
  float seed = 0.f;

  uint64_t owner = 0; // Emitter entity key (0 = free-space / one-shot FX)
  uint16_t texIndex = 0; // 0 = procedural, 1..N = ParticleSystem::textures()[idx-1]
  uint8_t flipbookCols = 1;
  uint8_t flipbookRows = 1;
  ParticleBlend blendMode = ParticleBlend::Alpha;
  ParticleAlign alignMode = ParticleAlign::Billboard;
  ParticleProcedural proceduralTex = ParticleProcedural::Smoke;
};

struct ParticleSpawnOptions {
  int count = 1;
  float speedMin = 0.f;
  float speedMax = 0.f;
  float spread = 0.f; // Cone half-angle degrees
  float lifetimeMin = 1.f;
  float lifetimeMax = 1.f;
  float sizeStart = 0.3f;
  float sizeMid = 0.5f;
  float sizeEnd = 0.8f;
  float sizeMidTime = 0.5f;
  glm::vec3 colorStart{1.f};
  glm::vec3 colorMid{1.f};
  glm::vec3 colorEnd{0.5f};
  float colorMidTime = 0.5f;
  float alpha = 1.f;
  float fadeIn = 0.1f;
  float fadeOut = 0.3f;
  float rotStartMin = 0.f;
  float rotStartMax = 360.f;
  float rotSpeedMin = 0.f;
  float rotSpeedMax = 0.f;
  float gravityScale = 0.f;
  float drag = 0.5f;
  glm::vec3 wind{0.f};
  float turbulenceStrength = 0.f;
  float turbulenceFreq = 0.6f;
  float turbulenceSpeed = 0.8f;
  float radialForce = 0.f;
  bool floorCollision = false;
  float floorY = 0.f;
  float bounce = 0.35f;
  float friction = 0.3f;
  bool killOnHit = false;
  bool worldCollision = false;
  ParticleBlend blendMode = ParticleBlend::Alpha;
  ParticleAlign alignMode = ParticleAlign::Billboard;
  ParticleProcedural proceduralTex = ParticleProcedural::SoftCircle;
  std::string texture;
  int flipbookCols = 1;
  int flipbookRows = 1;
  float softness = 0.35f;
  float receiveLighting = 0.5f;
  float stretchFactor = 0.4f;
  float hdrIntensity = 1.0f;
  float distortionStrength = 0.015f;
  uint64_t owner = 0;
};

struct ParticleEmitterFeed {
  uint64_t id = 0;
  glm::dvec3 worldPos{};
  glm::quat worldRot{1, 0, 0, 0};
  ParticleEmitter emitter;
};

struct ParticleWorldCollision {
  bool hit = false;
  glm::dvec3 pushPos{};
  glm::vec3 normal{0.f, 1.f, 0.f};
  glm::vec3 velocity{0.f};
};

struct ParticleCallbacks {
  // Optional cheap broadphase/sphere query (e.g. Jolt) for worldCollision particles.
  std::function<ParticleWorldCollision(glm::dvec3 center, float radius)>
      collideSphere;
};

struct ParticleStats {
  uint32_t count = 0;
  uint32_t emitters = 0;
  uint32_t alphaCount = 0;
  uint32_t additiveCount = 0;
  uint32_t distortCount = 0;
  float stepMs = 0.f;
};

struct ParticleBuildResult {
  std::span<const ParticleInstance> instances;
  std::span<const std::string> texturePaths;
  uint32_t alphaCount = 0;
  uint32_t additiveCount = 0;
  uint32_t distortCount = 0;
};

// CPU particle simulator with pre-allocated pool and zero per-frame heap allocs.
// Uses a double-precision world anchor + local float positions so large-world
// coordinates never lose precision. Outputs compact 80B ParticleInstance records
// compatible with a future GPU compute particle_sim.comp pass.
class ParticleSystem {
public:
  static constexpr uint32_t kDefaultCapacity = 16384;

  explicit ParticleSystem(uint32_t capacity = kDefaultCapacity);
  ~ParticleSystem() = default;

  ParticleSystem(const ParticleSystem &) = delete;
  ParticleSystem &operator=(const ParticleSystem &) = delete;

  uint32_t capacity() const { return capacity_; }
  uint32_t activeCount() const { return activeCount_; }
  uint32_t countByOwner(uint64_t ownerId) const;
  glm::dvec3 anchor() const { return anchor_; }
  ParticleStats stats() const { return stats_; }
  std::span<const Particle> particles() const {
    return {particles_.data(), activeCount_};
  }
  std::span<const std::string> texturePaths() const { return texturePaths_; }

  void setAnchor(glm::dvec3 worldAnchor);
  void clear();
  void clearOwner(uint64_t ownerId);

  // Playback control per emitter id.
  void play(uint64_t ownerId);
  void pause(uint64_t ownerId);
  void stop(uint64_t ownerId, bool clearParticles = false);
  bool isPlaying(uint64_t ownerId) const;

  // MeshSurface point cache per emitter owner (zero per-frame mesh scanning).
  bool hasSurfaceCache(uint64_t ownerId, uint64_t signature) const;
  void setSurfaceSamples(uint64_t ownerId, uint64_t signature,
                         std::vector<ParticleSurfaceSample> samples);
  void clearSurfaceCache(uint64_t ownerId);
  uint32_t surfaceSampleCount(uint64_t ownerId) const;

  // Spawns one-shot particles directly in world space (no entity required).
  uint32_t spawn(glm::dvec3 worldPos, glm::vec3 baseVel,
                 const ParticleSpawnOptions &opts);

  // Spawns a complete layered preset effect directly at worldPos (e.g. "explosion",
  // "water_splash", "sparks", "fire", "smoke", "shockwave").
  uint32_t spawnEffect(std::string_view effectName, glm::dvec3 worldPos,
                       float scale = 1.f, glm::vec3 dir = {0.f, 1.f, 0.f});

  // Immediately triggers a burst on an emitter feed.
  uint32_t burst(const ParticleEmitterFeed &feed, int count = -1);

  // Steps emitters & particles with zero allocations in the simulation hot path.
  void step(float dt, std::span<const ParticleEmitterFeed> emitters,
            const ParticleCallbacks &cb = {});

  // Builds camera-relative GPU instances grouped as [Alpha (sorted back-to-front)][Additive][Distort].
  ParticleBuildResult buildInstances(const glm::dvec3 &camPos) const;

private:
  struct EmitterState {
    double elapsed = 0.0;
    double accum = 0.0;
    double burstTimer = 0.0;
    bool playing = true;
    bool initialized = false;
    bool prewarmed = false;
    bool firstBurstDone = false;
    glm::dvec3 lastPos{};
    bool hasLastPos = false;
  };

  uint16_t internTexture(std::string_view path);
  void ensureAnchor(const glm::dvec3 &worldPos);
  float nextRand();
  float randRange(float lo, float hi);
  glm::vec3 randomConeDir(const glm::vec3 &dir, float spreadDeg);
  glm::vec3 sampleShapeOffset(const ParticleEmitter &em, const glm::quat &rot);
  uint32_t emitFromFeed(const ParticleEmitterFeed &feed, int count,
                        const glm::vec3 &originDelta, bool allowCapBypass,
                        float frameDt = 0.f, double remainder = 0.0);
  void updateParticles(float dt, const ParticleCallbacks &cb, uint32_t first = 0);

  uint32_t capacity_ = kDefaultCapacity;
  uint32_t activeCount_ = 0;
  bool anchorSet_ = false;
  glm::dvec3 anchor_{0.0};
  double simTime_ = 0.0;
  uint32_t rngState_ = 0x9E3779B9u;
  mutable ParticleStats stats_{};

  std::vector<Particle> particles_;
  std::vector<std::string> texturePaths_;
  std::unordered_map<std::string, uint16_t> textureLookup_;
  std::unordered_map<uint64_t, EmitterState> emitterStates_;

  struct SurfaceCache {
    uint64_t signature = 0;
    std::vector<ParticleSurfaceSample> samples;
    uint32_t closestIdx = 0;
  };
  std::unordered_map<uint64_t, SurfaceCache> surfaceCaches_;

  struct SortItem {
    uint32_t index;
    float dist2;
  };
  mutable std::vector<SortItem> alphaSort_;
  mutable std::vector<uint32_t> addIndices_;
  mutable std::vector<uint32_t> distIndices_;
  mutable std::vector<ParticleInstance> instances_;
};

} // namespace fr
