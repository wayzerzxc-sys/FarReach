#pragma once
#include "FarReach.hpp"
#include "Runtime.hpp"
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

namespace fr {

struct FluidParticle {
  glm::vec3 pos{0.f};       // Position relative to FluidSystem::anchor()
  glm::vec3 vel{0.f};       // World velocity (m/s)
  glm::vec3 color{0.25f, 0.72f, 0.95f};
  float radius = 0.065f;
  float restVolume = 0.f;  // Volume represented by this sample (m^3)
  float density = 1000.f;   // Rest density kg/m^3 (multi-species layering/buoyancy)
  float viscosity = 0.08f;  // XSPH blend factor [0..1]
  float opacity = 0.75f;
  float age = 0.f;
  float lifetime = 6.f;
  float gravityScale = 1.f;
  float dyeStrength = 0.65f;
  float splashStrength = 0.65f;
  uint64_t owner = 0;       // Emitter entity key (0 = free-space spawn)
  glm::vec3 outletVelocity{0.f};
  float outletRadius = 0.f;
  float jetSpeed = 0.f;    // Outlet speed until first contact, zero for free droplets
  bool onFloor = false;
  bool inWater = false;
  bool active = false;
};

struct FluidSpawnOptions {
  int count = 1;
  float speed = 0.f;
  float spread = 0.f;       // Cone half-angle degrees
  float radius = 0.065f;
  float density = 1000.f;
  float viscosity = 0.08f;
  glm::vec3 color{0.25f, 0.72f, 0.95f};
  float opacity = 0.75f;
  float lifetime = 6.f;
  float gravityScale = 1.f;
  float dyeStrength = 0.65f;
  float splashStrength = 0.65f;
  uint64_t owner = 0;
};

struct FluidStats {
  uint32_t count = 0;
  uint32_t emitters = 0;
  float stepMs = 0.f;
};

struct FluidEmitterFeed {
  uint64_t id = 0;
  glm::dvec3 worldPos{};
  glm::quat worldRot{1, 0, 0, 0};
  FluidEmitter emitter;
};

struct FluidWorldCollision {
  bool hit = false;
  glm::dvec3 pushPos{};     // Corrected sphere center in world space
  glm::vec3 normal{0, 1, 0};
  glm::vec3 velocity{0.f};  // Contact body velocity at hit point
};

struct FluidWaterQuery {
  bool inside = false;
  uint64_t waterId = 0;
  double surfaceY = 0.0;
  glm::vec2 flowVel{0.f};
  float drag = 2.2f;
};

struct FluidCallbacks {
  // Fast Jolt broadphase/narrowphase sphere collision query (no per-particle RigidBodies).
  std::function<FluidWorldCollision(glm::dvec3 center, float radius)> collideSphere;
  // Query WaterSurface under world XZ.
  std::function<FluidWaterQuery(double worldX, double worldZ)> queryWater;
  // Inject ripple splash into WaterSurface.
  std::function<void(uint64_t waterId, double worldX, double worldZ,
                     float strength, float radius)>
      splashWater;
  // Inject colored dye into WaterSurface dye mixing grid.
  std::function<void(uint64_t waterId, double worldX, double worldZ,
                     glm::vec3 color, float strength, float radius)>
      addWaterDye;
};

// CPU multi-species Position Based Fluids (PBF) solver.
// Pre-allocated particle pool and solver scratch space.
// Uses double-precision origin anchor + local float positions for precision + cache speed.
class FluidSystem {
public:
  static constexpr uint32_t kMaxParticles = 4096;
  static constexpr uint32_t kHashTableSize = 8192; // Power of 2
  static constexpr uint32_t kParallelThreshold = 256;

  explicit FluidSystem(uint32_t capacity = kMaxParticles);
  ~FluidSystem();

  FluidSystem(const FluidSystem &) = delete;
  FluidSystem &operator=(const FluidSystem &) = delete;

  uint32_t capacity() const { return capacity_; }
  uint32_t activeCount() const { return activeCount_; }
  glm::dvec3 anchor() const { return anchor_; }
  FluidStats stats() const { return stats_; }
  std::span<const FluidParticle> particles() const {
    return {particles_.data(), activeCount_};
  }

  void setGravity(glm::vec3 g) { gravity_ = g; }
  glm::vec3 gravity() const { return gravity_; }
  void setSolverIterations(int iters);
  int solverIterations() const { return solverIterations_; }
  void setFloorY(double y, bool enabled) {
    floorY_ = y;
    floorEnabled_ = enabled;
  }

  void setAnchor(glm::dvec3 worldAnchor);
  void clear();
  void clearOwner(uint64_t ownerId);

  // Spawns particles at world position with velocity & options. Returns number spawned.
  uint32_t spawn(glm::dvec3 worldPos, glm::vec3 vel,
                 const FluidSpawnOptions &opts);

  // Immediately emits `count` particles from an emitter description.
  uint32_t burst(const FluidEmitterFeed &feed, int count);

  // Advances emitter accumulation, PBF solver (density, constraint, s_corr, XSPH,
  // multi-species buoyancy, cohesion), Jolt collisions, and WaterSurface interaction.
  void step(float dt, std::span<const FluidEmitterFeed> emitters,
            const FluidCallbacks &cb = {});

  // Builds compact camera-relative GPU instances into internal scratch buffer (no alloc).
  std::span<const FluidInstance> buildInstances(const glm::dvec3 &camPos) const;

private:
  uint32_t emit(const FluidEmitterFeed &, int count, float dt, double remainder);
  void ensureAnchor(const glm::dvec3 &worldPos);
  uint32_t countByOwner(uint64_t ownerId) const;
  float nextRand();
  glm::vec3 randomConeDir(const glm::vec3 &dir, float spreadDeg);
  uint32_t hashCell(int cx, int cy, int cz) const;
  void buildSpatialHash(float cellSize);
  void solveDensityLambda(uint32_t begin, uint32_t end, float h, float h2,
                          float h6, float h9, float poly6C, float spikyC,
                          float invWdq);
  void solveConstraintDelta(uint32_t begin, uint32_t end, float h, float h2,
                            float h6, float h9, float poly6C, float spikyC,
                            float invWdq, float cellSize);
  void solveXsPhAndBuoyancy(uint32_t begin, uint32_t end, float dt, float h,
                            float h2, float h6, float poly6C, float cellSize);

  uint32_t capacity_ = kMaxParticles;
  uint32_t activeCount_ = 0;
  bool anchorSet_ = false;
  glm::dvec3 anchor_{0.0};
  glm::vec3 gravity_{0.f, -9.81f, 0.f};
  int solverIterations_ = 3;
  bool floorEnabled_ = false;
  double floorY_ = 0.0;
  uint32_t rngState_ = 0x12345678u;
  FluidStats stats_{};

  // Pre-allocated flat SoA scratch buffers (zero per-tick heap allocations).
  std::vector<FluidParticle> particles_;
  std::vector<glm::vec3> predPos_;
  std::vector<glm::vec3> ballisticPos_;
  std::vector<glm::vec3> deltaPos_;
  std::vector<glm::vec3> deltaVel_;
  std::vector<float> lambda_;
  std::vector<uint32_t> cellHash_;
  std::vector<uint32_t> cellCounts_;
  std::vector<uint32_t> cellOffsets_;
  std::vector<uint32_t> cellCursor_;
  std::vector<uint32_t> sortedIdx_;
  mutable std::vector<FluidInstance> instances_;

  struct Outlet {
    glm::dvec3 position{};
    double time = -1.0;
  };
  std::unordered_map<uint64_t, Outlet> outlets_;
  double simTime_ = 0.0;
  std::unordered_map<uint64_t, double> emitterAccum_;
  std::unordered_map<uint64_t, bool> emitterBurstDone_;
  std::unique_ptr<Jobs> jobs_;
  std::vector<std::future<void>> jobFutures_;
};

} // namespace fr
