#include "Water.hpp"
#include <algorithm>
#include <cmath>

namespace fr {
namespace {
constexpr double kTwoPi = 6.28318530717958647692;
constexpr float kDirAngles[5] = {0.f, -0.58f, 0.43f, -1.12f, 0.88f};
constexpr float kLenScales[5] = {1.00f, 0.62f, 0.37f, 0.21f, 0.13f};
constexpr float kAmpWeights[5] = {0.46f, 0.26f, 0.15f, 0.08f, 0.05f};
constexpr float kSpeedScales[5] = {1.00f, 1.18f, 1.42f, 1.75f, 2.15f};
constexpr float kSteepWeights[5] = {1.00f, 0.85f, 0.70f, 0.55f, 0.45f};
} // namespace

void buildGerstnerWaves(const WaterSurface &w, WaterWaveParam out[5]) {
  glm::vec2 baseDir = w.windDir;
  float len = glm::length(baseDir);
  if (len > 1e-5f)
    baseDir /= len;
  else
    baseDir = {0.8f, 0.6f};
  const float baseAmp = std::max(0.f, w.waveAmplitude);
  const float baseLen = std::max(0.25f, w.waveLength);
  const float baseSpeed = w.waveSpeed;
  const float baseSteep = std::clamp(w.waveSteepness, 0.f, 0.95f);

  float qSum = 0.f;
  for (int i = 0; i < 5; ++i) {
    float c = std::cos(kDirAngles[i]);
    float s = std::sin(kDirAngles[i]);
    glm::vec2 d{baseDir.x * c - baseDir.y * s, baseDir.x * s + baseDir.y * c};
    float wl = std::max(0.15f, baseLen * kLenScales[i]);
    float k = float(kTwoPi) / wl;
    float a = baseAmp * kAmpWeights[i];
    // Match water.vert dispersion formula identically.
    float omega = std::sqrt(9.81f * k) * baseSpeed * kSpeedScales[i];
    float q = (a * k > 1e-5f) ? (baseSteep * kSteepWeights[i] / (5.f * a * k))
                              : 0.f;
    qSum += q * a * k;
    out[i] = {d, a, k, omega, q};
  }
  // Guarantee Jacobian never flips even at extreme amplitude/steepness.
  if (qSum > 0.9f) {
    float scale = 0.9f / qSum;
    for (int i = 0; i < 5; ++i)
      out[i].steepness *= scale;
  }
}

WaterSample sampleWaterDisplaced(const WaterSurface &w,
                                 const glm::dvec3 &waterOrigin, double worldX,
                                 double worldZ, double timeSec) {
  WaterSample out{};
  out.height = waterOrigin.y;
  out.normal = {0.f, 1.f, 0.f};
  if (!w.enabled || w.waveAmplitude <= 1e-6f)
    return out;

  WaterWaveParam waves[5];
  buildGerstnerWaves(w, waves);

  const double flowLen = double(glm::length(w.flowDir));
  const double fx = flowLen > 1e-5 ? double(w.flowDir.x) / flowLen : 0.0;
  const double fz = flowLen > 1e-5 ? double(w.flowDir.y) / flowLen : 0.0;
  const double sx = (worldX - waterOrigin.x) - fx * double(w.flowSpeed) * timeSec;
  const double sz = (worldZ - waterOrigin.z) - fz * double(w.flowSpeed) * timeSec;

  double dispX = 0.0, dispY = 0.0, dispZ = 0.0;
  double nx = 0.0, ny = 1.0, nz = 0.0;
  double crest = 0.0;

  for (int i = 0; i < 5; ++i) {
    const auto &wv = waves[i];
    if (wv.amplitude <= 1e-6f)
      continue;
    double phase = double(wv.waveNumber) *
                       (double(wv.dir.x) * sx + double(wv.dir.y) * sz) -
                   double(wv.omega) * timeSec;
    phase = std::remainder(phase, kTwoPi);
    double s = std::sin(phase);
    double c = std::cos(phase);
    double qa = double(wv.steepness) * double(wv.amplitude);
    dispX += qa * double(wv.dir.x) * c;
    dispZ += qa * double(wv.dir.y) * c;
    dispY += double(wv.amplitude) * s;

    double wa = double(wv.waveNumber) * double(wv.amplitude);
    nx -= double(wv.dir.x) * wa * c;
    nz -= double(wv.dir.y) * wa * c;
    ny -= double(wv.steepness) * wa * s;
    crest += std::max(0.0, s) * double(kAmpWeights[i]);
  }

  out.displacement = {float(dispX), float(dispY), float(dispZ)};
  out.height = waterOrigin.y + dispY;
  double nLen = std::sqrt(nx * nx + ny * ny + nz * nz);
  if (nLen > 1e-8)
    out.normal = {float(nx / nLen), float(ny / nLen), float(nz / nLen)};
  out.crest = float(std::clamp(crest, 0.0, 1.0));
  return out;
}

WaterSample sampleWaterHeight(const WaterSurface &w,
                              const glm::dvec3 &waterOrigin, double worldX,
                              double worldZ, double timeSec) {
  if (!w.enabled || w.waveAmplitude <= 1e-6f) {
    return WaterSample{waterOrigin.y, glm::vec3(0.f, 1.f, 0.f), glm::vec3(0.f), 0.f};
  }
  double ux = worldX;
  double uz = worldZ;
  WaterSample s{};
  for (int iter = 0; iter < 2; ++iter) {
    s = sampleWaterDisplaced(w, waterOrigin, ux, uz, timeSec);
    ux = worldX - double(s.displacement.x);
    uz = worldZ - double(s.displacement.z);
  }
  return sampleWaterDisplaced(w, waterOrigin, ux, uz, timeSec);
}

bool pointInsideWater(const WaterSurface &w, const glm::dvec3 &waterOrigin,
                      double worldX, double worldZ) {
  if (!w.enabled)
    return false;
  double hx = double(std::max(0.01f, w.size.x)) * 0.5;
  double hz = double(std::max(0.01f, w.size.y)) * 0.5;
  return std::abs(worldX - waterOrigin.x) <= hx &&
         std::abs(worldZ - waterOrigin.z) <= hz;
}

WaterRippleGrid::WaterRippleGrid(uint32_t res, float worldSize)
    : res_(std::clamp(res, 16u, 256u)),
      worldSize_(std::max(2.f, worldSize)),
      prev_(size_t(res_) * res_, 0.f),
      curr_(size_t(res_) * res_, 0.f),
      next_(size_t(res_) * res_, 0.f) {}

void WaterRippleGrid::setWorldSize(float size) {
  size = std::max(2.f, size);
  if (std::abs(size - worldSize_) > 0.05f) {
    worldSize_ = size;
    reset(center_);
  }
}

void WaterRippleGrid::reset(glm::dvec2 worldCenter) {
  const double cell = double(worldSize_) / double(res_);
  center_ = {std::round(worldCenter.x / cell) * cell,
             std::round(worldCenter.y / cell) * cell};
  std::fill(prev_.begin(), prev_.end(), 0.f);
  std::fill(curr_.begin(), curr_.end(), 0.f);
  std::fill(next_.begin(), next_.end(), 0.f);
  active_ = false;
  calmFrames_ = 0;
  initialized_ = true;
  ++version_;
}

void WaterRippleGrid::recenter(double worldX, double worldZ) {
  const double cell = double(worldSize_) / double(res_);
  glm::dvec2 snapped{std::round(worldX / cell) * cell,
                     std::round(worldZ / cell) * cell};
  if (!initialized_) {
    center_ = snapped;
    initialized_ = true;
    return;
  }
  int dx = int(std::llround((snapped.x - center_.x) / cell));
  int dz = int(std::llround((snapped.y - center_.y) / cell));
  if (dx == 0 && dz == 0)
    return;
  center_ = snapped;
  if (!active_)
    return;
  const int n = int(res_);
  if (std::abs(dx) >= n || std::abs(dz) >= n) {
    std::fill(prev_.begin(), prev_.end(), 0.f);
    std::fill(curr_.begin(), curr_.end(), 0.f);
    active_ = false;
    ++version_;
    return;
  }
  auto shiftBuf = [&](std::vector<float> &buf) {
    std::fill(next_.begin(), next_.end(), 0.f);
    for (int z = 0; z < n; ++z) {
      int sz = z + dz;
      if (sz < 0 || sz >= n)
        continue;
      for (int x = 0; x < n; ++x) {
        int sx = x + dx;
        if (sx < 0 || sx >= n)
          continue;
        next_[size_t(z) * res_ + size_t(x)] =
            buf[size_t(sz) * res_ + size_t(sx)];
      }
    }
    buf.swap(next_);
  };
  shiftBuf(prev_);
  shiftBuf(curr_);
  ++version_;
}

void WaterRippleGrid::splash(double worldX, double worldZ, float strength,
                             float radiusMeters) {
  if (!std::isfinite(worldX) || !std::isfinite(worldZ) ||
      !std::isfinite(strength) || std::abs(strength) < 1e-5f)
    return;
  if (!initialized_)
    recenter(worldX, worldZ);
  const float cell = worldSize_ / float(res_);
  const float r = std::max(cell * 0.85f, radiusMeters);
  const double half = double(worldSize_) * 0.5;
  const float fx = float((worldX - (center_.x - half)) / double(cell));
  const float fz = float((worldZ - (center_.y - half)) / double(cell));
  const int radCells = int(std::ceil(r / cell));
  const int x0 = std::max(1, int(std::floor(fx)) - radCells);
  const int x1 = std::min(int(res_) - 2, int(std::ceil(fx)) + radCells);
  const int z0 = std::max(1, int(std::floor(fz)) - radCells);
  const int z1 = std::min(int(res_) - 2, int(std::ceil(fz)) + radCells);
  if (x0 > x1 || z0 > z1)
    return;
  const float clampedStr = std::clamp(strength, -1.5f, 1.5f);
  constexpr float kPi = 3.14159265f;
  for (int z = z0; z <= z1; ++z) {
    float dz = (float(z) + 0.5f - fz) * cell;
    for (int x = x0; x <= x1; ++x) {
      float dx = (float(x) + 0.5f - fx) * cell;
      float d = std::sqrt(dx * dx + dz * dz);
      if (d >= r)
        continue;
      float w = 0.5f * (1.f + std::cos(kPi * d / r));
      size_t idx = size_t(z) * res_ + size_t(x);
      curr_[idx] = std::clamp(curr_[idx] - clampedStr * w, -1.0f, 1.0f);
    }
  }
  active_ = true;
  calmFrames_ = 0;
  ++version_;
}

void WaterRippleGrid::step(float dt) {
  if (!active_ || !(dt > 0.f))
    return;
  const float stepDt = std::min(dt, 1.f / 30.f);
  // Normalize wave speed and damping so behavior is consistent near 60 Hz.
  const float ref = stepDt * 60.f;
  // Explicit 2D wave equation CFL stability requires coeff <= 0.5 (we clamp to 0.42).
  const float coeff = std::clamp(0.36f * ref * ref, 0.04f, 0.42f);
  const float damping = std::pow(0.968f, std::max(0.25f, ref));
  const uint32_t n = res_;
  float maxAbs = 0.f;

  // Clear outer 1-texel border to absorb edge reflections cleanly.
  for (uint32_t i = 0; i < n; ++i) {
    next_[i] = 0.f;
    next_[size_t(n - 1) * n + i] = 0.f;
    next_[size_t(i) * n] = 0.f;
    next_[size_t(i) * n + (n - 1)] = 0.f;
  }
  for (uint32_t z = 1; z < n - 1; ++z) {
    const size_t row = size_t(z) * n;
    for (uint32_t x = 1; x < n - 1; ++x) {
      const size_t idx = row + x;
      const float lap = curr_[idx - 1] + curr_[idx + 1] + curr_[idx - n] +
                        curr_[idx + n] - 4.f * curr_[idx];
      float h = (2.f * curr_[idx] - prev_[idx] + coeff * lap) * damping;
      if (!std::isfinite(h))
        h = 0.f;
      h = std::clamp(h, -1.0f, 1.0f);
      next_[idx] = h;
      maxAbs = std::max(maxAbs, std::abs(h));
    }
  }
  prev_.swap(curr_);
  curr_.swap(next_);
  ++version_;

  if (maxAbs < 1e-4f) {
    if (++calmFrames_ > 8) {
      std::fill(prev_.begin(), prev_.end(), 0.f);
      std::fill(curr_.begin(), curr_.end(), 0.f);
      active_ = false;
      calmFrames_ = 0;
      ++version_;
    }
  } else {
    calmFrames_ = 0;
  }
}

float WaterRippleGrid::sample(double worldX, double worldZ) const {
  if (!active_ || !initialized_)
    return 0.f;
  const double half = double(worldSize_) * 0.5;
  const double u = (worldX - (center_.x - half)) / double(worldSize_);
  const double v = (worldZ - (center_.y - half)) / double(worldSize_);
  if (u <= 0.0 || u >= 1.0 || v <= 0.0 || v >= 1.0)
    return 0.f;
  const float fx = float(u * double(res_)) - 0.5f;
  const float fz = float(v * double(res_)) - 0.5f;
  const int x0 = std::clamp(int(std::floor(fx)), 0, int(res_) - 2);
  const int z0 = std::clamp(int(std::floor(fz)), 0, int(res_) - 2);
  const float tx = std::clamp(fx - float(x0), 0.f, 1.f);
  const float tz = std::clamp(fz - float(z0), 0.f, 1.f);
  const size_t n = res_;
  const float h00 = curr_[size_t(z0) * n + size_t(x0)];
  const float h10 = curr_[size_t(z0) * n + size_t(x0 + 1)];
  const float h01 = curr_[size_t(z0 + 1) * n + size_t(x0)];
  const float h11 = curr_[size_t(z0 + 1) * n + size_t(x0 + 1)];
  const float h0 = h00 + (h10 - h00) * tx;
  const float h1 = h01 + (h11 - h01) * tx;
  return h0 + (h1 - h0) * tz;
}

WaterDyeGrid::WaterDyeGrid(uint32_t res, float worldSize)
    : res_(std::clamp(res, 16u, 256u)), worldSize_(std::max(1.f, worldSize)) {}

void WaterDyeGrid::ensureAllocated() {
  if (!curr_.empty())
    return;
  const size_t n = size_t(res_) * res_;
  curr_.assign(n, glm::vec4(0.f));
  next_.assign(n, glm::vec4(0.f));
}

void WaterDyeGrid::configure(glm::dvec2 worldCenter, float worldSize) {
  float newSize = std::max(1.f, worldSize);
  bool changed = (std::abs(newSize - worldSize_) > 0.05f) ||
                 (glm::length(worldCenter - center_) > 0.05);
  worldSize_ = newSize;
  center_ = worldCenter;
  if (changed && active_) {
    clear();
  }
}

void WaterDyeGrid::clear() {
  if (!curr_.empty()) {
    std::fill(curr_.begin(), curr_.end(), glm::vec4(0.f));
    std::fill(next_.begin(), next_.end(), glm::vec4(0.f));
  }
  active_ = false;
  diffuseAccum_ = 0.f;
  ++version_;
}

void WaterDyeGrid::addDye(double worldX, double worldZ, glm::vec3 linearColor,
                          float strength, float radiusMeters) {
  if (!std::isfinite(worldX) || !std::isfinite(worldZ) ||
      !std::isfinite(strength) || strength <= 1e-5f)
    return;
  if (!std::isfinite(linearColor.r) || !std::isfinite(linearColor.g) ||
      !std::isfinite(linearColor.b))
    return;
  const double half = double(worldSize_) * 0.5;
  const float cell = worldSize_ / float(res_);
  const float r = std::max(cell * 0.75f, radiusMeters);
  if (worldX < center_.x - half - r || worldX > center_.x + half + r ||
      worldZ < center_.y - half - r || worldZ > center_.y + half + r)
    return;

  ensureAllocated();
  const glm::vec3 col = glm::clamp(linearColor, glm::vec3(0.f), glm::vec3(4.f));
  const float fx = float((worldX - (center_.x - half)) / double(cell));
  const float fz = float((worldZ - (center_.y - half)) / double(cell));
  const int radCells = int(std::ceil(r / cell));
  const int x0 = std::max(1, int(std::floor(fx)) - radCells);
  const int x1 = std::min(int(res_) - 2, int(std::ceil(fx)) + radCells);
  const int z0 = std::max(1, int(std::floor(fz)) - radCells);
  const int z1 = std::min(int(res_) - 2, int(std::ceil(fz)) + radCells);
  if (x0 > x1 || z0 > z1)
    return;

  const float clampedStr = std::clamp(strength, 0.f, 1.f);
  constexpr float kPi = 3.14159265f;
  bool touched = false;
  for (int z = z0; z <= z1; ++z) {
    float dz = (float(z) + 0.5f - fz) * cell;
    for (int x = x0; x <= x1; ++x) {
      float dx = (float(x) + 0.5f - fx) * cell;
      float d = std::sqrt(dx * dx + dz * dz);
      if (d >= r)
        continue;
      float falloff = 0.5f * (1.f + std::cos(kPi * d / r));
      float addA = std::clamp(clampedStr * falloff, 0.f, 1.f);
      if (addA < 1e-4f)
        continue;
      glm::vec4 &dst = curr_[size_t(z) * res_ + size_t(x)];
      float oldA = std::clamp(dst.a, 0.f, 1.f);
      if (oldA < 1e-5f) {
        dst = glm::vec4(col * addA, addA);
      } else {
        glm::vec3 oldC = glm::clamp(glm::vec3(dst.r, dst.g, dst.b) / oldA,
                                    glm::vec3(0.f), glm::vec3(4.f));
        float wSum = oldA + addA;
        // Mix pigment transmission by concentration. A tiny addition must
        // not have the same weight as a full dose in a continuous stream.
        const float fraction = addA / wSum;
        const glm::vec3 linear = glm::mix(oldC, col, fraction);
        const glm::vec3 contrast = glm::abs(oldC - col);
        const float overlap = 4.f * fraction * (1.f - fraction);
        const float complementary = std::max(0.f, (oldC.r - oldC.b) * (col.b - col.r));
        const float sharedGreen = std::min(oldC.g, col.g);
        const float pigment = std::clamp(complementary * sharedGreen * 4.f, 0.f, 1.f);
        glm::vec3 mixed = linear - overlap * contrast * 0.12f;
        mixed.g = glm::mix(linear.g, std::max(oldC.g, col.g), pigment * overlap);
        mixed.r *= 1.f - 0.7f * pigment * overlap;
        mixed.b *= 1.f - 0.7f * pigment * overlap;
        mixed = glm::max(mixed, glm::vec3(0.f));
        float newA = std::min(1.f, oldA + addA * (1.f - oldA * 0.65f));
        dst = glm::vec4(mixed * newA, newA);
      }
      touched = true;
    }
  }
  if (touched) {
    active_ = true;
    ++version_;
  }
}

void WaterDyeGrid::step(float dt, glm::vec2 flowVelXZ, float decayRate) {
  if (!active_ || curr_.empty() || !(dt > 0.f))
    return;
  const float stepDt = std::min(dt, 0.05f);
  const float cell = worldSize_ / float(res_);
  const uint32_t n = res_;
  const float invN = 1.f / float(n);

  // Advection displacement in texels (semi-Lagrangian backtrace).
  const float shiftX = (std::isfinite(flowVelXZ.x) ? flowVelXZ.x : 0.f) * stepDt / cell;
  const float shiftZ = (std::isfinite(flowVelXZ.y) ? flowVelXZ.y : 0.f) * stepDt / cell;
  const bool hasAdvect = std::abs(shiftX) > 1e-4f || std::abs(shiftZ) > 1e-4f;

  // Mild isotropic 4-neighbor diffusion + exponential decay.
  const float diffCoeff = std::clamp(0.45f * stepDt / std::max(cell * cell, 0.04f), 0.f, 0.16f);
  const float decayFactor = std::exp(-std::max(0.f, decayRate) * stepDt);

  auto bilerpCurr = [&](float fx, float fz) -> glm::vec4 {
    fx = std::clamp(fx, 0.5f, float(n) - 1.5f);
    fz = std::clamp(fz, 0.5f, float(n) - 1.5f);
    int x0 = std::clamp(int(std::floor(fx - 0.5f)), 0, int(n) - 2);
    int z0 = std::clamp(int(std::floor(fz - 0.5f)), 0, int(n) - 2);
    float tx = std::clamp((fx - 0.5f) - float(x0), 0.f, 1.f);
    float tz = std::clamp((fz - 0.5f) - float(z0), 0.f, 1.f);
    const glm::vec4 c00 = curr_[size_t(z0) * n + size_t(x0)];
    const glm::vec4 c10 = curr_[size_t(z0) * n + size_t(x0 + 1)];
    const glm::vec4 c01 = curr_[size_t(z0 + 1) * n + size_t(x0)];
    const glm::vec4 c11 = curr_[size_t(z0 + 1) * n + size_t(x0 + 1)];
    return glm::mix(glm::mix(c00, c10, tx), glm::mix(c01, c11, tx), tz);
  };

  // Zero outer 1-texel border to keep boundary fade smooth.
  for (uint32_t i = 0; i < n; ++i) {
    next_[i] = glm::vec4(0.f);
    next_[size_t(n - 1) * n + i] = glm::vec4(0.f);
    next_[size_t(i) * n] = glm::vec4(0.f);
    next_[size_t(i) * n + (n - 1)] = glm::vec4(0.f);
  }

  float maxA = 0.f;
  (void)invN;
  for (uint32_t z = 1; z < n - 1; ++z) {
    const size_t row = size_t(z) * n;
    for (uint32_t x = 1; x < n - 1; ++x) {
      const size_t idx = row + x;
      glm::vec4 c = hasAdvect ? bilerpCurr(float(x) + 0.5f - shiftX,
                                           float(z) + 0.5f - shiftZ)
                              : curr_[idx];
      const glm::vec4 avg =
          0.25f * (curr_[idx - 1] + curr_[idx + 1] + curr_[idx - n] + curr_[idx + n]);
      glm::vec4 out = (c + (avg - c) * (diffCoeff * 4.f)) * decayFactor;
      if (!std::isfinite(out.r) || !std::isfinite(out.g) ||
          !std::isfinite(out.b) || !std::isfinite(out.a)) {
        out = glm::vec4(0.f);
      }
      out.a = std::clamp(out.a, 0.f, 1.f);
      out.r = std::clamp(out.r, 0.f, 4.f * out.a);
      out.g = std::clamp(out.g, 0.f, 4.f * out.a);
      out.b = std::clamp(out.b, 0.f, 4.f * out.a);
      next_[idx] = out;
      maxA = std::max(maxA, out.a);
    }
  }
  curr_.swap(next_);
  ++version_;

  if (maxA < 5e-4f) {
    clear();
  }
}

glm::vec4 WaterDyeGrid::sample(double worldX, double worldZ) const {
  if (!active_ || curr_.empty())
    return glm::vec4(0.f);
  const double half = double(worldSize_) * 0.5;
  const double u = (worldX - (center_.x - half)) / double(worldSize_);
  const double v = (worldZ - (center_.y - half)) / double(worldSize_);
  if (u <= 0.0 || u >= 1.0 || v <= 0.0 || v >= 1.0)
    return glm::vec4(0.f);
  const float fx = float(u * double(res_)) - 0.5f;
  const float fz = float(v * double(res_)) - 0.5f;
  const int x0 = std::clamp(int(std::floor(fx)), 0, int(res_) - 2);
  const int z0 = std::clamp(int(std::floor(fz)), 0, int(res_) - 2);
  const float tx = std::clamp(fx - float(x0), 0.f, 1.f);
  const float tz = std::clamp(fz - float(z0), 0.f, 1.f);
  const size_t n = res_;
  const glm::vec4 c00 = curr_[size_t(z0) * n + size_t(x0)];
  const glm::vec4 c10 = curr_[size_t(z0) * n + size_t(x0 + 1)];
  const glm::vec4 c01 = curr_[size_t(z0 + 1) * n + size_t(x0)];
  const glm::vec4 c11 = curr_[size_t(z0 + 1) * n + size_t(x0 + 1)];
  return glm::mix(glm::mix(c00, c10, tx), glm::mix(c01, c11, tx), tz);
}

} // namespace fr
