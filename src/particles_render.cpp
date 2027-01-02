#include "backend.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace fr {
namespace {

constexpr uint32_t particleVert[] =
#include "particle.vert.inc"
    ;
constexpr uint32_t particleFrag[] =
#include "particle.frag.inc"
    ;

struct ParticlePush {
  glm::mat4 camVP;
  glm::vec4 camRight; // xyz = right, w = nearPlane
  glm::vec4 camUp;    // xyz = up, w = time
  glm::vec4 camFwd;   // xyz = forward, w = 0
};

const Texture &defaultParticleWhite() {
  static Texture tex =
      std::make_shared<Image>(Image{1, 1, {255, 255, 255, 255}});
  return tex;
}

// Tileable 256x256 RGBA8 procedural noise LUT for photorealistic fire/smoke/heat haze:
//   R = 5-octave periodic Perlin gradient fBM (smooth domain warp & billowing volume)
//   G = 5-octave periodic ridged multifractal (crisp licking veins & serrated tongues)
//   B = 2-octave periodic Worley cellular (1 - F1) (organic cavities & lacy soot breakup)
//   A = high-frequency gradient + ridged micro-detail (sharp close-up edge wisps)
const Texture &defaultParticleNoise() {
  static Texture tex = []() -> Texture {
    constexpr uint32_t kSize = 256;
    constexpr float kTwoPiOver8 = 0.7853981633974483f;
    static const std::array<float, 8> kGradX = {
        std::cos(0.f * kTwoPiOver8), std::cos(1.f * kTwoPiOver8),
        std::cos(2.f * kTwoPiOver8), std::cos(3.f * kTwoPiOver8),
        std::cos(4.f * kTwoPiOver8), std::cos(5.f * kTwoPiOver8),
        std::cos(6.f * kTwoPiOver8), std::cos(7.f * kTwoPiOver8)};
    static const std::array<float, 8> kGradY = {
        std::sin(0.f * kTwoPiOver8), std::sin(1.f * kTwoPiOver8),
        std::sin(2.f * kTwoPiOver8), std::sin(3.f * kTwoPiOver8),
        std::sin(4.f * kTwoPiOver8), std::sin(5.f * kTwoPiOver8),
        std::sin(6.f * kTwoPiOver8), std::sin(7.f * kTwoPiOver8)};

    auto hash2 = [](uint32_t ix, uint32_t iy, uint32_t seed) -> uint32_t {
      uint32_t h = ix * 374761393u + iy * 668265263u + seed * 1442695041u;
      h = (h ^ (h >> 13u)) * 1274126177u;
      return h ^ (h >> 16u);
    };
    auto wrapMod = [](int v, int p) -> uint32_t {
      int m = v % p;
      return uint32_t(m < 0 ? m + p : m);
    };
    auto perlin = [&](float u, float v, int period, uint32_t seed) -> float {
      const float x = u * float(period);
      const float y = v * float(period);
      const int ix = int(std::floor(x));
      const int iy = int(std::floor(y));
      const float fx = x - float(ix);
      const float fy = y - float(iy);
      const float su = fx * fx * fx * (fx * (fx * 6.f - 15.f) + 10.f);
      const float sv = fy * fy * fy * (fy * (fy * 6.f - 15.f) + 10.f);
      const uint32_t x0 = wrapMod(ix, period);
      const uint32_t x1 = wrapMod(ix + 1, period);
      const uint32_t y0 = wrapMod(iy, period);
      const uint32_t y1 = wrapMod(iy + 1, period);
      const uint32_t g00 = hash2(x0, y0, seed) & 7u;
      const uint32_t g10 = hash2(x1, y0, seed) & 7u;
      const uint32_t g01 = hash2(x0, y1, seed) & 7u;
      const uint32_t g11 = hash2(x1, y1, seed) & 7u;
      const float n00 = kGradX[g00] * fx + kGradY[g00] * fy;
      const float n10 = kGradX[g10] * (fx - 1.f) + kGradY[g10] * fy;
      const float n01 = kGradX[g01] * fx + kGradY[g01] * (fy - 1.f);
      const float n11 = kGradX[g11] * (fx - 1.f) + kGradY[g11] * (fy - 1.f);
      const float nx0 = n00 + (n10 - n00) * su;
      const float nx1 = n01 + (n11 - n01) * su;
      return nx0 + (nx1 - nx0) * sv;
    };
    auto fbm = [&](float u, float v, int basePeriod, int octaves, uint32_t seed,
                   float gain) -> float {
      float acc = 0.f, amp = 0.5f, norm = 0.f;
      int p = basePeriod;
      for (int o = 0; o < octaves; ++o) {
        acc += amp * perlin(u, v, p, seed + uint32_t(o) * 31u);
        norm += amp;
        amp *= gain;
        p *= 2;
      }
      return std::clamp(acc / norm * 0.9f + 0.5f, 0.f, 1.f);
    };
    auto ridged = [&](float u, float v, int basePeriod, int octaves,
                      uint32_t seed) -> float {
      float acc = 0.f, amp = 0.5f, norm = 0.f, weight = 1.f;
      int p = basePeriod;
      for (int o = 0; o < octaves; ++o) {
        const float n = perlin(u, v, p, seed + uint32_t(o) * 47u);
        float r = std::clamp(1.f - std::abs(n * 1.45f), 0.f, 1.f);
        r = r * r * weight;
        weight = std::clamp(r * 1.8f, 0.15f, 1.f);
        acc += r * amp;
        norm += amp;
        amp *= 0.52f;
        p *= 2;
      }
      return std::clamp(acc / norm, 0.f, 1.f);
    };
    auto worley = [&](float u, float v, int cells, uint32_t seed) -> float {
      const float x = u * float(cells);
      const float y = v * float(cells);
      const int ix = int(std::floor(x));
      const int iy = int(std::floor(y));
      const float fx = x - float(ix);
      const float fy = y - float(iy);
      float minD2 = 9.f;
      for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
          const uint32_t nx = wrapMod(ix + dx, cells);
          const uint32_t ny = wrapMod(iy + dy, cells);
          const float px = float(hash2(nx, ny, seed) & 0xFFFFu) * (1.f / 65535.f);
          const float py =
              float(hash2(nx, ny, seed + 97u) & 0xFFFFu) * (1.f / 65535.f);
          const float ddx = float(dx) + px - fx;
          const float ddy = float(dy) + py - fy;
          minD2 = std::min(minD2, ddx * ddx + ddy * ddy);
        }
      }
      return std::clamp(1.f - std::sqrt(minD2), 0.f, 1.f);
    };

    Image img;
    img.width = kSize;
    img.height = kSize;
    img.rgba.resize(size_t(kSize) * size_t(kSize) * 4u);
    const float invSize = 1.f / float(kSize);
    for (uint32_t y = 0; y < kSize; ++y) {
      const float v = (float(y) + 0.5f) * invSize;
      for (uint32_t x = 0; x < kSize; ++x) {
        const float u = (float(x) + 0.5f) * invSize;
        float r = fbm(u, v, 4, 5, 101u, 0.52f);
        const float g = ridged(u, v, 5, 5, 313u);
        float b = 0.65f * worley(u, v, 6, 701u) + 0.35f * worley(u, v, 12, 919u);
        float a = 0.55f * fbm(u, v, 10, 4, 1301u, 0.55f) +
                  0.45f * ridged(u, v, 12, 3, 1511u);
        r = std::clamp((r - 0.14f) / 0.72f, 0.f, 1.f);
        b = std::clamp((b - 0.12f) / 0.80f, 0.f, 1.f);
        a = std::clamp((a - 0.12f) / 0.76f, 0.f, 1.f);
        const size_t idx = (size_t(y) * kSize + x) * 4u;
        img.rgba[idx + 0] = uint8_t(r * 255.f + 0.5f);
        img.rgba[idx + 1] = uint8_t(g * 255.f + 0.5f);
        img.rgba[idx + 2] = uint8_t(b * 255.f + 0.5f);
        img.rgba[idx + 3] = uint8_t(a * 255.f + 0.5f);
      }
    }
    return std::make_shared<Image>(std::move(img));
  }();
  return tex;
}

} // namespace

void Engine::Impl::initParticles() {
  VkDescriptorSetLayoutBinding bind[] = {
      {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
       VK_SHADER_STAGE_VERTEX_BIT, nullptr},
      {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
  VkDescriptorSetLayoutCreateInfo lc{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  lc.bindingCount = 5;
  lc.pBindings = bind;
  check(vkCreateDescriptorSetLayout(device, &lc, nullptr, &particleLayout));

  VkPushConstantRange pr{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ParticlePush)};
  VkDescriptorSetLayout layArr[] = {sets[0], particleLayout};
  VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pl.setLayoutCount = 2;
  pl.pSetLayouts = layArr;
  pl.pushConstantRangeCount = 1;
  pl.pPushConstantRanges = &pr;
  check(vkCreatePipelineLayout(device, &pl, nullptr, &particlePipeLayout));

  constexpr uint32_t totalSets = 2 * kParticleMaxSetsPerSlot;
  VkDescriptorPoolSize poolSize[] = {
      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, totalSets * 4},
      {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, totalSets}};
  VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pci.maxSets = totalSets;
  pci.poolSizeCount = 2;
  pci.pPoolSizes = poolSize;
  check(vkCreateDescriptorPool(device, &pci, nullptr, &particlePool));
}

void Engine::Impl::cleanupParticleTargets() {
  for (auto *pipe :
       {&particleAlphaPipeline, &particleAddPipeline, &particleDistortPipeline}) {
    if (*pipe) {
      vkDestroyPipeline(device, *pipe, nullptr);
      *pipe = {};
    }
  }
  for (int s = 0; s < 2; ++s) {
    for (uint32_t i = 0; i < kParticleMaxSetsPerSlot; ++i) {
      particleBoundDepth[s][i] = {};
      particleBoundRefract[s][i] = {};
      particleBoundTex[s][i] = {};
      particleBoundNoise[s][i] = {};
      particleBoundBuf[s][i] = {};
      particleBoundBufSize[s][i] = 0;
    }
  }
}

void Engine::Impl::shutdownParticles() {
  cleanupParticleTargets();
  particles.clear();
  particleTextures.clear();
  particleTexImages.clear();
  usedParticleImages.clear();
  particleFallbackTex.reset();
  particleNoiseTex.reset();
  for (auto &s : slots)
    destroy(s.particleBuf);
  if (particlePool) {
    vkDestroyDescriptorPool(device, particlePool, nullptr);
    particlePool = {};
  }
  if (particlePipeLayout) {
    vkDestroyPipelineLayout(device, particlePipeLayout, nullptr);
    particlePipeLayout = {};
  }
  if (particleLayout) {
    vkDestroyDescriptorSetLayout(device, particleLayout, nullptr);
    particleLayout = {};
  }
  for (int s = 0; s < 2; ++s)
    for (uint32_t i = 0; i < kParticleMaxSetsPerSlot; ++i)
      particleSets[s][i] = {};
}

void Engine::Impl::prepareParticleTextures() {
  usedParticleImages.clear();
  particleTexImages.clear();
  if (particles.empty())
    return;
  if (!particleFallbackTex)
    particleFallbackTex = texture(defaultParticleWhite(), TextureUsage::Albedo);
  if (!particleNoiseTex)
    particleNoiseTex =
        texture(defaultParticleNoise(), TextureUsage::LinearData);
  particleTexImages.reserve(particleTextures.size() + 1);
  particleTexImages.push_back(particleFallbackTex);
  usedParticleImages.push_back(particleFallbackTex);
  usedParticleImages.push_back(particleNoiseTex);
  for (const auto &tex : particleTextures) {
    if (tex) {
      auto img = texture(tex, TextureUsage::Albedo);
      particleTexImages.push_back(img);
      usedParticleImages.push_back(img);
    } else {
      particleTexImages.push_back(particleFallbackTex);
    }
  }
}

void Engine::Impl::ensureParticleResources() {
  if (particleAlphaPipeline && particleAddPipeline && particleDistortPipeline)
    return;

  VkPipelineShaderStageCreateInfo stages[2]{};
  auto makeStage = [&](int idx, const uint32_t *code, size_t size,
                       VkShaderStageFlagBits stage) {
    VkShaderModuleCreateInfo mc{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mc.pCode = code;
    mc.codeSize = size;
    stages[idx].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[idx].stage = stage;
    stages[idx].pName = "main";
    check(vkCreateShaderModule(device, &mc, nullptr, &stages[idx].module));
  };
  makeStage(0, particleVert, sizeof(particleVert), VK_SHADER_STAGE_VERTEX_BIT);
  try {
    makeStage(1, particleFrag, sizeof(particleFrag),
              VK_SHADER_STAGE_FRAGMENT_BIT);
  } catch (...) {
    vkDestroyShaderModule(device, stages[0].module, nullptr);
    throw;
  }

  VkPipelineVertexInputStateCreateInfo vi{
      VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo ia{
      VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkViewport vp{0, 0, float(extent.width), float(extent.height), 0, 1};
  VkRect2D sc{{}, extent};
  VkPipelineViewportStateCreateInfo vs{
      VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  vs.viewportCount = vs.scissorCount = 1;
  vs.pViewports = &vp;
  vs.pScissors = &sc;
  VkPipelineRasterizationStateCreateInfo rs{
      VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rs.lineWidth = 1.f;
  rs.cullMode = VK_CULL_MODE_NONE;
  rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  VkPipelineMultisampleStateCreateInfo ms{
      VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineDepthStencilStateCreateInfo ds{
      VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  ds.depthTestEnable = VK_TRUE;
  ds.depthWriteEnable = VK_FALSE;
  ds.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL; // Reverse-Z

  // Blend RGB only so hdrTarget.a (ambient ratio for GTAO) is preserved cleanly.
  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT;
  blend.blendEnable = VK_TRUE;
  blend.colorBlendOp = VK_BLEND_OP_ADD;
  blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
  blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
  blend.alphaBlendOp = VK_BLEND_OP_ADD;

  VkPipelineColorBlendStateCreateInfo bs{
      VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  bs.attachmentCount = 1;
  bs.pAttachments = &blend;

  VkPipelineRenderingCreateInfo ri{
      VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  ri.colorAttachmentCount = 1;
  ri.pColorAttachmentFormats = &hdrFormat;
  ri.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
  VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dsi{
      VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dsi.dynamicStateCount = 2;
  dsi.pDynamicStates = dyn;

  VkGraphicsPipelineCreateInfo pc{
      VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &ri};
  pc.stageCount = 2;
  pc.pStages = stages;
  pc.pVertexInputState = &vi;
  pc.pInputAssemblyState = &ia;
  pc.pViewportState = &vs;
  pc.pRasterizationState = &rs;
  pc.pMultisampleState = &ms;
  pc.pDepthStencilState = &ds;
  pc.pColorBlendState = &bs;
  pc.pDynamicState = &dsi;
  pc.layout = particlePipeLayout;

  auto build = [&](VkPipeline &out, VkBlendFactor srcRGB, VkBlendFactor dstRGB) {
    if (out)
      return;
    blend.srcColorBlendFactor = srcRGB;
    blend.dstColorBlendFactor = dstRGB;
    check(vkCreateGraphicsPipelines(device, {}, 1, &pc, nullptr, &out));
  };
  try {
    build(particleAlphaPipeline, VK_BLEND_FACTOR_SRC_ALPHA,
          VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
    build(particleAddPipeline, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE);
    build(particleDistortPipeline, VK_BLEND_FACTOR_SRC_ALPHA,
          VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
  } catch (...) {
    for (auto &st : stages)
      vkDestroyShaderModule(device, st.module, nullptr);
    throw;
  }
  for (auto &st : stages)
    vkDestroyShaderModule(device, st.module, nullptr);
}

void Engine::Impl::particlePass(VkCommandBuffer cmd, Slot &s, const Camera &cam,
                                VkRect2D area) {
  if (particles.empty())
    return;

  ensureParticleResources();

  const uint32_t total = uint32_t(std::min<size_t>(particles.size(), 16384));
  const size_t nbytes = size_t(total) * sizeof(ParticleInstance);
  reserve(s.particleBuf, nbytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
  std::memcpy(s.particleBuf.mapped, particles.data(), nbytes);
  check(vmaFlushAllocation(allocator, s.particleBuf.data.alloc, 0, nbytes));

  const float aspect = area.extent.height
                           ? float(area.extent.width) / float(area.extent.height)
                           : 1.f;
  const glm::quat rot = glm::normalize(cam.rotation);
  const float timeSec =
      std::chrono::duration<float>(std::chrono::steady_clock::now() - startTime)
          .count();

  ParticlePush pc{};
  pc.camVP = cameraProjection(cam, aspect) * cameraViewMatrix(cam);
  pc.camRight = {rot * glm::vec3(1.f, 0.f, 0.f), cam.nearPlane};
  pc.camUp = {rot * glm::vec3(0.f, 1.f, 0.f), timeSec};
  pc.camFwd = {rot * glm::vec3(0.f, 0.f, -1.f), 0.f};

  // Compute tight screen-space union rect of all active Distort particles so we only
  // copy the needed sub-region of hdrTarget when water/fluid didn't already copy full-screen.
  bool hasDistort = false;
  bool distortFullScreen = false;
  int32_t dMinX = int32_t(area.offset.x + area.extent.width);
  int32_t dMinY = int32_t(area.offset.y + area.extent.height);
  int32_t dMaxX = int32_t(area.offset.x);
  int32_t dMaxY = int32_t(area.offset.y);
  const int32_t maxDim = int32_t(std::max(extent.width, extent.height));
  const glm::vec3 camFwd = pc.camFwd;
  for (uint32_t i = 0; i < total; ++i) {
    const auto &pt = particles[i];
    if ((pt.meta.x & 0xFu) != uint32_t(ParticleBlend::Distort))
      continue;
    hasDistort = true;
    if (distortFullScreen)
      continue;
    const glm::vec3 center = glm::vec3(pt.posSize);
    float r = std::max(pt.posSize.w, 0.001f) * 0.85f;
    if (((pt.meta.x >> 4u) & 0xFu) == 1u)
      r += glm::length(glm::vec3(pt.velRot)) * std::max(pt.params.z, 0.f) * 0.35f;
    const float viewZ = glm::dot(center, camFwd);
    if (viewZ + r <= cam.nearPlane)
      continue;
    if (viewZ - r <= cam.nearPlane) {
      distortFullScreen = true;
      continue;
    }
    float ndcMinX = 1.f, ndcMinY = 1.f, ndcMaxX = -1.f, ndcMaxY = -1.f;
    bool clipped = false;
    for (int corner = 0; corner < 8; ++corner) {
      const glm::vec3 c = center + glm::vec3((corner & 1) ? r : -r,
                                             (corner & 2) ? r : -r,
                                             (corner & 4) ? r : -r);
      const glm::vec4 clip = pc.camVP * glm::vec4(c, 1.f);
      if (clip.w <= 1e-4f) {
        clipped = true;
        break;
      }
      const float nx = clip.x / clip.w;
      const float ny = clip.y / clip.w;
      ndcMinX = std::min(ndcMinX, nx);
      ndcMinY = std::min(ndcMinY, ny);
      ndcMaxX = std::max(ndcMaxX, nx);
      ndcMaxY = std::max(ndcMaxY, ny);
    }
    if (clipped) {
      distortFullScreen = true;
      continue;
    }
    if (ndcMaxX < -1.f || ndcMinX > 1.f || ndcMaxY < -1.f || ndcMinY > 1.f)
      continue;
    const float distAtten = 1.f / (1.f + std::max(viewZ - r, 0.f) * 0.06f);
    const int32_t margin =
        int32_t(std::ceil(float(maxDim) * std::max(pt.params.w, 0.f) * distAtten * 2.6f)) + 8;
    const float px0 = float(area.offset.x) + (std::clamp(ndcMinX, -1.f, 1.f) * 0.5f + 0.5f) * float(area.extent.width);
    const float px1 = float(area.offset.x) + (std::clamp(ndcMaxX, -1.f, 1.f) * 0.5f + 0.5f) * float(area.extent.width);
    const float py0 = float(area.offset.y) + (std::clamp(ndcMinY, -1.f, 1.f) * 0.5f + 0.5f) * float(area.extent.height);
    const float py1 = float(area.offset.y) + (std::clamp(ndcMaxY, -1.f, 1.f) * 0.5f + 0.5f) * float(area.extent.height);
    dMinX = std::min(dMinX, int32_t(std::floor(px0)) - margin);
    dMinY = std::min(dMinY, int32_t(std::floor(py0)) - margin);
    dMaxX = std::max(dMaxX, int32_t(std::ceil(px1)) + margin);
    dMaxY = std::max(dMaxY, int32_t(std::ceil(py1)) + margin);
  }

  if (hasDistort) {
    if (distortFullScreen) {
      snapshotRefraction(cmd);
    } else {
      const int32_t aX0 = area.offset.x;
      const int32_t aY0 = area.offset.y;
      const int32_t aX1 = area.offset.x + int32_t(area.extent.width);
      const int32_t aY1 = area.offset.y + int32_t(area.extent.height);
      const int32_t rx0 = std::clamp(dMinX, aX0, aX1);
      const int32_t ry0 = std::clamp(dMinY, aY0, aY1);
      const int32_t rx1 = std::clamp(dMaxX, aX0, aX1);
      const int32_t ry1 = std::clamp(dMaxY, aY0, aY1);
      if (rx1 > rx0 && ry1 > ry0) {
        VkRect2D region{{rx0, ry0}, {uint32_t(rx1 - rx0), uint32_t(ry1 - ry0)}};
        snapshotRefraction(cmd, &region);
      }
    }
  }

  const auto &texViews = particleTexImages;
  if (texViews.empty())
    return;

  constexpr auto readOnly = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  constexpr auto depthRead = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
  constexpr auto tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                         VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;

  transition(cmd, depthTarget->image, readOnly, depthRead,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             tests | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             VK_ACCESS_SHADER_READ_BIT,
             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                 VK_ACCESS_SHADER_READ_BIT,
             true);

  VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  a.imageView = hdrTarget->view;
  a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingAttachmentInfo z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  z.imageView = depthTarget->view;
  z.imageLayout = depthRead;
  z.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  z.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea.extent = extent;
  info.layerCount = 1;
  info.colorAttachmentCount = 1;
  info.pColorAttachments = &a;
  info.pDepthAttachment = &z;

  VkViewport vp{float(area.offset.x),
                float(area.offset.y),
                float(area.extent.width),
                float(area.extent.height),
                0,
                1};
  vkCmdBeginRendering(cmd, &info);
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdSetScissor(cmd, 0, 1, &area);
  vkCmdPushConstants(cmd, particlePipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                     sizeof(pc), &pc);

  const unsigned slotIdx = current;
  uint32_t nextSet = 0;
  auto bindBatchSet = [&](VkImageView texView) -> VkDescriptorSet {
    if (nextSet >= kParticleMaxSetsPerSlot)
      return VK_NULL_HANDLE;
    uint32_t idx = nextSet++;
    VkDescriptorSet &ds = particleSets[slotIdx][idx];
    if (!ds) {
      VkDescriptorSetAllocateInfo ai{
          VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, particlePool,
          1, &particleLayout};
      check(vkAllocateDescriptorSets(device, &ai, &ds));
    }
    VkImageView refractView =
        (refractColor && refractReady) ? refractColor->view : texView;
    VkDescriptorImageInfo iDepth{depthSampler, depthTarget->view, depthRead};
    VkDescriptorImageInfo iRefract{bloomSampler, refractView, readOnly};
    VkDescriptorImageInfo iTex{sampler, texView, readOnly};
    VkImageView noiseView =
        particleNoiseTex ? particleNoiseTex->view : texView;
    VkDescriptorImageInfo iNoise{sampler, noiseView, readOnly};
    VkDescriptorBufferInfo bInfo{s.particleBuf.data.b, 0, nbytes};
    if (particleBoundDepth[slotIdx][idx] != depthTarget->view ||
        particleBoundRefract[slotIdx][idx] != refractView ||
        particleBoundTex[slotIdx][idx] != texView ||
        particleBoundNoise[slotIdx][idx] != noiseView ||
        particleBoundBuf[slotIdx][idx] != s.particleBuf.data.b ||
        particleBoundBufSize[slotIdx][idx] != nbytes) {
      VkWriteDescriptorSet ws[5]{
          {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, 0, 0, 1,
           VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iDepth},
          {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, 1, 0, 1,
           VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iRefract},
          {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, 2, 0, 1,
           VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iTex},
          {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, 3, 0, 1,
           VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bInfo},
          {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, 4, 0, 1,
           VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iNoise}};
      vkUpdateDescriptorSets(device, 5, ws, 0, nullptr);
      particleBoundDepth[slotIdx][idx] = depthTarget->view;
      particleBoundRefract[slotIdx][idx] = refractView;
      particleBoundTex[slotIdx][idx] = texView;
      particleBoundNoise[slotIdx][idx] = noiseView;
      particleBoundBuf[slotIdx][idx] = s.particleBuf.data.b;
      particleBoundBufSize[slotIdx][idx] = nbytes;
    }
    return ds;
  };

  // Batch consecutive draws sharing (blendMode, textureIndex) to keep descriptor sets minimal & portable.
  VkPipeline activePipe = VK_NULL_HANDLE;
  VkDescriptorSet activeSet = VK_NULL_HANDLE;
  uint32_t i = 0;
  while (i < total) {
    const uint32_t blend = particles[i].meta.x & 0xFu;
    const uint32_t texIdx = (particles[i].meta.x >> 16u) & 0xFFFFu;
    uint32_t end = i + 1;
    while (end < total &&
           (particles[end].meta.x & 0xFu) == blend &&
           ((particles[end].meta.x >> 16u) & 0xFFFFu) == texIdx) {
      ++end;
    }
    VkPipeline targetPipe = blend == uint32_t(ParticleBlend::Additive)
                                ? particleAddPipeline
                            : blend == uint32_t(ParticleBlend::Distort)
                                ? particleDistortPipeline
                                : particleAlphaPipeline;
    if (targetPipe != activePipe) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, targetPipe);
      activePipe = targetPipe;
    }
    const uint32_t safeTexIdx =
        texIdx < texViews.size() ? texIdx : 0u;
    VkDescriptorSet ds = bindBatchSet(texViews[safeTexIdx]->view);
    if (!ds)
      break;
    if (ds != activeSet) {
      VkDescriptorSet descSets[] = {s.lighting, ds};
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              particlePipeLayout, 0, 2, descSets, 0, nullptr);
      activeSet = ds;
    }
    vkCmdDraw(cmd, 6, end - i, 0, i);
    i = end;
  }

  vkCmdEndRendering(cmd);

  transition(cmd, depthTarget->image, depthRead, readOnly,
             tests | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                 VK_ACCESS_SHADER_READ_BIT,
             VK_ACCESS_SHADER_READ_BIT, true);
}

void Engine::setParticles(std::span<const ParticleInstance> list,
                          std::span<const Texture> textures) {
  p->particles.assign(list.begin(), list.end());
  p->particleTextures.assign(textures.begin(), textures.end());
}

} // namespace fr
