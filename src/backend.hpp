#pragma once
#include "graph.hpp"
#include "texture_compress.hpp"
#include "visibility.hpp"
#include <GLFW/glfw3.h>
#include <glm/packing.hpp>
#include <vk_mem_alloc.h>
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace fr {
inline void check(VkResult r) {
  if (r != VK_SUCCESS)
    throw std::runtime_error("Vulkan error " + std::to_string(r));
}
inline void require(bool ok, const char *msg) {
  if (!ok)
    throw std::runtime_error(msg);
}
struct Buffer {
  VkBuffer b{};
  VmaAllocation alloc{};
  VmaAllocationInfo info{};
};
struct RetiredBuffer {
  VkBuffer buffer{};
  VmaAllocation alloc{};
};
struct RetiredImage {
  VkImage image{};
  VkImageView view{};
  VmaAllocation alloc{};
};
struct RetiredTarget {
  VkCommandBuffer cmd{};
  VkFence done{};
  VkDescriptorSet lightingSet{};
  VkDescriptorSet postSet{};
  VkDescriptorPool pool{};
};
struct Page {
  Buffer buffer;
  std::map<uint32_t, uint32_t> holes;
  void recycle(Region r) {
    auto [it, ok] = holes.emplace(r.offset, r.size);
    auto next = std::next(it);
    if (next != holes.end() && it->first + it->second == next->first) {
      it->second += next->second;
      holes.erase(next);
    }
    if (it != holes.begin()) {
      auto prev = std::prev(it);
      if (prev->first + prev->second == it->first) {
        prev->second += it->second;
        holes.erase(it);
      }
    }
  }
};
struct HostBuffer {
  Buffer data;
  void *mapped{};
  size_t capacity{};
};
struct Copy {
  uint32_t page;
  VkBufferCopy region;
};
struct GpuImage {
  VkImage image{};
  VkImageView view{};
  VmaAllocation alloc{};
  VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
  uint32_t width = 0, height = 0, levels = 1, layers = 1, depth = 1;
  std::vector<VkImageView> layerViews;
};
struct SplitViewSlot {
  HostBuffer lights, envBuf, draw, bones;
  VkDescriptorSet lightingSet{};
  VkDescriptorSet postSet{};
  VkImageView boundShadow{}, boundSpot{}, boundPoint{}, boundBones{};
  std::shared_ptr<GpuImage> boundProbe, boundProbeDepth;
  VkImageView boundProbeView{}, boundProbeDepthView{};
  VkBuffer boundBoneBuf{};
  VkDeviceSize boundBoneCap{};
  bool descInitialized = false;
};
struct RenderTarget {
  uint64_t id = 0;
  uint64_t uiTexId = 0;
  uint32_t width = 0, height = 0;
  std::shared_ptr<GpuImage> hdrColor, depth, color;
  std::shared_ptr<GpuImage> dummyShadow, dummyBlack, dummyWhite;
  std::shared_ptr<GpuImage> boundProbe, boundProbeDepth;
  VkImageView boundProbeView{}, boundProbeDepthView{};
  bool dummiesReady = false;
  bool colorReadable = false;
  HostBuffer lights, envBuf, draw, bones;
  VkDescriptorSet lightingSet{};
  VkDescriptorSet postSet{};
  VkCommandBuffer cmd{};
  VkFence done{};
  Buffer readback{};
  uint64_t lastSubmitValue = 0;
  bool hasPrevCam = false;
  glm::mat4 prevVP{1.f};
  glm::dvec3 prevCamPos{};
};
struct PrecompressedTextures {
  struct Entry {
    uint64_t hash = 0;
    CompressedTexture compressed;
  };
  struct Key {
    const Image *image = nullptr;
    TextureUsage usage = TextureUsage::LinearData;
    bool operator==(const Key &) const = default;
  };
  struct KeyHash {
    size_t operator()(const Key &k) const noexcept {
      size_t h = std::hash<const Image *>{}(k.image);
      return h ^ (std::hash<uint32_t>{}(uint32_t(k.usage)) + 0x9e3779b9u +
                  (h << 6) + (h >> 2));
    }
  };
  std::unordered_map<Key, Entry, KeyHash> entries;
  std::vector<Texture> keepAlive;
};

struct Surface {
  VkDescriptorSet set{};
  std::array<glm::vec4, 4> factors{};
  std::array<std::shared_ptr<GpuImage>, 6> maps;
  std::shared_ptr<const Material> source;
  AlphaMode alphaMode = AlphaMode::Opaque;
  bool doubleSided = false;
  bool hasNormal = false;
  bool hasDetailNormal = false;
  bool hasMetalRough = true;
  bool hasOcclusion = true;
  bool hasEmissive = true;
};
inline std::array<glm::vec4, 4> packMaterialFactors(
    const glm::vec3 &baseColor, float metallic, const glm::vec3 &emission,
    float roughness, float detailTiling, float detailStrength,
    float detailFadeDistance, float detailNormalAttenuation,
    float detailRoughness, float detailAlbedo, bool hasDetailNormal,
    float normalScale, float occlusionStrength, float alphaCutoff,
    float opacity, const glm::vec2 &uvScale, const glm::vec2 &uvOffset,
    float sss = 0.f, uint32_t uv1Mask = 0, bool hasMetalRough = true,
    bool hasOcclusion = true, bool hasEmissive = true) {
  auto pack2 = [](float a, float b) {
    return std::bit_cast<float>(glm::packHalf2x16(glm::vec2(a, b)));
  };
  const glm::vec3 base =
      glm::clamp(baseColor, glm::vec3(0.f), glm::vec3(65504.f));
  const glm::vec3 emis =
      glm::clamp(emission, glm::vec3(0.f), glm::vec3(65504.f));
  const float effDetailStr =
      hasDetailNormal ? std::clamp(detailStrength, 0.f, 4.f) : 0.f;
  const uint32_t sssByte =
      uint32_t(std::round(std::clamp(sss, 0.f, 1.f) * 255.f));
  const uint32_t detailFlags = (hasDetailNormal ? 1u : 0u) |
                               ((uv1Mask & 31u) << 1u) | (sssByte << 8u) |
                               (hasMetalRough ? (1u << 16u) : 0u) |
                               (hasOcclusion ? (1u << 17u) : 0u) |
                               (hasEmissive ? (1u << 18u) : 0u);
  return {
      glm::vec4(pack2(base.r, base.g),
                pack2(base.b, std::clamp(metallic, 0.f, 1.f)),
                pack2(emis.r, emis.g),
                pack2(emis.b, std::clamp(roughness, 0.05f, 1.f))),
      glm::vec4(pack2(std::clamp(detailTiling, 0.01f, 256.f), effDetailStr),
                pack2(std::clamp(detailFadeDistance, 0.f, 500.f),
                      std::clamp(detailNormalAttenuation, 0.f, 1.f)),
                pack2(std::clamp(detailRoughness, 0.f, 2.f),
                      std::clamp(detailAlbedo, 0.f, 2.f)),
                std::bit_cast<float>(detailFlags)),
      glm::vec4(normalScale, std::clamp(occlusionStrength, 0.f, 1.f),
                alphaCutoff, std::clamp(opacity, 0.f, 1.f)),
      glm::vec4(uvScale, uvOffset)};
}
struct LightBlock {
  glm::mat4 cascadeVP[3];
  glm::vec4 cascadeSplits; // xyz = split distances (m), w = cascadeCount
  glm::vec4 sunDir, sun, sky, ground;
  struct Point {
    glm::vec4 posRange;     // xyz = camera-relative pos, w = range
    glm::vec4 colorType;    // rgb = intensity, w = type (0 Point, 1 Spot)
    glm::vec4 spotDirInner; // xyz = normalized dir, w = innerConeCos
    glm::vec4 shadowOuter;  // x = shadowIdx (-1 none), y = outerConeCos, z = castShadows, w = 0
  };
  Point points[16];
  glm::mat4 spotVP[4];
  glm::mat4 pointShadowVP[12]; // 2 lights * 6 faces
};
struct EnvBlock {
  glm::vec4 skyColor;      // w = cloudCoverage
  glm::vec4 zenithColor;   // w = cloudSpeed
  glm::vec4 horizonColor;  // w = cloudScale
  glm::vec4 groundColor;   // w = mountains
  glm::vec4 fogColor;      // w = fogDensity
  glm::vec4 fogParams;     // x = fogStart, y = fogHeight, z = sunSize, w = sunGlow
  glm::vec4 gradeParams;   // x = toneMap, y = contrast, z = saturation, w = gamma
  glm::vec4 balanceParams; // x = temperature, y = tint, z = skyAmbient, w = time
  glm::vec4 postParams;    // x = vignette, y = grain, z = chromaticAberration, w = sharpen
  glm::vec4 bloomParams;   // x = bloomEnabled, y = threshold, z = intensity, w = scatter
  glm::vec4 lift;          // w = exposure
  glm::vec4 gain;          // w = cameraY
  glm::vec4 viewportUv;    // xy = min uv, zw = max uv
  glm::vec4 sunColor;      // w = strength
  glm::vec4 lensParams;    // x = lensFlare, y = lensGhosts, z = lensStreak, w = motionBlur
  glm::vec4 sunScreen;     // xy = sun vpUv (0..1), z = inFront (0/1), w = aspect
  glm::vec4 adaptParams;   // x = autoExposure (0/1), y = adaptKey, z = adaptMin, w = adaptMax
  glm::vec4 adaptTiming;   // x = speedUp, y = speedDown, z = dt, w = motionBlurMax
  glm::vec4 camBasis0;     // xyz = currCamRight * tx, w = nearPlane
  glm::vec4 camBasis1;     // xyz = currCamDown * ty, w = 0
  glm::vec4 camBasis2;     // xyz = currCamForward, w = 0
  glm::vec4 camDelta;      // xyz = currCamPos - prevCamPos, w = hasPrev (0/1)
  glm::mat4 prevVP;        // previous frame camera-relative view-projection
  glm::vec4 groundParams;  // x = style, y = roughness, z = wetness, w = gridOpacity
  glm::vec4 skyExtra;      // x = starsDensity, y = starsBrightness, z = nebulaIntensity, w = cloudGlow
  glm::vec4 nebulaColorA;  // rgb = nebula A, w = auroraIntensity
  glm::vec4 nebulaColorB;  // rgb = nebula B, w = auroraSpeed
  glm::vec4 auroraColorA;  // rgb = aurora bottom, w = auroraHeight
  glm::vec4 auroraColorB;  // rgb = aurora top, w = body2Size (0 = hidden)
  glm::vec4 body2Dir;      // xyz = normalized dir to body2, w = body2Glow
  glm::vec4 body2Color;    // rgb = color, w = body2Crater (0 = star, 1 = planet/moon)
  glm::vec4 cloudTint;     // rgb = cloud tint, w = body2Ring (0..1)
  glm::vec4 skyOptics;     // x = horizonSharpness, y = starsSize, z = starsTwinkle, w = milkyWayIntensity
  glm::vec4 skyFX;         // x = lightningIntensity, y = shootingStars, z = cloudAltitude, w = cloudThickness
  glm::vec4 skyDetail;     // x = cloudWindRad, y = mountainDetail, z = auroraFold, w = godRays
  glm::vec4 mtnColor;      // rgb = mountainColor, w = godRaysDecay
  glm::vec4 gradeExtra;    // x = fxaa, y = scanlines, z = dofFocus, w = dofBlur
  glm::vec4 shadowTint;    // rgb = shadow split tint, w = splitBalance
  glm::vec4 highlightTint; // rgb = highlight split tint, w = vignetteSoftness
  glm::vec4 vignetteColor; // rgb = vignette color, w = emissiveBoost
  glm::vec4 iblParams;     // x = effectiveIblIntensity, y = aoEnabled, z = aoIntensity, w = aoPower
  glm::vec4 aoParams;        // x = aoRadius, y = MSAA 4x, z = underwaterDepth, w = underwaterAbsorption
  glm::vec4 underwaterColor; // rgb = water tint color, w = underwater active (0/1)
  glm::vec4 waterPlane;      // x = surfaceY - camY, y = halfX, z = halfZ, w = nearWaterActive (0/1)
  glm::vec4 waterCenter;     // xyz = waterOrigin - camPos, w = waterTime
  glm::vec4 waterWave;       // x = amplitude, y = wavelength, z = speed, w = steepness
  glm::vec4 waterWind;       // xy = normalized windDir, zw = flowVelXZ (m/s)
  glm::vec4 probeCenter;     // xyz = camera-relative min corner, w = enabled (0/1)
  glm::vec4 probeInvSize;    // xyz = 1/size, w = bounceStrength
  glm::vec4 probeCellSize;   // xyz = cellSize, w = depthOctRes
  glm::vec4 probeDims;       // xyz = dims, w = hasDepthMoments (0/1)
  glm::vec4 cloudOrigin;     // xy = wrapped camPos.xz cloud UV, z = camSunCloudTrans, w = overcastFill
};
struct IblPush {
  glm::vec4 params;    // x = mode, y = face, z = roughness, w = sunPower
  glm::vec4 sky;       // rgb = skyColor, w = cloudCoverage
  glm::vec4 zenith;    // rgb = zenithColor, w = cloudThickness
  glm::vec4 horizon;   // rgb = horizonColor, w = cloudScale
  glm::vec4 ground;    // rgb = groundColor, w = cloudAltitude
  glm::vec4 sunColor;  // rgb = sunColor, w = 0
  glm::vec4 sunDir;    // xyz = toSun, w = 0
  glm::vec4 cloudTint; // rgb = cloudColor, w = cloudGlow
};
static_assert(sizeof(IblPush) <= 128, "IblPush must fit in minimum 128B Vulkan push constants");
struct AoPush {
  glm::vec4 params;
  glm::vec4 proj;
  glm::vec4 texel;
  glm::vec4 bounds;
};
struct DecalPush {
  glm::mat4 mvp;
  glm::mat4 invModel;
  glm::vec4 colorOp;
  glm::vec4 params;
};
struct WaterUniforms {
  glm::mat4 camVP;
  glm::vec4 originTime;
  glm::vec4 sizeFlow;
  glm::vec4 waveParams;
  glm::vec4 windRipple;
  glm::vec4 shallowColor;
  glm::vec4 deepColor;
  glm::vec4 foamParams;
  glm::vec4 rippleBounds;
  glm::vec4 dyeBounds; // xy = dyeCenterXZ - camPos.xz, z = dyeWorldSize, w = dyeActive (0/1)
};
struct BloomPush {
  glm::vec4 params;
  glm::vec4 uvClamp;
};
struct AdaptPush {
  glm::vec4 params; // x = mode, y = initialized, z = dt, w = keyValue
  glm::vec4 bounds; // xy = vpMin, zw = vpMax
  glm::vec4 limits; // x = minEV, y = maxEV, z = speedUp, w = speedDown
};
enum GpuPass : uint32_t {
  GpuPassShadow = 0,
  GpuPassOpaque,
  GpuPassSky,
  GpuPassGround,
  GpuPassAo,
  GpuPassWater,
  GpuPassFluid,
  GpuPassParticles,
  GpuPassShafts,
  GpuPassBloom,
  GpuPassPost,
  GpuPassCount
};
static constexpr uint32_t kFrameQueries = 2 + GpuPassCount * 2;
struct Slot {
  HostBuffer lights, envBuf, shadowDraw, bones, waterUbo, fluidBuf, particleBuf;
  VkDescriptorSet lighting{};
  VkDescriptorSet postSet{};
  std::vector<std::shared_ptr<Surface>> used;
  std::vector<std::shared_ptr<GpuImage>> uploaded;
  ShadowSnapshot shadowSnapshot;
  ShadowSnapshot staticShadowSnapshot;
  std::shared_ptr<GpuImage> shadow, staticShadow, spotShadow, pointShadow;
  std::shared_ptr<GpuImage> boundProbe, boundProbeDepth;
  VkImageView boundProbeView{}, boundProbeDepthView{};
  bool staticShadowReady = false;
  uint32_t spotShadowCount = 0, pointShadowCount = 0;
  std::array<glm::mat4, 3> cascadeVP{};
  std::array<float, 3> cascadeRadii{};
  uint32_t activeCascades = 1;
  std::array<glm::mat4, 4> spotVP{};
  std::array<float, 4> spotRanges{};
  std::array<glm::dvec3, 4> spotPos{};
  std::array<glm::mat4, 12> pointShadowVP{};
  std::array<glm::dvec3, 2> pointShadowPos{};
  std::array<float, 2> pointShadowRanges{};

  VkCommandBuffer cmd{};
  VkFence done{};
  VkSemaphore ready{};
  HostBuffer draw, staging;
  std::vector<Region> retired;
  std::vector<RetiredBuffer> retiredBuffers;
  std::vector<RetiredImage> retiredImages;
  std::vector<RetiredTarget> retiredTargets;
  std::array<SplitViewSlot, 4> splitViews{};
  VkDescriptorPool splitPool{};
  VkQueryPool timer{};
  uint32_t passWritten = 0;
  bool measured = false;
};
struct Target {
  VkImage image{};
  VkImageView view{};
  VkSemaphore finished{};
};
struct Engine::Impl {
  ~Impl();
  Config cfg;
  Lighting lighting;
  Environment environment;
  Frame lastFrame{};
  std::chrono::steady_clock::time_point startTime =
      std::chrono::steady_clock::now();
  std::chrono::steady_clock::time_point lastFrameTime = startTime;
  float lastDt = 1.f / 60.f;
  glm::mat4 prevVP{1.f};
  glm::dvec3 prevCamPos{};
  bool hasPrevCam = false;
  static constexpr unsigned bloomLevels = 5;
  static constexpr VkFormat hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
  static constexpr VkFormat lumFormat = VK_FORMAT_R16_SFLOAT;
  VkSampleCountFlagBits sceneSamples = VK_SAMPLE_COUNT_1_BIT;
  bool supportsMsaa4x = false;
  std::shared_ptr<GpuImage> msColor, msDepth;
  std::shared_ptr<GpuImage> hdrTarget, depthTarget, lumGrid;
  std::shared_ptr<GpuImage> aoRaw, aoTex, shaftsTex;
  std::array<std::shared_ptr<GpuImage>, 2> adaptTex;
  std::array<std::shared_ptr<GpuImage>, bloomLevels> bloomMips;
  bool bloomReady = false, adaptLayoutReady = false, adaptHistoryValid = false;
  bool aoReady = false, shaftsReady = false;
  // Procedural IBL (< 0.6 MiB VRAM total)
  std::shared_ptr<GpuImage> envCube, irradianceCube, prefilterCube, brdfLut;
  std::shared_ptr<GpuImage> cloudVolume;
  std::shared_ptr<GpuImage> probeFallback, probeTex;
  std::shared_ptr<GpuImage> probeDepthFallback, probeDepthTex;
  bool probeEnabled = false;
  glm::dvec3 probeCenter{};
  glm::vec3 probeSize{1.f};
  glm::ivec3 probeDims{0};
  int probeDepthOctRes = 0;
  float probeBounceStrength = 1.f;
  bool iblReady = false, iblDirty = true;
  glm::vec3 lastIblSky{}, lastIblZenith{}, lastIblHorizon{}, lastIblGround{},
      lastIblSunColor{}, lastIblSunDir{}, lastIblCloudColor{};
  float lastIblSunPower = -1.f, lastIblCloudCoverage = -1.f,
        lastIblCloudThickness = -1.f, lastIblCloudAltitude = -1.f,
        lastIblCloudScale = -1.f, lastIblCloudGlow = -1.f;
  void updateIblDirty(const glm::vec3 &sunDir, float sunPower);
  glm::vec4 computeCloudOrigin(const Camera &cam, const glm::vec3 &sunDir,
                               float sunPower, float time) const;
  VkDescriptorSetLayout iblLayout{}, aoLayout{};
  VkPipelineLayout iblPipeLayout{}, aoPipeLayout{};
  VkPipeline iblPipeline{}, iblBrdfPipeline{}, aoPipeline{};
  VkDescriptorPool iblPool{};
  VkDescriptorSet iblEnvSet{}, iblIrrSet{}, iblPrefSet{}, aoSet0{}, aoSet1{}, aoSet2{};
  VkSampler cubeSampler{};
  // Projected screen-space decals (skipped entirely when empty)
  std::vector<DecalDraw> decals;
  VkDescriptorSetLayout decalLayout{};
  VkPipelineLayout decalPipeLayout{};
  VkPipeline decalPipeline{};
  VkDescriptorPool decalPool{};
  struct DecalSetKey {
    const Image *albedo = nullptr;
    const Image *normal = nullptr;
    VkImageView depthView = VK_NULL_HANDLE;
    bool operator==(const DecalSetKey &) const = default;
  };
  struct DecalSetKeyHash {
    size_t operator()(const DecalSetKey &k) const {
      size_t h = std::hash<const void *>{}(k.albedo);
      h ^= std::hash<const void *>{}(k.normal) + 0x9e3779b9 + (h << 6) + (h >> 2);
      h ^= std::hash<const void *>{}(k.depthView) + 0x9e3779b9 + (h << 6) + (h >> 2);
      return h;
    }
  };
  struct DecalSetEntry {
    VkDescriptorSet set{};
    std::shared_ptr<GpuImage> albedo;
    std::shared_ptr<GpuImage> normal;
  };
  std::unordered_map<DecalSetKey, DecalSetEntry, DecalSetKeyHash> decalSets;
  std::vector<std::shared_ptr<GpuImage>> usedDecalImages;
  // Water surfaces (zero target/mesh VRAM and zero pass cost when empty)
  std::vector<WaterDraw> waters;
  std::shared_ptr<GpuImage> refractColor;
  bool refractReady = false;
  std::shared_ptr<GpuImage> waterFallbackRipple;
  std::shared_ptr<GpuImage> waterFallbackDye;
  bool waterFallbackReady = false;
  Buffer waterVB{}, waterIB{};
  uint32_t waterIndexCount = 0;
  uint32_t waterUboStride = 256;
  VkDescriptorSetLayout waterLayout{};
  VkPipelineLayout waterPipeLayout{};
  VkPipeline waterPipeline{};
  VkDescriptorPool waterPool{};
  struct WaterRippleCache {
    std::shared_ptr<GpuImage> tex;
    uint32_t res = 0;
    uint64_t uploadedVersion = 0;
    bool layoutReady = false;
    std::shared_ptr<GpuImage> dyeTex;
    uint32_t dyeRes = 0;
    uint64_t dyeUploadedVersion = 0;
    bool dyeLayoutReady = false;
    uint64_t lastUsedFrame = 0;
    VkDescriptorSet sets[2]{};
    VkImageView boundRefract[2]{};
    VkImageView boundDepth[2]{};
    VkImageView boundRipple[2]{};
    VkImageView boundDye[2]{};
    VkBuffer boundUbo[2]{};
    VkDeviceSize boundUboSize[2]{};
  };
  std::unordered_map<uint64_t, WaterRippleCache> waterCaches;
  std::vector<std::shared_ptr<GpuImage>> usedWaterImages;
  uint64_t waterFrameCounter = 0;
  // Fluid particles (100% lazy: zero VRAM and zero pass cost when empty)
  std::vector<FluidInstance> fluids;
  Buffer fluidVB{}, fluidIB{};
  VkDescriptorSetLayout fluidLayout{};
  VkPipelineLayout fluidPipeLayout{};
  VkPipeline fluidPipeline{}, fluidFrontPipeline{}, fluidMassPipeline{}, fluidResolvePipeline{};
  std::shared_ptr<GpuImage> fluidFront, fluidMass;
  VkDescriptorPool fluidPool{};
  VkDescriptorSet fluidSets[2]{};
  VkImageView fluidBoundDepth[2]{};
  // General ParticleSystem V1 (100% lazy: zero VRAM and zero pass cost when empty)
  std::vector<ParticleInstance> particles;
  std::vector<Texture> particleTextures;
  std::vector<std::shared_ptr<GpuImage>> usedParticleImages;
  VkDescriptorSetLayout particleLayout{};
  VkPipelineLayout particlePipeLayout{};
  VkPipeline particleAlphaPipeline{}, particleAddPipeline{}, particleDistortPipeline{};
  VkDescriptorPool particlePool{};
  static constexpr uint32_t kParticleMaxSetsPerSlot = 32;
  VkDescriptorSet particleSets[2][kParticleMaxSetsPerSlot]{};
  VkImageView particleBoundDepth[2][kParticleMaxSetsPerSlot]{};
  VkImageView particleBoundRefract[2][kParticleMaxSetsPerSlot]{};
  VkImageView particleBoundTex[2][kParticleMaxSetsPerSlot]{};
  VkImageView particleBoundNoise[2][kParticleMaxSetsPerSlot]{};
  VkBuffer particleBoundBuf[2][kParticleMaxSetsPerSlot]{};
  VkDeviceSize particleBoundBufSize[2][kParticleMaxSetsPerSlot]{};
  std::shared_ptr<GpuImage> particleFallbackTex;
  std::shared_ptr<GpuImage> particleNoiseTex;
  std::vector<std::shared_ptr<GpuImage>> particleTexImages;
  Visibility casters;
  VkPipeline shadowPipeline{}, shadowPipelineDouble{}, shadowMaskPipeline{},
      shadowMaskPipelineDouble{}, bloomDownPipeline{}, bloomUpPipeline{},
      adaptPipeline{}, shaftsPipeline{}, postPipeline{};
  VkDescriptorSetLayout sets[2]{}, bloomLayout{}, adaptLayout{}, postLayout{};
  VkPipelineLayout bloomPipeLayout{}, adaptPipeLayout{}, postPipeLayout{};
  VkDescriptorPool descriptors{}, postPool{};
  VkDescriptorSet bloomDownSets[bloomLevels]{}, bloomUpSets[bloomLevels - 1]{},
      adaptSets[2]{}, adaptGridSet{};
  VkSampler sampler{}, comparison{}, bloomSampler{}, depthSampler{},
      uiSampler{};
  std::unordered_map<uint64_t, std::shared_ptr<GpuImage>> uiTextures;
  uint64_t nextUITex = 1;
  static constexpr size_t maxRenderTargets = 8;
  static constexpr VkFormat offscreenColorFormat = VK_FORMAT_R8G8B8A8_SRGB;
  std::unordered_map<uint64_t, RenderTarget> renderTargets;
  uint64_t nextRenderTarget = 1;
  VkDescriptorPool rtPool{};
  VkPipeline offPipeline{}, offPipelineDouble{}, offMaskPipeline{},
      offMaskPipelineDouble{}, offBlendPipeline{}, offBlendPipelineDouble{},
      offGridPipeline{}, offPostPipeline{};
  void ensureOffscreenPipelines();
  void cleanupOffscreenPipelines();
  void initSplitResources(Slot &s);
  void cleanupSplitResources();
  void fillLightEnv(HostBuffer &lightsBuf, HostBuffer &envBuf,
                    const Camera &cam, VkRect2D area,
                    const std::array<glm::mat4, 3> &cascadeVP,
                    const std::array<glm::mat4, 4> &spotVP,
                    const std::array<glm::mat4, 12> &pointShadowVP,
                    uint32_t activeCascades, uint32_t spotCount,
                    uint32_t pointCount, glm::mat4 &prevVPRef,
                    glm::dvec3 &prevCamPosRef, bool &hasPrevCamRef,
                    bool updateIblTrack, bool isOffscreen = false,
                    uint32_t targetW = 0, uint32_t targetH = 0);
  glm::mat4 makeGridMatrix(const Camera &cam, VkRect2D area) const;
  RenderTargetHandle createRenderTarget(uint32_t width, uint32_t height);
  void destroyRenderTarget(uint64_t id);
  void clearRenderTargets();
  bool renderToTarget(uint64_t targetId, const Camera &cam,
                      std::span<const Draw> list);
  bool readRenderTarget(uint64_t targetId, std::vector<uint8_t> &rgba);
  Frame renderSplit(std::span<const CameraView> views,
                    std::span<const Draw> list, bool read);
  WindowMode windowMode = WindowMode::Windowed;
  int windowedX = 100, windowedY = 100, windowedW = 1280, windowedH = 720;
  std::shared_ptr<Surface> fallback;
  std::map<std::weak_ptr<const Material>, std::weak_ptr<Surface>,
           std::owner_less<>>
      surfaces;
  using ImageKey = std::pair<std::weak_ptr<const Image>, TextureUsage>;
  struct KeyLess {
    bool operator()(const ImageKey &a, const ImageKey &b) const {
      if (a.second != b.second)
        return uint32_t(a.second) < uint32_t(b.second);
      return a.first.owner_before(b.first);
    }
  };
  std::map<ImageKey, std::weak_ptr<GpuImage>, KeyLess> textures;
  struct ImageHashKey {
    uint32_t width = 0, height = 0;
    TextureUsage usage = TextureUsage::LinearData;
    uint64_t hash = 0;
    size_t bytes = 0;
    bool operator==(const ImageHashKey &o) const = default;
  };
  struct ImageHashKeyHash {
    size_t operator()(const ImageHashKey &k) const {
      size_t h = std::hash<uint64_t>{}(k.hash);
      h ^= std::hash<uint32_t>{}(k.width) + 0x9e3779b9 + (h << 6) + (h >> 2);
      h ^= std::hash<uint32_t>{}(k.height) + 0x9e3779b9 + (h << 6) + (h >> 2);
      h ^= std::hash<uint32_t>{}(uint32_t(k.usage)) + 0x9e3779b9 + (h << 6) + (h >> 2);
      return h;
    }
  };
  std::unordered_map<ImageHashKey, std::weak_ptr<GpuImage>, ImageHashKeyHash>
      textureByContent;
  struct CachedAsset {
    std::vector<Mesh> meshes;
    std::filesystem::file_time_type mtime{};
    uintmax_t fileSize = 0;
  };
  std::unordered_map<std::string, CachedAsset> assetCache;
  struct MipCopy {
    size_t offset = 0;
    uint32_t width = 0;
    uint32_t height = 0;
  };
  struct Pending {
    std::shared_ptr<GpuImage> image;
    size_t offset = 0;
    std::vector<MipCopy> mips;
  };
  std::vector<Pending> pending;
  void initMaterials();
  void shutdownMaterials();
  std::shared_ptr<Surface> surfaceFor(std::shared_ptr<const Material>);
  std::shared_ptr<Surface> resolveOverride(const Geometry &,
                                           const MaterialOverride *,
                                           std::array<glm::vec4, 4> &,
                                           AlphaMode &, bool &);
  struct OverrideSurfaceKey {
    const Surface *base = nullptr;
    const Image *albedo = nullptr;
    const Image *metalRough = nullptr;
    const Image *normal = nullptr;
    const Image *occlusion = nullptr;
    const Image *emissive = nullptr;
    const Image *detailNormal = nullptr;
    bool operator==(const OverrideSurfaceKey &) const = default;
  };
  struct OverrideSurfaceKeyHash {
    size_t operator()(const OverrideSurfaceKey &k) const {
      size_t h = std::hash<const void *>{}(k.base);
      auto mix = [&](const void *p) {
        h ^= std::hash<const void *>{}(p) + 0x9e3779b9 + (h << 6) + (h >> 2);
      };
      mix(k.albedo);
      mix(k.metalRough);
      mix(k.normal);
      mix(k.occlusion);
      mix(k.emissive);
      mix(k.detailNormal);
      return h;
    }
  };
  std::unordered_map<OverrideSurfaceKey, std::weak_ptr<Surface>,
                     OverrideSurfaceKeyHash>
      overrideSurfaces;
  const PrecompressedTextures *activePrecompressed = nullptr;
  std::shared_ptr<GpuImage> texture(Texture, TextureUsage);
  std::shared_ptr<GpuImage> makeImage(unsigned, unsigned, VkFormat, bool,
                                      uint32_t mipLevels = 0,
                                      bool compressed = false, uint32_t slices = 1);
  std::shared_ptr<GpuImage> makeVolume3D(uint32_t w, uint32_t h, uint32_t d,
                                         VkFormat format);
  std::shared_ptr<GpuImage> activeProbeImage() const {
    return (probeEnabled && probeTex) ? probeTex : probeFallback;
  }
  std::shared_ptr<GpuImage> activeProbeDepthImage() const {
    return (probeEnabled && probeDepthTex && probeDepthOctRes > 0)
               ? probeDepthTex
               : probeDepthFallback;
  }
  void writeProbeEnv(EnvBlock &env, const Camera &cam) const;
  void syncProbeBinding(VkDescriptorSet set, std::shared_ptr<GpuImage> &bound,
                        VkImageView &boundView,
                        std::shared_ptr<GpuImage> &boundDepth,
                        VkImageView &boundDepthView);
  std::shared_ptr<GpuImage> makeShadowArray(unsigned size, unsigned layers,
                                            VkImageUsageFlags extraUsage = 0);
  std::shared_ptr<GpuImage> makeTarget(unsigned, unsigned, VkFormat,
                                       VkImageUsageFlags,
                                       VkSampleCountFlagBits = VK_SAMPLE_COUNT_1_BIT);
  void initPost();
  void rebuildPost();
  void cleanupPost();
  void updatePostSets();
  void initIbl();
  void shutdownIbl();
  void updateIblPass(VkCommandBuffer);
  void aoPass(VkCommandBuffer, const Camera &);
  void initDecals();
  void shutdownDecals();
  void decalPass(VkCommandBuffer, Slot &, const Camera &, VkRect2D);
  void initWater();
  void shutdownWater();
  void ensureWaterResources(VkCommandBuffer);
  void cleanupWaterTargets();
  void snapshotRefraction(VkCommandBuffer, const VkRect2D *region = nullptr);
  void waterPass(VkCommandBuffer, Slot &, const Camera &, VkRect2D);
  void initFluid();
  void shutdownFluid();
  void ensureFluidResources(VkCommandBuffer);
  void cleanupFluidTargets();
  void fluidPass(VkCommandBuffer, Slot &, const Camera &, VkRect2D);
  void initParticles();
  void shutdownParticles();
  void prepareParticleTextures();
  void ensureParticleResources();
  void cleanupParticleTargets();
  void particlePass(VkCommandBuffer, Slot &, const Camera &, VkRect2D);
  std::shared_ptr<GpuImage> makeCubemap(unsigned size, unsigned mips);
  void bloomPass(VkCommandBuffer);
  void adaptPass(VkCommandBuffer, Slot &);
  void shaftsPass(VkCommandBuffer, Slot &);
  void postPass(VkCommandBuffer, Slot &, Target &, VkRect2D);
  void uploadImages(VkCommandBuffer, Slot &);
  void updateLights(Slot &, const Camera &);
  void shadowPass(VkCommandBuffer, Slot &, const Camera &, std::span<const Draw>);
  static constexpr unsigned shadowSize = 1024;
  static constexpr unsigned spotShadowSize = 512;
  static constexpr unsigned pointShadowSize = 256;
  static constexpr unsigned maxSpotShadows = 4;
  static constexpr unsigned maxPointShadows = 2;

  GLFWwindow *window{};
  VkInstance instance{};
  VkSurfaceKHR surface{};
  VkPhysicalDevice gpu{};
  uint32_t family{};
  VkDevice device{};
  VmaAllocator allocator{};
  bool shuttingDown = false;
  std::vector<RetiredBuffer> pendingBuffers;
  std::vector<RetiredImage> pendingImages;
  std::vector<RetiredTarget> pendingTargets;
  VkQueue queue{};
  VkSemaphore frameTimeline{};
  uint64_t frameValue = 0;
  VkCommandPool pool{};
  VkSwapchainKHR swap{};
  VkExtent2D extent{};
  VkFormat format{};
  VkPipelineLayout layout{};
  VkPipeline maskPipeline{}, maskPipelineDouble{};
  VkPipeline pipeline{}, pipelineDouble{}, pipelineNoSkin{},
      pipelineNoSkinDouble{}, depthPrepassPipeline{},
      depthPrepassPipelineDouble{}, blendPipeline{}, blendPipelineDouble{},
      gridPipeline{};
  VkRect2D viewport{};
  bool budget = false, supportsBC = false, fullScreenExclusive = false,
       showGrid = false;
  glm::mat4 gridData{};
  std::function<void(VkCommandBuffer)> overlay;
  std::vector<uint8_t> *capture = nullptr;
  Buffer pixels{};
  std::vector<Target> targets;
  Slot slots[2]{};
  unsigned current = 0;
  VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
  bool dirty = true, canRead = false;
  Buffer pixel{};
  MeshTable meshes;
  Visibility visible;
  SkinFrame skins;
  std::vector<Page> pages;
  std::vector<Region> retired;
  std::vector<Copy> copies;
  std::vector<std::byte> bytes;
  uint64_t geometryBytes = 0;
  uint32_t maxCommands = 1, timestampBits = 0;
  float period = 0;
  RenderGraph normalGraph{false}, captureGraph{true};
  Mesh next = 1;
  void init(Config c);
  VkCommandBuffer command();
  VkSemaphore semaphore();
  void freeBuffer(Buffer b);
  void flushRetired(Slot &s);
  void flushAllRetired();
  Buffer buffer(VkDeviceSize size, VkBufferUsageFlags usage, bool host,
                bool readback = false);
  void cleanupSwap();
  VkImageView view(VkImage im, VkFormat fmt, VkImageAspectFlags aspect);
  void rebuild(int w, int h);
  void createPipeline(bool shadow = false, bool grid = false);
  void createWorldPipeline(bool shadow, bool alphaMask, bool doubleSided,
                           bool blend, VkPipeline *out,
                           VkSampleCountFlagBits samplesOverride = VK_SAMPLE_COUNT_FLAG_BITS_MAX_ENUM,
                           bool noSkin = false, bool depthPrepass = false);
  static void transition(VkCommandBuffer cmd, VkImage im, VkImageLayout old,
                         VkImageLayout to, VkPipelineStageFlags src,
                         VkPipelineStageFlags dst, VkAccessFlags from,
                         VkAccessFlags access, bool depth = false);
  void destroy(HostBuffer &h);
  void reserve(HostBuffer &h, size_t size, VkBufferUsageFlags usage);
  void transfer(VkCommandBuffer cmd, Slot &s);
  void encode(VkCommandBuffer cmd, Slot &s, Frame &frame, int shadowLayer = -1,
              bool uploadShadowDraw = false);
  void encodeDepthPrepass(VkCommandBuffer cmd, VkDescriptorSet lightingSet,
                          HostBuffer &drawBuf);
  void encodeTransparent(VkCommandBuffer cmd, Slot &s, Frame &frame);
  Frame render(const Camera &cam, std::span<const Draw> list, bool read);
  Region allocate(uint32_t size);
  Mesh upload(std::span<const Vertex> v, std::span<const uint32_t> idx,
              bool retain, std::shared_ptr<const Material> mat = {});
  std::vector<Mesh> tryAcquireAsset(const std::filesystem::path &path);
  std::vector<Mesh> uploadAsset(const std::filesystem::path &path,
                                const std::vector<MeshData> &parts,
                                bool retain,
                                const PrecompressedTextures *precompressed = nullptr);
  void invalidateAsset(const std::filesystem::path &path);
};
float sampleCloudSunTransmittanceCpu(const Environment &e,
                                     const glm::dvec3 &worldPos,
                                     const glm::vec3 &sunDir, float time);
} // namespace fr
