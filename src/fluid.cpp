#include "Fluid.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

namespace fr {
namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kMaxSpeed = 40.f;
constexpr float kEps = 1e-6f;
constexpr float kCorrK = 0.0012f;

inline bool finiteVec3(const glm::vec3 &v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline glm::vec3 clampSpeed(const glm::vec3 &v, float maxSpd = kMaxSpeed) {
  if (!finiteVec3(v))
    return glm::vec3(0.f);
  float len2 = glm::dot(v, v);
  if (len2 > maxSpd * maxSpd)
    return v * (maxSpd / std::sqrt(len2));
  return v;
}
} // namespace

FluidSystem::FluidSystem(uint32_t capacity)
    : capacity_(std::clamp(capacity, 16u, kMaxParticles)) {
  particles_.resize(capacity_);
  predPos_.resize(capacity_);
  ballisticPos_.resize(capacity_);
  deltaPos_.resize(capacity_);
  deltaVel_.resize(capacity_);
  lambda_.resize(capacity_);
  cellHash_.resize(capacity_);
  cellCounts_.resize(kHashTableSize);
  cellOffsets_.resize(kHashTableSize);
  cellCursor_.resize(kHashTableSize);
  sortedIdx_.resize(capacity_);
  instances_.reserve(capacity_);
  jobFutures_.reserve(8);
}

FluidSystem::~FluidSystem() = default;

void FluidSystem::setSolverIterations(int iters) {
  solverIterations_ = std::clamp(iters, 1, 6);
}

void FluidSystem::setAnchor(glm::dvec3 worldAnchor) {
  if (!anchorSet_) {
    anchor_ = worldAnchor;
    anchorSet_ = true;
    return;
  }
  glm::vec3 shift = glm::vec3(anchor_ - worldAnchor);
  for (uint32_t i = 0; i < activeCount_; ++i)
    particles_[i].pos += shift;
  anchor_ = worldAnchor;
}

void FluidSystem::ensureAnchor(const glm::dvec3 &worldPos) {
  if (!anchorSet_) {
    anchor_ = worldPos;
    anchorSet_ = true;
    return;
  }
  // Re-anchor only if the spawn point drifts far (> 500 m) to preserve float precision.
  glm::dvec3 d = worldPos - anchor_;
  if (glm::dot(d, d) > 500.0 * 500.0)
    setAnchor(worldPos);
}

void FluidSystem::clear() {
  activeCount_ = 0;
  outlets_.clear();
  simTime_ = 0.0;
  emitterAccum_.clear();
  emitterBurstDone_.clear();
  stats_.count = 0;
  stats_.emitters = 0;
  stats_.stepMs = 0.f;
}

void FluidSystem::clearOwner(uint64_t ownerId) {
  uint32_t write = 0;
  for (uint32_t i = 0; i < activeCount_; ++i) {
    if (particles_[i].owner == ownerId)
      continue;
    if (write != i)
      particles_[write] = particles_[i];
    ++write;
  }
  activeCount_ = write;
  outlets_.erase(ownerId);
  emitterAccum_.erase(ownerId);
  emitterBurstDone_.erase(ownerId);
  stats_.count = activeCount_;
}

uint32_t FluidSystem::countByOwner(uint64_t ownerId) const {
  uint32_t c = 0;
  for (uint32_t i = 0; i < activeCount_; ++i)
    if (particles_[i].owner == ownerId)
      ++c;
  return c;
}

float FluidSystem::nextRand() {
  uint32_t x = rngState_;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rngState_ = x ? x : 0x6d2b79f5u;
  return float(rngState_ & 0x00FFFFFFu) / float(0x01000000u);
}

glm::vec3 FluidSystem::randomConeDir(const glm::vec3 &dir, float spreadDeg) {
  float len = glm::length(dir);
  glm::vec3 fwd = len > 1e-5f ? (dir / len) : glm::vec3(0.f, 0.f, 1.f);
  if (spreadDeg <= 0.01f)
    return fwd;
  float cosMax = std::cos(glm::radians(std::clamp(spreadDeg, 0.f, 89.f)));
  float u1 = nextRand();
  float u2 = nextRand();
  float cosT = 1.f - u1 * (1.f - cosMax);
  float sinT = std::sqrt(std::max(0.f, 1.f - cosT * cosT));
  float phi = 2.f * kPi * u2;
  glm::vec3 up = std::abs(fwd.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
  glm::vec3 right = glm::normalize(glm::cross(up, fwd));
  glm::vec3 ortho = glm::cross(fwd, right);
  return glm::normalize(fwd * cosT + right * (sinT * std::cos(phi)) +
                        ortho * (sinT * std::sin(phi)));
}

uint32_t FluidSystem::hashCell(int cx, int cy, int cz) const {
  // Distinct buckets for all 27 adjacent cells, including across zero.
  // XOR of signed coordinates can visit the same bucket twice near the origin.
  uint32_t h = uint32_t(cx) + 19u * uint32_t(cy) + 397u * uint32_t(cz);
  return h & (kHashTableSize - 1u);
}

void FluidSystem::buildSpatialHash(float cellSize) {
  std::fill(cellCounts_.begin(), cellCounts_.end(), 0u);
  const float invCell = 1.f / std::max(cellSize, 1e-3f);
  for (uint32_t i = 0; i < activeCount_; ++i) {
    const glm::vec3 &p = predPos_[i];
    int cx = int(std::floor(p.x * invCell));
    int cy = int(std::floor(p.y * invCell));
    int cz = int(std::floor(p.z * invCell));
    uint32_t h = hashCell(cx, cy, cz);
    cellHash_[i] = h;
    cellCounts_[h]++;
  }
  uint32_t sum = 0;
  for (uint32_t h = 0; h < kHashTableSize; ++h) {
    cellOffsets_[h] = sum;
    cellCursor_[h] = sum;
    sum += cellCounts_[h];
  }
  for (uint32_t i = 0; i < activeCount_; ++i) {
    uint32_t h = cellHash_[i];
    sortedIdx_[cellCursor_[h]++] = i;
  }
}

uint32_t FluidSystem::spawn(glm::dvec3 worldPos, glm::vec3 vel,
                            const FluidSpawnOptions &opts) {
  if (!std::isfinite(worldPos.x) || !std::isfinite(worldPos.y) ||
      !std::isfinite(worldPos.z))
    return 0;
  int n = std::clamp(opts.count, 0, int(capacity_));
  if (n <= 0)
    return 0;
  ensureAnchor(worldPos);
  const glm::vec3 basePos = glm::vec3(worldPos - anchor_);
  const float baseSpeed = glm::length(vel);
  const glm::vec3 baseDir = baseSpeed > 1e-4f ? (vel / baseSpeed) : glm::vec3(0, -1, 0);
  const float useSpeed = opts.speed > 0.f ? opts.speed : baseSpeed;
  const float radius = std::clamp(opts.radius, 0.02f, 0.35f);
  const float density = std::clamp(opts.density, 100.f, 4000.f);
  const float viscosity = std::clamp(opts.viscosity, 0.f, 1.f);
  const float opacity = std::clamp(opts.opacity, 0.02f, 1.f);
  const float lifetime = std::clamp(opts.lifetime, 0.2f, 60.f);
  const glm::vec3 color = glm::clamp(opts.color, glm::vec3(0.f), glm::vec3(4.f));

  uint32_t spawned = 0;
  // Offset each horizontal layer with a golden-angle disk. Keep the
  // requested origin at the base, even for an incomplete final layer.
  const int layers = std::max(1, int(std::round(std::cbrt(double(n)))));
  const int perLayer = (n + layers - 1) / layers;
  const float phase = nextRand() * 2.f * kPi;
  for (int i = 0; i < n && activeCount_ < capacity_; ++i) {
    FluidParticle &p = particles_[activeCount_++];
    glm::vec3 jitter(0.f);
    if (n > 1) {
      const float phi = phase + 2.39996323f * float(i);
      const float dist = radius * 1.13f * std::sqrt(float(i % perLayer) + 0.4f);
      jitter = {dist * std::cos(phi), float(i / perLayer) * radius * 1.85f,
                dist * std::sin(phi)};
      jitter += glm::vec3(nextRand() - 0.5f, nextRand() - 0.5f,
                          nextRand() - 0.5f) * (radius * 0.32f);
    }
    glm::vec3 d = opts.spread > 0.01f ? randomConeDir(baseDir, opts.spread) : baseDir;
    float spdJitter = opts.spread > 0.01f ? (0.88f + nextRand() * 0.24f) : 1.f;
    p.pos = basePos + jitter;
    p.vel = clampSpeed(d * (useSpeed * spdJitter));
    p.color = color;
    p.radius = radius;
    p.restVolume = std::pow(2.05f * radius, 3.f);
    p.density = density;
    p.viscosity = viscosity;
    p.opacity = opacity;
    p.age = 0.f;
    p.lifetime = lifetime * (0.92f + nextRand() * 0.16f);
    p.gravityScale = std::clamp(opts.gravityScale, -2.f, 4.f);
    p.dyeStrength = std::clamp(opts.dyeStrength, 0.f, 2.f);
    p.splashStrength = std::clamp(opts.splashStrength, 0.f, 2.f);
    p.onFloor = false;
    p.jetSpeed = 0.f;
    p.outletVelocity = glm::vec3(0.f);
    p.outletRadius = 0.f;
    p.owner = opts.owner;
    p.inWater = false;
    p.active = true;
    ++spawned;
  }
  stats_.count = activeCount_;
  return spawned;
}

uint32_t FluidSystem::burst(const FluidEmitterFeed &feed, int count) {
  return emit(feed, count, 0.f, 0.0);
}

uint32_t FluidSystem::emit(const FluidEmitterFeed &feed, int count, float dt,
                           double remainder) {
  if (count <= 0)
    return 0;
  const auto &em = feed.emitter;
  uint32_t existing = countByOwner(feed.id);
  int cap = std::clamp(em.maxParticles, 10, int(capacity_));
  int allow = std::min(count, std::max(0, cap - int(existing)));
  if (allow <= 0)
    return 0;

  glm::vec3 dirLocal = glm::length(em.direction) > 1e-5f
                           ? glm::normalize(em.direction)
                           : glm::vec3(0, 0, 1);
  if (em.mode == 2) // Rain points downward by default if user kept default forward.
    dirLocal = glm::length(em.direction) > 1e-5f ? glm::normalize(em.direction)
                                                 : glm::vec3(0, -1, 0);
  glm::vec3 worldDir = glm::normalize(feed.worldRot * dirLocal);
  glm::dvec3 baseWorld = feed.worldPos + glm::dvec3(feed.worldRot * em.localOffset);
  ensureAnchor(baseWorld);

  glm::vec3 up = std::abs(worldDir.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
  glm::vec3 right = glm::normalize(glm::cross(up, worldDir));
  glm::vec3 ortho = glm::cross(worldDir, right);

  float spread = std::clamp(em.spread, 0.f, 85.f);
  if (em.mode == 1) // Spray widens naturally
    spread = std::max(spread, 16.f);
  else if (em.mode == 2) // Rain drops straight down softly
    spread = std::min(spread, 8.f);

  float nozzleR = std::max(0.005f, em.radius);
  if (em.mode == 2)
    nozzleR = std::max(nozzleR, 1.5f);

  const float rate = std::clamp(em.rate, 0.f, 2000.f);
  const bool stream = em.mode == 0 && dt > 0.f && rate > 0.f && em.speed > 0.f;
  const float radius = std::clamp(em.particleRadius, 0.02f, 0.35f);
  const float jetR = std::min(radius, nozzleR);
  glm::dvec3 sourceVelocity(0.0);
  if (stream) {
    auto prev = outlets_.find(feed.id);
    if (prev != outlets_.end() && prev->second.time == simTime_) {
      sourceVelocity = (baseWorld - prev->second.position) / double(dt);
      // A teleport does not impart momentum to the fluid.
      if (glm::length(sourceVelocity) > kMaxSpeed)
        sourceVelocity = glm::dvec3(0.0);
    }
  }
  uint32_t spawned = 0;
  for (int i = 0; i < allow && activeCount_ < capacity_; ++i) {
    // The accumulator retains the fraction of a sample after the last
    // release. Integrate each parcel only for its actual time in flight.
    const float flight = dt > 0.f && rate > 0.f
        ? std::clamp(float((double(count - 1 - i) + remainder) / rate), 0.f, dt)
        : 0.f;
    float spd = std::clamp(em.speed, 0.f, 40.f);
    glm::vec3 off(0.f), d = worldDir;
    if (stream) {
      // A narrow nozzle emits a continuous column, with correlated
      // disturbances instead of a fresh random spray cone every sample.
      const float phase = float(feed.id % 1021) * 0.31f;
      const float t = float(std::fmod(simTime_ + dt - flight, 3600.0));
      const float a = glm::radians(spread) * 0.16f;
      d = glm::normalize(worldDir + a * (right * std::sin(12.f * t + phase) +
                                        ortho * std::sin(17.f * t + phase)));
      if (nozzleR > radius) {
        const float phi = 2.f * kPi * nextRand();
        off = (right * std::cos(phi) + ortho * std::sin(phi)) *
              (std::sqrt(nextRand()) * (nozzleR - radius));
      }
    } else {
      float phi = nextRand() * 2.f * kPi;
      float rad = std::sqrt(nextRand()) * nozzleR;
      off = right * (std::cos(phi) * rad) + ortho * (std::sin(phi) * rad);
      if (dt == 0.f && allow > 1)
        off += worldDir * (float(i) / float(allow) * radius * 1.6f);
      spd *= em.mode == 1 ? 0.72f + nextRand() * 0.56f : 0.85f + nextRand() * 0.30f;
      d = randomConeDir(worldDir, spread);
    }
    const glm::dvec3 pWorld = baseWorld + glm::dvec3(off) - sourceVelocity * double(flight);

    FluidParticle &p = particles_[activeCount_++];
    p.pos = glm::vec3(pWorld - anchor_);
    p.vel = clampSpeed(d * spd + glm::vec3(sourceVelocity));
    p.color = glm::clamp(em.color, glm::vec3(0.f), glm::vec3(4.f));
    p.radius = stream ? jetR : radius;
    p.jetSpeed = stream ? spd : 0.f;
    p.outletRadius = stream ? jetR : 0.f;
    p.outletVelocity = glm::vec3(sourceVelocity);
    // Q = A v. Each emitted sample represents Q / rate cubic metres.
    // Wide emitters distribute multiple filaments over the aperture.
    const float diameter = 2.05f * p.radius;
    p.restVolume = stream ? kPi * jetR * jetR * spd / rate
                          : diameter * diameter * diameter;
    p.density = std::clamp(em.density, 100.f, 4000.f);
    p.viscosity = std::clamp(em.viscosity, 0.f, 1.f);
    p.opacity = std::clamp(em.opacity, 0.02f, 1.f);
    p.age = flight - dt;
    p.lifetime = std::clamp(em.lifetime, 0.2f, 60.f) * (0.92f + nextRand() * 0.16f);
    p.gravityScale = std::clamp(em.gravityScale, -2.f, 4.f);
    p.dyeStrength = std::clamp(em.dyeStrength, 0.f, 2.f);
    p.splashStrength = std::clamp(em.splashStrength, 0.f, 2.f);
    p.onFloor = false;
    p.owner = feed.id;
    p.inWater = false;
    p.active = true;
    ++spawned;
  }
  stats_.count = activeCount_;
  return spawned;
}

void FluidSystem::solveDensityLambda(uint32_t begin, uint32_t end, float h,
                                     float h2, float /*h6*/, float /*h9*/,
                                     float poly6C, float spikyC,
                                     float /*invWdq*/) {
  const float invCell = 1.f / std::max(h, 1e-3f);
  for (uint32_t i = begin; i < end; ++i) {
    const FluidParticle &pi = particles_[i];
    const glm::vec3 &xi = predPos_[i];
    const int cx0 = int(std::floor(xi.x * invCell));
    const int cy0 = int(std::floor(xi.y * invCell));
    const int cz0 = int(std::floor(xi.z * invCell));

    const float rho0 = std::max(100.f, pi.density);
    float rhoSum = 0.f;
    float gradSqSum = 0.f;
    glm::vec3 gradSelf(0.f);

    for (int dz = -1; dz <= 1; ++dz) {
      for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
          uint32_t bucket = hashCell(cx0 + dx, cy0 + dy, cz0 + dz);
          uint32_t start = cellOffsets_[bucket];
          uint32_t cnt = cellCounts_[bucket];
          for (uint32_t k = 0; k < cnt; ++k) {
            uint32_t j = sortedIdx_[start + k];
            glm::vec3 rij = xi - predPos_[j];
            float r2 = glm::dot(rij, rij);
            if (r2 >= h2)
              continue;
            const FluidParticle &pj = particles_[j];
            const float volJ = pj.restVolume;
            const float mj = volJ * std::max(100.f, pj.density);
            float diff = h2 - r2;
            float w = poly6C * diff * diff * diff;
            rhoSum += mj * w;
            if (j != i && r2 > 1e-8f) {
              float r = std::sqrt(r2);
              float hr = h - r;
              glm::vec3 gradJ = (spikyC * hr * hr / r) * rij * (mj / rho0);
              gradSqSum += glm::dot(gradJ, gradJ);
              gradSelf += gradJ;
            }
          }
        }
      }
    }

    // Smooth cohesive stream: age-ramp PBF repulsion slightly over the first 0.12s
    // so newborn droplets exiting the nozzle never explode into a starburst!
    const float ageWeight = std::clamp(pi.age / 0.12f, 0.12f, 1.0f);
    // Clamp C_i >= 0 so free-surface air streams never pull violently inward.
    float C = std::max(0.f, rhoSum / rho0 - 1.f) * ageWeight;
    gradSqSum += glm::dot(gradSelf, gradSelf);
    constexpr float relaxEps = 1400.f;
    float lam = -C / (gradSqSum + relaxEps);
    lambda_[i] = std::isfinite(lam) ? std::clamp(lam, -0.25f, 0.25f) : 0.f;
  }
}

void FluidSystem::solveConstraintDelta(uint32_t begin, uint32_t end, float h,
                                       float h2, float /*h6*/, float /*h9*/,
                                       float poly6C, float spikyC,
                                       float invWdq, float cellSize) {
  const float invCell = 1.f / std::max(cellSize, 1e-3f);
  const float maxDelta = h * 0.10f;
  for (uint32_t i = begin; i < end; ++i) {
    const FluidParticle &pi = particles_[i];
    const glm::vec3 &xi = predPos_[i];
    const float rho0 = std::max(100.f, pi.density);
    const float lamI = lambda_[i];
    const float diameter = 2.05f * pi.radius;
    const float fill = pi.jetSpeed > 0.f ? 0.f :
        std::min(1.f, pi.restVolume / (diameter * diameter * diameter));
    const int cx0 = int(std::floor(xi.x * invCell));
    const int cy0 = int(std::floor(xi.y * invCell));
    const int cz0 = int(std::floor(xi.z * invCell));

    glm::vec3 dp(0.f);
    for (int dz = -1; dz <= 1; ++dz) {
      for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
          uint32_t bucket = hashCell(cx0 + dx, cy0 + dy, cz0 + dz);
          uint32_t start = cellOffsets_[bucket];
          uint32_t cnt = cellCounts_[bucket];
          for (uint32_t k = 0; k < cnt; ++k) {
            uint32_t j = sortedIdx_[start + k];
            if (j == i)
              continue;
            glm::vec3 rij = xi - predPos_[j];
            float r2 = glm::dot(rij, rij);
            if (r2 >= h2 || r2 <= 1e-8f)
              continue;
            float r = std::sqrt(r2);
            float diff = h2 - r2;
            float ratio = (poly6C * diff * diff * diff) * invWdq;
            float r2p = ratio * ratio;
            float sCorr = -kCorrK * fill * fill * (r2p * r2p); // n = 4 tensile instability term
            float hr = h - r;
            float wGrad = spikyC * hr * hr / r;
            const FluidParticle &pj = particles_[j];
            float mRatio = std::max(100.f, pj.density) / rho0;
            float volJ = pj.restVolume;
            dp += (lamI + lambda_[j] + sCorr) * mRatio * volJ * wGrad * rij;
          }
        }
      }
    }

    if (!finiteVec3(dp)) {
      deltaPos_[i] = glm::vec3(0.f);
    } else {
      float len2 = glm::dot(dp, dp);
      if (len2 > maxDelta * maxDelta)
        dp *= maxDelta / std::sqrt(len2);
      deltaPos_[i] = dp;
    }
  }
}

void FluidSystem::solveXsPhAndBuoyancy(uint32_t begin, uint32_t end, float dt,
                                       float h, float h2, float /*h6*/,
                                       float poly6C, float cellSize) {
  const float invCell = 1.f / std::max(cellSize, 1e-3f);
  for (uint32_t i = begin; i < end; ++i) {
    const FluidParticle &pi = particles_[i];
    const glm::vec3 &xi = predPos_[i];
    const glm::vec3 &vi = particles_[i].vel;
    const int cx0 = int(std::floor(xi.x * invCell));
    const int cy0 = int(std::floor(xi.y * invCell));
    const int cz0 = int(std::floor(xi.z * invCell));

    glm::vec3 viscAccum(0.f);
    glm::vec3 cohAccum(0.f);
    float wSum = 0.f;
    float neighRhoSum = 0.f;

    for (int dz = -1; dz <= 1; ++dz) {
      for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
          uint32_t bucket = hashCell(cx0 + dx, cy0 + dy, cz0 + dz);
          uint32_t start = cellOffsets_[bucket];
          uint32_t cnt = cellCounts_[bucket];
          for (uint32_t k = 0; k < cnt; ++k) {
            uint32_t j = sortedIdx_[start + k];
            if (j == i)
              continue;
            glm::vec3 rij = predPos_[j] - xi;
            float r2 = glm::dot(rij, rij);
            if (r2 >= h2)
              continue;
            const FluidParticle &pj = particles_[j];
            float diff = h2 - r2;
            float w = poly6C * diff * diff * diff;
            float volJ = pj.restVolume;
            float wNorm = w * volJ;
            float viscPair = 0.5f * (pi.viscosity + pj.viscosity);
            viscAccum += (pj.vel - vi) * (wNorm * viscPair);
            // Gentle surface-tension cohesion keeps streams cohesive instead of scattering like dust.
            float r = std::sqrt(r2 + 1e-6f);
            if (r > pi.radius * 1.45f)
              cohAccum += (rij / r) * wNorm;
            neighRhoSum += pj.density * wNorm;
            wSum += wNorm;
          }
        }
      }
    }

    // Bound the local blend for crowded cells and keep equivalent damping
    // when the simulation rate changes.
    const float viscBlend = 1.f - std::pow(0.05f, dt * 60.f);
    glm::vec3 dv = viscAccum * (viscBlend / std::max(1.f, wSum));
    dv += cohAccum * (0.45f + 0.65f * pi.viscosity) * dt;

    // Multi-species buoyancy layering: lighter particles rise over heavier neighbors.
    if (wSum > 0.02f) {
      float avgNeighRho = neighRhoSum / wSum;
      float relDiff = (avgNeighRho - pi.density) / std::max(pi.density, 100.f);
      relDiff = std::clamp(relDiff, -1.6f, 1.6f);
      dv += (-gravity_) * (relDiff * 0.90f * dt);
    }

    deltaVel_[i] = finiteVec3(dv) ? dv : glm::vec3(0.f);
  }
}

void FluidSystem::step(float dt, std::span<const FluidEmitterFeed> emitters,
                       const FluidCallbacks &cb) {
  if (!(dt > 0.f) || !std::isfinite(dt))
    return;
  const auto tStart = std::chrono::steady_clock::now();
  const float stepDt = std::min(dt, 1.f / 30.f);

  // 1. Emit particles from active emitters.
  uint32_t liveEmitters = 0;
  for (const auto &feed : emitters) {
    const auto &em = feed.emitter;
    if (!em.enabled)
      continue;
    ++liveEmitters;
    if (em.mode == 3) { // Burst mode: emit once when enabled
      if (!emitterBurstDone_[feed.id]) {
        emitterBurstDone_[feed.id] = true;
        int n = std::clamp(int(std::round(em.rate)), 1, em.maxParticles);
        burst(feed, n);
      }
      continue;
    }
    emitterBurstDone_[feed.id] = false;
    float rate = std::clamp(em.rate, 0.f, 2000.f);
    if (rate <= 0.f)
      continue;
    double &acc = emitterAccum_[feed.id];
    acc += double(rate) * stepDt;
    int emitCount = int(std::floor(acc));
    if (emitCount > 0) {
      acc -= float(emitCount);
      emit(feed, emitCount, stepDt, acc);
    }
    if (em.mode == 0) {
      auto pos = feed.worldPos + glm::dvec3(feed.worldRot * em.localOffset);
      outlets_[feed.id] = {pos, simTime_ + stepDt};
    }
  }
  simTime_ += stepDt;
  stats_.emitters = liveEmitters;

  // 2. Age & retire expired particles (in-place compact swap).
  for (uint32_t i = 0; i < activeCount_;) {
    FluidParticle &p = particles_[i];
    p.age += stepDt;
    if (p.age >= p.lifetime || !finiteVec3(p.pos) || !finiteVec3(p.vel) ||
        glm::dot(p.pos, p.pos) > 40000.f * 40000.f) {
      particles_[i] = particles_[--activeCount_];
      continue;
    }
    ++i;
  }

  if (activeCount_ == 0) {
    stats_.count = 0;
    stats_.stepMs = std::chrono::duration<float, std::milli>(
                        std::chrono::steady_clock::now() - tStart)
                        .count();
    return;
  }

  // 3. Predict positions with gravity & gentle air drag.
  float avgR = 0.f;
  for (uint32_t i = 0; i < activeCount_; ++i) {
    FluidParticle &p = particles_[i];
    const float elapsed = std::min(stepDt, p.age);
    const glm::vec3 oldV = p.vel;
    glm::vec3 g = gravity_ * p.gravityScale;
    // The displaced-water force opposes gravity, including neutral
    // buoyancy at equal density. Integrate both forces in the same step.
    if (p.inWater && cb.queryWater) {
      const auto wp = anchor_ + glm::dvec3(p.pos);
      const auto water = cb.queryWater(wp.x, wp.z);
      if (water.inside) {
        const float u = std::clamp(0.5f + float(water.surfaceY - wp.y) /
                                   (2.f * p.radius), 0.f, 1.f);
        const float displaced = u * u * (3.f - 2.f * u);
        g -= gravity_ * (displaced * 1000.f / p.density);
      }
    }
    // Integrate gravity and linear drag together; trapezoidal displacement
    // avoids a full extra half-step of downward motion at low tick rates.
    constexpr float drag = 0.08f;
    const float travel = -std::expm1(-drag * elapsed) / drag;
    p.vel = clampSpeed(oldV + (g - drag * oldV) * travel);
    if (p.jetSpeed > 0.f) {
      // Continuity in the frame translating with the nozzle. Limit the
      // stagnation singularity for upward-pointing jets.
      const float speed = glm::length(p.vel - p.outletVelocity);
      p.radius = p.outletRadius * std::sqrt(p.jetSpeed / std::max(speed, 0.5f * p.jetSpeed));
    }
    predPos_[i] = p.pos + (oldV + p.vel) * (0.5f * elapsed);
    avgR += p.radius;
    ballisticPos_[i] = predPos_[i];
  }
  avgR /= float(activeCount_);
  const float h = std::clamp(avgR * 3.25f, 0.14f, 0.72f);
  const float h2 = h * h;
  const float h6 = h2 * h2 * h2;
  const float h9 = h6 * h2 * h;
  const float poly6C = 315.f / (64.f * kPi * h9);
  const float spikyC = -45.f / (kPi * h6);
  const float dq = 0.25f * h;
  const float diffDq = h2 - dq * dq;
  const float wDq = std::max(poly6C * diffDq * diffDq * diffDq, kEps);
  const float invWdq = 1.f / wDq;

  // 4. Spatial hash grid + PBF constraint iterations (parallelized via Jobs when >= 256).
  buildSpatialHash(h);

  const bool useJobs = activeCount_ >= kParallelThreshold;
  if (useJobs && !jobs_)
    jobs_ = std::make_unique<Jobs>(3);
  auto runRange = [&](auto &&fn) {
    if (!useJobs || !jobs_) {
      fn(0u, activeCount_);
      return;
    }
    constexpr uint32_t kSlices = 4;
    const uint32_t chunk = (activeCount_ + kSlices - 1u) / kSlices;
    jobFutures_.clear();
    for (uint32_t s = 1; s < kSlices; ++s) {
      uint32_t b = s * chunk;
      if (b >= activeCount_)
        break;
      uint32_t e = std::min(activeCount_, b + chunk);
      jobFutures_.push_back(jobs_->submit([&fn, b, e] { fn(b, e); }));
    }
    fn(0u, std::min(activeCount_, chunk));
    for (auto &f : jobFutures_)
      f.wait();
  };

  const int iters = activeCount_ > 1800 ? std::min(solverIterations_, 2)
                                        : solverIterations_;
  for (int it = 0; it < iters; ++it) {
    runRange([&](uint32_t b, uint32_t e) {
      solveDensityLambda(b, e, h, h2, h6, h9, poly6C, spikyC, invWdq);
    });
    runRange([&](uint32_t b, uint32_t e) {
      solveConstraintDelta(b, e, h, h2, h6, h9, poly6C, spikyC, invWdq, h);
    });
    for (uint32_t i = 0; i < activeCount_; ++i)
      predPos_[i] += deltaPos_[i];
  }

  // Reserve spray in the unused tail. These samples join the grid next
  // step, after all parallel passes over the original indices have ended.
  uint32_t sprayCount = 0;
  auto sprayAllowed = [&](uint64_t owner) {
    for (const auto &feed : emitters) {
      if (feed.id != owner)
        continue;
      const uint32_t limit = uint32_t(std::clamp(feed.emitter.maxParticles, 10, int(capacity_)));
      if (activeCount_ + sprayCount < limit)
        return true;
      uint32_t used = countByOwner(owner);
      for (uint32_t j = 0; j < sprayCount; ++j)
        used += particles_[activeCount_ + j].owner == owner;
      return used < limit;
    }
    return true;
  };
  // 5. Collisions (optional analytic floor + direct Jolt narrowphase sphere query)
  // and WaterSurface interaction (splash ripples + dye mixing + buoyancy).
  const float invDt = 1.f / std::max(stepDt, 1e-4f);
  for (uint32_t i = 0; i < activeCount_; ++i) {
    FluidParticle &p = particles_[i];
    glm::vec3 xNew = predPos_[i];
    if (!finiteVec3(xNew)) {
      xNew = p.pos;
    }

    p.onFloor = false;
    // Analytic test floor (optional).
    if (floorEnabled_) {
      float minLocalY = float(floorY_ - anchor_.y) + p.radius;
      if (xNew.y < minLocalY) {
        p.jetSpeed = 0.f;
        p.onFloor = true;
        xNew.y = minLocalY;
        glm::vec3 v = (xNew - p.pos) * invDt;
        if (v.y < 0.f)
          v.y = -v.y * 0.12f;
        float fric = 0.08f + p.viscosity * 0.35f;
        const float damping = std::pow(1.f - fric, stepDt * 60.f);
        v.x *= damping;
        v.z *= damping;
        p.pos = xNew;
        p.vel = clampSpeed(v);
        continue;
      }
    }

    // Preserve real velocity and apply damped PBF correction velocity so streams
    // stay smooth & cohesive instead of turning overlap corrections into explosions.
    const glm::vec3 &predRaw = ballisticPos_[i];
    glm::vec3 corr = (xNew - predRaw) * invDt;
    corr = clampSpeed(corr, 3.2f);
    glm::vec3 vNew = p.vel + corr * 0.42f;
    if (cb.collideSphere) {
      glm::dvec3 worldC = anchor_ + glm::dvec3(xNew);
      FluidWorldCollision col = cb.collideSphere(worldC, p.radius);
      if (col.hit && finiteVec3(col.normal) &&
          std::isfinite(col.pushPos.x) && std::isfinite(col.pushPos.y) &&
          std::isfinite(col.pushPos.z)) {
        p.jetSpeed = 0.f;
        xNew = glm::vec3(col.pushPos - anchor_);
        glm::vec3 n = glm::normalize(col.normal);
        glm::vec3 relV = vNew - col.velocity;
        float vn = glm::dot(relV, n);
        p.onFloor = n.y > 0.985f && vn < 0.25f;
        if (vn < 0.f) {
          // Convert normal momentum to a spreading sheet. Only a small
          // fraction of fast impacts break away from the contact line.
          const glm::vec3 vt = relV - n * vn;
          const float fric = std::clamp(0.08f + p.viscosity * 0.42f, 0.f, 0.85f);
          // A fast impact loses more tangential momentum than a parcel
          // already sliding along the surface. Use the normal impulse
          // to bound the additional friction.
          const float slideSpeed = glm::length(vt);
          const float loss = std::min(slideSpeed, -vn * (0.18f + 0.25f * p.viscosity));
          relV = vt * (1.f - loss / std::max(slideSpeed, 1e-5f)) *
                 std::pow(1.f - fric, stepDt * 60.f);
          // Compare impact inertia to surface tension (water-like default).
          constexpr float tension = 0.072f;
          const float weber = p.density * vn * vn * (2.f * p.radius) / tension;
          const float breakup = std::clamp((weber - 120.f) / 800.f, 0.f, 1.f);
          if (n.y > 0.985f && vn < -1.5f && p.radius > 0.004f &&
              activeCount_ + sprayCount < capacity_ &&
              nextRand() < 0.32f * breakup * p.splashStrength * (1.f - p.viscosity) &&
              sprayAllowed(p.owner)) {
            const float scale = 0.26f + 0.22f * nextRand();
            auto &drop = particles_[activeCount_ + sprayCount++];
            drop = p;
            drop.onFloor = false;
            drop.restVolume *= scale * scale * scale;
            drop.radius = std::cbrt(3.f * drop.restVolume / (4.f * kPi));
            p.restVolume -= drop.restVolume;
            drop.pos = xNew + n * std::max(0.f, drop.radius - p.radius);
            const float angle = nextRand() * 2.f * kPi;
            const glm::vec3 radial(std::cos(angle), 0.f, std::sin(angle));
            drop.vel = clampSpeed(col.velocity + 0.35f * vt -
                                  vn * (n * (0.2f + nextRand() * 0.22f) + radial * 0.34f));
          }
          // Micro splash scatter on fast impacts for natural droplet breakup.
          if (vn < -1.f) {
            glm::vec3 tang = glm::cross(n, glm::vec3(0, 1, 0));
            if (glm::dot(tang, tang) < 1e-4f)
              tang = glm::cross(n, glm::vec3(1, 0, 0));
            tang = glm::normalize(tang);
            glm::vec3 bitang = glm::cross(n, tang);
            float angle = 2.f * kPi * nextRand();
            float scatter = (-vn) * 0.32f * std::sqrt(nextRand()) *
                            (1.f - 0.75f * p.viscosity);
            relV += scatter * (tang * std::cos(angle) + bitang * std::sin(angle));
            relV = clampSpeed(relV, std::sqrt(slideSpeed * slideSpeed + vn * vn));
          }
          vNew = relV + col.velocity;
        }
      }
    }

    p.pos = xNew;
    p.vel = clampSpeed(vNew);
  }

  // 6. XSPH viscosity, cohesion & multi-species buoyancy layering.
  runRange([&](uint32_t b, uint32_t e) {
    solveXsPhAndBuoyancy(b, e, stepDt, h, h2, h6, poly6C, h);
  });
  for (uint32_t i = 0; i < activeCount_; ++i) {
    particles_[i].vel = clampSpeed(particles_[i].vel + deltaVel_[i]);
  }

  activeCount_ += sprayCount;

  // 7. WaterSurface interaction (splash ripples + dye injection + density buoyancy).
  if (cb.queryWater) {
    for (uint32_t i = 0; i < activeCount_;) {
      FluidParticle &p = particles_[i];
      glm::dvec3 wp = anchor_ + glm::dvec3(p.pos);
      FluidWaterQuery wq = cb.queryWater(wp.x, wp.z);
      if (wq.inside && wp.y - double(p.radius) <= wq.surfaceY) {
        const float relDensity = p.density / 1000.f;
        // Scale the impulses by parcel mass and the dye by parcel volume.
        // 25 mL is the reference dose used by splash/dye strength controls.
        const float dose = p.restVolume / 0.000025f;
        if (!p.inWater) {
          p.jetSpeed = 0.f;
          p.inWater = true;
          float impactSpd = std::max(0.f, -p.vel.y);
          if (cb.splashWater && p.splashStrength > 1e-3f && impactSpd > 0.35f) {
            float str = std::min(impactSpd * 0.0024f * p.splashStrength * dose * relDensity, 0.035f);
            cb.splashWater(wq.waterId, wp.x, wp.z, str, std::max(0.24f, p.radius * 4.2f));
          }
          if (cb.addWaterDye && p.dyeStrength > 1e-3f) {
            const float pigment = 0.085f * p.dyeStrength * p.opacity * dose;
            // Carry pigment downrange with the jet as it enters the water.
            glm::vec2 drift(p.vel.x, p.vel.z);
            drift *= 0.12f / std::max(1.f, glm::length(drift) / 4.f);
            const float radius = std::max(0.13f, p.radius * 5.f) +
                                 0.023f * std::min(impactSpd, 6.f);
            // The cosine footprint integrates proportionally to r^2.
            // Retain the dose of the wider source as the jet narrows.
            const float reference = std::max(0.42f, p.radius * 9.f) +
                                    0.075f * std::min(impactSpd, 6.f);
            const float ratio = reference / radius;
            const float dStr = std::min(pigment * ratio * ratio, 0.50f);
            cb.addWaterDye(wq.waterId, wp.x + drift.x, wp.z + drift.y,
                           p.color, dStr, radius);
          }
          // Reuse a fraction of incoming samples as short-lived spray.
          // Their pigment was already deposited at first contact.
          if (impactSpd > 1.5f && nextRand() < 0.27f * p.splashStrength) {
            const float angle = nextRand() * 2.f * kPi;
            const float speed = std::min(impactSpd * 0.42f, 2.6f);
            p.vel = glm::vec3(std::cos(angle), 0.55f + nextRand() * 0.6f,
                              std::sin(angle)) * speed;
            p.radius *= 0.38f;
            p.restVolume *= 0.38f * 0.38f * 0.38f;
            p.age = 0.f;
            p.lifetime = 0.38f;
            p.dyeStrength = p.splashStrength = 0.f;
            p.inWater = false;
            ++i;
            continue;
          }
        } else if (cb.addWaterDye && p.dyeStrength > 1e-3f && nextRand() < 15.f * stepDt) {
          float dStr = std::min(0.055f * p.dyeStrength * p.opacity * dose, 0.16f);
          cb.addWaterDye(wq.waterId, wp.x, wp.z, p.color, dStr,
                         std::max(0.38f, p.radius * 7.2f));
        }

        // Water flow & drag.
        glm::vec3 targetV(wq.flowVel.x, 0.f, wq.flowVel.y);
        float wDrag = std::exp(-std::clamp(wq.drag * 1.4f, 0.5f, 12.f) * stepDt);
        p.vel = targetV + (p.vel - targetV) * wDrag;

        // Miscible water/dye dissolves cleanly into the WaterDyeGrid instead of piling up forever.
        if (relDensity >= 0.85f && p.dyeStrength > 0.05f) {
          p.age += stepDt * (3.8f + p.lifetime * 3.f);
          if (p.age >= p.lifetime) {
            particles_[i] = particles_[--activeCount_];
            continue;
          }
        }
      } else {
        p.inWater = false;
      }
      ++i;
    }
  }

  stats_.count = activeCount_;
  stats_.stepMs = std::chrono::duration<float, std::milli>(
                      std::chrono::steady_clock::now() - tStart)
                      .count();
}

std::span<const FluidInstance>
FluidSystem::buildInstances(const glm::dvec3 &camPos) const {
  instances_.clear();
  if (activeCount_ == 0)
    return {};
  const glm::vec3 camShift = glm::vec3(anchor_ - camPos);
  for (uint32_t i = 0; i < activeCount_; ++i) {
    const FluidParticle &p = particles_[i];
    if (!p.active || !finiteVec3(p.pos))
      continue;
    float lifeFrac = std::clamp(1.f - p.age / std::max(p.lifetime, 0.1f), 0.f, 1.f);
    float fade = std::min(1.f, lifeFrac * 3.f);
    if (p.inWater && p.dyeStrength > 0.05f)
      fade *= 0.16f;
    FluidInstance inst{};
    inst.posRadius = {p.pos + camShift, p.radius * (0.45f + 0.55f * fade)};
    inst.velLife = {p.vel, lifeFrac};
    if (p.jetSpeed > 0.f) {
      const glm::vec3 axis = p.vel - p.outletVelocity;
      inst.velLife = {axis, lifeFrac};
      const float area = kPi * p.radius * p.radius;
      inst.velLife.w = 1.f + p.restVolume / std::max(area, 1e-8f);
    }
    inst.colorOpacity = {p.color, p.opacity * fade};
    if (p.onFloor && !p.inWater) {
      // A settled parcel wets a disk of area V / film depth. The kernel
      // threshold cuts its visible radius to about 2.1 times the input.
      const float depth = 0.0016f + 0.004f * p.viscosity;
      const float wetRadius = std::sqrt(p.restVolume / (kPi * depth));
      const float footprint = std::clamp(wetRadius / 2.1f, 0.65f * p.radius, 2.8f * p.radius);
      inst.posRadius.w = footprint * std::sqrt(fade);
      inst.posRadius.y -= p.radius;
      inst.velLife.w = -1.f;
    }
    instances_.push_back(inst);
  }
  return instances_;
}

} // namespace fr
