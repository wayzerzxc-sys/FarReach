#include "backend.hpp"
#include "Water.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace fr {
namespace {
constexpr uint32_t rtGridVert[] =
#include "grid.vert.inc"
    ;
constexpr uint32_t rtGridFrag[] =
#include "grid.frag.inc"
    ;
constexpr uint32_t rtPostVert[] =
#include "post.vert.inc"
    ;
constexpr uint32_t rtPostFrag[] =
#include "post.frag.inc"
    ;

void transitionRtArray(VkCommandBuffer cmd, VkImage im, uint32_t layers,
                       VkImageLayout old, VkImageLayout to,
                       VkPipelineStageFlags src, VkPipelineStageFlags dst,
                       VkAccessFlags from, VkAccessFlags access) {
  VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  b.image = im;
  b.oldLayout = old;
  b.newLayout = to;
  b.srcAccessMask = from;
  b.dstAccessMask = access;
  b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, layers};
  vkCmdPipelineBarrier(cmd, src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void writeLightingSet(VkDevice device, VkDescriptorSet set,
                      VkBuffer lightBuf, VkBuffer envBuf, VkBuffer boneBuf,
                      VkDeviceSize boneCap, VkSampler cmpSampler,
                      VkImageView shadowView, VkImageView spotView,
                      VkImageView pointView) {
  VkDescriptorBufferInfo uniform{lightBuf, 0, sizeof(LightBlock)};
  VkDescriptorBufferInfo envUniform{envBuf, 0, sizeof(EnvBlock)};
  VkDescriptorBufferInfo boneInfo{
      boneBuf, 0, std::min<size_t>(size_t(boneCap), 128u * 1024 * 1024)};
  VkDescriptorImageInfo shadowInfo{
      cmpSampler, shadowView, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
  VkDescriptorImageInfo spotInfo{
      cmpSampler, spotView, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
  VkDescriptorImageInfo pointInfo{
      cmpSampler, pointView, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet writes[] = {
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0, 1,
       VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &uniform},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 1, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &shadowInfo},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 2, 0, 1,
       VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &envUniform},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 3, 0, 1,
       VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &boneInfo},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 4, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &spotInfo},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 5, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &pointInfo}};
  vkUpdateDescriptorSets(device, 6, writes, 0, nullptr);
}

void writePostSet(VkDevice device, VkDescriptorSet set, VkSampler linSampler,
                  VkSampler depSampler, VkImageView hdrView,
                  VkImageView bloomView, VkBuffer envBuf, VkImageView depthView,
                  VkImageView adaptView, VkImageView aoView,
                  VkImageView shaftsView) {
  VkDescriptorImageInfo hdrInfo{linSampler, hdrView,
                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkDescriptorImageInfo bloomInfo{linSampler, bloomView,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkDescriptorBufferInfo envInfo{envBuf, 0, sizeof(EnvBlock)};
  VkDescriptorImageInfo depthInfo{depSampler, depthView,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkDescriptorImageInfo adaptInfo{linSampler, adaptView,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkDescriptorImageInfo aoInfo{linSampler, aoView,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkDescriptorImageInfo shaftsInfo{linSampler, shaftsView,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet writes[] = {
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &hdrInfo},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 1, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &bloomInfo},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 2, 0, 1,
       VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &envInfo},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 3, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depthInfo},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 4, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &adaptInfo},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 5, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &aoInfo},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 6, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &shaftsInfo}};
  vkUpdateDescriptorSets(device, 7, writes, 0, nullptr);
}

void writeIblIntoLightingSet(VkDevice device, VkDescriptorSet set,
                             VkSampler cubeSampler, VkSampler lutSampler,
                             VkImageView irrView, VkImageView prefView,
                             VkImageView lutView) {
  VkDescriptorImageInfo irr{cubeSampler, irrView,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkDescriptorImageInfo pref{cubeSampler, prefView,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkDescriptorImageInfo lut{lutSampler, lutView,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet writes[] = {
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 6, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &irr},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 7, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &pref},
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 8, 0, 1,
       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &lut}};
  vkUpdateDescriptorSets(device, 3, writes, 0, nullptr);
}
} // namespace

void Engine::Impl::ensureOffscreenPipelines() {
  if (offPostPipeline && offPipeline && offGridPipeline)
    return;
  if (!offPipeline)
    createWorldPipeline(false, false, false, false, &offPipeline,
                        VK_SAMPLE_COUNT_1_BIT);
  if (!offPipelineDouble)
    createWorldPipeline(false, false, true, false, &offPipelineDouble,
                        VK_SAMPLE_COUNT_1_BIT);
  if (!offMaskPipeline)
    createWorldPipeline(false, true, false, false, &offMaskPipeline,
                        VK_SAMPLE_COUNT_1_BIT);
  if (!offMaskPipelineDouble)
    createWorldPipeline(false, true, true, false, &offMaskPipelineDouble,
                        VK_SAMPLE_COUNT_1_BIT);
  if (!offBlendPipeline)
    createWorldPipeline(false, false, false, true, &offBlendPipeline,
                        VK_SAMPLE_COUNT_1_BIT);
  if (!offBlendPipelineDouble)
    createWorldPipeline(false, false, true, true, &offBlendPipelineDouble,
                        VK_SAMPLE_COUNT_1_BIT);

  auto makeModule = [&](const uint32_t *code, size_t size) {
    VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    c.pCode = code;
    c.codeSize = size;
    VkShaderModule m{};
    check(vkCreateShaderModule(device, &c, nullptr, &m));
    return m;
  };
  if (!offGridPipeline) {
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr,
                 0, VK_SHADER_STAGE_VERTEX_BIT,
                 makeModule(rtGridVert, sizeof(rtGridVert)), "main"};
    try {
      stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr,
                   0, VK_SHADER_STAGE_FRAGMENT_BIT,
                   makeModule(rtGridFrag, sizeof(rtGridFrag)), "main"};
    } catch (...) {
      vkDestroyShaderModule(device, stages[0].module, nullptr);
      throw;
    }
    VkPipelineVertexInputStateCreateInfo vi{
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{
        VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport vp{0, 0, 1, 1, 0, 1};
    VkRect2D sc{{}, {1, 1}};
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
    ds.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = 15;
    VkPipelineColorBlendStateCreateInfo bs{
        VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    bs.attachmentCount = 1;
    bs.pAttachments = &blend;
    VkPipelineRenderingCreateInfo ri{
        VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &hdrFormat;
    ri.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT,
                            VK_DYNAMIC_STATE_SCISSOR};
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
    pc.layout = layout;
    auto res =
        vkCreateGraphicsPipelines(device, {}, 1, &pc, nullptr, &offGridPipeline);
    vkDestroyShaderModule(device, stages[0].module, nullptr);
    vkDestroyShaderModule(device, stages[1].module, nullptr);
    check(res);
  }
  if (!offPostPipeline) {
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr,
                 0, VK_SHADER_STAGE_VERTEX_BIT,
                 makeModule(rtPostVert, sizeof(rtPostVert)), "main"};
    try {
      stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr,
                   0, VK_SHADER_STAGE_FRAGMENT_BIT,
                   makeModule(rtPostFrag, sizeof(rtPostFrag)), "main"};
    } catch (...) {
      vkDestroyShaderModule(device, stages[0].module, nullptr);
      throw;
    }
    VkPipelineVertexInputStateCreateInfo vi{
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{
        VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport vp{0, 0, 1, 1, 0, 1};
    VkRect2D sc{{}, {1, 1}};
    VkPipelineViewportStateCreateInfo vs{
        VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vs.viewportCount = vs.scissorCount = 1;
    vs.pViewports = &vp;
    vs.pScissors = &sc;
    VkPipelineRasterizationStateCreateInfo rs{
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.lineWidth = 1.f;
    rs.cullMode = VK_CULL_MODE_NONE;
    VkPipelineMultisampleStateCreateInfo ms{
        VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{
        VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = 15;
    VkPipelineColorBlendStateCreateInfo bs{
        VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    bs.attachmentCount = 1;
    bs.pAttachments = &blend;
    VkFormat outFmt = offscreenColorFormat;
    VkPipelineRenderingCreateInfo ri{
        VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &outFmt;
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT,
                            VK_DYNAMIC_STATE_SCISSOR};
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
    pc.layout = postPipeLayout;
    auto res =
        vkCreateGraphicsPipelines(device, {}, 1, &pc, nullptr, &offPostPipeline);
    vkDestroyShaderModule(device, stages[0].module, nullptr);
    vkDestroyShaderModule(device, stages[1].module, nullptr);
    check(res);
  }
}

void Engine::Impl::cleanupOffscreenPipelines() {
  for (auto *pipe : {&offPipeline, &offPipelineDouble, &offMaskPipeline,
                     &offMaskPipelineDouble, &offBlendPipeline,
                     &offBlendPipelineDouble, &offGridPipeline,
                     &offPostPipeline}) {
    if (*pipe) {
      vkDestroyPipeline(device, *pipe, nullptr);
      *pipe = {};
    }
  }
}

void Engine::Impl::fillLightEnv(
    HostBuffer &lightsBuf, HostBuffer &envBuf, const Camera &cam, VkRect2D area,
    const std::array<glm::mat4, 3> &cascadeVP,
    const std::array<glm::mat4, 4> &spotVP,
    const std::array<glm::mat4, 12> &pointShadowVP, uint32_t activeCascades,
    uint32_t spotCount, uint32_t pointCount, glm::mat4 &prevVPRef,
    glm::dvec3 &prevCamPosRef, bool &hasPrevCamRef, bool updateIblTrack,
    bool isOffscreen, uint32_t targetW, uint32_t targetH) {
  auto &l = lighting;
  const auto &e = environment;
  std::vector<size_t> order(l.points.size());
  for (size_t i = 0; i < order.size(); ++i)
    order[i] = i;
  std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    glm::dvec3 da = l.points[a].position - cam.position;
    glm::dvec3 db = l.points[b].position - cam.position;
    return glm::dot(da, da) < glm::dot(db, db);
  });
  const unsigned activeCount = unsigned(std::min<size_t>(order.size(), 16));

  LightBlock block{};
  const glm::vec3 z = glm::normalize(l.toSun);
  for (uint32_t c = 0; c < 3; ++c)
    block.cascadeVP[c] = cascadeVP[c];
  block.cascadeSplits = {l.shadowRadius, l.shadowRadius, l.shadowRadius,
                         float(std::max(1u, activeCascades))};
  block.sunDir = {z, isOffscreen ? 0.f : l.shadowRadius};
  block.sun = {l.sun, l.exposure};
  block.sky = {l.sky, float(activeCount)};
  block.ground = {l.ground, isOffscreen ? 0.f : float(spotCount)};
  for (uint32_t i = 0; i < spotCount && i < 4; ++i)
    block.spotVP[i] = spotVP[i];
  for (uint32_t i = 0; i < pointCount * 6u && i < 12; ++i)
    block.pointShadowVP[i] = pointShadowVP[i];

  unsigned spotIdx = 0, pointIdx = 0;
  for (unsigned i = 0; i < activeCount; ++i) {
    const auto &pl = l.points[order[i]];
    glm::vec3 rel = glm::vec3(pl.position - cam.position);
    glm::vec3 dir = glm::length(pl.direction) > 1e-5f
                        ? glm::normalize(pl.direction)
                        : glm::vec3(0.f, 0.f, -1.f);
    float shadowIdx = -1.f;
    if (!isOffscreen && pl.castShadows && pl.type == LightType::Spot &&
        spotIdx < spotCount)
      shadowIdx = float(spotIdx++);
    else if (!isOffscreen && pl.castShadows && pl.type == LightType::Point &&
             pointIdx < pointCount)
      shadowIdx = float(pointIdx++);
    block.points[i] = {
        {rel, pl.range},
        {pl.intensity, float(int(pl.type))},
        {dir, pl.innerConeCos},
        {shadowIdx, pl.outerConeCos, (!isOffscreen && pl.castShadows) ? 1.f : 0.f, 0.f}};
  }
  std::memcpy(lightsBuf.mapped, &block, sizeof(block));
  check(vmaFlushAllocation(allocator, lightsBuf.data.alloc, 0, sizeof(block)));

  const uint32_t totalW = targetW ? targetW : extent.width;
  const uint32_t totalH = targetH ? targetH : extent.height;
  const float invW = totalW ? 1.f / float(totalW) : 1.f;
  const float invH = totalH ? 1.f / float(totalH) : 1.f;
  const float minU = (float(area.offset.x) + .5f) * invW;
  const float minV = (float(area.offset.y) + .5f) * invH;
  const float maxU = (float(area.offset.x + area.extent.width) - .5f) * invW;
  const float maxV = (float(area.offset.y + area.extent.height) - .5f) * invH;
  const float aspect = area.extent.height
                           ? float(area.extent.width) / float(area.extent.height)
                           : 1.f;
  const float ty = std::tan(glm::radians(std::clamp(cam.verticalFov, 1.f, 170.f)) * .5f);
  const float tx = ty * aspect;
  const glm::quat rot = glm::normalize(cam.rotation);
  const glm::mat3 camMat = glm::mat3_cast(rot);
  const glm::vec3 camRight = camMat[0];
  const glm::vec3 camUp = camMat[1];
  const glm::vec3 camFwd = -camMat[2];
  const float orthoFlag = cam.orthographic ? 1.f : 0.f;
  const float orthoSpan =
      std::max(std::isfinite(cam.orthoDepth) ? cam.orthoDepth : 1000.f, 1.f);
  const float bx = cam.orthographic ? std::max(cam.orthoSize, 0.01f) * aspect : tx;
  const float by = cam.orthographic ? std::max(cam.orthoSize, 0.01f) : ty;
  const glm::mat4 currVP = cameraProjection(cam, aspect) * cameraViewMatrix(cam);
  const float time =
      std::chrono::duration<float>(std::chrono::steady_clock::now() - startTime)
          .count();
  const float sunPower = std::max({l.sun.r, l.sun.g, l.sun.b, 0.f});
  const glm::vec3 sunView = glm::conjugate(rot) * z;
  const bool sunInFront = !cam.orthographic && sunView.z < -0.01f;
  glm::vec2 sunVpUv{0.5f, 0.5f};
  if (sunInFront) {
    sunVpUv = {(sunView.x / (-sunView.z * tx)) * 0.5f + 0.5f,
               (-sunView.y / (-sunView.z * ty)) * 0.5f + 0.5f};
  }

  EnvBlock env{};
  env.skyColor = {e.skyColor, e.cloudCoverage};
  env.zenithColor = {e.zenithColor, e.cloudSpeed};
  env.horizonColor = {e.horizonColor, e.cloudScale};
  env.groundColor = {e.groundColor, e.mountains};
  env.fogColor = {e.fogColor, e.fogDensity};
  env.fogParams = {e.fogStart, e.fogHeight, e.sunSize, e.sunGlow};
  env.gradeParams = {float(int(e.toneMap)), e.contrast, e.saturation, e.gamma};
  env.balanceParams = {e.temperature, e.tint, e.skyAmbient, time};
  env.postParams = {isOffscreen ? 0.f : e.vignette, isOffscreen ? 0.f : e.grain,
                    isOffscreen ? 0.f : e.chromaticAberration,
                    isOffscreen ? 0.f : e.sharpen};
  env.bloomParams = {(!isOffscreen && e.bloom) ? 1.f : 0.f, e.bloomThreshold,
                     isOffscreen ? 0.f : e.bloomIntensity, e.bloomScatter};
  env.lift = {e.lift, l.exposure};
  env.gain = {e.gain, float(cam.position.y)};
  env.viewportUv = {minU, minV, std::max(minU, maxU), std::max(minV, maxV)};
  env.sunColor = {e.sunColor, sunPower};
  env.lensParams = {isOffscreen ? 0.f : e.lensFlare, e.lensGhosts, e.lensStreak,
                    isOffscreen ? 0.f : e.motionBlur};
  env.sunScreen = {sunVpUv, sunInFront ? 1.f : 0.f, aspect};
  env.adaptParams = {(!isOffscreen && e.autoExposure) ? 1.f : 0.f, e.adaptKey,
                     e.adaptMin, e.adaptMax};
  env.adaptTiming = {e.adaptSpeedUp, e.adaptSpeedDown, lastDt, e.motionBlurMax};
  env.camBasis0 = {camRight * bx, cam.nearPlane};
  env.camBasis1 = {-camUp * by, orthoFlag};
  env.camBasis2 = {camFwd, orthoSpan};
  env.camDelta = {hasPrevCamRef ? glm::vec3(cam.position - prevCamPosRef)
                                : glm::vec3(0.f),
                  hasPrevCamRef ? 1.f : 0.f};
  env.prevVP = hasPrevCamRef ? prevVPRef : currVP;
  env.groundParams = {float(int(e.groundStyle)), e.groundRoughness,
                      e.groundWetness, e.gridOpacity};
  const float b2Az = glm::radians(e.body2Azimuth);
  const float b2El = glm::radians(e.body2Elevation);
  env.skyExtra = {e.starsDensity, e.starsBrightness, e.nebulaIntensity,
                  e.cloudGlow};
  env.nebulaColorA = {e.nebulaColorA, e.auroraIntensity};
  env.nebulaColorB = {e.nebulaColorB, e.auroraSpeed};
  env.auroraColorA = {e.auroraColorA, e.auroraHeight};
  env.auroraColorB = {e.auroraColorB, e.body2Enabled ? e.body2Size : 0.f};
  env.body2Dir = {glm::vec3(std::sin(b2Az) * std::cos(b2El), std::sin(b2El),
                            std::cos(b2Az) * std::cos(b2El)),
                  e.body2Glow};
  env.body2Color = {e.body2Color, e.body2Crater};
  env.cloudTint = {e.cloudColor, e.body2Ring};
  env.skyOptics = {e.horizonSharpness, e.starsSize, e.starsTwinkle,
                   e.milkyWayIntensity};
  env.skyFX = {e.lightningIntensity, e.shootingStars, e.cloudAltitude,
               e.cloudThickness};
  env.skyDetail = {glm::radians(e.cloudWindAngle), e.mountainDetail,
                   e.auroraFold, isOffscreen ? 0.f : e.godRays};
  env.mtnColor = {e.mountainColor, e.godRaysDecay};
  env.gradeExtra = {e.fxaa ? 1.f : 0.f, isOffscreen ? 0.f : e.scanlines,
                    e.dofFocus, isOffscreen ? 0.f : e.dofBlur};
  env.shadowTint = {e.shadowTint, e.splitBalance};
  env.highlightTint = {e.highlightTint, e.vignetteSoftness};
  env.vignetteColor = {e.vignetteColor, e.emissiveBoost};
  env.iblParams = {std::max(0.f, e.iblIntensity),
                   (!isOffscreen && e.aoEnabled) ? 1.f : 0.f,
                   isOffscreen ? 0.f : std::max(0.f, e.aoIntensity),
                   std::max(0.25f, e.aoPower)};
  env.aoParams = {std::max(0.05f, e.aoRadius),
                  (!isOffscreen && sceneSamples == VK_SAMPLE_COUNT_4_BIT) ? 1.f
                                                                        : 0.f,
                  0.f, 0.85f};
  writeProbeEnv(env, cam);
  prevVPRef = currVP;
  prevCamPosRef = cam.position;
  hasPrevCamRef = true;
  std::memcpy(envBuf.mapped, &env, sizeof(env));
  check(vmaFlushAllocation(allocator, envBuf.data.alloc, 0, sizeof(env)));

  if (updateIblTrack) {
    const auto diff3 = [](const glm::vec3 &a, const glm::vec3 &b) {
      glm::vec3 d = a - b;
      return glm::dot(d, d) > 1e-5f;
    };
    if (diff3(e.skyColor, lastIblSky) || diff3(e.zenithColor, lastIblZenith) ||
        diff3(e.horizonColor, lastIblHorizon) ||
        diff3(e.groundColor, lastIblGround) ||
        diff3(e.sunColor, lastIblSunColor) || diff3(z, lastIblSunDir) ||
        std::abs(sunPower - lastIblSunPower) > 1e-3f) {
      lastIblSky = e.skyColor;
      lastIblZenith = e.zenithColor;
      lastIblHorizon = e.horizonColor;
      lastIblGround = e.groundColor;
      lastIblSunColor = e.sunColor;
      lastIblSunDir = z;
      lastIblSunPower = sunPower;
      iblDirty = true;
    }
  }
}

void Engine::Impl::initSplitResources(Slot &s) {
  if (!s.splitPool) {
    VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4 * 3},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 * 12}};
    VkDescriptorPoolCreateInfo pci{
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pci.maxSets = 4 * 2;
    pci.poolSizeCount = 3;
    pci.pPoolSizes = sizes;
    check(vkCreateDescriptorPool(device, &pci, nullptr, &s.splitPool));
  }
  for (auto &sv : s.splitViews) {
    if (sv.lightingSet)
      continue;
    reserve(sv.lights, sizeof(LightBlock), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    reserve(sv.envBuf, sizeof(EnvBlock), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    VkDescriptorSetAllocateInfo ai{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, s.splitPool, 1,
        &sets[0]};
    check(vkAllocateDescriptorSets(device, &ai, &sv.lightingSet));
    ai.pSetLayouts = &postLayout;
    check(vkAllocateDescriptorSets(device, &ai, &sv.postSet));
  }
}

void Engine::Impl::cleanupSplitResources() {
  for (auto &s : slots) {
    for (auto &sv : s.splitViews) {
      destroy(sv.lights);
      destroy(sv.envBuf);
      destroy(sv.draw);
      destroy(sv.bones);
      sv.lightingSet = {};
      sv.postSet = {};
      sv.descInitialized = false;
      sv.boundShadow = sv.boundSpot = sv.boundPoint = {};
      sv.boundProbe.reset();
      sv.boundProbeView = {};
      sv.boundProbeDepth.reset();
      sv.boundProbeDepthView = {};
      sv.boundBoneBuf = {};
      sv.boundBoneCap = 0;
    }
    if (s.splitPool) {
      vkDestroyDescriptorPool(device, s.splitPool, nullptr);
      s.splitPool = {};
    }
  }
}

RenderTargetHandle Engine::Impl::createRenderTarget(uint32_t width,
                                                    uint32_t height) {
  if (renderTargets.size() >= maxRenderTargets)
    return {};
  width = std::clamp(width, 16u, 4096u);
  height = std::clamp(height, 16u, 4096u);
  ensureOffscreenPipelines();
  if (!rtPool) {
    VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, uint32_t(maxRenderTargets * 4)},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, uint32_t(maxRenderTargets * 2)},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         uint32_t(maxRenderTargets * 16)}};
    VkDescriptorPoolCreateInfo pci{
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pci.maxSets = uint32_t(maxRenderTargets * 2);
    pci.poolSizeCount = 3;
    pci.pPoolSizes = sizes;
    check(vkCreateDescriptorPool(device, &pci, nullptr, &rtPool));
  }

  RenderTarget rt{};
  rt.id = nextRenderTarget++;
  rt.width = width;
  rt.height = height;
  rt.hdrColor = makeTarget(width, height, hdrFormat,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                               VK_IMAGE_USAGE_SAMPLED_BIT);
  rt.depth = makeTarget(width, height, VK_FORMAT_D32_SFLOAT,
                        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                            VK_IMAGE_USAGE_SAMPLED_BIT);
  rt.color = makeTarget(width, height, offscreenColorFormat,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                            VK_IMAGE_USAGE_SAMPLED_BIT |
                            VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  rt.dummyShadow = makeShadowArray(1, 1);
  rt.dummyBlack =
      makeTarget(1, 1, hdrFormat,
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                     VK_IMAGE_USAGE_SAMPLED_BIT);
  rt.dummyWhite =
      makeTarget(1, 1, lumFormat,
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                     VK_IMAGE_USAGE_SAMPLED_BIT);
  reserve(rt.lights, sizeof(LightBlock), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
  reserve(rt.envBuf, sizeof(EnvBlock), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
  reserve(rt.bones, std::max<size_t>(65536, sizeof(glm::mat4) * 4),
          VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
  VkDescriptorSetAllocateInfo ai{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, rtPool, 1,
      &sets[0]};
  check(vkAllocateDescriptorSets(device, &ai, &rt.lightingSet));
  ai.pSetLayouts = &postLayout;
  check(vkAllocateDescriptorSets(device, &ai, &rt.postSet));
  rt.cmd = command();
  VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr,
                       VK_FENCE_CREATE_SIGNALED_BIT};
  check(vkCreateFence(device, &fc, nullptr, &rt.done));

  writeLightingSet(device, rt.lightingSet, rt.lights.data.b, rt.envBuf.data.b,
                   rt.bones.data.b, rt.bones.capacity, comparison,
                   rt.dummyShadow->view, rt.dummyShadow->view,
                   rt.dummyShadow->view);
  writeIblIntoLightingSet(device, rt.lightingSet, cubeSampler, uiSampler,
                          irradianceCube->view, prefilterCube->view,
                          brdfLut->view);
  syncProbeBinding(rt.lightingSet, rt.boundProbe, rt.boundProbeView,
                   rt.boundProbeDepth, rt.boundProbeDepthView);
  writePostSet(device, rt.postSet, bloomSampler, depthSampler,
               rt.hdrColor->view, rt.dummyBlack->view, rt.envBuf.data.b,
               rt.depth->view, rt.dummyWhite->view, rt.dummyWhite->view,
               rt.dummyBlack->view);

  rt.uiTexId = nextUITex++;
  uiTextures[rt.uiTexId] = rt.color;
  RenderTargetHandle h{rt.id, width, height, rt.uiTexId};
  renderTargets.emplace(rt.id, std::move(rt));
  return h;
}

void Engine::Impl::destroyRenderTarget(uint64_t id) {
  auto it = renderTargets.find(id);
  if (it == renderTargets.end())
    return;
  auto &rt = it->second;
  uiTextures.erase(rt.uiTexId);
  rt.boundProbe.reset();
  rt.boundProbeView = {};
  rt.boundProbeDepth.reset();
  rt.boundProbeDepthView = {};
  if (shuttingDown) {
    destroy(rt.lights);
    destroy(rt.envBuf);
    destroy(rt.draw);
    destroy(rt.bones);
    freeBuffer(rt.readback);
    if (rt.cmd)
      vkFreeCommandBuffers(device, pool, 1, &rt.cmd);
    if (rt.done)
      vkDestroyFence(device, rt.done, nullptr);
    if (rtPool && rt.lightingSet)
      vkFreeDescriptorSets(device, rtPool, 1, &rt.lightingSet);
    if (rtPool && rt.postSet)
      vkFreeDescriptorSets(device, rtPool, 1, &rt.postSet);
  } else {
    auto retireBuf = [&](HostBuffer &hb) {
      if (hb.data.b)
        pendingBuffers.push_back({hb.data.b, hb.data.alloc});
      hb = {};
    };
    retireBuf(rt.lights);
    retireBuf(rt.envBuf);
    retireBuf(rt.draw);
    retireBuf(rt.bones);
    if (rt.readback.b) {
      pendingBuffers.push_back({rt.readback.b, rt.readback.alloc});
      rt.readback = {};
    }
    pendingTargets.push_back(
        {rt.cmd, rt.done, rt.lightingSet, rt.postSet, rtPool});
  }
  renderTargets.erase(it);
}

void Engine::Impl::clearRenderTargets() {
  std::vector<uint64_t> ids;
  ids.reserve(renderTargets.size());
  for (const auto &[id, _] : renderTargets)
    ids.push_back(id);
  for (uint64_t id : ids)
    destroyRenderTarget(id);
}

bool Engine::Impl::renderToTarget(uint64_t targetId, const Camera &cam,
                                  std::span<const Draw> list) {
  auto it = renderTargets.find(targetId);
  if (it == renderTargets.end())
    return false;
  auto &rt = it->second;
  ensureOffscreenPipelines();
  check(vkWaitForFences(device, 1, &rt.done, true, UINT64_MAX));
  syncProbeBinding(rt.lightingSet, rt.boundProbe, rt.boundProbeView,
                   rt.boundProbeDepth, rt.boundProbeDepthView);

  VkRect2D area{{0, 0}, {rt.width, rt.height}};
  const float aspect = float(rt.width) / float(rt.height);
  skins.prepare(list, meshes);
  const size_t boneBytes = skins.matrices.size() * sizeof(glm::mat4);
  require(boneBytes <= 128u * 1024 * 1024,
          "Skin palette exceeds portable SSBO range");
  if (boneBytes > rt.bones.capacity) {
    reserve(rt.bones, boneBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    writeLightingSet(device, rt.lightingSet, rt.lights.data.b, rt.envBuf.data.b,
                     rt.bones.data.b, rt.bones.capacity, comparison,
                     rt.dummyShadow->view, rt.dummyShadow->view,
                     rt.dummyShadow->view);
  }
  std::memcpy(rt.bones.mapped, skins.matrices.data(), boneBytes);
  check(vmaFlushAllocation(allocator, rt.bones.data.alloc, 0, boneBytes));

  auto ovFn = [this](const Geometry &g, const MaterialOverride *ov,
                     std::array<glm::vec4, 4> &factors, AlphaMode &am,
                     bool &ds) {
    return resolveOverride(g, ov, factors, am, ds);
  };
  Frame stats{};
  visible.prepare(cam, aspect, list, meshes, skins, stats, 0, ovFn);

  std::array<glm::mat4, 3> dummyCsm{glm::mat4(1.f), glm::mat4(1.f), glm::mat4(1.f)};
  std::array<glm::mat4, 4> dummySpot{};
  std::array<glm::mat4, 12> dummyPt{};
  fillLightEnv(rt.lights, rt.envBuf, cam, area, dummyCsm, dummySpot, dummyPt, 1,
               0, 0, rt.prevVP, rt.prevCamPos, rt.hasPrevCam, true, true,
               rt.width, rt.height);

  auto cmd = rt.cmd;
  check(vkResetCommandBuffer(cmd, 0));
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  check(vkBeginCommandBuffer(cmd, &begin));

  if (!bytes.empty()) {
    auto &slot = slots[current];
    check(vkWaitForFences(device, 1, &slot.done, true, UINT64_MAX));
    transfer(cmd, slot);
  }
  updateIblPass(cmd);

  constexpr auto color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  constexpr auto depth = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  constexpr auto readOnly = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  constexpr auto output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr auto tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                         VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  constexpr auto frag = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;

  if (!rt.dummiesReady) {
    transitionRtArray(cmd, rt.dummyShadow->image, 1, VK_IMAGE_LAYOUT_UNDEFINED,
                      depth, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, tests, 0,
                      VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    {
      VkRenderingAttachmentInfo dz{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      dz.imageView = rt.dummyShadow->layerViews[0];
      dz.imageLayout = depth;
      dz.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      dz.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      dz.clearValue.depthStencil = {0.f, 0};
      VkRenderingInfo di{VK_STRUCTURE_TYPE_RENDERING_INFO};
      di.renderArea.extent = {1, 1};
      di.layerCount = 1;
      di.pDepthAttachment = &dz;
      vkCmdBeginRendering(cmd, &di);
      vkCmdEndRendering(cmd);
    }
    transitionRtArray(cmd, rt.dummyShadow->image, 1, depth,
                      VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, tests,
                      frag, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                      VK_ACCESS_SHADER_READ_BIT);

    auto clearTo = [&](GpuImage &img, float r, float g, float b, float a) {
      transition(cmd, img.image, VK_IMAGE_LAYOUT_UNDEFINED, color,
                 VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
      VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      ca.imageView = img.view;
      ca.imageLayout = color;
      ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      ca.clearValue.color = {{r, g, b, a}};
      VkRenderingInfo ci{VK_STRUCTURE_TYPE_RENDERING_INFO};
      ci.renderArea.extent = {1, 1};
      ci.layerCount = 1;
      ci.colorAttachmentCount = 1;
      ci.pColorAttachments = &ca;
      vkCmdBeginRendering(cmd, &ci);
      vkCmdEndRendering(cmd);
      transition(cmd, img.image, color, readOnly, output, frag,
                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_ACCESS_SHADER_READ_BIT);
    };
    clearTo(*rt.dummyBlack, 0.f, 0.f, 0.f, 0.f);
    clearTo(*rt.dummyWhite, 1.f, 1.f, 1.f, 1.f);
    rt.dummiesReady = true;
  }

  transition(cmd, rt.hdrColor->image, VK_IMAGE_LAYOUT_UNDEFINED, color,
             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
  transition(cmd, rt.depth->image, VK_IMAGE_LAYOUT_UNDEFINED, depth,
             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, tests, 0,
             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
             true);
  VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  a.imageView = rt.hdrColor->view;
  a.imageLayout = color;
  a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  a.clearValue.color = {{.009f, .013f, .02f, 1.f}};
  VkRenderingAttachmentInfo z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  z.imageView = rt.depth->view;
  z.imageLayout = depth;
  z.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  z.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea = area;
  info.layerCount = 1;
  info.colorAttachmentCount = 1;
  info.pColorAttachments = &a;
  info.pDepthAttachment = &z;
  vkCmdBeginRendering(cmd, &info);
  VkViewport vp{0, 0, float(rt.width), float(rt.height), 0, 1};
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdSetScissor(cmd, 0, 1, &area);

  // Encode visible geometry into rt.draw using single-sample offscreen pipelines.
  if (!visible.commands.empty()) {
    constexpr size_t stride = sizeof(VkDrawIndexedIndirectCommand);
    const size_t instBytes = visible.instances.size() * sizeof(InstanceData);
    const size_t cmdBytes = visible.commands.size() * stride;
    reserve(rt.draw, instBytes + cmdBytes,
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
    std::memcpy(rt.draw.mapped, visible.instances.data(), instBytes);
    std::memcpy(static_cast<std::byte *>(rt.draw.mapped) + instBytes,
                visible.commands.data(), cmdBytes);
    check(vmaFlushAllocation(allocator, rt.draw.data.alloc, 0,
                             instBytes + cmdBytes));

    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1,
                            &rt.lightingSet, 0, nullptr);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                       sizeof(glm::mat4), &visible.vp);
    VkDeviceSize zero = 0;
    vkCmdBindVertexBuffers(cmd, 1, 1, &rt.draw.data.b, &zero);
    VkPipeline activePipe = VK_NULL_HANDLE;
    auto &slot = slots[current];
    for (auto &batch : visible.batches) {
      VkPipeline targetPipe =
          batch.alphaMode == AlphaMode::Mask
              ? (batch.doubleSided ? offMaskPipelineDouble : offMaskPipeline)
              : (batch.doubleSided ? offPipelineDouble : offPipeline);
      if (targetPipe != activePipe) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, targetPipe);
        activePipe = targetPipe;
      }
      slot.used.push_back(batch.surface);
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1,
                              1, &batch.surface->set, 0, nullptr);
      vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 64, 64,
                         batch.factors.data());
      auto b = pages[batch.page].buffer.b;
      vkCmdBindVertexBuffers(cmd, 0, 1, &b, &zero);
      vkCmdBindIndexBuffer(cmd, b, 0, VK_INDEX_TYPE_UINT32);
      auto rem = batch.count, first = batch.first;
      while (rem) {
        auto n = std::min(rem, maxCommands);
        vkCmdDrawIndexedIndirect(cmd, rt.draw.data.b, instBytes + first * stride,
                                 n, stride);
        rem -= n;
        first += n;
      }
    }
    for (auto &batch : visible.transparentBatches) {
      VkPipeline targetPipe =
          batch.doubleSided ? offBlendPipelineDouble : offBlendPipeline;
      if (targetPipe != activePipe) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, targetPipe);
        activePipe = targetPipe;
      }
      slot.used.push_back(batch.surface);
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1,
                              1, &batch.surface->set, 0, nullptr);
      vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 64, 64,
                         batch.factors.data());
      auto b = pages[batch.page].buffer.b;
      vkCmdBindVertexBuffers(cmd, 0, 1, &b, &zero);
      vkCmdBindIndexBuffer(cmd, b, 0, VK_INDEX_TYPE_UINT32);
      vkCmdDrawIndexedIndirect(cmd, rt.draw.data.b,
                               instBytes + batch.first * stride, batch.count,
                               stride);
    }
  }
  if (showGrid) {
    glm::mat4 gm = makeGridMatrix(cam, area);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, offGridPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1,
                            &rt.lightingSet, 0, nullptr);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, 64, &gm);
    const float span = std::abs(gm[0].y) + std::abs(gm[1].y);
    if (gm[2].y + span >= 0.f)
      vkCmdDraw(cmd, 3, 1, 0, 0);
    if (gm[2].y - span < 0.f)
      vkCmdDraw(cmd, 3, 1, 0, 1);
  }
  vkCmdEndRendering(cmd);

  transition(cmd, rt.hdrColor->image, color, readOnly, output, frag,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
  transition(cmd, rt.depth->image, depth, readOnly, tests, frag,
             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
             VK_ACCESS_SHADER_READ_BIT, true);

  // Tonemap into RGBA8_SRGB color texture ready for UI sampling / readback.
  transition(cmd, rt.color->image, VK_IMAGE_LAYOUT_UNDEFINED, color,
             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
  VkRenderingAttachmentInfo pa{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  pa.imageView = rt.color->view;
  pa.imageLayout = color;
  pa.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  pa.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo pi{VK_STRUCTURE_TYPE_RENDERING_INFO};
  pi.renderArea = area;
  pi.layerCount = 1;
  pi.colorAttachmentCount = 1;
  pi.pColorAttachments = &pa;
  vkCmdBeginRendering(cmd, &pi);
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdSetScissor(cmd, 0, 1, &area);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, offPostPipeline);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, postPipeLayout,
                          0, 1, &rt.postSet, 0, nullptr);
  vkCmdDraw(cmd, 3, 1, 0, 0);
  vkCmdEndRendering(cmd);
  transition(cmd, rt.color->image, color, readOnly, output, frag,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
  rt.colorReadable = true;
  check(vkEndCommandBuffer(cmd));

  uint64_t prevValue = frameValue;
  uint64_t nextValue = ++frameValue;
  VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT;
  VkTimelineSemaphoreSubmitInfo tl{
      VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
  tl.waitSemaphoreValueCount = prevValue > 0 ? 1 : 0;
  tl.pWaitSemaphoreValues = &prevValue;
  tl.signalSemaphoreValueCount = 1;
  tl.pSignalSemaphoreValues = &nextValue;
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, &tl};
  submit.waitSemaphoreCount = prevValue > 0 ? 1 : 0;
  submit.pWaitSemaphores = &frameTimeline;
  submit.pWaitDstStageMask = &waitStage;
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &cmd;
  submit.signalSemaphoreCount = 1;
  submit.pSignalSemaphores = &frameTimeline;
  check(vkResetFences(device, 1, &rt.done));
  check(vkQueueSubmit(queue, 1, &submit, rt.done));
  rt.lastSubmitValue = nextValue;
  return true;
}

bool Engine::Impl::readRenderTarget(uint64_t targetId,
                                    std::vector<uint8_t> &rgba) {
  auto it = renderTargets.find(targetId);
  if (it == renderTargets.end() || !it->second.colorReadable)
    return false;
  auto &rt = it->second;
  check(vkWaitForFences(device, 1, &rt.done, true, UINT64_MAX));
  const size_t nbytes = size_t(rt.width) * rt.height * 4;
  if (!rt.readback.b)
    rt.readback = buffer(nbytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, true);

  auto cmd = rt.cmd;
  check(vkResetCommandBuffer(cmd, 0));
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  check(vkBeginCommandBuffer(cmd, &begin));
  transition(cmd, rt.color->image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
             VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_READ_BIT,
             VK_ACCESS_TRANSFER_READ_BIT);
  VkBufferImageCopy copy{};
  copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.imageExtent = {rt.width, rt.height, 1};
  vkCmdCopyImageToBuffer(cmd, rt.color->image,
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rt.readback.b,
                         1, &copy);
  transition(cmd, rt.color->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
             VK_PIPELINE_STAGE_TRANSFER_BIT,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
             VK_ACCESS_SHADER_READ_BIT);
  VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
                       VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, nullptr, 0,
                       nullptr);
  check(vkEndCommandBuffer(cmd));

  uint64_t prevValue = frameValue;
  uint64_t nextValue = ++frameValue;
  VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  VkTimelineSemaphoreSubmitInfo tl{
      VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
  tl.waitSemaphoreValueCount = prevValue > 0 ? 1 : 0;
  tl.pWaitSemaphoreValues = &prevValue;
  tl.signalSemaphoreValueCount = 1;
  tl.pSignalSemaphoreValues = &nextValue;
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, &tl};
  submit.waitSemaphoreCount = prevValue > 0 ? 1 : 0;
  submit.pWaitSemaphores = &frameTimeline;
  submit.pWaitDstStageMask = &waitStage;
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &cmd;
  submit.signalSemaphoreCount = 1;
  submit.pSignalSemaphores = &frameTimeline;
  check(vkResetFences(device, 1, &rt.done));
  check(vkQueueSubmit(queue, 1, &submit, rt.done));
  check(vkWaitForFences(device, 1, &rt.done, true, UINT64_MAX));
  check(vmaInvalidateAllocation(allocator, rt.readback.alloc, 0, nbytes));
  rgba.resize(nbytes);
  std::memcpy(rgba.data(), rt.readback.info.pMappedData, nbytes);
  return true;
}

Frame Engine::Impl::renderSplit(std::span<const CameraView> views,
                                std::span<const Draw> list, bool read) {
  if (views.empty())
    return {};
  if (views.size() == 1) {
    const auto &v = views[0];
    if (v.width > 0 && v.height > 0)
      viewport = {{v.x, v.y}, {v.width, v.height}};
    return render(v.camera, list, read);
  }
  using Clock = std::chrono::steady_clock;
  auto start = Clock::now();
  Frame frame{};
  int w = 0, h = 0;
  glfwGetFramebufferSize(window, &w, &h);
  if (!w || !h) {
    glfwWaitEventsTimeout(.1);
    return {};
  }
  if (dirty || extent.width != uint32_t(w) || extent.height != uint32_t(h))
    rebuild(w, h);
  if (read) {
    require(canRead, "Surface does not support readback");
    if (!pixel.b)
      pixel = buffer(4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, true);
  }
  double waitMs = 0.0;
  auto addWait = [&](auto fn) {
    auto t0 = Clock::now();
    fn();
    waitMs += std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
  };
  auto &s = slots[current];
  addWait([&] { check(vkWaitForFences(device, 1, &s.done, true, UINT64_MAX)); });
  for (auto r : s.retired)
    pages[r.page].recycle(r);
  s.retired.clear();
  flushRetired(s);
  if (s.staging.capacity > (16u << 20) && bytes.empty())
    destroy(s.staging);
  s.used.clear();
  s.uploaded.clear();
  syncProbeBinding(s.lighting, s.boundProbe, s.boundProbeView,
                   s.boundProbeDepth, s.boundProbeDepthView);
  frame.geometryBytes = geometryBytes;

  initSplitResources(s);
  const size_t count = std::min<size_t>(views.size(), 4);

  // Prepare bones once for all views.
  skins.prepare(list, meshes);
  const size_t boneBytes = skins.matrices.size() * sizeof(glm::mat4);
  require(boneBytes <= 128u * 1024 * 1024,
          "Skin palette exceeds portable SSBO range");
  if (boneBytes > s.bones.capacity) {
    reserve(s.bones, boneBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    VkDescriptorBufferInfo info{
        s.bones.data.b, 0,
        std::min<size_t>(s.bones.capacity, 128u * 1024 * 1024)};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr,
                               s.lighting, 3, 0, 1,
                               VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr,
                               &info};
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
  }
  std::memcpy(s.bones.mapped, skins.matrices.data(), boneBytes);
  check(vmaFlushAllocation(allocator, s.bones.data.alloc, 0, boneBytes));

  // Ensure shadow arrays exist from view 0.
  updateLights(s, views[0].camera);
  auto ovFn = [this](const Geometry &g, const MaterialOverride *ov,
                     std::array<glm::vec4, 4> &factors, AlphaMode &am,
                     bool &ds) {
    return resolveOverride(g, ov, factors, am, ds);
  };
  Frame unused;
  if (lighting.shadowRadius > 0 || s.spotShadowCount > 0 ||
      s.pointShadowCount > 0)
    casters.prepare(views[0].camera, 1, list, meshes, skins, unused,
                    std::max(lighting.shadowRadius, 60.f), ovFn);
  else
    casters.clear();

  uint32_t index = 0;
  VkResult status = VK_SUCCESS;
  addWait([&] {
    status = vkAcquireNextImageKHR(device, swap, UINT64_MAX, s.ready, {}, &index);
  });
  if (status == VK_ERROR_OUT_OF_DATE_KHR) {
    dirty = true;
    return {};
  }
  if (status == VK_SUBOPTIMAL_KHR)
    dirty = true;
  else
    check(status);
  auto &t = targets[index];
  auto cmd = s.cmd;
  check(vkResetCommandBuffer(cmd, 0));
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  check(vkBeginCommandBuffer(cmd, &begin));

  constexpr auto color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  constexpr auto depth = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  constexpr auto readOnly = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  constexpr auto output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr auto tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                         VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  constexpr auto frag = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  const bool msaa = sceneSamples != VK_SAMPLE_COUNT_1_BIT;
  const auto depthStage = msaa ? output : tests;
  const auto depthWrite = msaa ? VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
                               : VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

  transfer(cmd, s);
  updateIblPass(cmd);
  shadowPass(cmd, s, views[0].camera, list);
  // Ensure bloom/ao/shafts/adapt textures are in valid read layouts.
  if (!bloomReady) {
    transition(cmd, bloomMips[0]->image, VK_IMAGE_LAYOUT_UNDEFINED, readOnly,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, frag, 0,
               VK_ACCESS_SHADER_READ_BIT);
    bloomReady = true;
  }
  if (!aoReady) {
    transition(cmd, aoTex->image, VK_IMAGE_LAYOUT_UNDEFINED, color,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    ca.imageView = aoTex->view;
    ca.imageLayout = color;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ca.clearValue.color = {{1.f, 1.f, 1.f, 1.f}};
    VkRenderingInfo ci{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ci.renderArea.extent = {aoTex->width, aoTex->height};
    ci.layerCount = 1;
    ci.colorAttachmentCount = 1;
    ci.pColorAttachments = &ca;
    vkCmdBeginRendering(cmd, &ci);
    vkCmdEndRendering(cmd);
    transition(cmd, aoTex->image, color, readOnly, output, frag,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    aoReady = true;
  }
  if (!shaftsReady) {
    transition(cmd, shaftsTex->image, VK_IMAGE_LAYOUT_UNDEFINED, readOnly,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, frag, 0,
               VK_ACCESS_SHADER_READ_BIT);
    shaftsReady = true;
  }
  if (!adaptLayoutReady) {
    for (auto &tex : adaptTex) {
      transition(cmd, tex->image, VK_IMAGE_LAYOUT_UNDEFINED, color,
                 VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
      VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      ca.imageView = tex->view;
      ca.imageLayout = color;
      ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      ca.clearValue.color = {{1.f, 0.f, 0.f, 1.f}};
      VkRenderingInfo ci{VK_STRUCTURE_TYPE_RENDERING_INFO};
      ci.renderArea.extent = {1, 1};
      ci.layerCount = 1;
      ci.colorAttachmentCount = 1;
      ci.pColorAttachments = &ca;
      vkCmdBeginRendering(cmd, &ci);
      vkCmdEndRendering(cmd);
      transition(cmd, tex->image, color, readOnly, output, frag,
                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_ACCESS_SHADER_READ_BIT);
    }
    adaptLayoutReady = true;
  }

  // Clear full hdrTarget & depthTarget once before rendering sub-rects.
  transition(cmd, hdrTarget->image, VK_IMAGE_LAYOUT_UNDEFINED, color,
             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
  transition(cmd, depthTarget->image, VK_IMAGE_LAYOUT_UNDEFINED, depth,
             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, depthStage, 0,
             msaa ? depthWrite
                  : (depthWrite | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT),
             true);
  {
    VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    ca.imageView = hdrTarget->view;
    ca.imageLayout = color;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ca.clearValue.color = {{.009f, .013f, .02f, 1.f}};
    VkRenderingAttachmentInfo za{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    za.imageView = depthTarget->view;
    za.imageLayout = depth;
    za.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    za.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    za.clearValue.depthStencil = {0.f, 0};
    VkRenderingInfo ci{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ci.renderArea.extent = extent;
    ci.layerCount = 1;
    ci.colorAttachmentCount = 1;
    ci.pColorAttachments = &ca;
    ci.pDepthAttachment = &za;
    vkCmdBeginRendering(cmd, &ci);
    vkCmdEndRendering(cmd);
  }
  if (msaa) {
    transition(cmd, msColor->image, VK_IMAGE_LAYOUT_UNDEFINED, color,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    transition(cmd, msDepth->image, VK_IMAGE_LAYOUT_UNDEFINED, depth,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, tests, 0,
               VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                   VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
               true);
  }

  std::array<VkRect2D, 4> areas{};
  for (size_t vi = 0; vi < count; ++vi) {
    const auto &v = views[vi];
    int vx = std::clamp(v.x, 0, int(extent.width));
    int vy = std::clamp(v.y, 0, int(extent.height));
    uint32_t vw = v.width ? std::min(v.width, extent.width - uint32_t(vx))
                          : (extent.width - uint32_t(vx));
    uint32_t vh = v.height ? std::min(v.height, extent.height - uint32_t(vy))
                           : (extent.height - uint32_t(vy));
    if (vw == 0 || vh == 0)
      continue;
    VkRect2D area{{vx, vy}, {vw, vh}};
    areas[vi] = area;
    const float aspect = float(vw) / float(vh);

    auto &sv = s.splitViews[vi];
    if (!sv.descInitialized || sv.boundShadow != s.shadow->view ||
        sv.boundSpot != s.spotShadow->view ||
        sv.boundPoint != s.pointShadow->view ||
        sv.boundBoneBuf != s.bones.data.b ||
        sv.boundBoneCap != s.bones.capacity) {
      writeLightingSet(device, sv.lightingSet, sv.lights.data.b,
                       sv.envBuf.data.b, s.bones.data.b, s.bones.capacity,
                       comparison, s.shadow->view, s.spotShadow->view,
                       s.pointShadow->view);
      writeIblIntoLightingSet(device, sv.lightingSet, cubeSampler, uiSampler,
                              irradianceCube->view, prefilterCube->view,
                              brdfLut->view);
      writePostSet(device, sv.postSet, bloomSampler, depthSampler,
                   hdrTarget->view, bloomMips[0]->view, sv.envBuf.data.b,
                   depthTarget->view, adaptTex[current]->view, aoTex->view,
                   shaftsTex->view);
      sv.boundShadow = s.shadow->view;
      sv.boundSpot = s.spotShadow->view;
      sv.boundPoint = s.pointShadow->view;
      sv.boundBoneBuf = s.bones.data.b;
      sv.boundBoneCap = s.bones.capacity;
      sv.descInitialized = true;
    }
    syncProbeBinding(sv.lightingSet, sv.boundProbe, sv.boundProbeView,
                     sv.boundProbeDepth, sv.boundProbeDepthView);

    glm::mat4 dummyPrevVP{1.f};
    glm::dvec3 dummyPrevPos{};
    bool dummyHasPrev = false;
    fillLightEnv(sv.lights, sv.envBuf, v.camera, area, s.cascadeVP, s.spotVP,
                 s.pointShadowVP, s.activeCascades, s.spotShadowCount,
                 s.pointShadowCount, dummyPrevVP, dummyPrevPos, dummyHasPrev,
                 false, false, extent.width, extent.height);

    Frame vf{};
    visible.prepare(v.camera, aspect, list, meshes, skins, vf, 0, ovFn);
    frame.visible += vf.visible;
    frame.occluded += vf.occluded;
    frame.batches += vf.batches;
    frame.lodSwitches += vf.lodSwitches;

    VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    a.imageView = hdrTarget->view;
    a.imageLayout = color;
    a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingAttachmentInfo z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    z.imageView = depthTarget->view;
    z.imageLayout = depth;
    z.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    z.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    if (msaa) {
      a.resolveImageView = hdrTarget->view;
      a.resolveImageLayout = color;
      a.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
      a.imageView = msColor->view;
      a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      a.clearValue.color = {{.009f, .013f, .02f, 1.f}};
      a.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
      z.resolveImageView = depthTarget->view;
      z.resolveImageLayout = depth;
      z.resolveMode = VK_RESOLVE_MODE_MAX_BIT;
      z.imageView = msDepth->view;
      z.loadOp = v.clearDepth ? VK_ATTACHMENT_LOAD_OP_CLEAR
                              : VK_ATTACHMENT_LOAD_OP_LOAD;
      z.clearValue.depthStencil = {0.f, 0};
      z.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    VkViewport vp{float(vx), float(vy), float(vw), float(vh), 0, 1};
    // Depth-only pre-pass for opaque batches so EQUAL depth test works cleanly in split views.
    if (!visible.commands.empty()) {
      VkRenderingAttachmentInfo zPre{
          VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      zPre.imageView = msaa ? msDepth->view : depthTarget->view;
      zPre.imageLayout = depth;
      zPre.loadOp = v.clearDepth ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                 : VK_ATTACHMENT_LOAD_OP_LOAD;
      zPre.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      zPre.clearValue.depthStencil = {0.f, 0};
      VkRenderingInfo preInfo{VK_STRUCTURE_TYPE_RENDERING_INFO};
      preInfo.renderArea = area;
      preInfo.layerCount = 1;
      preInfo.colorAttachmentCount = 0;
      preInfo.pDepthAttachment = &zPre;
      vkCmdBeginRendering(cmd, &preInfo);
      vkCmdSetViewport(cmd, 0, 1, &vp);
      vkCmdSetScissor(cmd, 0, 1, &area);
      encodeDepthPrepass(cmd, sv.lightingSet, sv.draw);
      vkCmdEndRendering(cmd);
      VkImageMemoryBarrier db{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
      db.image = msaa ? msDepth->image : depthTarget->image;
      db.oldLayout = depth;
      db.newLayout = depth;
      db.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
      db.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
      db.srcQueueFamilyIndex = db.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      db.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
      vkCmdPipelineBarrier(cmd, tests, tests, 0, 0, nullptr, 0, nullptr, 1,
                           &db);
      z.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    }
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = area;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &a;
    ri.pDepthAttachment = &z;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &area);
    if (!msaa && v.clearDepth && visible.commands.empty()) {
      VkClearAttachment clr{};
      clr.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
      clr.clearValue.depthStencil = {0.f, 0};
      VkClearRect cr{area, 0, 1};
      vkCmdClearAttachments(cmd, 1, &clr, 1, &cr);
    }

    if (!visible.commands.empty()) {
      constexpr size_t stride = sizeof(VkDrawIndexedIndirectCommand);
      const size_t instBytes = visible.instances.size() * sizeof(InstanceData);
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0,
                              1, &sv.lightingSet, 0, nullptr);
      vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                         sizeof(glm::mat4), &visible.vp);
      VkDeviceSize zero = 0;
      vkCmdBindVertexBuffers(cmd, 1, 1, &sv.draw.data.b, &zero);
      VkPipeline activePipe = VK_NULL_HANDLE;
      for (auto &batch : visible.batches) {
        const uint32_t sssByte =
            (std::bit_cast<uint32_t>(batch.factors[1].w) >> 8u) & 255u;
        const bool noSkin = (sssByte <= 1u);
        VkPipeline targetPipe =
            batch.alphaMode == AlphaMode::Mask
                ? (batch.doubleSided ? maskPipelineDouble : maskPipeline)
                : (noSkin ? (batch.doubleSided ? pipelineNoSkinDouble
                                               : pipelineNoSkin)
                          : (batch.doubleSided ? pipelineDouble : pipeline));
        if (targetPipe != activePipe) {
          vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, targetPipe);
          activePipe = targetPipe;
        }
        s.used.push_back(batch.surface);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1,
                                1, &batch.surface->set, 0, nullptr);
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 64, 64,
                           batch.factors.data());
        auto b = pages[batch.page].buffer.b;
        vkCmdBindVertexBuffers(cmd, 0, 1, &b, &zero);
        vkCmdBindIndexBuffer(cmd, b, 0, VK_INDEX_TYPE_UINT32);
        auto rem = batch.count, first = batch.first;
        while (rem) {
          auto n = std::min(rem, maxCommands);
          vkCmdDrawIndexedIndirect(cmd, sv.draw.data.b,
                                   instBytes + first * stride, n, stride);
          rem -= n;
          first += n;
          ++frame.indirectCalls;
        }
      }
      if (!msaa && !visible.transparentBatches.empty()) {
        for (auto &batch : visible.transparentBatches) {
          VkPipeline targetPipe =
              batch.doubleSided ? blendPipelineDouble : blendPipeline;
          if (targetPipe != activePipe) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, targetPipe);
            activePipe = targetPipe;
          }
          s.used.push_back(batch.surface);
          vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout,
                                  1, 1, &batch.surface->set, 0, nullptr);
          vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 64, 64,
                             batch.factors.data());
          auto b = pages[batch.page].buffer.b;
          vkCmdBindVertexBuffers(cmd, 0, 1, &b, &zero);
          vkCmdBindIndexBuffer(cmd, b, 0, VK_INDEX_TYPE_UINT32);
          vkCmdDrawIndexedIndirect(cmd, sv.draw.data.b,
                                   instBytes + batch.first * stride,
                                   batch.count, stride);
          ++frame.indirectCalls;
        }
      }
    }
    if (showGrid) {
      glm::mat4 gm = makeGridMatrix(v.camera, area);
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gridPipeline);
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0,
                              1, &sv.lightingSet, 0, nullptr);
      vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, 64, &gm);
      const float span = std::abs(gm[0].y) + std::abs(gm[1].y);
      if (gm[2].y + span >= 0.f)
        vkCmdDraw(cmd, 3, 1, 0, 0);
      if (gm[2].y - span < 0.f)
        vkCmdDraw(cmd, 3, 1, 0, 1);
    }
    vkCmdEndRendering(cmd);
  }

  transition(cmd, hdrTarget->image, color, readOnly, output, frag,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
  transition(cmd, depthTarget->image, depth, readOnly, depthStage, frag,
             depthWrite, VK_ACCESS_SHADER_READ_BIT, true);

  // Clear full swapchain target once, then composite each sub-rect with its own postSet.
  transition(cmd, t.image, VK_IMAGE_LAYOUT_UNDEFINED, color, output, output, 0,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
  {
    VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    ca.imageView = t.view;
    ca.imageLayout = color;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ca.clearValue.color = {{.009f, .013f, .02f, 1.f}};
    VkRenderingInfo ci{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ci.renderArea.extent = extent;
    ci.layerCount = 1;
    ci.colorAttachmentCount = 1;
    ci.pColorAttachments = &ca;
    vkCmdBeginRendering(cmd, &ci);
    vkCmdEndRendering(cmd);
  }
  for (size_t vi = 0; vi < count; ++vi) {
    const auto &area = areas[vi];
    if (!area.extent.width || !area.extent.height)
      continue;
    VkRenderingAttachmentInfo pa{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    pa.imageView = t.view;
    pa.imageLayout = color;
    pa.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    pa.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo pi{VK_STRUCTURE_TYPE_RENDERING_INFO};
    pi.renderArea = area;
    pi.layerCount = 1;
    pi.colorAttachmentCount = 1;
    pi.pColorAttachments = &pa;
    vkCmdBeginRendering(cmd, &pi);
    VkViewport vp{float(area.offset.x),
                  float(area.offset.y),
                  float(area.extent.width),
                  float(area.extent.height),
                  0,
                  1};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &area);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, postPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, postPipeLayout,
                            0, 1, &s.splitViews[vi].postSet, 0, nullptr);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
  }

  if (overlay) {
    transition(cmd, t.image, color, color, output, output,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
               VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    a.imageView = t.view;
    a.imageLayout = color;
    a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea.extent = extent;
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &a;
    vkCmdBeginRendering(cmd, &info);
    overlay(cmd);
    vkCmdEndRendering(cmd);
  }

  if (read) {
    transition(cmd, t.image, color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, output,
               VK_PIPELINE_STAGE_TRANSFER_BIT,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
               VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageOffset = {w / 2, h / 2, 0};
    copy.imageExtent = {1, 1, 1};
    vkCmdCopyImageToBuffer(cmd, t.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           pixel.b, 1, &copy);
    if (capture) {
      auto size = size_t(w) * h * 4;
      capture->resize(size);
      pixels = buffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, true);
      copy.imageOffset = {};
      copy.imageExtent = {unsigned(w), unsigned(h), 1};
      vkCmdCopyImageToBuffer(cmd, t.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                             pixels.b, 1, &copy);
    }
    VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
                         VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, nullptr,
                         0, nullptr);
  }
  transition(cmd, t.image, read ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : color,
             VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
             read ? VK_PIPELINE_STAGE_TRANSFER_BIT : output,
             VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
             read ? VK_ACCESS_TRANSFER_READ_BIT
                  : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
             0);

  s.retired.swap(retired);
  s.retiredBuffers.insert(s.retiredBuffers.end(), pendingBuffers.begin(),
                          pendingBuffers.end());
  pendingBuffers.clear();
  s.retiredImages.insert(s.retiredImages.end(), pendingImages.begin(),
                         pendingImages.end());
  pendingImages.clear();
  s.retiredTargets.insert(s.retiredTargets.end(), pendingTargets.begin(),
                          pendingTargets.end());
  pendingTargets.clear();
  check(vkEndCommandBuffer(cmd));

  uint64_t prevValue = frameValue;
  uint64_t nextValue = ++frameValue;
  VkSemaphore waitSems[] = {s.ready, frameTimeline};
  VkPipelineStageFlags waitStages[] = {output,
                                       VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT};
  uint64_t waitValues[] = {0, prevValue};
  VkSemaphore signalSems[] = {t.finished, frameTimeline};
  uint64_t signalValues[] = {0, nextValue};
  VkTimelineSemaphoreSubmitInfo tl{
      VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
  tl.waitSemaphoreValueCount = prevValue > 0 ? 2 : 1;
  tl.pWaitSemaphoreValues = waitValues;
  tl.signalSemaphoreValueCount = 2;
  tl.pSignalSemaphoreValues = signalValues;
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, &tl};
  submit.waitSemaphoreCount = prevValue > 0 ? 2 : 1;
  submit.pWaitSemaphores = waitSems;
  submit.pWaitDstStageMask = waitStages;
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &cmd;
  submit.signalSemaphoreCount = 2;
  submit.pSignalSemaphores = signalSems;
  check(vkResetFences(device, 1, &s.done));
  check(vkQueueSubmit(queue, 1, &submit, s.done));
  VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  present.waitSemaphoreCount = 1;
  present.pWaitSemaphores = &t.finished;
  present.swapchainCount = 1;
  present.pSwapchains = &swap;
  present.pImageIndices = &index;
  addWait([&] { status = vkQueuePresentKHR(queue, &present); });
  if (status == VK_ERROR_OUT_OF_DATE_KHR || status == VK_SUBOPTIMAL_KHR)
    dirty = true;
  else
    check(status);
  current = 1 - current;
  frame.presented = status != VK_ERROR_OUT_OF_DATE_KHR;
  if (read) {
    addWait([&] { check(vkWaitForFences(device, 1, &s.done, true, UINT64_MAX)); });
    check(vmaInvalidateAllocation(allocator, pixel.alloc, 0, 4));
    std::memcpy(&frame.centerPixel, pixel.info.pMappedData, 4);
    if (capture) {
      check(
          vmaInvalidateAllocation(allocator, pixels.alloc, 0, capture->size()));
      std::memcpy(capture->data(), pixels.info.pMappedData, capture->size());
      freeBuffer(pixels);
      pixels = {};
      if (format == VK_FORMAT_B8G8R8A8_SRGB)
        for (size_t i = 0; i < capture->size(); i += 4)
          std::swap((*capture)[i], (*capture)[i + 2]);
      capture = nullptr;
    }
    if (format == VK_FORMAT_B8G8R8A8_SRGB)
      std::swap(frame.centerPixel.r, frame.centerPixel.b);
  }
  const double totalMs =
      std::chrono::duration<double, std::milli>(Clock::now() - start).count();
  frame.cpuWaitMs = waitMs;
  frame.cpuMs = std::max(0.0, totalMs - waitMs);
  lastFrame = frame;
  return frame;
}

RenderTargetHandle Engine::createRenderTarget(uint32_t width, uint32_t height) {
  return p->createRenderTarget(width, height);
}
void Engine::destroyRenderTarget(uint64_t id) { p->destroyRenderTarget(id); }
void Engine::clearRenderTargets() { p->clearRenderTargets(); }
bool Engine::renderToTarget(uint64_t targetId, const Camera &cam,
                            std::span<const Draw> draws) {
  return p->renderToTarget(targetId, cam, draws);
}
bool Engine::readRenderTarget(uint64_t targetId, std::vector<uint8_t> &rgba) {
  return p->readRenderTarget(targetId, rgba);
}
Frame Engine::renderSplit(std::span<const CameraView> views,
                          std::span<const Draw> draws, bool readCenter) {
  return p->renderSplit(views, draws, readCenter);
}
} // namespace fr
