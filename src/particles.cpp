#include "Particles.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>

namespace fr {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kDegToRad = kPi / 180.f;
constexpr float kGravityY = -9.81f;

constexpr ParticlePresetInfo kPresets[] = {
    {"drizzle", "Морось", "Погода"},
    {"rain", "Дождь", "Погода"},
    {"downpour", "Ливень", "Погода"},
    {"snow", "Снег", "Погода"},
    {"blizzard", "Метель", "Погода"},
    {"leaves", "Листопад", "Погода"},
    {"dust", "Пыль", "Погода"},
    {"mist", "Туман", "Погода"},
    {"fire", "Огонь", "Огонь и дым"},
    {"smoke", "Дым", "Огонь и дым"},
    {"steam", "Пар", "Огонь и дым"},
    {"sparks", "Искры", "Огонь и дым"},
    {"embers", "Угли", "Огонь и дым"},
    {"heat_haze", "Марево", "Огонь и дым"},
    {"explosion", "Взрыв", "Огонь и дым"},
    {"shockwave", "Ударная волна", "Огонь и дым"},
    {"water_splash", "Брызги", "Вода"},
    {"fountain", "Фонтан", "Вода"},
    {"waterfall", "Водопад", "Вода"},
    {"ripple", "Рябь", "Вода"},
    {"bubbles", "Пузырьки", "Вода"},
    {"fireflies", "Светлячки", "Свет и декор"},
    {"magic", "Магия", "Свет и декор"},
    {"stars", "Звёзды", "Свет и декор"},
    {"confetti", "Конфетти", "Свет и декор"},
    {"petals", "Лепестки", "Свет и декор"},
};

inline glm::vec3 safeNormalize(const glm::vec3 &v, const glm::vec3 &fb) {
  float len2 = glm::dot(v, v);
  if (len2 > 1e-10f && std::isfinite(len2))
    return v * (1.f / std::sqrt(len2));
  return fb;
}

inline glm::vec3 evalColor3(const glm::vec3 &c0, const glm::vec3 &c1,
                            const glm::vec3 &c2, float midT, float t) {
  midT = std::clamp(midT, 0.01f, 0.99f);
  if (t <= midT)
    return glm::mix(c0, c1, t / midT);
  return glm::mix(c1, c2, (t - midT) / (1.f - midT));
}

inline float evalFloat3(float s0, float s1, float s2, float midT, float t) {
  midT = std::clamp(midT, 0.01f, 0.99f);
  if (t <= midT)
    return s0 + (s1 - s0) * (t / midT);
  return s1 + (s2 - s1) * ((t - midT) / (1.f - midT));
}

// Fast smooth curl-like 3D vector field using cross-coupled trig derivatives.
// Zero memory lookups, continuous in space and time, looks natural for smoke/fire/dust.
inline glm::vec3 curlNoise3(const glm::vec3 &p, float freq, float t) {
  const float x = p.x * freq;
  const float y = p.y * freq;
  const float z = p.z * freq;
  const float s1 = std::sin(y * 1.13f + t * 0.91f) + std::cos(z * 0.87f - t * 0.67f);
  const float s2 = std::sin(z * 1.07f + t * 0.73f) + std::cos(x * 0.93f - t * 0.83f);
  const float s3 = std::sin(x * 1.21f + t * 0.61f) + std::cos(y * 0.79f - t * 1.01f);
  // Secondary higher-frequency octave for organic wisps.
  const float w1 = std::sin(y * 2.31f - z * 1.73f + t * 1.43f);
  const float w2 = std::sin(z * 2.17f - x * 1.89f + t * 1.27f);
  const float w3 = std::sin(x * 2.41f - y * 1.67f + t * 1.37f);
  return glm::vec3(s1 * 0.55f + w1 * 0.30f, s2 * 0.55f + w2 * 0.30f,
                   s3 * 0.55f + w3 * 0.30f);
}

inline uint32_t floatBits(float v) {
  uint32_t u = 0;
  std::memcpy(&u, &v, sizeof(u));
  return u;
}

inline void bakeEmitterVisuals(Particle &pt, const ParticleEmitter &em,
                               uint16_t texIdx) {
  pt.colorStart = em.colorStart;
  pt.colorMid = em.colorMid;
  pt.colorEnd = em.colorEnd;
  pt.colorMidTime = std::clamp(em.colorMidTime, 0.01f, 0.99f);
  pt.alpha = std::clamp(em.alpha, 0.f, 1.f);
  pt.fadeIn = std::clamp(em.fadeIn, 0.f, 1.f);
  pt.fadeOut = std::clamp(em.fadeOut, 0.f, 1.f);
  pt.sizeStart = std::max(0.001f, em.sizeStart);
  pt.sizeMid = std::max(0.001f, em.sizeMid);
  pt.sizeEnd = std::max(0.001f, em.sizeEnd);
  pt.sizeMidTime = std::clamp(em.sizeMidTime, 0.01f, 0.99f);
  pt.softness = std::max(0.f, em.softness);
  pt.receiveLighting = std::clamp(em.receiveLighting, 0.f, 1.f);
  pt.stretchFactor = std::max(0.f, em.stretchFactor);
  pt.hdrIntensity = std::max(0.f, em.hdrIntensity);
  pt.distortionStrength = std::clamp(em.distortionStrength, 0.f, 0.25f);
  pt.texIndex = texIdx;
  pt.flipbookCols = uint8_t(std::clamp(em.flipbookCols, 1, 64));
  pt.flipbookRows = uint8_t(std::clamp(em.flipbookRows, 1, 64));
  pt.blendMode = em.blendMode;
  pt.alignMode = em.alignMode;
  pt.proceduralTex = em.proceduralTex;
}

} // namespace

std::span<const ParticlePresetInfo> particlePresets() { return kPresets; }

std::vector<ParticleSurfaceSample> sampleMeshSurface(
    const std::vector<MeshData> &meshes, const glm::dmat4 &meshWorld,
    const glm::dvec3 &boxCenterWorld, const glm::dvec3 &emitterWorldPos,
    const glm::vec3 &boxHalfExtents, int surfaceFilter, uint32_t maxSamples,
    uint32_t seed) {
  std::vector<ParticleSurfaceSample> out;
  if (meshes.empty() || maxSamples == 0)
    return out;

  const glm::dvec3 halfExt = glm::max(glm::dvec3(boxHalfExtents), glm::dvec3(0.0));
  const glm::dvec3 boxMin = boxCenterWorld - halfExt;
  const glm::dvec3 boxMax = boxCenterWorld + halfExt;
  const glm::dmat3 normalMat =
      glm::transpose(glm::inverse(glm::dmat3(meshWorld)));

  struct CandTri {
    glm::dvec3 p0, p1, p2;
    glm::vec3 normal;
    uint8_t flags;
  };
  std::vector<CandTri> cands;
  std::vector<double> cdf;
  double totalArea = 0.0;

  for (const auto &m : meshes) {
    const AlphaMode mode = m.material ? m.material->alphaMode : AlphaMode::Opaque;
    const bool isMask = (mode == AlphaMode::Mask);
    const bool isOpaque = (mode == AlphaMode::Opaque);
    if (surfaceFilter == 1 && !isMask)
      continue;
    if (surfaceFilter == 2 && !isOpaque)
      continue;
    const uint8_t triFlag = isMask ? 1u : (isOpaque ? 2u : 0u);

    const size_t vCount = m.vertices.size();
    const bool indexed = !m.indices.empty();
    const size_t triCount = indexed ? (m.indices.size() / 3) : (vCount / 3);
    if (triCount == 0)
      continue;

    for (size_t t = 0; t < triCount; ++t) {
      const uint32_t i0 = indexed ? m.indices[t * 3 + 0] : uint32_t(t * 3 + 0);
      const uint32_t i1 = indexed ? m.indices[t * 3 + 1] : uint32_t(t * 3 + 1);
      const uint32_t i2 = indexed ? m.indices[t * 3 + 2] : uint32_t(t * 3 + 2);
      if (i0 >= vCount || i1 >= vCount || i2 >= vCount)
        continue;

      const glm::dvec3 p0 = glm::dvec3(meshWorld * glm::dvec4(glm::dvec3(m.vertices[i0].position), 1.0));
      const glm::dvec3 p1 = glm::dvec3(meshWorld * glm::dvec4(glm::dvec3(m.vertices[i1].position), 1.0));
      const glm::dvec3 p2 = glm::dvec3(meshWorld * glm::dvec4(glm::dvec3(m.vertices[i2].position), 1.0));

      // Fast spatial box overlap check in double precision (catches twigs/branches crossing the box)
      const glm::dvec3 tMin = glm::min(p0, glm::min(p1, p2));
      const glm::dvec3 tMax = glm::max(p0, glm::max(p1, p2));
      if (tMax.x < boxMin.x || tMin.x > boxMax.x ||
          tMax.y < boxMin.y || tMin.y > boxMax.y ||
          tMax.z < boxMin.z || tMin.z > boxMax.z)
        continue;

      const glm::dvec3 e1 = p1 - p0;
      const glm::dvec3 e2 = p2 - p0;
      const glm::dvec3 crossP = glm::cross(e1, e2);
      const double doubleArea = glm::length(crossP);
      if (doubleArea <= 1e-7 || !std::isfinite(doubleArea))
        continue;

      const glm::dvec3 avgVn =
          normalMat * glm::dvec3(m.vertices[i0].normal + m.vertices[i1].normal + m.vertices[i2].normal);
      const double vnLen = glm::length(avgVn);
      const glm::vec3 unitN =
          (vnLen > 1e-6 && std::isfinite(vnLen))
              ? glm::vec3(avgVn / vnLen)
              : glm::vec3(crossP / doubleArea);

      totalArea += doubleArea * 0.5;
      cands.push_back({p0, p1, p2, unitN, triFlag});
      cdf.push_back(totalArea);
    }
  }

  if (cands.empty() || totalArea <= 0.0)
    return out;

  uint32_t rng = seed ? seed : 0x51F7A32Bu;
  auto nextU01 = [&]() -> double {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return double(rng & 0x00FFFFFFu) * (1.0 / double(0x01000000u));
  };

  out.reserve(maxSamples);
  for (uint32_t s = 0; s < maxSamples; ++s) {
    // Retry a few times if a huge triangle extends outside the sampling box.
    glm::dvec3 wp{};
    size_t idx = 0;
    bool inside = false;
    for (int attempt = 0; attempt < 6; ++attempt) {
      const double pick = nextU01() * totalArea;
      auto it = std::lower_bound(cdf.begin(), cdf.end(), pick);
      idx = it == cdf.end() ? (cands.size() - 1) : size_t(it - cdf.begin());
      const auto &tri = cands[idx];
      // Uniform random barycentric coordinates
      double r1 = std::sqrt(nextU01());
      double r2 = nextU01();
      double w0 = 1.0 - r1;
      double w1 = r1 * (1.0 - r2);
      double w2 = r1 * r2;
      wp = tri.p0 * w0 + tri.p1 * w1 + tri.p2 * w2;
      if (wp.x >= boxMin.x && wp.x <= boxMax.x &&
          wp.y >= boxMin.y && wp.y <= boxMax.y &&
          wp.z >= boxMin.z && wp.z <= boxMax.z) {
        inside = true;
        break;
      }
    }
    if (!inside) {
      // Clamp fallback keeps point inside box bounds when a huge tri spans the whole box.
      wp = glm::clamp(wp, boxMin, boxMax);
    }
    const auto &tri = cands[idx];
    ParticleSurfaceSample sample{};
    sample.localPos = glm::vec3(wp - emitterWorldPos);
    sample.normal = tri.normal;
    sample.distFromOrigin = float(glm::length(wp - boxCenterWorld));
    sample.flags = tri.flags;
    out.push_back(sample);
  }
  return out;
}

bool applyParticlePreset(ParticleEmitter &e, std::string_view name) {
  e = ParticleEmitter{};
  e.enabled = true;
  e.playOnAwake = true;
  e.worldSpace = true;
  e.localOffset = {0.f, 0.f, 0.f};
  e.direction = {0.f, 1.f, 0.f};
  e.texture.clear();
  e.flipbookCols = 1;
  e.flipbookRows = 1;

  if (name == "fire") {
    e.loop = true;
    e.prewarm = true;
    e.maxParticles = 400;
    e.shape = ParticleShape::Circle;
    e.shapeSize = {0.31f, 0.06f, 0.31f};
    e.rate = 68.f;
    e.speedMin = 1.3f;
    e.speedMax = 2.6f;
    e.spread = 10.f;
    e.gravityScale = -0.28f;
    e.drag = 0.72f;
    e.turbulenceStrength = 1.65f;
    e.turbulenceFreq = 1.35f;
    e.turbulenceSpeed = 2.2f;
    e.blendMode = ParticleBlend::Alpha;
    e.alignMode = ParticleAlign::Stretched;
    e.stretchFactor = 1.35f;
    e.proceduralTex = ParticleProcedural::Flame;
    e.inheritSurfaceNormal = false;
    e.softness = 0.30f;
    e.receiveLighting = 0.f;
    e.hdrIntensity = 1.35f;
    e.colorStart = {1.0f, 0.42f, 0.04f};
    e.colorMid = {0.95f, 0.17f, 0.008f};
    e.colorEnd = {0.22f, 0.018f, 0.003f};
    e.colorMidTime = 0.42f;
    e.alpha = 0.92f;
    e.fadeIn = 0.045f;
    e.fadeOut = 0.56f;
    e.sizeStart = 0.72f;
    e.sizeMid = 1.04f;
    e.sizeEnd = 0.16f;
    e.sizeMidTime = 0.36f;
    e.rotStartMin = -10.f;
    e.rotStartMax = 10.f;
    e.rotSpeedMin = -12.f;
    e.rotSpeedMax = 12.f;
    e.lifetimeMin = 0.52f;
    e.lifetimeMax = 0.98f;
    return true;
  }
  if (name == "smoke") {
    e.loop = true;
    e.prewarm = true;
    e.maxParticles = 320;
    e.shape = ParticleShape::Circle;
    e.shapeSize = {0.35f, 0.05f, 0.35f};
    e.rate = 22.f;
    e.speedMin = 0.7f;
    e.speedMax = 1.6f;
    e.spread = 22.f;
    e.gravityScale = -0.08f;
    e.drag = 0.65f;
    e.wind = {0.4f, 0.f, 0.15f};
    e.turbulenceStrength = 0.85f;
    e.turbulenceFreq = 0.48f;
    e.turbulenceSpeed = 0.65f;
    e.blendMode = ParticleBlend::Alpha;
    e.alignMode = ParticleAlign::Billboard;
    e.proceduralTex = ParticleProcedural::Smoke;
    e.softness = 0.75f;
    e.receiveLighting = 0.92f;
    e.hdrIntensity = 1.0f;
    e.colorStart = {0.26f, 0.24f, 0.23f};
    e.colorMid = {0.34f, 0.34f, 0.35f};
    e.colorEnd = {0.48f, 0.48f, 0.50f};
    e.colorMidTime = 0.45f;
    e.alpha = 0.62f;
    e.fadeIn = 0.18f;
    e.fadeOut = 0.55f;
    e.sizeStart = 0.55f;
    e.sizeMid = 1.45f;
    e.sizeEnd = 2.65f;
    e.sizeMidTime = 0.45f;
    e.rotStartMin = 0.f;
    e.rotStartMax = 360.f;
    e.rotSpeedMin = -28.f;
    e.rotSpeedMax = 28.f;
    e.lifetimeMin = 2.6f;
    e.lifetimeMax = 4.6f;
    return true;
  }
  if (name == "explosion") {
    e.loop = false;
    e.prewarm = false;
    e.maxParticles = 300;
    e.duration = 2.0f;
    e.shape = ParticleShape::Sphere;
    e.shapeSize = {0.35f, 0.35f, 0.35f};
    e.rate = 0.f;
    e.burstCount = 55;
    e.burstInterval = 0.f;
    e.speedMin = 3.5f;
    e.speedMax = 9.5f;
    e.spread = 180.f;
    e.gravityScale = -0.15f;
    e.drag = 2.8f;
    e.turbulenceStrength = 1.8f;
    e.turbulenceFreq = 0.9f;
    e.turbulenceSpeed = 1.5f;
    e.blendMode = ParticleBlend::Additive;
    e.alignMode = ParticleAlign::Billboard;
    e.proceduralTex = ParticleProcedural::Smoke;
    e.softness = 0.55f;
    e.receiveLighting = 0.f;
    e.hdrIntensity = 5.5f;
    e.colorStart = {1.0f, 0.96f, 0.68f};
    e.colorMid = {1.0f, 0.38f, 0.06f};
    e.colorEnd = {0.18f, 0.03f, 0.01f};
    e.colorMidTime = 0.32f;
    e.alpha = 0.95f;
    e.fadeIn = 0.03f;
    e.fadeOut = 0.55f;
    e.sizeStart = 0.85f;
    e.sizeMid = 2.2f;
    e.sizeEnd = 3.0f;
    e.sizeMidTime = 0.32f;
    e.rotStartMin = 0.f;
    e.rotStartMax = 360.f;
    e.rotSpeedMin = -50.f;
    e.rotSpeedMax = 50.f;
    e.lifetimeMin = 0.55f;
    e.lifetimeMax = 1.15f;
    return true;
  }
  if (name == "sparks") {
    e.loop = true;
    e.prewarm = false;
    e.maxParticles = 400;
    e.shape = ParticleShape::Point;
    e.shapeSize = {0.06f, 0.06f, 0.06f};
    e.rate = 65.f;
    e.speedMin = 3.5f;
    e.speedMax = 8.5f;
    e.spread = 42.f;
    e.gravityScale = 1.0f;
    e.drag = 0.45f;
    e.turbulenceStrength = 0.6f;
    e.turbulenceFreq = 1.2f;
    e.turbulenceSpeed = 2.0f;
    e.floorCollision = true;
    e.floorY = 0.f;
    e.bounce = 0.55f;
    e.friction = 0.25f;
    e.blendMode = ParticleBlend::Additive;
    e.alignMode = ParticleAlign::Stretched;
    e.proceduralTex = ParticleProcedural::Spark;
    e.softness = 0.08f;
    e.stretchFactor = 0.75f;
    e.receiveLighting = 0.f;
    e.hdrIntensity = 6.0f;
    e.colorStart = {1.0f, 0.92f, 0.55f};
    e.colorMid = {1.0f, 0.52f, 0.12f};
    e.colorEnd = {0.9f, 0.18f, 0.02f};
    e.colorMidTime = 0.45f;
    e.alpha = 1.0f;
    e.fadeIn = 0.02f;
    e.fadeOut = 0.35f;
    e.sizeStart = 0.085f;
    e.sizeMid = 0.065f;
    e.sizeEnd = 0.025f;
    e.sizeMidTime = 0.5f;
    e.rotStartMin = 0.f;
    e.rotStartMax = 0.f;
    e.rotSpeedMin = 0.f;
    e.rotSpeedMax = 0.f;
    e.lifetimeMin = 0.45f;
    e.lifetimeMax = 1.2f;
    return true;
  }
  if (name == "heat_haze") {
    e.loop = true;
    e.prewarm = true;
    e.maxParticles = 120;
    e.shape = ParticleShape::Circle;
    e.shapeSize = {0.42f, 0.05f, 0.42f};
    e.rate = 18.f;
    e.speedMin = 1.2f;
    e.speedMax = 2.4f;
    e.spread = 12.f;
    e.gravityScale = -0.18f;
    e.drag = 0.5f;
    e.turbulenceStrength = 0.9f;
    e.turbulenceFreq = 1.4f;
    e.turbulenceSpeed = 2.4f;
    e.blendMode = ParticleBlend::Distort;
    e.alignMode = ParticleAlign::Billboard;
    e.proceduralTex = ParticleProcedural::HeatNoise;
    e.softness = 0.6f;
    e.distortionStrength = 0.022f;
    e.receiveLighting = 0.f;
    e.hdrIntensity = 1.0f;
    e.colorStart = {1.f, 1.f, 1.f};
    e.colorMid = {1.f, 1.f, 1.f};
    e.colorEnd = {1.f, 1.f, 1.f};
    e.alpha = 0.85f;
    e.fadeIn = 0.2f;
    e.fadeOut = 0.45f;
    e.sizeStart = 0.8f;
    e.sizeMid = 1.35f;
    e.sizeEnd = 1.85f;
    e.sizeMidTime = 0.45f;
    e.rotStartMin = 0.f;
    e.rotStartMax = 360.f;
    e.rotSpeedMin = -18.f;
    e.rotSpeedMax = 18.f;
    e.lifetimeMin = 0.9f;
    e.lifetimeMax = 1.6f;
    return true;
  }
  if (name == "water_splash") {
    e.loop = false;
    e.prewarm = false;
    e.maxParticles = 300;
    e.duration = 1.6f;
    e.shape = ParticleShape::Circle;
    e.shapeSize = {0.28f, 0.05f, 0.28f};
    e.rate = 0.f;
    e.burstCount = 50;
    e.speedMin = 2.8f;
    e.speedMax = 6.2f;
    e.spread = 38.f;
    e.gravityScale = 1.0f;
    e.drag = 0.3f;
    e.floorCollision = true;
    e.floorY = 0.f;
    e.killOnHit = true;
    e.blendMode = ParticleBlend::Alpha;
    e.alignMode = ParticleAlign::Stretched;
    e.proceduralTex = ParticleProcedural::Drop;
    e.softness = 0.12f;
    e.stretchFactor = 0.45f;
    e.receiveLighting = 0.95f;
    e.hdrIntensity = 1.0f;
    e.colorStart = {0.86f, 0.95f, 1.0f};
    e.colorMid = {0.72f, 0.88f, 0.98f};
    e.colorEnd = {0.65f, 0.84f, 0.96f};
    e.alpha = 0.8f;
    e.fadeIn = 0.04f;
    e.fadeOut = 0.35f;
    e.sizeStart = 0.10f;
    e.sizeMid = 0.14f;
    e.sizeEnd = 0.08f;
    e.sizeMidTime = 0.4f;
    e.rotStartMin = 0.f;
    e.rotStartMax = 0.f;
    e.rotSpeedMin = 0.f;
    e.rotSpeedMax = 0.f;
    e.lifetimeMin = 0.55f;
    e.lifetimeMax = 1.15f;
    return true;
  }
  if (name == "mist") {
    e.loop = true;
    e.prewarm = true;
    e.maxParticles = 240;
    e.shape = ParticleShape::Circle;
    e.shapeSize = {1.8f, 0.2f, 1.8f};
    e.rate = 18.f;
    e.speedMin = 0.25f;
    e.speedMax = 0.75f;
    e.spread = 45.f;
    e.gravityScale = -0.02f;
    e.drag = 0.5f;
    e.wind = {0.35f, 0.f, 0.12f};
    e.turbulenceStrength = 0.45f;
    e.turbulenceFreq = 0.35f;
    e.turbulenceSpeed = 0.35f;
    e.blendMode = ParticleBlend::Alpha;
    e.alignMode = ParticleAlign::Billboard;
    e.proceduralTex = ParticleProcedural::Smoke;
    e.softness = 1.2f;
    e.receiveLighting = 0.95f;
    e.hdrIntensity = 1.0f;
    e.colorStart = {0.86f, 0.92f, 0.96f};
    e.colorMid = {0.82f, 0.89f, 0.94f};
    e.colorEnd = {0.78f, 0.86f, 0.92f};
    e.alpha = 0.26f;
    e.fadeIn = 0.28f;
    e.fadeOut = 0.45f;
    e.sizeStart = 1.2f;
    e.sizeMid = 2.6f;
    e.sizeEnd = 4.0f;
    e.sizeMidTime = 0.5f;
    e.rotStartMin = 0.f;
    e.rotStartMax = 360.f;
    e.rotSpeedMin = -12.f;
    e.rotSpeedMax = 12.f;
    e.lifetimeMin = 3.2f;
    e.lifetimeMax = 5.4f;
    return true;
  }
  if (name == "rain" || name == "drizzle" || name == "downpour") {
    e.loop = true;
    e.prewarm = true;
    const bool light = name == "drizzle", heavy = name == "downpour";
    e.maxParticles = heavy ? 5200 : 2200;
    e.localOffset.y = 9.f;
    e.shape = ParticleShape::Box;
    e.shapeSize = {14.f, 0.2f, 14.f};
    e.direction = {0.06f, -1.f, 0.02f};
    e.rate = light ? 460.f : heavy ? 4300.f : 1850.f;
    e.speedMin = light ? 8.f : heavy ? 19.f : 14.f;
    e.speedMax = light ? 11.f : heavy ? 24.f : 19.f;
    e.spread = 3.f;
    e.gravityScale = 0.6f;
    e.drag = 0.0f;
    e.wind = {heavy ? 5.f : 0.8f, 0.f, 0.3f};
    e.floorCollision = true;
    e.floorY = 0.f;
    e.killOnHit = true;
    e.blendMode = ParticleBlend::Alpha;
    e.alignMode = ParticleAlign::Stretched;
    e.proceduralTex = ParticleProcedural::Rain;
    e.softness = 0.1f;
    e.stretchFactor = light ? 0.5f : heavy ? 1.2f : 0.85f;
    e.receiveLighting = 0.75f;
    e.hdrIntensity = 1.0f;
    e.colorStart = {0.72f, 0.82f, 0.92f};
    e.colorMid = {0.72f, 0.82f, 0.92f};
    e.colorEnd = {0.68f, 0.78f, 0.88f};
    e.alpha = light ? 0.38f : heavy ? 0.72f : 0.56f;
    e.fadeIn = 0.05f;
    e.fadeOut = 0.1f;
    e.sizeStart = 0.032f;
    e.sizeMid = 0.032f;
    e.sizeEnd = 0.028f;
    e.rotStartMin = 0.f;
    e.rotStartMax = 0.f;
    e.rotSpeedMin = 0.f;
    e.rotSpeedMax = 0.f;
    e.lifetimeMin = 1.2f;
    e.lifetimeMax = 1.5f;
    return true;
  }
  if (name == "snow" || name == "blizzard") {
    const bool storm = name == "blizzard";
    e.shape = ParticleShape::Box;
    e.shapeSize = {14.f, 3.f, 14.f};
    e.localOffset = {storm ? -3.f : -0.7f, 5.f, 0.f};
    e.direction = {0.f, -1.f, 0.f};
    e.rate = storm ? 860.f : 260.f;
    e.maxParticles = storm ? 4700 : 1800;
    e.prewarm = true;
    e.speedMin = storm ? 2.1f : 1.2f;
    e.speedMax = storm ? 3.6f : 2.25f;
    e.wind = {storm ? 4.2f : 0.42f, -1.15f, 0.2f};
    e.drag = 1.1f;
    e.turbulenceStrength = storm ? 2.1f : 0.72f;
    e.floorCollision = e.killOnHit = true;
    e.proceduralTex = ParticleProcedural::Snow;
    e.colorStart = e.colorMid = e.colorEnd = {0.88f, 0.94f, 1.f};
    e.sizeStart = 0.042f;
    e.sizeMid = 0.074f;
    e.sizeEnd = 0.035f;
    e.lifetimeMin = 4.f;
    e.lifetimeMax = 6.f;
    e.fadeOut = 0.15f;
    e.softness = 0.08f;
    e.receiveLighting = 0.38f;
    return true;
  }
  if (name == "leaves" || name == "petals") {
    e.localOffset.y = 4.f;
    e.loop = true;
    e.prewarm = true;
    e.maxParticles = 180;
    e.shape = ParticleShape::Box;
    e.shapeSize = {6.f, 1.5f, 6.f};
    e.direction = {0.2f, -1.f, 0.1f};
    e.rate = 14.f;
    e.speedMin = 0.4f;
    e.speedMax = 1.2f;
    e.spread = 35.f;
    e.gravityScale = 0.12f;
    e.drag = 1.4f;
    e.wind = {0.9f, 0.f, 0.25f};
    e.turbulenceStrength = 2.0f;
    e.turbulenceFreq = 0.65f;
    e.turbulenceSpeed = 0.9f;
    e.floorCollision = true;
    e.floorY = 0.f;
    e.bounce = 0.05f;
    e.friction = 0.85f;
    e.blendMode = ParticleBlend::Alpha;
    e.alignMode = ParticleAlign::Billboard;
    e.proceduralTex = ParticleProcedural::Leaf;
    e.softness = 0.08f;
    e.receiveLighting = 0.95f;
    e.hdrIntensity = 1.0f;
    e.colorStart = {0.82f, 0.42f, 0.10f};
    e.colorMid = {0.68f, 0.24f, 0.06f};
    e.colorEnd = {0.38f, 0.18f, 0.05f};
    e.alpha = 0.95f;
    e.fadeIn = 0.08f;
    e.fadeOut = 0.25f;
    e.sizeStart = 0.15f;
    e.sizeMid = 0.16f;
    e.sizeEnd = 0.13f;
    e.rotStartMin = 0.f;
    e.rotStartMax = 360.f;
    e.rotSpeedMin = -180.f;
    e.rotSpeedMax = 180.f;
    e.lifetimeMin = 4.0f;
    e.lifetimeMax = 7.5f;
    if (name == "petals") {
      e.colorStart = {1.f, 0.72f, 0.83f};
      e.colorMid = {1.f, 0.35f, 0.55f};
      e.colorEnd = {0.8f, 0.14f, 0.3f};
      e.sizeStart = e.sizeMid = e.sizeEnd = 0.08f;
      e.rate = 28.f;
    }
    return true;
  }
  if (name == "dust") {
    e.loop = true;
    e.prewarm = true;
    e.maxParticles = 260;
    e.shape = ParticleShape::Box;
    e.shapeSize = {8.f, 3.5f, 8.f};
    e.rate = 26.f;
    e.speedMin = 0.05f;
    e.speedMax = 0.22f;
    e.spread = 180.f;
    e.gravityScale = 0.0f;
    e.drag = 0.8f;
    e.wind = {0.12f, 0.02f, 0.05f};
    e.turbulenceStrength = 0.28f;
    e.turbulenceFreq = 0.55f;
    e.turbulenceSpeed = 0.35f;
    e.blendMode = ParticleBlend::Alpha;
    e.alignMode = ParticleAlign::Billboard;
    e.proceduralTex = ParticleProcedural::SoftCircle;
    e.softness = 0.4f;
    e.receiveLighting = 0.9f;
    e.hdrIntensity = 1.0f;
    e.colorStart = {0.95f, 0.88f, 0.72f};
    e.colorMid = {0.92f, 0.84f, 0.68f};
    e.colorEnd = {0.85f, 0.78f, 0.64f};
    e.alpha = 0.38f;
    e.fadeIn = 0.25f;
    e.fadeOut = 0.35f;
    e.sizeStart = 0.045f;
    e.sizeMid = 0.065f;
    e.sizeEnd = 0.035f;
    e.lifetimeMin = 4.5f;
    e.lifetimeMax = 8.5f;
    return true;
  }
  if (name == "fireflies") {
    e.loop = true;
    e.prewarm = true;
    e.maxParticles = 120;
    e.shape = ParticleShape::Box;
    e.shapeSize = {7.f, 2.2f, 7.f};
    e.rate = 12.f;
    e.speedMin = 0.12f;
    e.speedMax = 0.42f;
    e.spread = 180.f;
    e.gravityScale = 0.0f;
    e.drag = 1.0f;
    e.turbulenceStrength = 0.95f;
    e.turbulenceFreq = 0.7f;
    e.turbulenceSpeed = 0.8f;
    e.blendMode = ParticleBlend::Additive;
    e.alignMode = ParticleAlign::Billboard;
    e.proceduralTex = ParticleProcedural::SoftCircle;
    e.softness = 0.25f;
    e.receiveLighting = 0.f;
    e.hdrIntensity = 4.5f;
    e.colorStart = {0.82f, 1.0f, 0.32f};
    e.colorMid = {1.0f, 0.92f, 0.28f};
    e.colorEnd = {0.45f, 0.85f, 0.15f};
    e.alpha = 0.95f;
    e.fadeIn = 0.28f;
    e.fadeOut = 0.35f;
    e.sizeStart = 0.05f;
    e.sizeMid = 0.12f;
    e.sizeEnd = 0.04f;
    e.sizeMidTime = 0.5f;
    e.lifetimeMin = 3.0f;
    e.lifetimeMax = 6.0f;
    return true;
  }
  if (name == "shockwave") {
    e.loop = false;
    e.prewarm = false;
    e.maxParticles = 32;
    e.duration = 1.2f;
    e.shape = ParticleShape::Point;
    e.shapeSize = {0.f, 0.f, 0.f};
    e.rate = 0.f;
    e.burstCount = 1;
    e.speedMin = 0.f;
    e.speedMax = 0.f;
    e.spread = 0.f;
    e.gravityScale = 0.f;
    e.drag = 0.f;
    e.blendMode = ParticleBlend::Distort;
    e.alignMode = ParticleAlign::Horizontal;
    e.proceduralTex = ParticleProcedural::Ring;
    e.softness = 0.4f;
    e.distortionStrength = 0.045f;
    e.receiveLighting = 0.f;
    e.hdrIntensity = 1.0f;
    e.colorStart = {1.f, 1.f, 1.f};
    e.colorMid = {1.f, 1.f, 1.f};
    e.colorEnd = {1.f, 1.f, 1.f};
    e.alpha = 1.0f;
    e.fadeIn = 0.05f;
    e.fadeOut = 0.65f;
    e.sizeStart = 0.8f;
    e.sizeMid = 5.5f;
    e.sizeEnd = 10.5f;
    e.sizeMidTime = 0.4f;
    e.rotStartMin = 0.f;
    e.rotStartMax = 0.f;
    e.rotSpeedMin = 0.f;
    e.rotSpeedMax = 0.f;
    e.lifetimeMin = 0.65f;
    e.lifetimeMax = 0.65f;
    return true;
  }
  if (name == "steam") {
    applyParticlePreset(e, "smoke");
    e.colorStart = e.colorMid = e.colorEnd = {0.88f, 0.94f, 1.f};
    e.alpha = 0.32f;
    e.speedMin = 1.8f;
    e.speedMax = 2.8f;
    e.lifetimeMin = 0.7f;
    e.lifetimeMax = 1.6f;
    e.sizeStart = 0.19f;
    e.sizeMid = 0.72f;
    e.sizeEnd = 1.6f;
    return true;
  }
  if (name == "embers") {
    applyParticlePreset(e, "sparks");
    e.prewarm = true;
    e.rate = 36.f;
    e.speedMin = 0.48f;
    e.speedMax = 1.45f;
    e.gravityScale = -0.09f;
    e.floorCollision = false;
    e.turbulenceStrength = 1.8f;
    e.lifetimeMin = 1.1f;
    e.lifetimeMax = 2.8f;
    e.colorMid = {1.f, 0.16f, 0.01f};
    e.proceduralTex = ParticleProcedural::SoftCircle;
    e.alignMode = ParticleAlign::Billboard;
    return true;
  }
  if (name == "fountain" || name == "waterfall") {
    applyParticlePreset(e, "water_splash");
    e.loop = e.prewarm = true;
    e.burstCount = 0;
    e.maxParticles = 2400;
    e.rate = 520.f;
    e.spread = 12.f;
    e.speedMin = 5.8f;
    e.speedMax = 7.6f;
    e.lifetimeMin = 1.6f;
    e.lifetimeMax = 2.1f;
    e.localOffset.y = 0.08f;
    if (name == "waterfall") {
      e.shape = ParticleShape::Box;
      e.shapeSize = {2.6f, 0.16f, 0.28f};
      e.direction = {0.f, -1.f, 0.25f};
      e.localOffset.y = 5.f;
      e.rate = 1450.f;
      e.spread = 4.f;
      e.stretchFactor = 1.6f;
    }
    return true;
  }
  if (name == "ripple") {
    applyParticlePreset(e, "shockwave");
    e.loop = true;
    e.burstInterval = 0.52f;
    e.blendMode = ParticleBlend::Alpha;
    e.alpha = 0.6f;
    e.localOffset.y = 0.026f;
    e.softness = 0.02f;
    e.sizeStart = 0.08f;
    e.sizeMid = 1.4f;
    e.sizeEnd = 2.2f;
    e.lifetimeMin = e.lifetimeMax = 1.35f;
    e.turbulenceStrength = 0.f;
    return true;
  }
  if (name == "bubbles" || name == "magic" || name == "stars") {
    const bool bubbles = name == "bubbles", stars = name == "stars";
    e.prewarm = true;
    e.shape = stars ? ParticleShape::Box : ParticleShape::Circle;
    e.shapeSize = stars ? glm::vec3(4, 2, 4) : glm::vec3(0.5f);
    e.localOffset.y = stars ? 1.5f : 0.f;
    e.rate = stars ? 18.f : 32.f;
    e.speedMin = stars ? 0.f : 0.45f;
    e.speedMax = stars ? 0.12f : 1.3f;
    e.lifetimeMin = stars ? 0.45f : 1.4f;
    e.lifetimeMax = stars ? 1.25f : 2.8f;
    e.gravityScale = stars ? 0.f : -0.045f;
    e.turbulenceStrength = stars ? 0.04f : 0.65f;
    e.proceduralTex = bubbles ? ParticleProcedural::Bubble : ParticleProcedural::Star;
    e.blendMode = bubbles ? ParticleBlend::Alpha : ParticleBlend::Additive;
    e.hdrIntensity = bubbles ? 1.3f : 4.f;
    e.colorStart = {0.35f, 0.85f, 1.f};
    e.colorMid = stars ? glm::vec3(1.f, 0.78f, 0.32f) : glm::vec3(0.62f, 0.76f, 1.f);
    e.colorEnd = {0.8f, 0.24f, 1.f};
    e.sizeStart = 0.045f;
    e.sizeMid = 0.22f;
    e.sizeEnd = bubbles ? 0.28f : 0.025f;
    e.softness = 0.09f;
    return true;
  }
  if (name == "confetti") {
    e.loop = false;
    e.shape = ParticleShape::Point;
    e.rate = 0.f;
    e.burstCount = 185;
    e.spread = 46.f;
    e.speedMin = 5.f;
    e.speedMax = 11.f;
    e.gravityScale = 0.65f;
    e.drag = 1.35f;
    e.turbulenceStrength = 3.f;
    e.rotSpeedMin = -420.f;
    e.rotSpeedMax = 420.f;
    e.proceduralTex = ParticleProcedural::Confetti;
    e.colorStart = e.colorMid = e.colorEnd = glm::vec3(1.f);
    e.lifetimeMin = 1.6f;
    e.lifetimeMax = 3.f;
    e.sizeStart = e.sizeMid = e.sizeEnd = 0.11f;
    e.floorCollision = e.killOnHit = true;
    e.softness = 0.06f;
    return true;
  }
  return false;
}

ParticleSystem::ParticleSystem(uint32_t capacity)
    : capacity_(std::max(1u, capacity)) {
  particles_.resize(capacity_);
  alphaSort_.reserve(capacity_);
  addIndices_.reserve(capacity_);
  distIndices_.reserve(capacity_);
  instances_.reserve(capacity_);
}

void ParticleSystem::setAnchor(glm::dvec3 worldAnchor) {
  if (anchorSet_) {
    const glm::vec3 shift = glm::vec3(anchor_ - worldAnchor);
    for (uint32_t i = 0; i < activeCount_; ++i) {
      particles_[i].pos += shift;
      particles_[i].origin += shift;
      particles_[i].floorY += shift.y;
    }
  }
  anchor_ = worldAnchor;
  anchorSet_ = true;
}

void ParticleSystem::ensureAnchor(const glm::dvec3 &worldPos) {
  if (!anchorSet_) {
    anchor_ = worldPos;
    anchorSet_ = true;
    return;
  }
  // Re-anchor smoothly if the camera/emitter moved > 512m so local float stays ultra-precise.
  const glm::dvec3 delta = worldPos - anchor_;
  if (glm::dot(delta, delta) > 512.0 * 512.0 && activeCount_ == 0)
    anchor_ = worldPos;
}

void ParticleSystem::clear() {
  activeCount_ = 0;
  emitterStates_.clear();
  surfaceCaches_.clear();
  stats_ = {};
}

void ParticleSystem::clearOwner(uint64_t ownerId) {
  uint32_t i = 0;
  while (i < activeCount_) {
    if (particles_[i].owner == ownerId) {
      particles_[i] = particles_[--activeCount_];
    } else {
      ++i;
    }
  }
  emitterStates_.erase(ownerId);
  surfaceCaches_.erase(ownerId);
}

uint32_t ParticleSystem::countByOwner(uint64_t ownerId) const {
  uint32_t n = 0;
  for (uint32_t i = 0; i < activeCount_; ++i)
    if (particles_[i].owner == ownerId)
      ++n;
  return n;
}

void ParticleSystem::play(uint64_t ownerId) {
  auto &st = emitterStates_[ownerId];
  st.playing = true;
  st.initialized = true;
}

void ParticleSystem::pause(uint64_t ownerId) {
  auto &st = emitterStates_[ownerId];
  st.playing = false;
  st.initialized = true;
}

void ParticleSystem::stop(uint64_t ownerId, bool clearParticles) {
  auto &st = emitterStates_[ownerId];
  st.playing = false;
  st.initialized = true;
  st.elapsed = 0.0;
  st.accum = 0.0;
  st.burstTimer = 0.0;
  st.firstBurstDone = false;
  if (clearParticles) {
    uint32_t i = 0;
    while (i < activeCount_) {
      if (particles_[i].owner == ownerId)
        particles_[i] = particles_[--activeCount_];
      else
        ++i;
    }
  }
}

bool ParticleSystem::isPlaying(uint64_t ownerId) const {
  auto it = emitterStates_.find(ownerId);
  return it == emitterStates_.end() ? true : it->second.playing;
}

bool ParticleSystem::hasSurfaceCache(uint64_t ownerId,
                                     uint64_t signature) const {
  auto it = surfaceCaches_.find(ownerId);
  return it != surfaceCaches_.end() && it->second.signature == signature;
}

void ParticleSystem::setSurfaceSamples(
    uint64_t ownerId, uint64_t signature,
    std::vector<ParticleSurfaceSample> samples) {
  uint32_t closest = 0;
  float bestD = 1e30f;
  for (uint32_t i = 0; i < uint32_t(samples.size()); ++i) {
    if (samples[i].distFromOrigin < bestD) {
      bestD = samples[i].distFromOrigin;
      closest = i;
    }
  }
  surfaceCaches_[ownerId] = {signature, std::move(samples), closest};
}

void ParticleSystem::clearSurfaceCache(uint64_t ownerId) {
  surfaceCaches_.erase(ownerId);
}

uint32_t ParticleSystem::surfaceSampleCount(uint64_t ownerId) const {
  auto it = surfaceCaches_.find(ownerId);
  return it == surfaceCaches_.end() ? 0u : uint32_t(it->second.samples.size());
}

uint16_t ParticleSystem::internTexture(std::string_view path) {
  if (path.empty())
    return 0;
  std::string key(path);
  auto it = textureLookup_.find(key);
  if (it != textureLookup_.end())
    return it->second;
  if (texturePaths_.size() >= 64)
    return 0;
  uint16_t idx = uint16_t(texturePaths_.size() + 1);
  texturePaths_.push_back(key);
  textureLookup_.emplace(std::move(key), idx);
  return idx;
}

float ParticleSystem::nextRand() {
  uint32_t x = rngState_;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rngState_ = x;
  return float(x & 0x00FFFFFFu) * (1.f / float(0x01000000u));
}

float ParticleSystem::randRange(float lo, float hi) {
  if (hi <= lo)
    return lo;
  return lo + (hi - lo) * nextRand();
}

glm::vec3 ParticleSystem::randomConeDir(const glm::vec3 &dir, float spreadDeg) {
  const glm::vec3 axis = safeNormalize(dir, {0.f, 1.f, 0.f});
  if (spreadDeg <= 0.01f)
    return axis;
  if (spreadDeg >= 179.9f) {
    float z = nextRand() * 2.f - 1.f;
    float phi = nextRand() * kTwoPi;
    float r = std::sqrt(std::max(0.f, 1.f - z * z));
    return {r * std::cos(phi), z, r * std::sin(phi)};
  }
  const float cosMax = std::cos(std::clamp(spreadDeg, 0.f, 179.f) * kDegToRad);
  const float cosTheta = cosMax + (1.f - cosMax) * nextRand();
  const float sinTheta = std::sqrt(std::max(0.f, 1.f - cosTheta * cosTheta));
  const float phi = nextRand() * kTwoPi;
  const glm::vec3 ref =
      std::abs(axis.y) < 0.99f ? glm::vec3(0.f, 1.f, 0.f) : glm::vec3(1.f, 0.f, 0.f);
  const glm::vec3 tangent = safeNormalize(glm::cross(ref, axis), {1.f, 0.f, 0.f});
  const glm::vec3 bitangent = glm::cross(axis, tangent);
  return safeNormalize(tangent * (sinTheta * std::cos(phi)) +
                           bitangent * (sinTheta * std::sin(phi)) +
                           axis * cosTheta,
                       axis);
}

glm::vec3 ParticleSystem::sampleShapeOffset(const ParticleEmitter &em,
                                            const glm::quat &rot) {
  const glm::vec3 sz = glm::max(em.shapeSize, glm::vec3(0.f));
  glm::vec3 local{0.f};
  switch (em.shape) {
  case ParticleShape::Point:
    break;
  case ParticleShape::Sphere: {
    float z = nextRand() * 2.f - 1.f;
    float phi = nextRand() * kTwoPi;
    float s = std::sqrt(std::max(0.f, 1.f - z * z));
    float r = em.emitFromEdge ? 1.f : std::cbrt(nextRand());
    local = glm::vec3(s * std::cos(phi), z, s * std::sin(phi)) * (sz * r);
    break;
  }
  case ParticleShape::Box: {
    float x = nextRand() * 2.f - 1.f;
    float y = nextRand() * 2.f - 1.f;
    float z = nextRand() * 2.f - 1.f;
    if (em.emitFromEdge) {
      int face = int(nextRand() * 6.f) % 6;
      if (face == 0) x = -1.f;
      else if (face == 1) x = 1.f;
      else if (face == 2) y = -1.f;
      else if (face == 3) y = 1.f;
      else if (face == 4) z = -1.f;
      else z = 1.f;
    }
    local = glm::vec3(x, y, z) * (sz * 0.5f);
    break;
  }
  case ParticleShape::Cone:
  case ParticleShape::Circle: {
    float phi = nextRand() * kTwoPi;
    float r = em.emitFromEdge ? 1.f : std::sqrt(nextRand());
    local = {std::cos(phi) * r * sz.x, (nextRand() - 0.5f) * sz.y,
             std::sin(phi) * r * sz.z};
    break;
  }
  case ParticleShape::MeshSurface: {
    // Graceful sphere fallback when surface cache is empty
    float z = nextRand() * 2.f - 1.f;
    float phi = nextRand() * kTwoPi;
    float s = std::sqrt(std::max(0.f, 1.f - z * z));
    float r = std::cbrt(nextRand());
    local = glm::vec3(s * std::cos(phi), z, s * std::sin(phi)) * (sz * r);
    break;
  }
  }
  return rot * (em.localOffset + local);
}

uint32_t ParticleSystem::emitFromFeed(const ParticleEmitterFeed &feed,
                                      int count, const glm::vec3 &originDelta,
                                      bool allowCapBypass, float frameDt,
                                      double remainder) {
  if (count <= 0)
    return 0;
  const auto &em = feed.emitter;
  ensureAnchor(feed.worldPos);
  const uint32_t emCap =
      uint32_t(std::clamp(em.maxParticles, 1, int(capacity_)));
  uint32_t owned = allowCapBypass ? 0u : countByOwner(feed.id);
  const uint16_t texIdx = internTexture(em.texture);
  const glm::quat rot = glm::normalize(feed.worldRot);
  const glm::vec3 baseDir =
      rot * safeNormalize(em.direction, {0.f, 1.f, 0.f});
  const glm::vec3 anchorRelOrigin = glm::vec3(feed.worldPos - anchor_);
  const float localFloorY =
      float(double(em.floorY) - anchor_.y);

  const SurfaceCache *surfCache = nullptr;
  double emitterElapsed = 0.0;
  if (em.shape == ParticleShape::MeshSurface) {
    if (auto cit = surfaceCaches_.find(feed.id);
        cit != surfaceCaches_.end() && !cit->second.samples.empty()) {
      surfCache = &cit->second;
    }
    if (auto eit = emitterStates_.find(feed.id); eit != emitterStates_.end())
      emitterElapsed = eit->second.elapsed;
  }
  const bool spreading =
      surfCache && em.ignitionSpreadSpeed > 1e-4f;
  const float maxIgnDist =
      std::max(0.f, em.ignitionRadius) +
      float(emitterElapsed) * std::max(0.f, em.ignitionSpreadSpeed);

  uint32_t spawned = 0;
  for (int i = 0; i < count; ++i) {
    if (activeCount_ >= capacity_)
      break;
    if (!allowCapBypass && owned >= emCap)
      break;
    Particle &pt = particles_[activeCount_++];
    pt = Particle{};
    // Distribute continuous emissions across the frame, including fractional carry.
    const float ageAtEnd = frameDt > 0.f
        ? std::clamp(float((count - 1 - i + remainder) / em.rate), 0.f, frameDt)
        : 0.f;
    const float frac = frameDt > 0.f && em.worldSpace ? ageAtEnd / frameDt : 0.f;
    pt.origin = anchorRelOrigin - originDelta * frac;
    glm::vec3 dir{};
    if (surfCache) {
      const uint32_t nSamples = uint32_t(surfCache->samples.size());
      uint32_t pickIdx = uint32_t(nextRand() * float(nSamples));
      if (pickIdx >= nSamples)
        pickIdx = nSamples - 1;
      if (spreading) {
        bool found = surfCache->samples[pickIdx].distFromOrigin <= maxIgnDist;
        for (int tries = 0; !found && tries < 24; ++tries) {
          uint32_t cand = uint32_t(nextRand() * float(nSamples));
          if (cand >= nSamples)
            cand = nSamples - 1;
          if (surfCache->samples[cand].distFromOrigin <= maxIgnDist) {
            pickIdx = cand;
            found = true;
          }
        }
        if (!found)
          pickIdx = surfCache->closestIdx;
      }
      const auto &smp = surfCache->samples[pickIdx];
      pt.pos = pt.origin + smp.localPos + smp.normal * em.surfaceOffset;
      const glm::vec3 launchAxis =
          em.inheritSurfaceNormal ? safeNormalize(smp.normal, baseDir) : baseDir;
      dir = randomConeDir(launchAxis, em.spread);
    } else {
      const glm::vec3 off = sampleShapeOffset(em, rot);
      pt.pos = pt.origin + off;
      dir = (em.shape == ParticleShape::Sphere && em.spread >= 179.f)
                ? safeNormalize(off, randomConeDir(baseDir, 180.f))
                : randomConeDir(baseDir, em.spread);
    }
    const float speed = randRange(em.speedMin, em.speedMax);
    pt.vel = dir * speed;
    pt.age = ageAtEnd - frameDt; // Delay integration until birth.
    pt.lifetime = std::max(0.02f, randRange(em.lifetimeMin, em.lifetimeMax));
    pt.rot = randRange(em.rotStartMin, em.rotStartMax) * kDegToRad;
    pt.rotSpeed = randRange(em.rotSpeedMin, em.rotSpeedMax) * kDegToRad;
    pt.gravityScale = em.gravityScale;
    pt.drag = std::max(0.f, em.drag);
    pt.wind = em.wind;
    pt.turbStrength = std::max(0.f, em.turbulenceStrength);
    pt.turbFreq = std::max(0.05f, em.turbulenceFreq);
    pt.turbSpeed = em.turbulenceSpeed;
    pt.radialForce = em.radialForce;
    pt.floorCollision = em.floorCollision;
    pt.floorY = localFloorY;
    pt.bounce = std::clamp(em.bounce, 0.f, 1.f);
    pt.friction = std::clamp(em.friction, 0.f, 1.f);
    pt.killOnHit = em.killOnHit;
    pt.worldCollision = em.worldCollision;
    pt.worldSpace = em.worldSpace;
    pt.seed = nextRand();
    pt.owner = feed.id;
    bakeEmitterVisuals(pt, em, texIdx);
    ++owned;
    ++spawned;
  }
  return spawned;
}

uint32_t ParticleSystem::spawn(glm::dvec3 worldPos, glm::vec3 baseVel,
                               const ParticleSpawnOptions &opts) {
  if (opts.count <= 0)
    return 0;
  ensureAnchor(worldPos);
  const uint16_t texIdx = internTexture(opts.texture);
  const glm::vec3 relOrigin = glm::vec3(worldPos - anchor_);
  const float baseSpeed = glm::length(baseVel);
  const glm::vec3 baseDir =
      baseSpeed > 1e-4f ? (baseVel / baseSpeed) : glm::vec3(0.f, 1.f, 0.f);
  const float localFloorY = float(double(opts.floorY) - anchor_.y);

  uint32_t spawned = 0;
  for (int i = 0; i < opts.count && activeCount_ < capacity_; ++i) {
    Particle &pt = particles_[activeCount_++];
    pt = Particle{};
    pt.origin = relOrigin;
    pt.pos = relOrigin;
    const glm::vec3 dir = randomConeDir(baseDir, opts.spread);
    float spd = (opts.speedMax > 0.f || opts.speedMin > 0.f)
                    ? randRange(opts.speedMin, opts.speedMax)
                    : baseSpeed;
    pt.vel = dir * spd;
    pt.age = 0.f;
    pt.lifetime =
        std::max(0.02f, randRange(opts.lifetimeMin, opts.lifetimeMax));
    pt.rot = randRange(opts.rotStartMin, opts.rotStartMax) * kDegToRad;
    pt.rotSpeed = randRange(opts.rotSpeedMin, opts.rotSpeedMax) * kDegToRad;
    pt.gravityScale = opts.gravityScale;
    pt.drag = std::max(0.f, opts.drag);
    pt.wind = opts.wind;
    pt.turbStrength = std::max(0.f, opts.turbulenceStrength);
    pt.turbFreq = std::max(0.05f, opts.turbulenceFreq);
    pt.turbSpeed = opts.turbulenceSpeed;
    pt.radialForce = opts.radialForce;
    pt.floorCollision = opts.floorCollision;
    pt.floorY = localFloorY;
    pt.bounce = std::clamp(opts.bounce, 0.f, 1.f);
    pt.friction = std::clamp(opts.friction, 0.f, 1.f);
    pt.killOnHit = opts.killOnHit;
    pt.worldCollision = opts.worldCollision;
    pt.worldSpace = true;
    pt.seed = nextRand();
    pt.owner = opts.owner;
    pt.colorStart = opts.colorStart;
    pt.colorMid = opts.colorMid;
    pt.colorEnd = opts.colorEnd;
    pt.colorMidTime = std::clamp(opts.colorMidTime, 0.01f, 0.99f);
    pt.alpha = std::clamp(opts.alpha, 0.f, 1.f);
    pt.fadeIn = std::clamp(opts.fadeIn, 0.f, 1.f);
    pt.fadeOut = std::clamp(opts.fadeOut, 0.f, 1.f);
    pt.sizeStart = std::max(0.001f, opts.sizeStart);
    pt.sizeMid = std::max(0.001f, opts.sizeMid);
    pt.sizeEnd = std::max(0.001f, opts.sizeEnd);
    pt.sizeMidTime = std::clamp(opts.sizeMidTime, 0.01f, 0.99f);
    pt.softness = std::max(0.f, opts.softness);
    pt.receiveLighting = std::clamp(opts.receiveLighting, 0.f, 1.f);
    pt.stretchFactor = std::max(0.f, opts.stretchFactor);
    pt.hdrIntensity = std::max(0.f, opts.hdrIntensity);
    pt.distortionStrength = std::clamp(opts.distortionStrength, 0.f, 0.25f);
    pt.texIndex = texIdx;
    pt.flipbookCols = uint8_t(std::clamp(opts.flipbookCols, 1, 64));
    pt.flipbookRows = uint8_t(std::clamp(opts.flipbookRows, 1, 64));
    pt.blendMode = opts.blendMode;
    pt.alignMode = opts.alignMode;
    pt.proceduralTex = opts.proceduralTex;
    ++spawned;
  }
  return spawned;
}

uint32_t ParticleSystem::spawnEffect(std::string_view effectName,
                                     glm::dvec3 worldPos, float scale,
                                     glm::vec3 dir) {
  scale = std::clamp(scale, 0.05f, 20.f);
  const glm::vec3 upDir = safeNormalize(dir, {0.f, 1.f, 0.f});
  uint32_t total = 0;

  if (effectName == "explosion") {
    // 1) Fiery HDR core fireball
    ParticleSpawnOptions fire{};
    fire.count = int(std::clamp(32.f * scale, 10.f, 120.f));
    fire.speedMin = 2.0f * scale;
    fire.speedMax = 6.5f * scale;
    fire.spread = 180.f;
    fire.lifetimeMin = 0.35f;
    fire.lifetimeMax = 0.78f;
    fire.sizeStart = 0.65f * scale;
    fire.sizeMid = 1.95f * scale;
    fire.sizeEnd = 2.4f * scale;
    fire.sizeMidTime = 0.3f;
    fire.colorStart = {1.0f, 0.96f, 0.72f};
    fire.colorMid = {1.0f, 0.38f, 0.05f};
    fire.colorEnd = {0.22f, 0.03f, 0.01f};
    fire.colorMidTime = 0.35f;
    fire.alpha = 0.95f;
    fire.fadeIn = 0.03f;
    fire.fadeOut = 0.6f;
    fire.drag = 3.2f;
    fire.gravityScale = -0.18f;
    fire.turbulenceStrength = 2.2f * scale;
    fire.blendMode = ParticleBlend::Additive;
    fire.proceduralTex = ParticleProcedural::Smoke;
    fire.softness = 0.6f * scale;
    fire.hdrIntensity = 6.0f;
    total += spawn(worldPos, upDir, fire);

    // 2) Hot stretched HDR sparks with floor bounce
    ParticleSpawnOptions sparks{};
    sparks.count = int(std::clamp(55.f * scale, 16.f, 180.f));
    sparks.speedMin = 6.0f * scale;
    sparks.speedMax = 16.0f * scale;
    sparks.spread = 110.f;
    sparks.lifetimeMin = 0.45f;
    sparks.lifetimeMax = 1.25f;
    sparks.sizeStart = 0.11f * scale;
    sparks.sizeMid = 0.075f * scale;
    sparks.sizeEnd = 0.025f * scale;
    sparks.colorStart = {1.0f, 0.95f, 0.62f};
    sparks.colorMid = {1.0f, 0.48f, 0.08f};
    sparks.colorEnd = {0.8f, 0.12f, 0.01f};
    sparks.alpha = 1.f;
    sparks.fadeIn = 0.02f;
    sparks.fadeOut = 0.35f;
    sparks.gravityScale = 1.1f;
    sparks.drag = 0.6f;
    sparks.floorCollision = true;
    sparks.floorY = float(worldPos.y - 0.1);
    sparks.bounce = 0.45f;
    sparks.friction = 0.25f;
    sparks.blendMode = ParticleBlend::Additive;
    sparks.alignMode = ParticleAlign::Stretched;
    sparks.proceduralTex = ParticleProcedural::Spark;
    sparks.stretchFactor = 0.85f;
    sparks.softness = 0.08f;
    sparks.hdrIntensity = 7.5f;
    total += spawn(worldPos, upDir, sparks);

    // 3) Rising billowing dark smoke plume
    ParticleSpawnOptions smoke{};
    smoke.count = int(std::clamp(22.f * scale, 8.f, 80.f));
    smoke.speedMin = 1.6f * scale;
    smoke.speedMax = 4.2f * scale;
    smoke.spread = 65.f;
    smoke.lifetimeMin = 1.8f;
    smoke.lifetimeMax = 3.8f;
    smoke.sizeStart = 0.8f * scale;
    smoke.sizeMid = 2.4f * scale;
    smoke.sizeEnd = 3.8f * scale;
    smoke.sizeMidTime = 0.4f;
    smoke.colorStart = {0.20f, 0.16f, 0.14f};
    smoke.colorMid = {0.26f, 0.25f, 0.25f};
    smoke.colorEnd = {0.42f, 0.42f, 0.44f};
    smoke.alpha = 0.72f;
    smoke.fadeIn = 0.12f;
    smoke.fadeOut = 0.55f;
    smoke.gravityScale = -0.14f;
    smoke.drag = 1.5f;
    smoke.turbulenceStrength = 1.6f;
    smoke.turbulenceFreq = 0.45f;
    smoke.blendMode = ParticleBlend::Alpha;
    smoke.proceduralTex = ParticleProcedural::Smoke;
    smoke.softness = 0.85f * scale;
    smoke.receiveLighting = 0.9f;
    total += spawn(worldPos + glm::dvec3(0.0, 0.2 * scale, 0.0), upDir, smoke);

    // 4) Ground shockwave distortion ring
    ParticleSpawnOptions ring{};
    ring.count = 1;
    ring.lifetimeMin = 0.55f;
    ring.lifetimeMax = 0.55f;
    ring.sizeStart = 0.6f * scale;
    ring.sizeMid = 5.5f * scale;
    ring.sizeEnd = 10.5f * scale;
    ring.sizeMidTime = 0.35f;
    ring.alpha = 1.0f;
    ring.fadeIn = 0.04f;
    ring.fadeOut = 0.65f;
    ring.blendMode = ParticleBlend::Distort;
    ring.alignMode = ParticleAlign::Horizontal;
    ring.proceduralTex = ParticleProcedural::Ring;
    ring.softness = 0.45f;
    ring.distortionStrength = 0.048f;
    ring.rotStartMin = ring.rotStartMax = 0.f;
    total += spawn(worldPos + glm::dvec3(0.0, 0.15, 0.0), {0.f, 0.f, 0.f}, ring);

    // 5) Heat haze shimmer rising above blast
    ParticleSpawnOptions haze{};
    haze.count = 6;
    haze.speedMin = 0.8f * scale;
    haze.speedMax = 1.8f * scale;
    haze.spread = 35.f;
    haze.lifetimeMin = 0.9f;
    haze.lifetimeMax = 1.6f;
    haze.sizeStart = 1.6f * scale;
    haze.sizeMid = 2.8f * scale;
    haze.sizeEnd = 3.8f * scale;
    haze.drag = 0.8f;
    haze.gravityScale = -0.15f;
    haze.turbulenceStrength = 0.8f;
    haze.blendMode = ParticleBlend::Distort;
    haze.proceduralTex = ParticleProcedural::HeatNoise;
    haze.softness = 0.7f;
    haze.distortionStrength = 0.025f;
    total += spawn(worldPos, upDir, haze);
    return total;
  }

  if (effectName == "water_splash") {
    ParticleSpawnOptions drops{};
    drops.count = int(std::clamp(48.f * scale, 12.f, 160.f));
    drops.speedMin = 2.6f * scale;
    drops.speedMax = 6.2f * scale;
    drops.spread = 42.f;
    drops.lifetimeMin = 0.5f;
    drops.lifetimeMax = 1.1f;
    drops.sizeStart = 0.09f * scale;
    drops.sizeMid = 0.14f * scale;
    drops.sizeEnd = 0.06f * scale;
    drops.colorStart = {0.88f, 0.96f, 1.0f};
    drops.colorMid = {0.72f, 0.88f, 0.98f};
    drops.colorEnd = {0.62f, 0.82f, 0.96f};
    drops.alpha = 0.82f;
    drops.fadeIn = 0.03f;
    drops.fadeOut = 0.35f;
    drops.gravityScale = 1.0f;
    drops.drag = 0.35f;
    drops.floorCollision = true;
    drops.floorY = float(worldPos.y - 0.05);
    drops.killOnHit = true;
    drops.blendMode = ParticleBlend::Alpha;
    drops.alignMode = ParticleAlign::Stretched;
    drops.proceduralTex = ParticleProcedural::Drop;
    drops.stretchFactor = 0.5f;
    drops.softness = 0.1f;
    drops.receiveLighting = 0.95f;
    total += spawn(worldPos, upDir, drops);

    ParticleSpawnOptions mist{};
    mist.count = int(std::clamp(12.f * scale, 4.f, 40.f));
    mist.speedMin = 0.6f * scale;
    mist.speedMax = 1.8f * scale;
    mist.spread = 55.f;
    mist.lifetimeMin = 0.8f;
    mist.lifetimeMax = 1.7f;
    mist.sizeStart = 0.4f * scale;
    mist.sizeMid = 1.1f * scale;
    mist.sizeEnd = 1.8f * scale;
    mist.colorStart = {0.9f, 0.95f, 1.0f};
    mist.colorMid = {0.85f, 0.92f, 0.98f};
    mist.colorEnd = {0.8f, 0.88f, 0.95f};
    mist.alpha = 0.32f;
    mist.fadeIn = 0.1f;
    mist.fadeOut = 0.6f;
    mist.drag = 1.6f;
    mist.blendMode = ParticleBlend::Alpha;
    mist.proceduralTex = ParticleProcedural::Smoke;
    mist.softness = 0.5f;
    mist.receiveLighting = 0.95f;
    total += spawn(worldPos, upDir, mist);

    ParticleSpawnOptions ring{};
    ring.count = 1;
    ring.lifetimeMin = 0.7f;
    ring.lifetimeMax = 0.7f;
    ring.sizeStart = 0.4f * scale;
    ring.sizeMid = 2.0f * scale;
    ring.sizeEnd = 3.8f * scale;
    ring.colorStart = {0.92f, 0.97f, 1.0f};
    ring.colorMid = {0.82f, 0.92f, 1.0f};
    ring.colorEnd = {0.75f, 0.88f, 0.98f};
    ring.alpha = 0.58f;
    ring.fadeIn = 0.05f;
    ring.fadeOut = 0.7f;
    ring.blendMode = ParticleBlend::Alpha;
    ring.alignMode = ParticleAlign::Horizontal;
    ring.proceduralTex = ParticleProcedural::Ring;
    ring.softness = 0.15f;
    ring.receiveLighting = 0.9f;
    ring.rotStartMin = ring.rotStartMax = 0.f;
    total += spawn(worldPos + glm::dvec3(0.0, 0.04, 0.0), {0.f, 0.f, 0.f}, ring);
    return total;
  }

  ParticleEmitter em{};
  if (!applyParticlePreset(em, effectName))
    return 0;
  if (dir.x != 0.f || dir.z != 0.f || dir.y != 1.f)
    em.direction = upDir;
  em.localOffset *= scale;
  em.shapeSize *= scale;
  em.speedMin *= scale;
  em.speedMax *= scale;
  em.sizeStart *= scale;
  em.sizeMid *= scale;
  em.sizeEnd *= scale;
  em.softness *= scale;
  em.floorY = float(worldPos.y - 0.05);
  int count = em.burstCount > 0
                  ? int(std::clamp(float(em.burstCount) * scale, 1.f, 512.f))
                  : int(std::clamp(em.rate * 0.45f * scale, 8.f, 160.f));
  ParticleEmitterFeed feed{};
  feed.id = 0;
  feed.worldPos = worldPos;
  feed.worldRot = {1, 0, 0, 0};
  feed.emitter = em;
  return emitFromFeed(feed, count, {0.f, 0.f, 0.f}, true);
}

uint32_t ParticleSystem::burst(const ParticleEmitterFeed &feed, int count) {
  int n = count >= 0 ? count : std::max(1, feed.emitter.burstCount);
  return emitFromFeed(feed, n, {0.f, 0.f, 0.f}, true);
}

void ParticleSystem::updateParticles(float frameDt, const ParticleCallbacks &cb,
                                     uint32_t first) {
  uint32_t i = first;
  while (i < activeCount_) {
    Particle &pt = particles_[i];
    const float dt = frameDt + std::min(pt.age, 0.f);
    pt.age += frameDt;
    if (dt <= 0.f) {
      ++i;
      continue;
    }
    if (pt.age >= pt.lifetime) {
      particles_[i] = particles_[--activeCount_];
      continue;
    }

    // Forces: gravity + wind + drag + curl turbulence + radial force
    pt.vel.y += kGravityY * pt.gravityScale * dt;
    if (pt.turbStrength > 1e-4f) {
      const glm::vec3 turb =
          curlNoise3(pt.pos, pt.turbFreq, float(simTime_) * pt.turbSpeed + pt.seed * 6.28f);
      pt.vel += turb * (pt.turbStrength * dt);
    }
    if (std::abs(pt.radialForce) > 1e-4f) {
      const glm::vec3 fromOrigin = pt.pos - pt.origin;
      const float dist = glm::length(fromOrigin);
      if (dist > 1e-4f)
        pt.vel += (fromOrigin / dist) * (pt.radialForce * dt);
    }
    if (pt.drag > 1e-4f) {
      const glm::vec3 relVel = pt.vel - pt.wind;
      pt.vel = pt.wind + relVel * std::exp(-pt.drag * dt);
    } else if (glm::dot(pt.wind, pt.wind) > 1e-6f) {
      pt.vel += pt.wind * dt;
    }

    pt.pos += pt.vel * dt;
    pt.rot += pt.rotSpeed * dt;

    bool killed = false;
    if (pt.floorCollision && pt.pos.y <= pt.floorY) {
      if (pt.killOnHit && pt.proceduralTex == ParticleProcedural::Rain &&
          pt.texIndex == 0 && pt.seed < 0.32f) {
        // Reuse the drop slot for a short ripple without allocating a second emitter.
        pt.proceduralTex = ParticleProcedural::Ring;
        pt.alignMode = ParticleAlign::Horizontal;
        pt.pos.y = pt.floorY + 0.012f;
        pt.vel = pt.wind = glm::vec3(0.f);
        pt.gravityScale = pt.turbStrength = pt.radialForce = 0.f;
        pt.floorCollision = pt.worldCollision = false;
        pt.age = 0.f;
        pt.lifetime = 0.18f + pt.seed * 0.3f;
        pt.sizeStart = 0.018f;
        pt.sizeMid = 0.13f;
        pt.sizeEnd = 0.22f;
        pt.softness = 0.012f;
        pt.fadeOut = 0.85f;
      } else if (pt.killOnHit) {
        killed = true;
      } else {
        pt.pos.y = pt.floorY;
        if (pt.vel.y < 0.f)
          pt.vel.y = -pt.vel.y * pt.bounce;
        const float damp = std::max(0.f, 1.f - pt.friction);
        pt.vel.x *= damp;
        pt.vel.z *= damp;
        if (std::abs(pt.vel.y) < 0.08f)
          pt.vel.y = 0.f;
      }
    }

    if (!killed && pt.worldCollision && cb.collideSphere) {
      const float ageNorm = pt.age / pt.lifetime;
      const float radius = std::max(
          0.02f, evalFloat3(pt.sizeStart, pt.sizeMid, pt.sizeEnd,
                            pt.sizeMidTime, ageNorm) *
                     0.35f);
      const glm::dvec3 worldPos = anchor_ + glm::dvec3(pt.pos);
      const ParticleWorldCollision hit = cb.collideSphere(worldPos, radius);
      if (hit.hit) {
        if (pt.killOnHit) {
          killed = true;
        } else {
          pt.pos = glm::vec3(hit.pushPos - anchor_);
          const glm::vec3 n = safeNormalize(hit.normal, {0.f, 1.f, 0.f});
          const glm::vec3 relV = pt.vel - hit.velocity;
          const float vn = glm::dot(relV, n);
          if (vn < 0.f) {
            const glm::vec3 vt = relV - n * vn;
            pt.vel = hit.velocity + vt * std::max(0.f, 1.f - pt.friction) -
                     n * (vn * pt.bounce);
          }
        }
      }
    }

    if (killed) {
      particles_[i] = particles_[--activeCount_];
      continue;
    }
    ++i;
  }
}

void ParticleSystem::step(float dt,
                          std::span<const ParticleEmitterFeed> emitters,
                          const ParticleCallbacks &cb) {
  const auto t0 = std::chrono::steady_clock::now();
  dt = std::clamp(dt, 0.f, 0.1f);
  if (dt <= 0.f)
    return;
  simTime_ += double(dt);

  uint32_t activeEmitters = 0;
  for (const auto &feed : emitters) {
    const auto &em = feed.emitter;
    if (!em.enabled)
      continue;
    ++activeEmitters;
    auto &st = emitterStates_[feed.id];
    if (!st.initialized) {
      st.playing = em.playOnAwake;
      st.initialized = true;
    }
    // Prewarm once on first active step so fire/smoke/rain look full immediately.
    if (em.prewarm && !st.prewarmed && st.playing) {
      st.prewarmed = true;
      const float warmTime = std::min(3.0f, std::max(em.lifetimeMax, 0.5f));
      const int steps = std::clamp(int(std::ceil(warmTime / 0.05f)), 1, 60);
      const float subDt = warmTime / float(steps);
      // Advance only this emitter's appended range, leaving the shared clock intact.
      const uint32_t first = activeCount_;
      const double now = simTime_;
      for (int s = 0; s < steps; ++s) {
        simTime_ = now - dt - double(steps - 1 - s) * subDt;
        st.accum += double(em.rate) * subDt;
        const int toEmit = int(std::floor(st.accum));
        st.accum -= toEmit;
        if (toEmit > 0)
          emitFromFeed(feed, toEmit, {}, false, subDt, st.accum);
        updateParticles(subDt, {}, first);
      }
      simTime_ = now;
      st.elapsed += warmTime;
    }

    const glm::vec3 originDelta =
        st.hasLastPos ? glm::vec3(feed.worldPos - st.lastPos) : glm::vec3(0.f);
    // Optional local-space following: shift existing particles owned by this emitter.
    if (!em.worldSpace && st.hasLastPos &&
        glm::dot(originDelta, originDelta) > 1e-10f) {
      for (uint32_t i = 0; i < activeCount_; ++i) {
        if (particles_[i].owner == feed.id) {
          particles_[i].pos += originDelta;
          particles_[i].origin += originDelta;
        }
      }
    }
    st.lastPos = feed.worldPos;
    st.hasLastPos = true;

    if (!st.playing)
      continue;
    st.elapsed += double(dt);
    if (st.elapsed < double(em.delay))
      continue;
    const double activeTime = st.elapsed - double(em.delay);
    if (!em.loop && em.duration > 0.f && activeTime > double(em.duration)) {
      st.playing = false;
      continue;
    }

    if (em.rate > 0.f) {
      st.accum += double(em.rate) * double(dt);
      int n = int(std::floor(st.accum));
      if (n > 0) {
        st.accum -= double(n);
        emitFromFeed(feed, n, originDelta, false, dt, st.accum);
      }
    }
    if (em.burstCount > 0) {
      if (!st.firstBurstDone) {
        st.firstBurstDone = true;
        st.burstTimer = 0.0;
        emitFromFeed(feed, em.burstCount, {0.f, 0.f, 0.f}, false);
      } else if (em.burstInterval > 0.01f) {
        st.burstTimer += double(dt);
        if (st.burstTimer >= double(em.burstInterval)) {
          st.burstTimer = std::fmod(st.burstTimer, double(em.burstInterval));
          emitFromFeed(feed, em.burstCount, {0.f, 0.f, 0.f}, false);
        }
      }
    }
  }

  updateParticles(dt, cb);

  stats_.count = activeCount_;
  stats_.emitters = activeEmitters;
  stats_.stepMs =
      std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0)
          .count();
}

ParticleBuildResult ParticleSystem::buildInstances(const glm::dvec3 &camPos) const {
  alphaSort_.clear();
  addIndices_.clear();
  distIndices_.clear();
  instances_.clear();

  const glm::vec3 anchorRelCam = glm::vec3(anchor_ - camPos);
  for (uint32_t i = 0; i < activeCount_; ++i) {
    const Particle &pt = particles_[i];
    if (pt.blendMode == ParticleBlend::Additive) {
      addIndices_.push_back(i);
    } else if (pt.blendMode == ParticleBlend::Distort) {
      distIndices_.push_back(i);
    } else {
      const glm::vec3 rel = pt.pos + anchorRelCam;
      alphaSort_.push_back({i, glm::dot(rel, rel)});
    }
  }

  // Sort Alpha particles back-to-front so smoke & dust layer smoothly without popping.
  std::sort(alphaSort_.begin(), alphaSort_.end(),
            [](const SortItem &a, const SortItem &b) {
              return a.dist2 > b.dist2;
            });

  instances_.reserve(activeCount_);
  auto pushInst = [&](uint32_t idx) {
    const Particle &pt = particles_[idx];
    const float ageNorm = std::clamp(pt.age / std::max(pt.lifetime, 1e-4f), 0.f, 1.f);
    const glm::vec3 col =
        evalColor3(pt.colorStart, pt.colorMid, pt.colorEnd, pt.colorMidTime, ageNorm);
    const float sz =
        evalFloat3(pt.sizeStart, pt.sizeMid, pt.sizeEnd, pt.sizeMidTime, ageNorm);
    float fade = 1.f;
    if (pt.fadeIn > 1e-4f && ageNorm < pt.fadeIn)
      fade *= ageNorm / pt.fadeIn;
    if (pt.fadeOut > 1e-4f && ageNorm > 1.f - pt.fadeOut)
      fade *= (1.f - ageNorm) / pt.fadeOut;
    fade = std::clamp(fade, 0.f, 1.f);
    const float finalAlpha = std::clamp(pt.alpha * fade, 0.f, 1.f);

    ParticleInstance inst{};
    inst.posSize = glm::vec4(pt.pos + anchorRelCam, sz);
    inst.velRot = glm::vec4(pt.vel, pt.rot);
    inst.colorAlpha = glm::vec4(col * pt.hdrIntensity, finalAlpha);
    inst.params = glm::vec4(
        ageNorm, pt.softness, pt.stretchFactor,
        pt.blendMode == ParticleBlend::Distort ? pt.distortionStrength
                                               : pt.receiveLighting);
    const uint32_t packed0 =
        (uint32_t(pt.blendMode) & 0xFu) |
        ((uint32_t(pt.alignMode) & 0xFu) << 4u) |
        ((uint32_t(pt.proceduralTex) & 0xFFu) << 8u) |
        ((uint32_t(pt.texIndex) & 0xFFFFu) << 16u);
    const uint32_t packed1 =
        (uint32_t(pt.flipbookCols) & 0xFFFFu) |
        ((uint32_t(pt.flipbookRows) & 0xFFFFu) << 16u);
    inst.meta = glm::uvec4(packed0, packed1, floatBits(pt.seed), 0u);
    instances_.push_back(inst);
  };

  for (const auto &it : alphaSort_)
    pushInst(it.index);
  for (uint32_t idx : addIndices_)
    pushInst(idx);
  for (uint32_t idx : distIndices_)
    pushInst(idx);

  const uint32_t aCount = uint32_t(alphaSort_.size());
  const uint32_t addCount = uint32_t(addIndices_.size());
  const uint32_t dCount = uint32_t(distIndices_.size());
  stats_.alphaCount = aCount;
  stats_.additiveCount = addCount;
  stats_.distortCount = dCount;

  return {instances_, texturePaths_, aCount, addCount, dCount};
}

} // namespace fr
