#pragma once
#include "Animation.hpp"
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace fr {
struct Vertex {
  glm::vec3 position, normal, color{1};
  glm::vec2 uv{};
  glm::vec4 tangent{};
  glm::u16vec4 joints{};
  glm::u16vec4 weights{};
  glm::u16vec4 joints1{}, weights1{};
  glm::vec2 uv1{};
};
struct Camera {
  glm::dvec3 position{};
  glm::quat rotation{1, 0, 0, 0};
  float verticalFov = 65, nearPlane = 0.02f;
  bool orthographic = false;
  float orthoSize = 10.f;   // vertical half-height in meters (total height = 2 * orthoSize)
  float orthoDepth = 1000.f; // finite Reverse-Z depth span for orthographic cameras
};
// Shared Reverse-Z perspective matrix (Vulkan depth [0..1], z=-zNear -> 1, z=-zFar -> 0).
inline glm::mat4 reverseZPerspective(float fovRad, float aspect, float zNear,
                                     float zFar) {
  const float f = 1.f / std::tan(fovRad * 0.5f);
  glm::mat4 p(0.f);
  p[0][0] = f / std::max(aspect, 1e-4f);
  p[1][1] = -f;
  const float span = std::max(zFar - zNear, 1e-4f);
  p[2][2] = zNear / span;
  p[2][3] = -1.f;
  p[3][2] = (zNear * zFar) / span;
  return p;
}
// Shared Reverse-Z orthographic matrix (Vulkan depth [0..1], z=-zNear -> 1, z=-zFar -> 0).
inline glm::mat4 reverseZOrtho(float halfW, float halfH, float zNear,
                               float zFar) {
  glm::mat4 p(0.f);
  p[0][0] = 1.f / std::max(halfW, 1e-4f);
  p[1][1] = -1.f / std::max(halfH, 1e-4f);
  const float invSpan = 1.f / std::max(zFar - zNear, 1e-4f);
  p[2][2] = invSpan;
  p[3][2] = zFar * invSpan;
  p[3][3] = 1.f;
  return p;
}
inline glm::mat4 cameraProjection(const Camera &cam, float aspect) {
  const float safeAspect = std::max(std::isfinite(aspect) ? aspect : 1.f, 1e-4f);
  if (cam.orthographic) {
    const float halfH =
        std::max(std::isfinite(cam.orthoSize) ? cam.orthoSize : 10.f, 0.01f);
    const float halfW = halfH * safeAspect;
    const float zNear = std::isfinite(cam.nearPlane) ? cam.nearPlane : 0.02f;
    const float depthSpan =
        std::max(std::isfinite(cam.orthoDepth) ? cam.orthoDepth : 1000.f, 1.f);
    return reverseZOrtho(halfW, halfH, zNear, zNear + depthSpan);
  }
  const float fov =
      std::clamp(std::isfinite(cam.verticalFov) ? cam.verticalFov : 65.f, 1.f, 170.f);
  const float ty = std::tan(glm::radians(fov) * 0.5f);
  const float tx = std::max(ty * safeAspect, 1e-5f);
  glm::mat4 p(0.f);
  p[0][0] = 1.f / tx;
  p[1][1] = -1.f / std::max(ty, 1e-5f);
  p[2][3] = -1.f;
  p[3][2] = std::max(std::isfinite(cam.nearPlane) ? cam.nearPlane : 0.02f, 1e-4f);
  return p;
}
inline glm::dmat4 cameraProjectionD(const Camera &cam, double aspect) {
  const double safeAspect = std::max(std::isfinite(aspect) ? aspect : 1.0, 1e-6);
  if (cam.orthographic) {
    const double halfH =
        std::max(std::isfinite(cam.orthoSize) ? double(cam.orthoSize) : 10.0, 0.01);
    const double halfW = halfH * safeAspect;
    const double zNear = std::isfinite(cam.nearPlane) ? double(cam.nearPlane) : 0.02;
    const double depthSpan =
        std::max(std::isfinite(cam.orthoDepth) ? double(cam.orthoDepth) : 1000.0, 1.0);
    const double zFar = zNear + depthSpan;
    glm::dmat4 p(0.0);
    p[0][0] = 1.0 / halfW;
    p[1][1] = -1.0 / halfH;
    const double invSpan = 1.0 / (zFar - zNear);
    p[2][2] = invSpan;
    p[3][2] = zFar * invSpan;
    p[3][3] = 1.0;
    return p;
  }
  const double fov =
      std::clamp(std::isfinite(cam.verticalFov) ? double(cam.verticalFov) : 65.0, 1.0, 170.0);
  const double ty = std::tan(glm::radians(fov) * 0.5);
  const double tx = std::max(ty * safeAspect, 1e-7);
  glm::dmat4 p(0.0);
  p[0][0] = 1.0 / tx;
  p[1][1] = -1.0 / std::max(ty, 1e-7);
  p[2][3] = -1.0;
  p[3][2] = std::max(std::isfinite(cam.nearPlane) ? double(cam.nearPlane) : 0.02, 1e-5);
  return p;
}
inline glm::mat4 cameraViewMatrix(const Camera &cam) {
  return glm::mat4_cast(glm::conjugate(glm::normalize(cam.rotation)));
}
inline glm::dmat4 cameraViewMatrixD(const Camera &cam) {
  return glm::mat4_cast(glm::conjugate(glm::dquat(glm::normalize(cam.rotation))));
}
struct RenderTargetHandle {
  uint64_t id = 0;
  uint32_t width = 0, height = 0;
  uint64_t uiTextureId = 0;
  explicit operator bool() const { return id != 0; }
};
struct CameraView {
  Camera camera;
  int x = 0, y = 0;
  uint32_t width = 0, height = 0;
  bool clearDepth = true;
};
using Mesh = uint64_t;
struct Lod {
  float distance;
  Mesh mesh;
};
struct Image {
  uint32_t width, height;
  std::vector<uint8_t> rgba;
};
using Texture = std::shared_ptr<const Image>;
enum class AlphaMode : int { Opaque = 0, Mask = 1, Blend = 2 };
struct Material {
  glm::vec3 baseColor{1}, emission{};
  float metallic = 0, roughness = .8f, normalScale = 1, occlusionStrength = 1;
  float opacity = 1.f;
  AlphaMode alphaMode = AlphaMode::Opaque;
  float alphaCutoff = 0.5f;
  bool doubleSided = false;
  glm::vec2 uvScale{1.f}, uvOffset{0.f};
  Texture albedo, metalRough, normal, occlusion, emissive, detailNormal;
  float detailTiling = 1.f, detailStrength = 0.f, detailFadeDistance = 0.f;
  float detailNormalAttenuation = 0.f, detailRoughness = 0.f, detailAlbedo = 0.f;
  uint32_t uv1Mask = 0; // albedo, metal/rough, normal, occlusion, emissive
  float sss = 0.f; // Subsurface scattering / warm skin wrap (0 = off, 1 = full)
};
struct MaterialOverride {
  int slot = -1; // -1 = all submeshes, >= 0 = specific submesh index
  bool enabled = true;
  bool hasBaseColor = false;
  glm::vec3 baseColor{1.f};
  bool hasOpacity = false;
  float opacity = 1.f;
  bool hasEmission = false;
  glm::vec3 emission{0.f};
  bool hasMetallic = false;
  float metallic = 0.f;
  bool hasRoughness = false;
  float roughness = 0.8f;
  bool hasNormalScale = false;
  float normalScale = 1.f;
  bool hasOcclusionStrength = false;
  float occlusionStrength = 1.f;
  bool hasAlphaMode = false;
  AlphaMode alphaMode = AlphaMode::Opaque;
  bool hasAlphaCutoff = false;
  float alphaCutoff = 0.5f;
  bool hasDoubleSided = false;
  bool doubleSided = false;
  bool hasUvScale = false;
  glm::vec2 uvScale{1.f};
  bool hasUvOffset = false;
  glm::vec2 uvOffset{0.f};
  bool hasDetailTiling = false;
  float detailTiling = 1.f;
  bool hasDetailStrength = false;
  float detailStrength = 0.f;
  bool hasDetailFadeDistance = false;
  float detailFadeDistance = 0.f;
  bool hasDetailNormalAttenuation = false;
  float detailNormalAttenuation = 0.f;
  bool hasDetailRoughness = false;
  float detailRoughness = 0.f;
  bool hasDetailAlbedo = false;
  float detailAlbedo = 0.f;
  bool hasSss = false;
  float sss = 0.f;
  std::string albedoPath, normalPath, metalRoughPath, occlusionPath,
      emissivePath, detailNormalPath;
  Texture albedoTex, normalTex, metalRoughTex, occlusionTex, emissiveTex,
      detailNormalTex;
  std::vector<MaterialOverride> slots; // Optional per-submesh overrides.
  bool hasLocalOverride() const {
    return hasBaseColor || hasOpacity || hasEmission || hasMetallic ||
           hasRoughness || hasNormalScale || hasOcclusionStrength ||
           hasAlphaMode || hasAlphaCutoff || hasDoubleSided || hasUvScale ||
           hasUvOffset || hasDetailTiling || hasDetailStrength ||
           hasDetailFadeDistance || hasDetailNormalAttenuation ||
           hasDetailRoughness || hasDetailAlbedo || hasSss || !albedoPath.empty() ||
           !normalPath.empty() || !metalRoughPath.empty() ||
           !occlusionPath.empty() || !emissivePath.empty() ||
           !detailNormalPath.empty() || albedoTex || normalTex ||
           metalRoughTex || occlusionTex || emissiveTex || detailNormalTex;
  }
  bool hasAnyOverride() const {
    if (hasLocalOverride())
      return true;
    for (const auto &s : slots)
      if (s.enabled && s.hasLocalOverride())
        return true;
    return false;
  }
  bool hasAnyTexture() const {
    return albedoTex || normalTex || metalRoughTex || occlusionTex ||
           emissiveTex || detailNormalTex;
  }
  const MaterialOverride *forSlot(int submeshIndex) const {
    if (!enabled)
      return nullptr;
    for (const auto &s : slots)
      if (s.enabled && s.slot == submeshIndex && s.hasLocalOverride())
        return &s;
    if ((slot < 0 || slot == submeshIndex) && hasLocalOverride())
      return this;
    return nullptr;
  }
};
enum class LightType : int { Point = 0, Spot = 1 };
struct PointLight {
  glm::dvec3 position{};
  glm::vec3 intensity{1.f};
  float range = 12.f;
  LightType type = LightType::Point;
  glm::vec3 direction{0.f, 0.f, -1.f};
  float innerConeCos = 0.9063f; // cos(25 deg)
  float outerConeCos = 0.7660f; // cos(40 deg)
  bool castShadows = false;
};
enum class ToneMap : int {
  ACES = 0,
  AgX = 1,
  Filmic = 2,
  Reinhard = 3,
  Linear = 4
};
enum class GroundStyle : int {
  Concrete = 0,
  WetAsphalt = 1,
  GlossyTile = 2,
  ClassicGrid = 3,
  Horizon = 4
};
struct Environment {
  glm::vec3 skyColor{.027f, .25f, .68f};
  glm::vec3 zenithColor{.016f, .11f, .44f};
  glm::vec3 horizonColor{.64f, .83f, .98f};
  glm::vec3 sunColor{1.f, .94f, .85f};
  glm::vec3 groundColor{.14f, .16f, .18f};
  GroundStyle groundStyle = GroundStyle::Concrete;
  float groundRoughness = .58f, groundWetness = .35f, gridOpacity = .45f;
  float cloudCoverage = .52f, cloudSpeed = .02f, cloudScale = 1.f;
  float cloudAltitude = 1.f, cloudThickness = 1.f, cloudWindAngle = 0.f;
  glm::vec3 cloudColor{1.f, .98f, .95f};
  float cloudGlow = 0.f;
  float sunSize = 1.f, sunGlow = 1.f, horizonSharpness = 1.f;
  float mountains = 1.f, mountainDetail = 1.f;
  glm::vec3 mountainColor{.22f, .34f, .48f};
  float skyAmbient = 1.f;
  // Composable cosmic sky layers (all 0 = off, zero hardcoding)
  float starsDensity = 0.f, starsBrightness = 1.f, starsSize = 1.f,
        starsTwinkle = 1.f;
  float milkyWayIntensity = 0.f;
  float nebulaIntensity = 0.f;
  glm::vec3 nebulaColorA{.18f, .42f, .95f}, nebulaColorB{.85f, .22f, .68f};
  float auroraIntensity = 0.f, auroraSpeed = .18f, auroraHeight = 1.f,
        auroraFold = 1.f;
  glm::vec3 auroraColorA{.08f, 1.f, .52f}, auroraColorB{.52f, .18f, 1.f};
  float lightningIntensity = 0.f, shootingStars = 0.f;
  // Secondary celestial body (2nd sun, moon, blood moon, ringed gas giant)
  bool body2Enabled = false;
  float body2Azimuth = -148.f, body2Elevation = 22.f, body2Size = .9f;
  float body2Glow = .8f, body2Crater = 0.f, body2Ring = 0.f;
  glm::vec3 body2Color{1.f, .76f, .48f};
  glm::vec3 fogColor{.64f, .83f, .98f};
  float fogDensity = 0.f, fogHeight = 25.f, fogStart = 12.f;
  bool bloom = false;
  float bloomThreshold = 1.15f, bloomIntensity = .22f, bloomScatter = .72f;
  ToneMap toneMap = ToneMap::ACES;
  float contrast = 1.f, saturation = 1.f, temperature = 0.f, tint = 0.f,
        gamma = 1.f;
  glm::vec3 lift{0.f}, gain{1.f};
  // Lens flare / cinema optics
  float lensFlare = 0.f, lensGhosts = 1.f, lensStreak = 1.f;
  // Motion blur (depth-reprojected camera velocity)
  float motionBlur = 0.f, motionBlurMax = .04f;
  // Eye adaptation / auto-exposure (GPU log-luminance)
  bool autoExposure = false;
  float adaptKey = .18f, adaptMin = .35f, adaptMax = 2.8f;
  float adaptSpeedUp = 3.f, adaptSpeedDown = 1.2f;
  // Lens / film / cinema post effects
  float godRays = 0.f, godRaysDecay = .94f;
  float vignette = 0.f, vignetteSoftness = 1.f;
  glm::vec3 vignetteColor{0.f};
  float grain = 0.f, chromaticAberration = 0.f, sharpen = 0.f;
  bool msaa4x = true;
  bool fxaa = false;
  float scanlines = 0.f;
  float dofFocus = 18.f, dofBlur = 0.f;
  glm::vec3 shadowTint{1.f}, highlightTint{1.f};
  float splitBalance = 0.f;
  float emissiveBoost = 1.f;
  // Cascaded shadow maps (GTX 1050 friendly defaults: 3x 1024^2 D32 = ~12 MiB)
  int shadowCascades = 3;
  int shadowResolution = 2048;
  float shadowSplitLambda = 0.65f;
  // Procedural IBL (environment cubemap + irradiance + prefilter + BRDF LUT, < 0.6 MiB)
  float iblIntensity = 1.f;
  // Half-res GTAO contact darkening (aoEnabled=false or aoIntensity=0 skips pass completely)
  bool aoEnabled = false;
  float aoIntensity = 0.75f;
  float aoRadius = 0.6f;
  float aoPower = 1.25f;
};
struct Lighting {
  glm::vec3 toSun{.4, .8, .5}, sun{4.5, 4.2, 3.8}, sky{.22, .26, .34},
      ground{.08, .06, .05};
  float exposure = 1, shadowRadius = 0;
  std::vector<PointLight> points;
};
// 3D irradiance / sky-visibility probe volume (RGBA16F on GPU).
// rgb = 1-bounce indirect diffuse irradiance (linear HDR), a = skyVisibility [0..1].
struct ProbeVolumeData {
  bool enabled = false;
  glm::dvec3 center{};
  glm::vec3 size{1.f};
  glm::ivec3 dims{0};
  float bounceStrength = 1.f;
  std::vector<glm::vec4> texels;
  // Optional DDGI directional depth moments: dims.x*dims.y*dims.z * depthOctRes^2.
  // Each texel stores (meanDist, meanDist^2) in meters; meanDist < 0 marks an invalid probe.
  int depthOctRes = 0;
  std::vector<glm::vec2> depthMoments;
};
struct MorphData {
  struct Delta { glm::vec3 position{}, normal{}, tangent{}; };
  struct Clip {
    float length = 0;
    std::vector<Rig::Track> weights;
  };
  std::vector<std::vector<Delta>> targets;
  std::vector<float> defaults;
  std::vector<std::string> names;
  std::unordered_map<std::string, unsigned> indexByName;
  std::unordered_map<std::string,Clip> clips;
  std::vector<float> sample(const Animator *) const;
};
struct MeshData {
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
  std::shared_ptr<const Material> material{};
  std::shared_ptr<const Skin> skin;
  std::shared_ptr<const MorphData> morph;
};
struct PrecompressedTextures;
struct PreparedAsset {
  std::vector<MeshData> parts;
  std::shared_ptr<PrecompressedTextures> textures;
};
// Worker-safe: hashes and loads disk cache or compresses BC1-BC7 mip chains
// for every unique Texture in `parts`. Checks `cancel` between textures.
std::shared_ptr<PrecompressedTextures>
precompressAssetTextures(const std::vector<MeshData> &parts,
                         const std::atomic<bool> *cancel = nullptr);
// Worker-safe: decodes glTF and optionally precompresses textures for upload.
PreparedAsset loadPreparedAsset(const std::filesystem::path &path,
                                bool compressTextures,
                                const std::atomic<bool> *cancel = nullptr);
std::vector<MeshData> loadGltf(const std::filesystem::path &);
Texture loadTexture(const std::filesystem::path &);
struct Decal {
  std::string texturePath;
  std::string normalPath;
  glm::vec3 color{1.f};
  float opacity = 1.f;
  float roughness = 0.7f;
  float normalStrength = 0.f;
  glm::vec3 size{1.f};
  float fadeDistance = 40.f;
  int layer = 0;
  bool enabled = true;
  Texture albedoTex;
  Texture normalTex;
};
struct DecalDraw {
  glm::dvec3 position{};
  glm::quat rotation{1, 0, 0, 0};
  glm::vec3 size{1.f};
  glm::vec3 color{1.f};
  float opacity = 1.f;
  float roughness = 0.7f;
  float normalStrength = 0.f;
  float fadeDistance = 40.f;
  int layer = 0;
  Texture albedoTex;
  Texture normalTex;
};
struct WaterSurface {
  bool enabled = true;
  glm::vec2 size{40.f, 40.f}; // world meters, X/Z extent
  float waveAmplitude = 0.14f;
  float waveLength = 6.5f;
  float waveSpeed = 1.0f;
  float waveSteepness = 0.45f;
  glm::vec2 windDir{0.8f, 0.6f};
  glm::vec3 shallowColor{0.14f, 0.56f, 0.58f};
  glm::vec3 deepColor{0.02f, 0.14f, 0.28f};
  float depthAbsorption = 0.75f;
  float foamDistance = 0.65f;
  float foamStrength = 0.85f;
  float refractionStrength = 0.035f;
  float reflectivity = 0.85f;
  float roughness = 0.06f;
  float buoyancy = 1.0f;
  float drag = 2.2f;
  glm::vec2 flowDir{0.f, 0.f};
  float flowSpeed = 0.f;
  bool ripplesEnabled = true;
  float rippleRadius = 18.f;
  float rippleStrength = 1.0f;
  float dyeDecay = 0.025f; // Exponential decay rate (1/s) for mixed liquid dye
};
struct WaterDraw {
  uint64_t id = 0; // Stable owner key (entity or object hash) for ripple/dye texture caching
  glm::dvec3 position{};
  WaterSurface surface;
  double time = 0.0;
  // Optional borrowed ripple heightfield (valid until Engine::render returns).
  const float *rippleHeights = nullptr;
  uint32_t rippleRes = 0;
  uint64_t rippleVersion = 0;
  bool rippleActive = false;
  glm::dvec2 rippleCenter{};
  float rippleWorldSize = 36.f;
  // Optional borrowed premultiplied RGBA dye grid (valid until Engine::render returns).
  const glm::vec4 *dyeRgba = nullptr;
  uint32_t dyeRes = 0;
  uint64_t dyeVersion = 0;
  bool dyeActive = false;
  glm::dvec2 dyeCenter{};
  float dyeWorldSize = 40.f;
};
struct FluidEmitter {
  bool enabled = true;
  float rate = 120.f;          // particles/sec (0..2000)
  float speed = 4.5f;          // m/s (0..40)
  float spread = 6.0f;         // cone half-angle degrees (0..85)
  float radius = 0.03f;        // nozzle radius m
  float particleRadius = 0.065f; // m (0.02..0.35)
  float density = 1000.0f;     // kg/m^3 (100..4000)
  float viscosity = 0.08f;     // 0..1
  glm::vec3 color{0.25f, 0.72f, 0.95f};
  float opacity = 0.75f;       // 0..1
  float lifetime = 6.0f;       // seconds (0.2..60)
  float gravityScale = 1.0f;
  float dyeStrength = 0.65f;   // 0..2
  float splashStrength = 0.65f; // 0..2
  int mode = 0;                // 0=Stream, 1=Spray, 2=Rain, 3=Burst
  glm::vec3 localOffset{0.f, 0.f, 0.f};
  glm::vec3 direction{0.f, 0.f, 1.f};
  int maxParticles = 1500;     // 10..4096
};
// Compact GPU instance pod (48 bytes) for velocity-aligned glossy liquid impostors.
struct FluidInstance {
  glm::vec4 posRadius;    // xyz = camera-relative world pos, w = sphere radius (m)
  // xyz = world velocity (m/s). w = normalized life [0..1] for drops,
  // -1 for film, or 1 + axial sample spacing (m) for a continuous jet.
  glm::vec4 velLife;
  glm::vec4 colorOpacity; // rgb = linear liquid color, w = opacity [0..1]
};
enum class ParticleShape : int {
  Point = 0,
  Sphere = 1,
  Box = 2,
  Cone = 3,
  Circle = 4,
  MeshSurface = 5
};
enum class ParticleBlend : int {
  Alpha = 0,
  Additive = 1,
  Distort = 2
};
enum class ParticleAlign : int {
  Billboard = 0,
  Stretched = 1,
  Horizontal = 2
};
enum class ParticleProcedural : int {
  SoftCircle = 0,
  Smoke = 1,
  Spark = 2,
  Ring = 3,
  Flame = 4,
  Drop = 5,
  HeatNoise = 6,
  Rain = 7,
  Snow = 8,
  Leaf = 9,
  Bubble = 10,
  Star = 11,
  Confetti = 12
};
struct ParticleEmitter {
  // Playback
  bool enabled = true;
  bool playOnAwake = true;
  bool loop = true;
  bool prewarm = false;
  bool worldSpace = true;
  float duration = 5.0f;
  int maxParticles = 512;

  // Shape
  ParticleShape shape = ParticleShape::Cone;
  glm::vec3 shapeSize{0.25f, 0.25f, 0.25f};
  glm::vec3 localOffset{0.f, 0.f, 0.f};
  glm::vec3 direction{0.f, 1.f, 0.f};
  bool emitFromEdge = false;

  // Spawn
  float rate = 40.f;
  int burstCount = 0;
  float burstInterval = 0.f;
  float delay = 0.f;

  // Motion
  float speedMin = 1.0f;
  float speedMax = 3.0f;
  float spread = 18.f;
  float gravityScale = 0.f;
  float drag = 0.5f;
  glm::vec3 wind{0.f, 0.f, 0.f};
  float turbulenceStrength = 0.5f;
  float turbulenceFreq = 0.6f;
  float turbulenceSpeed = 0.8f;
  float radialForce = 0.f;

  // Collision
  bool floorCollision = false;
  float floorY = 0.f;
  float bounce = 0.35f;
  float friction = 0.3f;
  bool killOnHit = false;
  bool worldCollision = false;

  // Visuals
  ParticleBlend blendMode = ParticleBlend::Alpha;
  ParticleAlign alignMode = ParticleAlign::Billboard;
  ParticleProcedural proceduralTex = ParticleProcedural::Smoke;
  std::string texture;
  int flipbookCols = 1;
  int flipbookRows = 1;
  float softness = 0.35f;
  float receiveLighting = 0.85f;
  float stretchFactor = 0.4f;
  float hdrIntensity = 1.0f;
  float distortionStrength = 0.015f;

  // Over-lifetime curves
  glm::vec3 colorStart{1.0f, 1.0f, 1.0f};
  glm::vec3 colorMid{0.8f, 0.8f, 0.8f};
  glm::vec3 colorEnd{0.4f, 0.4f, 0.4f};
  float colorMidTime = 0.5f;
  float alpha = 0.85f;
  float fadeIn = 0.12f;
  float fadeOut = 0.35f;
  float sizeStart = 0.3f;
  float sizeMid = 0.6f;
  float sizeEnd = 0.9f;
  float sizeMidTime = 0.5f;
  float rotStartMin = 0.f;
  float rotStartMax = 360.f;
  float rotSpeedMin = -25.f;
  float rotSpeedMax = 25.f;
  float lifetimeMin = 1.0f;
  float lifetimeMax = 2.0f;

  // MeshSurface emission (used when shape == ParticleShape::MeshSurface)
  int surfaceFilter = 0;             // 0=All, 1=AlphaMask (Leaves), 2=Opaque (Branches/Trunk)
  std::string targetEntity;          // Optional entity GUID/name (empty = self or auto-scan scene)
  float surfaceOffset = 0.02f;       // Offset along triangle normal (m)
  bool inheritSurfaceNormal = false; // Bias launch velocity along outward triangle normal
  float ignitionSpreadSpeed = 0.0f;  // >0 m/s: expanding ignition radius from origin over time
  float ignitionRadius = 0.0f;       // Initial ignition radius (m) when spread speed > 0
};
// Compact GPU instance pod (80 bytes, std430-aligned) shared by CPU sim and future GPU compute sim.
struct ParticleInstance {
  glm::vec4 posSize;    // xyz = camera-relative world pos, w = size (m)
  glm::vec4 velRot;     // xyz = world velocity (m/s), w = roll rotation (rad)
  glm::vec4 colorAlpha; // rgb = linear RGB * hdrIntensity, w = alpha [0..1]
  glm::vec4 params;     // x = ageNorm [0..1], y = softness (m), z = stretchFactor, w = receiveLighting (Alpha) or distortionStrength (Distort)
  glm::uvec4 meta;      // x = blend|(align<<4)|(proc<<8)|(texIdx<<16), y = cols|(rows<<16), z = floatBitsToUint(seed), w = reserved (0)
};
static_assert(sizeof(ParticleInstance) == 80, "ParticleInstance must stay 80B std430 aligned");
struct ParticleRenderBatch {
  uint32_t first = 0;
  uint32_t count = 0;
  ParticleBlend blend = ParticleBlend::Alpha;
  uint16_t textureIndex = 0; // 0 = procedural, 1..N = textures[index-1]
};
// Universal GPU procedural mesh deformer (works on ANY static or rigged mesh).
// Angles stored in radians on GPU; Lua API accepts degrees.
struct ProceduralDeform {
  bool enabled = false;
  float weight = 1.f;          // 0..1 global blend
  float squash = 0.f;          // Volume-preserving Y stretch (>0 tall/thin, <0 flat/wide)
  float bendAngle = 0.f;       // Bend arc angle in radians
  float bendDir = 0.f;         // Bend azimuth in XZ plane (radians around Y)
  float twistAngle = 0.f;      // Twist around local Y (radians, proportional to height)
  float taper = 0.f;           // Linear X/Z scale change from bottom to top
  float waveAmp = 0.f;         // Sinusoidal sway amplitude (meters)
  float waveFreq = 1.f;        // Spatial wave cycles over mesh height
  float wavePhase = 0.f;       // Animated wave phase (radians)
  glm::vec3 waveDir{1.f, 0.f, 0.f}; // Sway direction in local space
  glm::vec3 jelly{};           // Instant shear (XZ) and vertical squash (Y)
  float jellyWobble = 0.f;     // Secondary ripple wobble amplitude
  float jellyFreq = 8.f;       // Spatial ripple frequency
  float jellyPhase = 0.f;      // Animated ripple phase (radians)
  float minY = 0.f, maxY = 0.f; // Bounds override; auto-filled from mesh AABB if maxY <= minY

  bool isActive() const {
    if (!enabled || weight <= 1e-5f)
      return false;
    return std::abs(squash) > 1e-5f ||
           std::abs(bendAngle) > 1e-5f ||
           std::abs(twistAngle) > 1e-5f ||
           std::abs(taper) > 1e-5f ||
           std::abs(waveAmp) > 1e-5f ||
           glm::dot(jelly, jelly) > 1e-8f ||
           std::abs(jellyWobble) > 1e-5f;
  }
};
struct Draw {
  Mesh mesh;
  glm::dvec3 position{};
  glm::quat rotation{1, 0, 0, 0};
  glm::vec3 scale{1.f};
  std::span<const Lod> lods{};
  bool occluder = false;
  const Animator *animator = nullptr; // Borrowed until render returns.
  // Optional precomputed joint palette (global[j] * inverseBind[j]) produced
  // by AnimationSystem on CPU so poses are never recomputed per mesh or shadow pass.
  std::span<const glm::mat4> skinPalette{};
  const Skin *paletteSkin = nullptr; // Exact Skin identity guard (never match by count alone).
  const MaterialOverride *materialOverride = nullptr; // Borrowed until render returns.
  const ProceduralDeform *deform = nullptr; // Borrowed until render returns (zero cost when null/inactive).
};
struct Config {
  int width = 1280, height = 720;
  bool vsync = true, validation = false;
  bool hidden = false;
};
enum class WindowMode : int {
  Windowed = 0,
  Borderless = 1,
  Fullscreen = 2
};
struct VideoMode {
  int width = 0, height = 0, refresh = 0;
};
struct GpuTextureHandle {
  uint64_t id = 0;
  void *imageView = nullptr;
  void *sampler = nullptr;
  uint32_t width = 0, height = 0;
};
struct PassTimings {
  double shadowMs = 0, opaqueMs = 0, skyMs = 0, aoMs = 0, waterMs = 0,
         fluidMs = 0, particlesMs = 0, shaftsMs = 0, bloomMs = 0, postMs = 0,
         groundMs = 0;
};
struct Frame {
  unsigned visible = 0, occluded = 0, batches = 0, indirectCalls = 0,
           lodSwitches = 0;
  double cpuMs = 0, cpuWaitMs = 0, gpuMs = 0;
  PassTimings passes{};
  uint64_t geometryBytes = 0;
  bool presented = false;
  glm::u8vec4 centerPixel{};
};
class Engine {
  friend class Editor;

  struct Impl;
  std::unique_ptr<Impl> p;

public:
  struct MemoryStats {
    uint64_t used = 0, budget = 0, allocated = 0;
  };
  explicit Engine(Config config = {});
  ~Engine();
  std::string gpu() const;
  std::string presentMode() const;
  bool vsync() const;
  void setVsync(bool enabled);
  std::pair<uint32_t, uint32_t> extent() const;
  void setViewport(int x, int y, uint32_t w, uint32_t h);
  MemoryStats memoryStats() const;
  void *nativeWindow() const;
  void setCapture(std::vector<uint8_t> *target);
  void waitIdle();
  bool poll(bool quitOnEscape = true);
  void resize(int width, int height);
  WindowMode windowMode() const;
  void setWindowMode(WindowMode mode, int width = 0, int height = 0);
  std::vector<VideoMode> videoModes() const;
  std::pair<float, float> contentScale() const;
  GpuTextureHandle createUITexture(uint32_t width, uint32_t height,
                                   const uint8_t *rgba, bool srgb = true);
  GpuTextureHandle uiTexture(uint64_t id) const;
  void destroyUITexture(uint64_t id);
  void clearUITextures();
  RenderTargetHandle createRenderTarget(uint32_t width, uint32_t height);
  void destroyRenderTarget(uint64_t id);
  void clearRenderTargets();
  bool renderToTarget(uint64_t targetId, const Camera &,
                      std::span<const Draw>);
  bool readRenderTarget(uint64_t targetId, std::vector<uint8_t> &rgba);
  Mesh upload(std::span<const Vertex>, std::span<const uint32_t>,
              bool retainOccluder = false);
  const Rig *rig(Mesh) const;
  std::shared_ptr<const Skin> skin(Mesh) const;
  std::shared_ptr<const MorphData> morph(Mesh) const;
  Mesh upload(const MeshData &, bool retainOccluder = false);
  bool supportsTextureCompression() const;
  std::vector<Mesh> tryAcquireAsset(const std::filesystem::path &);
  std::vector<Mesh> acquireAsset(const std::filesystem::path &,
                                 bool retainOccluder = false);
  std::vector<Mesh> uploadAsset(const std::filesystem::path &,
                                const std::vector<MeshData> &,
                                bool retainOccluder = false);
  std::vector<Mesh> uploadAsset(const std::filesystem::path &,
                                const PreparedAsset &,
                                bool retainOccluder = false);
  void invalidateAsset(const std::filesystem::path &);
  void setGrid(const Camera &, bool enabled);
  void setLighting(Lighting);
  void setEnvironment(const Environment &);
  void setProbeVolume(const ProbeVolumeData &data);
  void clearProbeVolume();
  void setDecals(std::span<const DecalDraw>);
  void setWaters(std::span<const WaterDraw>);
  void setFluids(std::span<const FluidInstance>);
  void setParticles(std::span<const ParticleInstance> instances,
                    std::span<const Texture> textures = {});
  // Acquire another reference to a live handle without consulting the filesystem.
  bool retain(Mesh);
  void release(Mesh);
  struct OverlayTarget {
    void *instance{}, *physicalDevice{}, *device{}, *queue{};
    uint32_t queueFamily = 0, imageCount = 0, colorFormat = 0;
  };
  OverlayTarget overlayTarget() const;
  void setOverlay(std::function<void(void *commandBuffer)>);
  Frame render(const Camera &, std::span<const Draw>, bool readCenter = false);
  Frame renderSplit(std::span<const CameraView> views, std::span<const Draw>,
                    bool readCenter = false);
  const Frame &lastFrame() const;
  PassTimings passTimings() const;
};
} // namespace fr
