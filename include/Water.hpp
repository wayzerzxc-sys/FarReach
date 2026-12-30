#pragma once
#include "FarReach.hpp"
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

namespace fr {

struct WaterSample {
  double height = 0.0;
  glm::vec3 normal{0.f, 1.f, 0.f};
  glm::vec3 displacement{0.f};
  float crest = 0.f;
};

// Shared deterministic 5-wave Gerstner model matching shaders/water.vert & water.frag.
struct WaterWaveParam {
  glm::vec2 dir{1.f, 0.f};
  float amplitude = 0.f;
  float waveNumber = 1.f;
  float omega = 1.f;
  float steepness = 0.f;
};

void buildGerstnerWaves(const WaterSurface &w, WaterWaveParam out[5]);

// Evaluates Gerstner displacement at undisplaced local XZ (relative to waterOrigin).
WaterSample sampleWaterDisplaced(const WaterSurface &w,
                                 const glm::dvec3 &waterOrigin, double worldX,
                                 double worldZ, double timeSec);

// Evaluates water surface height and normal at a target world (X, Z) point using
// 2 fixed-point iterations to invert Gerstner horizontal displacement (< 1 mm error).
WaterSample sampleWaterHeight(const WaterSurface &w,
                              const glm::dvec3 &waterOrigin, double worldX,
                              double worldZ, double timeSec);

bool pointInsideWater(const WaterSurface &w, const glm::dvec3 &waterOrigin,
                      double worldX, double worldZ);

// Lightweight damped 2D wave-equation heightfield on CPU (GTX 1050 friendly:
// 128x128 float grid = 64 KiB VRAM, integer-cell world shifting, zero extra render passes).
class WaterRippleGrid {
public:
  static constexpr uint32_t kDefaultRes = 128;

  explicit WaterRippleGrid(uint32_t res = kDefaultRes, float worldSize = 36.f);

  uint32_t resolution() const { return res_; }
  float worldSize() const { return worldSize_; }
  glm::dvec2 center() const { return center_; }
  uint64_t version() const { return version_; }
  bool active() const { return active_; }
  const float *data() const { return curr_.data(); }
  size_t byteSize() const { return curr_.size() * sizeof(float); }

  void setWorldSize(float size);
  void reset(glm::dvec2 worldCenter = {0.0, 0.0});

  // Shifts grid by integer texel steps so ripples never swim or smear in world space.
  void recenter(double worldX, double worldZ);

  // Injects a smooth bounded impulse into the heightfield.
  void splash(double worldX, double worldZ, float strength,
              float radiusMeters = 0.85f);

  // Advances damped 2D wave simulation. Early-outs in O(1) when calm.
  void step(float dt);

  // Bilinear sample in world space (returns 0 outside grid bounds).
  float sample(double worldX, double worldZ) const;

private:
  uint32_t res_ = kDefaultRes;
  float worldSize_ = 36.f;
  glm::dvec2 center_{0.0, 0.0};
  bool initialized_ = false;
  bool active_ = false;
  uint64_t version_ = 1;
  std::vector<float> prev_;
  std::vector<float> curr_;
  std::vector<float> next_;
  int calmFrames_ = 0;
};

// Lazy 128x128 RGBA dye / liquid mixing grid on CPU.
// Allocates 0 bytes until addDye() is called, so clean pools have zero RAM/VRAM cost.
// Channels: rgb = premultiplied linear dye color, a = concentration [0..1].
class WaterDyeGrid {
public:
  static constexpr uint32_t kDefaultRes = 128;

  explicit WaterDyeGrid(uint32_t res = kDefaultRes, float worldSize = 40.f);

  uint32_t resolution() const { return res_; }
  float worldSize() const { return worldSize_; }
  glm::dvec2 center() const { return center_; }
  uint64_t version() const { return version_; }
  bool active() const { return active_ && !curr_.empty(); }
  bool allocated() const { return !curr_.empty(); }
  const glm::vec4 *data() const { return curr_.empty() ? nullptr : curr_.data(); }
  size_t byteSize() const { return curr_.size() * sizeof(glm::vec4); }

  void configure(glm::dvec2 worldCenter, float worldSize);
  void clear();

  // Injects colored liquid dye with pigment-aware color mixing (e.g. yellow + blue -> green).
  void addDye(double worldX, double worldZ, glm::vec3 linearColor,
              float strength, float radiusMeters = 0.45f);

  // Advects along flowVelXZ, gently diffuses via 4-neighbor Laplacian, and decays exponentially.
  void step(float dt, glm::vec2 flowVelXZ = {0.f, 0.f}, float decayRate = 0.025f);

  // Bilinear sample in world space (returns vec4(0) outside bounds or when inactive).
  glm::vec4 sample(double worldX, double worldZ) const;

private:
  void ensureAllocated();

  uint32_t res_ = kDefaultRes;
  float worldSize_ = 40.f;
  glm::dvec2 center_{0.0, 0.0};
  bool active_ = false;
  uint64_t version_ = 1;
  std::vector<glm::vec4> curr_;
  std::vector<glm::vec4> next_;
  float diffuseAccum_ = 0.f;
};

} // namespace fr
