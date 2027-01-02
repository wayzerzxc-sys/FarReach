#include "backend.hpp"
#include <bit>
#include <unordered_set>
namespace fr {
void Engine::Impl::initMaterials() {
  constexpr auto image = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  constexpr auto uniform = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
  for (unsigned set = 0; set < 2; ++set) {
    VkDescriptorSetLayoutBinding bindings[12]{};
    unsigned n = set ? 6 : 12;
    for (unsigned i = 0; i < n; ++i)
      bindings[i] = {i, (!set && (i == 0 || i == 2)) ? uniform : image, 1,
                     VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    if (!set)
      bindings[3] = {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo c{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    c.bindingCount = n;
    c.pBindings = bindings;
    check(vkCreateDescriptorSetLayout(device, &c, nullptr, &sets[set]));
  }
  constexpr unsigned limit = 2048;
  VkDescriptorPoolSize sizes[] = {{image, 6 * limit + 40}, {uniform, 4}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2}};
  VkDescriptorPoolCreateInfo poolInfo{
      VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
  poolInfo.maxSets = limit + 2;
  poolInfo.poolSizeCount = 3;
  poolInfo.pPoolSizes = sizes;
  check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptors));
  VkSamplerCreateInfo c{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  c.magFilter = c.minFilter = VK_FILTER_LINEAR;
  c.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  c.maxLod = VK_LOD_CLAMP_NONE;
  check(vkCreateSampler(device, &c, nullptr, &sampler));
  c.addressModeU = c.addressModeV = c.addressModeW =
      VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  c.compareEnable = true;
  c.compareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
  c.maxLod = 0;
  check(vkCreateSampler(device, &c, nullptr, &comparison));
  VkSamplerCreateInfo uc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  uc.magFilter = uc.minFilter = VK_FILTER_LINEAR;
  uc.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  uc.addressModeU = uc.addressModeV = uc.addressModeW =
      VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  uc.maxLod = VK_LOD_CLAMP_NONE;
  check(vkCreateSampler(device, &uc, nullptr, &uiSampler));
  for (auto &s : slots) {
    VkDescriptorSetAllocateInfo alloc{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, descriptors, 1,
        sets};
    check(vkAllocateDescriptorSets(device, &alloc, &s.lighting));
    reserve(s.lights, sizeof(LightBlock), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    reserve(s.envBuf, sizeof(EnvBlock), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
  }
  fallback = surfaceFor(std::make_shared<Material>());
  initIbl();
  initDecals();
  initWater();
  initFluid();
  initParticles();
  initPost();
}
void Engine::Impl::shutdownMaterials() {
  shutdownParticles();
  shutdownFluid();
  shutdownWater();
  shutdownDecals();
  shutdownIbl();
  for (auto &s : slots) {
    s.used.clear();
    s.uploaded.clear();
    s.shadow.reset();
    s.staticShadow.reset();
    s.staticShadowReady = false;
    s.spotShadow.reset();
    s.pointShadow.reset();
    s.boundProbe.reset();
    s.boundProbeView = {};
    s.boundProbeDepth.reset();
    s.boundProbeDepthView = {};
  }
  meshes.clear();
  assetCache.clear();
  textureByContent.clear();
  textures.clear();
  uiTextures.clear();
  surfaces.clear();
  overrideSurfaces.clear();
  visible.clear();
  casters.clear();
  fallback.reset();
  pending.clear();
  vkDestroyDescriptorPool(device, descriptors, nullptr);
  for (auto set : sets)
    vkDestroyDescriptorSetLayout(device, set, nullptr);
  vkDestroySampler(device, sampler, nullptr);
  vkDestroySampler(device, comparison, nullptr);
  if (uiSampler)
    vkDestroySampler(device, uiSampler, nullptr);
  if (postPool)
    vkDestroyDescriptorPool(device, postPool, nullptr);
  if (bloomPipeLayout)
    vkDestroyPipelineLayout(device, bloomPipeLayout, nullptr);
  if (adaptPipeLayout)
    vkDestroyPipelineLayout(device, adaptPipeLayout, nullptr);
  if (postPipeLayout)
    vkDestroyPipelineLayout(device, postPipeLayout, nullptr);
  if (bloomLayout)
    vkDestroyDescriptorSetLayout(device, bloomLayout, nullptr);
  if (adaptLayout)
    vkDestroyDescriptorSetLayout(device, adaptLayout, nullptr);
  if (postLayout)
    vkDestroyDescriptorSetLayout(device, postLayout, nullptr);
  if (bloomSampler)
    vkDestroySampler(device, bloomSampler, nullptr);
  if (depthSampler)
    vkDestroySampler(device, depthSampler, nullptr);
  if (cubeSampler)
    vkDestroySampler(device, cubeSampler, nullptr);
}
std::shared_ptr<GpuImage> Engine::Impl::makeCubemap(unsigned size,
                                                    unsigned mips) {
  size = std::max(1u, size);
  mips = std::max(1u, mips);
  auto tex = std::shared_ptr<GpuImage>(new GpuImage, [this](GpuImage *t) {
    if (shuttingDown) {
      for (auto lv : t->layerViews)
        if (lv)
          vkDestroyImageView(device, lv, nullptr);
      if (t->view)
        vkDestroyImageView(device, t->view, nullptr);
      if (t->image)
        vmaDestroyImage(allocator, t->image, t->alloc);
    } else {
      for (auto lv : t->layerViews)
        if (lv)
          pendingImages.push_back({VK_NULL_HANDLE, lv, nullptr});
      if (t->image || t->view)
        pendingImages.push_back({t->image, t->view, t->alloc});
    }
    delete t;
  });
  tex->width = size;
  tex->height = size;
  tex->levels = mips;
  tex->layers = 6;
  VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  c.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
  c.imageType = VK_IMAGE_TYPE_2D;
  c.format = VK_FORMAT_R16G16B16A16_SFLOAT;
  c.extent = {size, size, 1};
  c.mipLevels = mips;
  c.arrayLayers = 6;
  c.samples = VK_SAMPLE_COUNT_1_BIT;
  c.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  VmaAllocationCreateInfo ai{};
  ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  check(vmaCreateImage(allocator, &c, &ai, &tex->image, &tex->alloc, nullptr));
  VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  v.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
  v.image = tex->image;
  v.format = VK_FORMAT_R16G16B16A16_SFLOAT;
  v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, 6};
  check(vkCreateImageView(device, &v, nullptr, &tex->view));
  tex->layerViews.reserve(size_t(mips) * 6u);
  for (unsigned m = 0; m < mips; ++m) {
    for (unsigned f = 0; f < 6; ++f) {
      v.viewType = VK_IMAGE_VIEW_TYPE_2D;
      v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, m, 1, f, 1};
      VkImageView lv{};
      check(vkCreateImageView(device, &v, nullptr, &lv));
      tex->layerViews.push_back(lv);
    }
  }
  return tex;
}
namespace {
constexpr unsigned cloudSize = 64;
size_t alignBytes16(std::vector<std::byte> &);

// Periodic volume. R: weather, G: billows, B: cellular erosion, A: detail.
// Generate once per process, with no file dependency or per-frame uploads.
const std::vector<uint8_t> &cloudVoxels() {
  static const auto volume = [] {
    constexpr unsigned n = cloudSize;
    std::vector<uint8_t> data(n * n * n * 4);
    auto random = [](glm::ivec3 p, unsigned period, unsigned seed) {
      unsigned mask = period - 1;
      unsigned h = (unsigned(p.x) & mask) * 15823u +
                   (unsigned(p.y) & mask) * 973733u +
                   (unsigned(p.z) & mask) * 457537u + seed;
      h = (h ^ (h >> 16)) * 0x7feb352du;
      h = (h ^ (h >> 15)) * 0x846ca68bu;
      return float((h ^ (h >> 16)) >> 8) / 16777216.f;
    };
    auto noise = [&](glm::vec3 p, unsigned period) {
      p *= float(period);
      glm::ivec3 cell(p);
      glm::vec3 f = glm::fract(p);
      f = f * f * (3.f - 2.f * f);
      auto row = [&](int y, int z) {
        return glm::mix(random(cell + glm::ivec3(0,y,z), period, period),
                        random(cell + glm::ivec3(1,y,z), period, period), f.x);
      };
      return glm::mix(glm::mix(row(0,0), row(1,0), f.y),
                      glm::mix(row(0,1), row(1,1), f.y), f.z);
    };
    std::array<glm::vec3, 1000> cells;
    for (int z = 0; z < 10; ++z)
      for (int y = 0; y < 10; ++y)
        for (int x = 0; x < 10; ++x) {
          glm::ivec3 c(x-1, y-1, z-1);
          cells[x+10*y+100*z] = glm::vec3(c) + glm::vec3(
              random(c,8,11), random(c,8,17), random(c,8,29));
        }
    for (unsigned i = 0; i < n*n*n; ++i) {
      glm::vec3 p = (glm::vec3(i%n, (i/n)%n, i/(n*n)) + .5f) / float(n);
      glm::vec3 q = p * 8.f;
      glm::ivec3 c(q);
      float nearest = 1.f;
      for (int z = c.z; z <= c.z+2; ++z)
        for (int y = c.y; y <= c.y+2; ++y)
          for (int x = c.x; x <= c.x+2; ++x) {
            auto d = q - cells[x+10*y+100*z];
            nearest = std::min(nearest, glm::dot(d,d));
          }
      float a = noise(p,4), b = noise(p,8), f = noise(p,16), g = noise(p,32);
      data[4*i] = uint8_t(255.f * (.68f*a + .32f*b));
      data[4*i+1] = uint8_t(255.f * (.57f*b + .28f*f + .15f*g));
      data[4*i+2] = uint8_t(255.f * (1.f - std::sqrt(nearest)));
      data[4*i+3] = uint8_t(255.f * (.64f*f + .36f*g));
    }
    return data;
  }();
  return volume;
}

float skyShellCpu(float y, float altitude) {
  const float b = 6371.f * std::max(y, 0.f);
  const float a = std::max(altitude, 0.f);
  const float c = a * (12742.f + a);
  return c / std::max(std::sqrt(b * b + c) + b, 1e-5f);
}

glm::vec4 sampleWeatherNoiseCpu(const std::vector<uint8_t> &vol,
                                const glm::vec3 &uvw) {
  constexpr int N = int(cloudSize);
  constexpr float Nf = float(cloudSize);
  auto wrap = [](int i) { return i & (N - 1); };
  const float fx = uvw.x * Nf - 0.5f;
  const float fy = uvw.y * Nf - 0.5f;
  const float fz = uvw.z * Nf - 0.5f;
  const int x0 = int(std::floor(fx));
  const int y0 = int(std::floor(fy));
  const int z0 = int(std::floor(fz));
  const float tx = fx - float(x0);
  const float ty = fy - float(y0);
  const float tz = fz - float(z0);
  const int wx0 = wrap(x0), wx1 = wrap(x0 + 1);
  const int wy0 = wrap(y0), wy1 = wrap(y0 + 1);
  const int wz0 = wrap(z0), wz1 = wrap(z0 + 1);
  auto fetch = [&](int x, int y, int z) -> glm::vec4 {
    const size_t idx = (size_t(x) + size_t(N) * (size_t(y) + size_t(N) * size_t(z))) * 4u;
    constexpr float inv = 1.f / 255.f;
    return {vol[idx] * inv, vol[idx + 1] * inv, vol[idx + 2] * inv, vol[idx + 3] * inv};
  };
  const glm::vec4 c000 = fetch(wx0, wy0, wz0), c100 = fetch(wx1, wy0, wz0);
  const glm::vec4 c010 = fetch(wx0, wy1, wz0), c110 = fetch(wx1, wy1, wz0);
  const glm::vec4 c001 = fetch(wx0, wy0, wz1), c101 = fetch(wx1, wy0, wz1);
  const glm::vec4 c011 = fetch(wx0, wy1, wz1), c111 = fetch(wx1, wy1, wz1);
  const glm::vec4 c00 = glm::mix(c000, c100, tx);
  const glm::vec4 c10 = glm::mix(c010, c110, tx);
  const glm::vec4 c01 = glm::mix(c001, c101, tx);
  const glm::vec4 c11 = glm::mix(c011, c111, tx);
  return glm::mix(glm::mix(c00, c10, ty), glm::mix(c01, c11, ty), tz);
}
} // namespace

float sampleCloudSunTransmittanceCpu(const Environment &e,
                                     const glm::dvec3 &worldPos,
                                     const glm::vec3 &sunDir, float time) {
  const float coverage = std::clamp(e.cloudCoverage, 0.f, 1.f);
  if (coverage <= 0.001f || sunDir.y <= 0.f)
    return 1.f;
  const float scale = std::max(e.cloudScale, 0.15f);
  const float altitude = std::max(e.cloudAltitude, 0.25f);
  const float thickness = std::clamp(e.cloudThickness, 0.2f, 2.5f);
  const float base = 1.45f * altitude;
  const float depth = 0.65f + 0.55f * thickness;
  const float surfY = float(worldPos.y * 0.001);
  if (surfY >= base + depth)
    return 1.f;
  const float start = (surfY < base) ? skyShellCpu(sunDir.y, base - surfY) : 0.f;
  const float end = skyShellCpu(sunDir.y, base + depth - surfY);
  const float span = end - start;
  if (span <= 1e-4f)
    return 1.f;

  const float windRad = glm::radians(e.cloudWindAngle);
  const glm::vec2 wind{std::cos(windRad), std::sin(windRad)};
  const float tAnim = time * e.cloudSpeed;
  const float threshold = glm::mix(0.765f, 0.275f, coverage);
  const double freqXZ = 0.119 * double(scale);
  const float freqY = 0.124f;
  const double uBase = (worldPos.x * 0.001) * freqXZ;
  const double vBase = (worldPos.z * 0.001) * freqXZ;
  const glm::vec2 baseUvXZ{
      float(uBase - std::floor(uBase)) + wind.x * tAnim * 0.56f * float(freqXZ) + 0.523f,
      float(vBase - std::floor(vBase)) + wind.y * tAnim * 0.56f * float(freqXZ) + 0.282f};

  const float effSpan = std::min(span, depth * 4.5f);
  const float overcast = glm::smoothstep(0.72f, 0.98f, coverage);
  const auto &vol = cloudVoxels();
  constexpr float fracs[4] = {0.15f, 0.36f, 0.60f, 0.84f};
  constexpr float weights[4] = {0.24f, 0.26f, 0.26f, 0.24f};
  float tau = 0.f;
  for (int i = 0; i < 4; ++i) {
    const float t = start + fracs[i] * span;
    const glm::vec2 xzKm = glm::vec2(sunDir.x, sunDir.z) * t;
    const float worldY = surfY + sunDir.y * t + glm::dot(xzKm, xzKm) / 12742.f;
    const float h = std::clamp((worldY - base) / depth, 0.f, 1.f);
    const glm::vec3 p{baseUvXZ.x + xzKm.x * float(freqXZ),
                      (surfY + sunDir.y * t - base) * freqY + 0.36f,
                      baseUvXZ.y + xzKm.y * float(freqXZ)};
    const glm::vec4 n = sampleWeatherNoiseCpu(vol, p);
    const float profile = (1.f - glm::smoothstep(0.f, 0.15f, h)) * 0.32f +
                          glm::smoothstep(0.28f, 1.f, h) * 0.35f;
    const float mass = 0.62f * n.r + 0.18f * n.g + 0.20f * n.b - threshold - profile;
    float density =
        glm::smoothstep(-0.007f, 0.20f, mass) * glm::smoothstep(0.f, 0.12f, h);
    const float deck = overcast * 0.85f * glm::smoothstep(0.f, 0.12f, h) *
                       (1.f - glm::smoothstep(0.45f, 0.95f, h));
    density = std::max(density, deck);
    tau += density * (effSpan * weights[i]);
  }
  const float overcastTau = overcast * overcast * 3.6f * thickness;
  return std::exp(-(tau * (7.5f * thickness) + overcastTau));
}

void Engine::Impl::initIbl() {
  cloudVolume = makeImage(cloudSize, cloudSize, VK_FORMAT_R8G8B8A8_UNORM,
                          false, 1, false, cloudSize);
  const auto &voxels = cloudVoxels();
  const size_t offset = alignBytes16(bytes);
  bytes.resize(offset + voxels.size());
  std::memcpy(bytes.data() + offset, voxels.data(), voxels.size());
  pending.push_back({cloudVolume, offset, {}});
  VkDescriptorImageInfo cloudInfo{sampler, cloudVolume->view,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  // 1x1x1 RGBA16F fallback probe volume: (0, 0, 0, 1) => zero bounce, full sky visibility.
  probeFallback = makeVolume3D(1, 1, 1, VK_FORMAT_R16G16B16A16_SFLOAT);
  const uint32_t fallbackHalf[2] = {
      glm::packHalf2x16(glm::vec2(0.f, 0.f)),
      glm::packHalf2x16(glm::vec2(0.f, 1.f))};
  const size_t probeOffset = alignBytes16(bytes);
  bytes.resize(probeOffset + sizeof(fallbackHalf));
  std::memcpy(bytes.data() + probeOffset, fallbackHalf, sizeof(fallbackHalf));
  pending.push_back({probeFallback, probeOffset, {}});
  VkDescriptorImageInfo probeInfo{uiSampler, probeFallback->view,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  // 1x1 RG16F fallback depth moments: (16.0, 256.0) => open visibility.
  probeDepthFallback =
      makeImage(1, 1, VK_FORMAT_R16G16_SFLOAT, false, 1, false, 1);
  const uint32_t depthFallbackHalf =
      glm::packHalf2x16(glm::vec2(16.f, 256.f));
  const size_t probeDepthOffset = alignBytes16(bytes);
  bytes.resize(probeDepthOffset + sizeof(depthFallbackHalf));
  std::memcpy(bytes.data() + probeDepthOffset, &depthFallbackHalf,
              sizeof(depthFallbackHalf));
  pending.push_back({probeDepthFallback, probeDepthOffset, {}});
  VkDescriptorImageInfo probeDepthInfo{
      uiSampler, probeDepthFallback->view,
      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  sc.magFilter = sc.minFilter = VK_FILTER_LINEAR;
  sc.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  sc.addressModeU = sc.addressModeV = sc.addressModeW =
      VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sc.maxLod = 5.0f;
  check(vkCreateSampler(device, &sc, nullptr, &cubeSampler));

  // Total VRAM for IBL:
  //   envCube (64^2 * 6 * 8B)       ~ 192 KiB
  //   irradianceCube (16^2 * 6 * 8B)~  12 KiB
  //   prefilterCube (64^2..4^2,5mip)~ 256 KiB
  //   brdfLut (128^2 * 4B RG16F)    ~  64 KiB
  //   TOTAL                         ~ 524 KiB (< 0.6 MiB!)
  envCube = makeCubemap(64, 1);
  irradianceCube = makeCubemap(16, 1);
  prefilterCube = makeCubemap(64, 5);
  brdfLut = makeTarget(128, 128, VK_FORMAT_R16G16_SFLOAT,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                           VK_IMAGE_USAGE_SAMPLED_BIT);

  VkDescriptorSetLayoutBinding bind{
      0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
      VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo lc{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  lc.bindingCount = 1;
  lc.pBindings = &bind;
  check(vkCreateDescriptorSetLayout(device, &lc, nullptr, &iblLayout));

  VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(IblPush)};
  VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pl.setLayoutCount = 1;
  pl.pSetLayouts = &iblLayout;
  pl.pushConstantRangeCount = 1;
  pl.pPushConstantRanges = &push;
  check(vkCreatePipelineLayout(device, &pl, nullptr, &iblPipeLayout));

  VkDescriptorSetLayoutBinding aoBinds[] = {
      {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
  VkDescriptorSetLayoutCreateInfo alc{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  alc.bindingCount = 2;
  alc.pBindings = aoBinds;
  check(vkCreateDescriptorSetLayout(device, &alc, nullptr, &aoLayout));

  VkPushConstantRange aoPush{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(AoPush)};
  VkPipelineLayoutCreateInfo apl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  apl.setLayoutCount = 1;
  apl.pSetLayouts = &aoLayout;
  apl.pushConstantRangeCount = 1;
  apl.pPushConstantRanges = &aoPush;
  check(vkCreatePipelineLayout(device, &apl, nullptr, &aoPipeLayout));

  VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16};
  VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pci.maxSets = 8;
  pci.poolSizeCount = 1;
  pci.pPoolSizes = &ps;
  check(vkCreateDescriptorPool(device, &pci, nullptr, &iblPool));

  auto allocOne = [&](VkDescriptorSetLayout lay, VkDescriptorSet &out) {
    VkDescriptorSetAllocateInfo ai{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, iblPool, 1,
        &lay};
    check(vkAllocateDescriptorSets(device, &ai, &out));
  };
  allocOne(iblLayout, iblEnvSet);
  allocOne(iblLayout, iblIrrSet);
  allocOne(iblLayout, iblPrefSet);
  allocOne(aoLayout, aoSet0);
  allocOne(aoLayout, aoSet1);
  allocOne(aoLayout, aoSet2);

  VkDescriptorImageInfo envInfo{cubeSampler, envCube->view,
                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkDescriptorImageInfo dummyCubeInfo{cubeSampler, irradianceCube->view,
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet ws[] = {
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, iblEnvSet, 0, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &dummyCubeInfo},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, iblIrrSet, 0, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &envInfo},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, iblPrefSet, 0, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &envInfo}};
  vkUpdateDescriptorSets(device, 3, ws, 0, nullptr);

  // Bind IBL resources into both frame lighting descriptor sets once.
  VkDescriptorImageInfo irrInfo{cubeSampler, irradianceCube->view,
                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkDescriptorImageInfo prefInfo{cubeSampler, prefilterCube->view,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  for (auto &s : slots) {
    VkDescriptorImageInfo lutInfo{uiSampler, brdfLut->view,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet lw[] = {
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 6, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &irrInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 7, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &prefInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 8, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &lutInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 9, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &cloudInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 10, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &probeInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 11, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &probeDepthInfo}};
    vkUpdateDescriptorSets(device, 6, lw, 0, nullptr);
    s.boundProbe = probeFallback;
    s.boundProbeView = probeFallback->view;
    s.boundProbeDepth = probeDepthFallback;
    s.boundProbeDepthView = probeDepthFallback->view;
  }
  iblReady = false;
  iblDirty = true;
}
void Engine::Impl::shutdownIbl() {
  envCube.reset();
  irradianceCube.reset();
  prefilterCube.reset();
  brdfLut.reset();
  cloudVolume.reset();
  probeTex.reset();
  probeFallback.reset();
  probeDepthTex.reset();
  probeDepthFallback.reset();
  probeDepthOctRes = 0;
  probeEnabled = false;
  if (iblPool) {
    vkDestroyDescriptorPool(device, iblPool, nullptr);
    iblPool = {};
  }
  if (iblPipeLayout) {
    vkDestroyPipelineLayout(device, iblPipeLayout, nullptr);
    iblPipeLayout = {};
  }
  if (aoPipeLayout) {
    vkDestroyPipelineLayout(device, aoPipeLayout, nullptr);
    aoPipeLayout = {};
  }
  if (iblLayout) {
    vkDestroyDescriptorSetLayout(device, iblLayout, nullptr);
    iblLayout = {};
  }
  if (aoLayout) {
    vkDestroyDescriptorSetLayout(device, aoLayout, nullptr);
    aoLayout = {};
  }
}
void Engine::Impl::initDecals() {
  VkDescriptorSetLayoutBinding binds[] = {
      {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
  VkDescriptorSetLayoutCreateInfo lc{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  lc.bindingCount = 3;
  lc.pBindings = binds;
  check(vkCreateDescriptorSetLayout(device, &lc, nullptr, &decalLayout));

  VkDescriptorSetLayout layArr[] = {sets[0], decalLayout};
  VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT |
                               VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(DecalPush)};
  VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pl.setLayoutCount = 2;
  pl.pSetLayouts = layArr;
  pl.pushConstantRangeCount = 1;
  pl.pPushConstantRanges = &push;
  check(vkCreatePipelineLayout(device, &pl, nullptr, &decalPipeLayout));

  VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3 * 128};
  VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
  pci.maxSets = 128;
  pci.poolSizeCount = 1;
  pci.pPoolSizes = &ps;
  check(vkCreateDescriptorPool(device, &pci, nullptr, &decalPool));
}
void Engine::Impl::shutdownDecals() {
  decalSets.clear();
  usedDecalImages.clear();
  decals.clear();
  if (decalPool) {
    vkDestroyDescriptorPool(device, decalPool, nullptr);
    decalPool = {};
  }
  if (decalPipeLayout) {
    vkDestroyPipelineLayout(device, decalPipeLayout, nullptr);
    decalPipeLayout = {};
  }
  if (decalLayout) {
    vkDestroyDescriptorSetLayout(device, decalLayout, nullptr);
    decalLayout = {};
  }
}
std::shared_ptr<GpuImage> Engine::Impl::makeTarget(unsigned w, unsigned h,
                                                   VkFormat format,
                                                   VkImageUsageFlags usage,
                                                   VkSampleCountFlagBits samples) {
  auto tex = std::shared_ptr<GpuImage>(new GpuImage, [this](GpuImage *t) {
    if (shuttingDown) {
      if (t->view)
        vkDestroyImageView(device, t->view, nullptr);
      if (t->image)
        vmaDestroyImage(allocator, t->image, t->alloc);
    } else if (t->image || t->view) {
      pendingImages.push_back({t->image, t->view, t->alloc});
    }
    delete t;
  });
  tex->width = std::max(1u, w);
  tex->height = std::max(1u, h);
  tex->levels = 1;
  VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  c.imageType = VK_IMAGE_TYPE_2D;
  c.format = format;
  c.extent = {tex->width, tex->height, 1};
  c.mipLevels = 1;
  c.arrayLayers = 1;
  c.samples = samples;
  c.usage = usage;
  VmaAllocationCreateInfo ai{};
  ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  check(vmaCreateImage(allocator, &c, &ai, &tex->image, &tex->alloc, nullptr));
  VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  v.viewType = VK_IMAGE_VIEW_TYPE_2D;
  v.image = tex->image;
  v.format = format;
  VkImageAspectFlags aspect =
      (usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)
          ? VK_IMAGE_ASPECT_DEPTH_BIT
          : VK_IMAGE_ASPECT_COLOR_BIT;
  v.subresourceRange = {aspect, 0, 1, 0, 1};
  check(vkCreateImageView(device, &v, nullptr, &tex->view));
  return tex;
}
std::shared_ptr<GpuImage> Engine::Impl::makeShadowArray(unsigned size,
                                                       unsigned layers,
                                                       VkImageUsageFlags extraUsage) {
  layers = std::max(1u, layers);
  size = std::max(1u, size);
  auto tex = std::shared_ptr<GpuImage>(new GpuImage, [this](GpuImage *t) {
    if (shuttingDown) {
      for (auto lv : t->layerViews)
        if (lv)
          vkDestroyImageView(device, lv, nullptr);
      if (t->view)
        vkDestroyImageView(device, t->view, nullptr);
      if (t->image)
        vmaDestroyImage(allocator, t->image, t->alloc);
    } else {
      for (auto lv : t->layerViews)
        if (lv)
          pendingImages.push_back({VK_NULL_HANDLE, lv, nullptr});
      if (t->image || t->view)
        pendingImages.push_back({t->image, t->view, t->alloc});
    }
    delete t;
  });
  tex->width = size;
  tex->height = size;
  tex->levels = 1;
  tex->layers = layers;
  VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  c.imageType = VK_IMAGE_TYPE_2D;
  c.format = VK_FORMAT_D32_SFLOAT;
  c.extent = {size, size, 1};
  c.mipLevels = 1;
  c.arrayLayers = layers;
  c.samples = VK_SAMPLE_COUNT_1_BIT;
  c.usage = VK_IMAGE_USAGE_SAMPLED_BIT |
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | extraUsage;
  VmaAllocationCreateInfo ai{};
  ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  check(vmaCreateImage(allocator, &c, &ai, &tex->image, &tex->alloc, nullptr));
  VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  v.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
  v.image = tex->image;
  v.format = VK_FORMAT_D32_SFLOAT;
  v.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, layers};
  check(vkCreateImageView(device, &v, nullptr, &tex->view));
  tex->layerViews.resize(layers);
  for (unsigned i = 0; i < layers; ++i) {
    v.viewType = VK_IMAGE_VIEW_TYPE_2D;
    v.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, i, 1};
    check(vkCreateImageView(device, &v, nullptr, &tex->layerViews[i]));
  }
  return tex;
}
std::shared_ptr<GpuImage> Engine::Impl::makeVolume3D(uint32_t w, uint32_t h,
                                                     uint32_t d,
                                                     VkFormat format) {
  w = std::max(1u, w);
  h = std::max(1u, h);
  d = std::max(1u, d);
  auto tex = std::shared_ptr<GpuImage>(new GpuImage, [this](GpuImage *t) {
    if (shuttingDown) {
      if (t->view)
        vkDestroyImageView(device, t->view, nullptr);
      if (t->image)
        vmaDestroyImage(allocator, t->image, t->alloc);
    } else if (t->image || t->view) {
      pendingImages.push_back({t->image, t->view, t->alloc});
    }
    delete t;
  });
  tex->format = format;
  tex->width = w;
  tex->height = h;
  tex->depth = d;
  tex->levels = 1;
  tex->layers = 1;
  VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  c.imageType = VK_IMAGE_TYPE_3D;
  c.format = format;
  c.extent = {w, h, d};
  c.mipLevels = 1;
  c.arrayLayers = 1;
  c.samples = VK_SAMPLE_COUNT_1_BIT;
  c.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  VmaAllocationCreateInfo ai{};
  ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  check(vmaCreateImage(allocator, &c, &ai, &tex->image, &tex->alloc, nullptr));
  VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  v.viewType = VK_IMAGE_VIEW_TYPE_3D;
  v.image = tex->image;
  v.format = format;
  v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  check(vkCreateImageView(device, &v, nullptr, &tex->view));
  return tex;
}
void Engine::Impl::writeProbeEnv(EnvBlock &env, const Camera &cam) const {
  if (!probeEnabled || !probeTex || probeDims.x <= 0 || probeDims.y <= 0 ||
      probeDims.z <= 0) {
    env.probeCenter = glm::vec4(0.f);
    env.probeInvSize = glm::vec4(0.f);
    env.probeCellSize = glm::vec4(0.f);
    env.probeDims = glm::vec4(0.f);
    return;
  }
  const glm::vec3 safeSize = glm::max(probeSize, glm::vec3(1e-3f));
  const glm::dvec3 minCorner = probeCenter - 0.5 * glm::dvec3(safeSize);
  const glm::vec3 minRel = glm::vec3(minCorner - cam.position);
  const glm::vec3 invSize = 1.f / safeSize;
  const glm::vec3 cell = safeSize / glm::vec3(probeDims);
  const bool hasDepth = probeDepthTex && probeDepthOctRes > 0;
  env.probeCenter = {minRel, 1.f};
  env.probeInvSize = {invSize, std::max(0.f, probeBounceStrength)};
  env.probeCellSize = {cell, float(std::max(probeDepthOctRes, 1))};
  env.probeDims = {glm::vec3(probeDims), hasDepth ? 1.f : 0.f};
}
void Engine::Impl::syncProbeBinding(VkDescriptorSet set,
                                    std::shared_ptr<GpuImage> &bound,
                                    VkImageView &boundView,
                                    std::shared_ptr<GpuImage> &boundDepth,
                                    VkImageView &boundDepthView) {
  auto img = activeProbeImage();
  auto depthImg = activeProbeDepthImage();
  if (!set)
    return;
  VkDescriptorImageInfo infos[2]{};
  VkWriteDescriptorSet writes[2]{};
  uint32_t n = 0;
  if (img && boundView != img->view) {
    infos[n] = {uiSampler, img->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    writes[n] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 10, 0, 1,
                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &infos[n]};
    ++n;
    bound = img;
    boundView = img->view;
  }
  if (depthImg && boundDepthView != depthImg->view) {
    infos[n] = {uiSampler, depthImg->view,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    writes[n] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 11, 0, 1,
                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &infos[n]};
    ++n;
    boundDepth = depthImg;
    boundDepthView = depthImg->view;
  }
  if (n > 0)
    vkUpdateDescriptorSets(device, n, writes, 0, nullptr);
}
std::shared_ptr<GpuImage> Engine::Impl::makeImage(unsigned w, unsigned h,
                                                  VkFormat format, bool depth,
                                                  uint32_t mipLevels,
                                                  bool compressed, uint32_t slices) {
  require(slices == 1 || (slices > 1 && !depth && !compressed && mipLevels == 1),
          "Volume upload requires a single uncompressed color level");
  auto tex = std::shared_ptr<GpuImage>(new GpuImage, [this](GpuImage *t) {
    if (shuttingDown) {
      if (t->view)
        vkDestroyImageView(device, t->view, nullptr);
      if (t->image)
        vmaDestroyImage(allocator, t->image, t->alloc);
    } else if (t->image || t->view) {
      pendingImages.push_back({t->image, t->view, t->alloc});
    }
    delete t;
  });
  tex->format = format;
  tex->width = w;
  tex->height = h;
  tex->depth = slices;
  tex->levels = depth       ? 1
                : mipLevels ? mipLevels
                            : std::bit_width(std::max(w, h));
  VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  c.imageType = slices > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
  c.format = format;
  c.extent = {w, h, slices};
  c.mipLevels = tex->levels;
  c.arrayLayers = 1;
  c.samples = VK_SAMPLE_COUNT_1_BIT;
  c.usage = VK_IMAGE_USAGE_SAMPLED_BIT |
            (depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                   : (VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                      (compressed ? VkImageUsageFlags(0)
                                  : VK_IMAGE_USAGE_TRANSFER_SRC_BIT)));
  VmaAllocationCreateInfo ai{};
  ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  check(vmaCreateImage(allocator, &c, &ai, &tex->image, &tex->alloc, nullptr));
  VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  v.viewType = slices > 1 ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
  v.image = tex->image;
  v.format = format;
  v.subresourceRange = {VkImageAspectFlags(depth ? VK_IMAGE_ASPECT_DEPTH_BIT
                                                 : VK_IMAGE_ASPECT_COLOR_BIT),
                        0, tex->levels, 0, 1};
  check(vkCreateImageView(device, &v, nullptr, &tex->view));
  return tex;
}
namespace {
constexpr TextureUsage slotUsage(unsigned i) {
  switch (i) {
  case 0:
    return TextureUsage::Albedo;
  case 1:
    return TextureUsage::MetalRough;
  case 2:
    return TextureUsage::Normal;
  case 3:
    return TextureUsage::Occlusion;
  case 4:
    return TextureUsage::Emissive;
  case 5:
    return TextureUsage::DetailNormal;
  default:
    return TextureUsage::LinearData;
  }
}
bool isSrgbSlotUsage(TextureUsage usage) {
  return usage == TextureUsage::Albedo || usage == TextureUsage::Emissive;
}
size_t alignBytes16(std::vector<std::byte> &buf) {
  size_t off = (buf.size() + 15u) & ~size_t(15u);
  if (off > buf.size())
    buf.resize(off, std::byte{0});
  return off;
}
} // namespace

std::shared_ptr<PrecompressedTextures>
precompressAssetTextures(const std::vector<MeshData> &parts,
                         const std::atomic<bool> *cancel) {
  auto result = std::make_shared<PrecompressedTextures>();
  std::unordered_map<uint64_t, CompressedTexture> byHash;
  std::unordered_set<const Image *> retained;

  for (const auto &part : parts) {
    if (cancel && cancel->load(std::memory_order_acquire))
      return {};
    if (!part.material)
      continue;
    const Material &mat = *part.material;
    Texture inputs[] = {mat.albedo,    mat.metalRough, mat.normal,
                        mat.occlusion, mat.emissive,   mat.detailNormal};
    for (unsigned i = 0; i < 6; ++i) {
      if (cancel && cancel->load(std::memory_order_acquire))
        return {};
      const Texture &src = inputs[i];
      if (!src)
        continue;
      const TextureUsage usage = slotUsage(i);
      if (usage == TextureUsage::LinearData ||
          !shouldCompressTexture(src->width, src->height))
        continue;
      if (!src->width || !src->height || src->width > 16384 ||
          src->height > 16384 ||
          src->rgba.size() != size_t(src->width) * src->height * 4)
        continue;

      PrecompressedTextures::Key key{src.get(), usage};
      if (result->entries.contains(key))
        continue;

      const uint64_t hash = hashTextureContent(
          src->rgba.data(), src->rgba.size(), src->width, src->height, usage);
      PrecompressedTextures::Entry entry;
      entry.hash = hash;
      if (auto hit = byHash.find(hash); hit != byHash.end()) {
        entry.compressed = hit->second;
      } else {
        entry.compressed = loadOrCompressTexture(
            src->rgba.data(), src->width, src->height, usage, hash);
        byHash.emplace(hash, entry.compressed);
      }
      if (retained.insert(src.get()).second)
        result->keepAlive.push_back(src);
      result->entries.emplace(key, std::move(entry));
    }
  }
  return result;
}

PreparedAsset loadPreparedAsset(const std::filesystem::path &path,
                                bool compressTextures,
                                const std::atomic<bool> *cancel) {
  PreparedAsset out;
  if (cancel && cancel->load(std::memory_order_acquire))
    return out;
  out.parts = loadGltf(path);
  if (cancel && cancel->load(std::memory_order_acquire)) {
    out.parts.clear();
    return out;
  }
  if (compressTextures && !out.parts.empty()) {
    out.textures = precompressAssetTextures(out.parts, cancel);
    if (cancel && cancel->load(std::memory_order_acquire)) {
      out.parts.clear();
      out.textures.reset();
    }
  }
  return out;
}

std::shared_ptr<GpuImage> Engine::Impl::texture(Texture src,
                                                TextureUsage usage) {
  ImageKey key{src, usage};
  if (auto cached = textures[key].lock())
    return cached;
  require(src->width && src->height && src->width <= 16384 &&
              src->height <= 16384 &&
              src->rgba.size() == size_t(src->width) * src->height * 4,
          "Invalid RGBA8 texture");
  const PrecompressedTextures::Entry *pre = nullptr;
  if (activePrecompressed) {
    if (auto pit = activePrecompressed->entries.find({src.get(), usage});
        pit != activePrecompressed->entries.end())
      pre = &pit->second;
  }
  const uint64_t hash =
      pre ? pre->hash
          : hashTextureContent(src->rgba.data(), src->rgba.size(), src->width,
                               src->height, usage);
  ImageHashKey contentKey{src->width, src->height, usage, hash,
                          src->rgba.size()};
  if (auto it = textureByContent.find(contentKey);
      it != textureByContent.end()) {
    if (auto shared = it->second.lock()) {
      textures[key] = shared;
      return shared;
    }
    textureByContent.erase(it);
  }
  std::shared_ptr<GpuImage> tex;
  if (supportsBC && shouldCompressTexture(src->width, src->height) &&
      usage != TextureUsage::LinearData) {
    CompressedTexture localCt;
    const CompressedTexture &ct =
        (pre && !pre->compressed.data.empty())
            ? pre->compressed
            : (localCt = loadOrCompressTexture(src->rgba.data(), src->width,
                                               src->height, usage, hash));
    tex = makeImage(ct.width, ct.height, ct.format, false, ct.mipCount, true);
    const size_t baseOffset = alignBytes16(bytes);
    bytes.resize(baseOffset + ct.data.size());
    std::memcpy(bytes.data() + baseOffset, ct.data.data(), ct.data.size());
    std::vector<MipCopy> copies;
    copies.reserve(ct.mips.size());
    for (const auto &m : ct.mips)
      copies.push_back({baseOffset + m.offset, m.width, m.height});
    pending.push_back({tex, baseOffset, std::move(copies)});
  } else {
    const bool srgb = isSrgbSlotUsage(usage);
    tex = makeImage(src->width, src->height,
                    srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM,
                    false);
    const size_t offset = alignBytes16(bytes);
    bytes.resize(offset + src->rgba.size());
    std::memcpy(bytes.data() + offset, src->rgba.data(), src->rgba.size());
    pending.push_back({tex, offset, {}});
  }
  textures[key] = tex;
  textureByContent[contentKey] = tex;
  return tex;
}
std::shared_ptr<Surface>
Engine::Impl::surfaceFor(std::shared_ptr<const Material> mat) {
  if (auto existing = surfaces[mat].lock())
    return existing;
  if (surfaces.size() > 256) {
    std::erase_if(surfaces, [](auto &e) {
      return e.first.expired() || e.second.expired();
    });
    std::erase_if(textures, [](auto &e) {
      return e.first.first.expired() || e.second.expired();
    });
    std::erase_if(textureByContent,
                  [](auto &e) { return e.second.expired(); });
  }
  auto result = std::shared_ptr<Surface>(
      new Surface, [d = device, p = descriptors](Surface *s) {
        if (s->set)
          vkFreeDescriptorSets(d, p, 1, &s->set);
        delete s;
      });
  VkDescriptorSetAllocateInfo a{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                nullptr, descriptors, 1, &sets[1]};
  check(vkAllocateDescriptorSets(device, &a, &result->set));
  result->source = mat;
  result->alphaMode = mat->alphaMode;
  result->doubleSided = mat->doubleSided;
  result->hasNormal = bool(mat->normal);
  result->hasDetailNormal = bool(mat->detailNormal);
  result->hasMetalRough = bool(mat->metalRough);
  result->hasOcclusion = bool(mat->occlusion);
  result->hasEmissive = bool(mat->emissive);
  const float cutoff = mat->alphaMode == AlphaMode::Mask  ? mat->alphaCutoff
                       : mat->alphaMode == AlphaMode::Blend ? -2.0f
                                                            : -1.0f;
  result->factors = packMaterialFactors(
      mat->baseColor, mat->metallic, mat->emission, mat->roughness,
      mat->detailTiling, mat->detailStrength, mat->detailFadeDistance,
      mat->detailNormalAttenuation, mat->detailRoughness, mat->detailAlbedo,
      result->hasDetailNormal, mat->normal ? mat->normalScale : 0.f,
      mat->occlusionStrength, cutoff, mat->opacity, mat->uvScale,
      mat->uvOffset, mat->sss, mat->uv1Mask, result->hasMetalRough,
      result->hasOcclusion, result->hasEmissive);
  static Texture white =
      std::make_shared<Image>(Image{1, 1, {255, 255, 255, 255}});
  static Texture flatNormal =
      std::make_shared<Image>(Image{1, 1, {128, 128, 255, 255}});
  Texture inputs[] = {mat->albedo,    mat->metalRough, mat->normal,
                      mat->occlusion, mat->emissive,   mat->detailNormal};
  VkDescriptorImageInfo infos[6];
  VkWriteDescriptorSet writes[6]{};
  for (unsigned i = 0; i < 6; ++i) {
    auto &map = result->maps[i];
    Texture fallbackTex = (i == 5) ? flatNormal : white;
    map = texture(inputs[i] ? inputs[i] : fallbackTex, slotUsage(i));
    infos[i] = {sampler, map->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                 nullptr,
                 result->set,
                 i,
                 0,
                 1,
                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                 &infos[i]};
  }
  vkUpdateDescriptorSets(device, 6, writes, 0, nullptr);
  surfaces[mat] = result;
  return result;
}
std::shared_ptr<Surface> Engine::Impl::resolveOverride(
    const Geometry &g, const MaterialOverride *ov,
    std::array<glm::vec4, 4> &outFactors, AlphaMode &outAlphaMode,
    bool &outDoubleSided) {
  auto base = g.surface ? g.surface : fallback;
  outFactors = base->factors;
  outAlphaMode = base->alphaMode;
  outDoubleSided = base->doubleSided;
  if (!ov || !ov->enabled)
    return base;
  static const Material defaultMat{};
  const Material &bm = base->source ? *base->source : defaultMat;
  glm::vec3 baseColor = ov->hasBaseColor ? ov->baseColor : bm.baseColor;
  float metallic = ov->hasMetallic ? ov->metallic : bm.metallic;
  glm::vec3 emission = ov->hasEmission ? ov->emission : bm.emission;
  float roughness = ov->hasRoughness ? ov->roughness : bm.roughness;
  float occlusionStrength =
      ov->hasOcclusionStrength ? ov->occlusionStrength : bm.occlusionStrength;
  float opacity = ov->hasOpacity ? ov->opacity : bm.opacity;
  if (ov->hasAlphaMode)
    outAlphaMode = ov->alphaMode;
  float cutoffVal = ov->hasAlphaCutoff ? std::clamp(ov->alphaCutoff, 0.f, 1.f)
                                       : bm.alphaCutoff;
  const float cutoff = outAlphaMode == AlphaMode::Mask  ? cutoffVal
                       : outAlphaMode == AlphaMode::Blend ? -2.0f
                                                          : -1.0f;
  if (ov->hasDoubleSided)
    outDoubleSided = ov->doubleSided;
  glm::vec2 uvScale = ov->hasUvScale ? ov->uvScale : bm.uvScale;
  glm::vec2 uvOffset = ov->hasUvOffset ? ov->uvOffset : bm.uvOffset;
  const bool hasNormalTex = base->hasNormal || bool(ov->normalTex);
  float normalScaleVal = base->hasNormal ? bm.normalScale : 0.f;
  if (ov->hasNormalScale)
    normalScaleVal = hasNormalTex ? ov->normalScale : 0.f;
  else if (ov->normalTex && !base->hasNormal)
    normalScaleVal = 1.f;
  const bool hasDetailTex = base->hasDetailNormal || bool(ov->detailNormalTex);
  float detailTilingVal =
      ov->hasDetailTiling ? ov->detailTiling : bm.detailTiling;
  float detailStrengthVal =
      ov->hasDetailStrength ? ov->detailStrength : bm.detailStrength;
  float detailFadeVal =
      ov->hasDetailFadeDistance ? ov->detailFadeDistance : bm.detailFadeDistance;
  float detailAttenVal = ov->hasDetailNormalAttenuation
                             ? ov->detailNormalAttenuation
                             : bm.detailNormalAttenuation;
  float detailRoughVal =
      ov->hasDetailRoughness ? ov->detailRoughness : bm.detailRoughness;
  float detailAlbedoVal =
      ov->hasDetailAlbedo ? ov->detailAlbedo : bm.detailAlbedo;
  float sssVal = ov->hasSss ? ov->sss : bm.sss;
  const bool hasMetalRoughTex = base->hasMetalRough || bool(ov->metalRoughTex);
  const bool hasOcclusionTex = base->hasOcclusion || bool(ov->occlusionTex);
  const bool hasEmissiveTex = base->hasEmissive || bool(ov->emissiveTex);
  outFactors = packMaterialFactors(
      baseColor, metallic, emission, roughness, detailTilingVal,
      detailStrengthVal, detailFadeVal, detailAttenVal, detailRoughVal,
      detailAlbedoVal, hasDetailTex, normalScaleVal, occlusionStrength, cutoff,
      opacity, uvScale, uvOffset, sssVal, bm.uv1Mask, hasMetalRoughTex,
      hasOcclusionTex, hasEmissiveTex);
  if (!ov->hasAnyTexture())
    return base;
  OverrideSurfaceKey key{base.get(),
                         ov->albedoTex.get(),
                         ov->metalRoughTex.get(),
                         ov->normalTex.get(),
                         ov->occlusionTex.get(),
                         ov->emissiveTex.get(),
                         ov->detailNormalTex.get()};
  if (auto existing = overrideSurfaces[key].lock())
    return existing;
  if (overrideSurfaces.size() > 256)
    std::erase_if(overrideSurfaces,
                  [](auto &e) { return e.second.expired(); });
  auto result = std::shared_ptr<Surface>(
      new Surface, [d = device, p = descriptors](Surface *s) {
        if (s->set)
          vkFreeDescriptorSets(d, p, 1, &s->set);
        delete s;
      });
  VkDescriptorSetAllocateInfo a{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                nullptr, descriptors, 1, &sets[1]};
  check(vkAllocateDescriptorSets(device, &a, &result->set));
  result->source = base->source;
  result->alphaMode = outAlphaMode;
  result->doubleSided = outDoubleSided;
  result->hasNormal = hasNormalTex;
  result->hasDetailNormal = hasDetailTex;
  result->hasMetalRough = hasMetalRoughTex;
  result->hasOcclusion = hasOcclusionTex;
  result->hasEmissive = hasEmissiveTex;
  result->factors = outFactors;
  Texture overrides[] = {ov->albedoTex,    ov->metalRoughTex, ov->normalTex,
                         ov->occlusionTex, ov->emissiveTex,   ov->detailNormalTex};
  VkDescriptorImageInfo infos[6];
  VkWriteDescriptorSet writes[6]{};
  for (unsigned i = 0; i < 6; ++i) {
    auto &map = result->maps[i];
    map = overrides[i] ? texture(overrides[i], slotUsage(i)) : base->maps[i];
    infos[i] = {sampler, map->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                 nullptr,
                 result->set,
                 i,
                 0,
                 1,
                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                 &infos[i]};
  }
  vkUpdateDescriptorSets(device, 6, writes, 0, nullptr);
  overrideSurfaces[key] = result;
  return result;
}
void Engine::Impl::uploadImages(VkCommandBuffer cmd, Slot &s) {
  constexpr auto dst = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 src = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
  for (auto &job : pending) {
    auto &t = *job.image;
    auto barrier = [&](unsigned level, unsigned count, VkImageLayout old,
                       VkImageLayout next) {
      VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
      b.image = t.image;
      b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      b.oldLayout = old;
      b.newLayout = next;
      b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, count, 0, 1};
      b.srcAccessMask = old == src   ? VK_ACCESS_TRANSFER_READ_BIT
                        : old == dst ? VK_ACCESS_TRANSFER_WRITE_BIT
                                     : 0;
      b.dstAccessMask = next == src   ? VK_ACCESS_TRANSFER_READ_BIT
                        : next == dst ? VK_ACCESS_TRANSFER_WRITE_BIT
                                      : VK_ACCESS_SHADER_READ_BIT;
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           next == src || next == dst
                               ? VK_PIPELINE_STAGE_TRANSFER_BIT
                               : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                           0, 0, nullptr, 0, nullptr, 1, &b);
    };
    barrier(0, t.levels, VK_IMAGE_LAYOUT_UNDEFINED, dst);
    if (!job.mips.empty()) {
      std::vector<VkBufferImageCopy> mipCopies;
      mipCopies.reserve(job.mips.size());
      for (uint32_t lvl = 0; lvl < uint32_t(job.mips.size()); ++lvl) {
        const auto &m = job.mips[lvl];
        VkBufferImageCopy copy{};
        copy.bufferOffset = m.offset;
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, lvl, 0, 1};
        copy.imageExtent = {m.width, m.height, 1};
        mipCopies.push_back(copy);
      }
      vkCmdCopyBufferToImage(cmd, s.staging.data.b, t.image, dst,
                             uint32_t(mipCopies.size()), mipCopies.data());
      barrier(0, t.levels, dst, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      s.uploaded.push_back(job.image);
      continue;
    }
    VkBufferImageCopy copy{};
    copy.bufferOffset = job.offset;
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {t.width, t.height, t.depth};
    vkCmdCopyBufferToImage(cmd, s.staging.data.b, t.image, dst, 1, &copy);
    int w = t.width, h = t.height;
    for (unsigned i = 1; i < t.levels; ++i) {
      barrier(i - 1, 1, dst, src);
      VkImageBlit blit{};
      blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 0, 1};
      blit.srcOffsets[1] = {w, h, 1};
      w = std::max(1, w / 2);
      h = std::max(1, h / 2);
      blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1};
      blit.dstOffsets[1] = {w, h, 1};
      vkCmdBlitImage(cmd, t.image, src, t.image, dst, 1, &blit,
                     VK_FILTER_LINEAR);
    }
    if (t.levels > 1)
      barrier(0, t.levels - 1, src, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    barrier(t.levels - 1, 1, dst, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    s.uploaded.push_back(job.image);
  }
  pending.clear();
}
} // namespace fr
