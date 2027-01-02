#include "backend.hpp"
#include "Water.hpp"
#include <algorithm>

namespace fr {
constexpr uint32_t waterVert[] =
#include "water.vert.inc"
    ;
constexpr uint32_t waterFrag[] =
#include "water.frag.inc"
    ;

namespace {
constexpr uint32_t kWaterGrid = 96; // 96x96 quads = ~185 KiB VRAM (vertex+index)
} // namespace

void Engine::Impl::initWater() {
  VkPhysicalDeviceProperties props{};
  vkGetPhysicalDeviceProperties(gpu, &props);
  uint32_t align = std::max<uint32_t>(16u, uint32_t(props.limits.minUniformBufferOffsetAlignment));
  waterUboStride = ((uint32_t(sizeof(WaterUniforms)) + align - 1u) / align) * align;

  VkDescriptorSetLayoutBinding binds[] = {
      {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}, // refractColor
      {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}, // sceneDepth
      {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
       nullptr}, // rippleMap
      {3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1,
       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
       nullptr}, // WaterUBO
      {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}}; // dyeMap
  VkDescriptorSetLayoutCreateInfo lc{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  lc.bindingCount = 5;
  lc.pBindings = binds;
  check(vkCreateDescriptorSetLayout(device, &lc, nullptr, &waterLayout));

  VkDescriptorSetLayout layArr[] = {sets[0], waterLayout};
  VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pl.setLayoutCount = 2;
  pl.pSetLayouts = layArr;
  check(vkCreatePipelineLayout(device, &pl, nullptr, &waterPipeLayout));

  VkDescriptorPoolSize sizes[] = {
      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 * 64},
      {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 64}};
  VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
  pci.maxSets = 64;
  pci.poolSizeCount = 2;
  pci.pPoolSizes = sizes;
  check(vkCreateDescriptorPool(device, &pci, nullptr, &waterPool));
}

void Engine::Impl::cleanupWaterTargets() {
  if (waterPipeline) {
    vkDestroyPipeline(device, waterPipeline, nullptr);
    waterPipeline = {};
  }
  refractColor.reset();
  refractReady = false;
  for (auto &[_, c] : waterCaches) {
    for (int k = 0; k < 2; ++k) {
      c.boundRefract[k] = {};
      c.boundDepth[k] = {};
    }
  }
}

void Engine::Impl::shutdownWater() {
  cleanupWaterTargets();
  waterCaches.clear();
  usedWaterImages.clear();
  waters.clear();
  waterFallbackRipple.reset();
  waterFallbackDye.reset();
  waterFallbackReady = false;
  if (waterVB.b) {
    freeBuffer(waterVB);
    waterVB = {};
  }
  if (waterIB.b) {
    freeBuffer(waterIB);
    waterIB = {};
  }
  waterIndexCount = 0;
  for (auto &s : slots)
    destroy(s.waterUbo);
  if (waterPool) {
    vkDestroyDescriptorPool(device, waterPool, nullptr);
    waterPool = {};
  }
  if (waterPipeLayout) {
    vkDestroyPipelineLayout(device, waterPipeLayout, nullptr);
    waterPipeLayout = {};
  }
  if (waterLayout) {
    vkDestroyDescriptorSetLayout(device, waterLayout, nullptr);
    waterLayout = {};
  }
}

void Engine::Impl::ensureWaterResources(VkCommandBuffer cmd) {
  if (!waterPipeline) {
    VkPipelineShaderStageCreateInfo stages[2]{};
    auto mod = [&](int idx, const uint32_t *code, size_t size,
                   VkShaderStageFlagBits stage) {
      VkShaderModuleCreateInfo mc{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
      mc.pCode = code;
      mc.codeSize = size;
      stages[idx].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      stages[idx].stage = stage;
      stages[idx].pName = "main";
      check(vkCreateShaderModule(device, &mc, nullptr, &stages[idx].module));
    };
    mod(0, waterVert, sizeof(waterVert), VK_SHADER_STAGE_VERTEX_BIT);
    try {
      mod(1, waterFrag, sizeof(waterFrag), VK_SHADER_STAGE_FRAGMENT_BIT);
    } catch (...) {
      vkDestroyShaderModule(device, stages[0].module, nullptr);
      throw;
    }
    VkVertexInputBindingDescription bind{0, sizeof(glm::vec2),
                                         VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attr{0, 0, VK_FORMAT_R32G32_SFLOAT, 0};
    VkPipelineVertexInputStateCreateInfo vi{
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &bind;
    vi.vertexAttributeDescriptionCount = 1;
    vi.pVertexAttributeDescriptions = &attr;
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
    rs.lineWidth = 1;
    rs.cullMode = VK_CULL_MODE_NONE; // Render underside gently if camera goes underwater.
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineMultisampleStateCreateInfo ms{
        VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{
        VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_FALSE;
    ds.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL; // Reverse-Z
    VkPipelineColorBlendAttachmentState blend{};
    // Blend RGB only so hdrTarget.a (ambient ratio for GTAO) is preserved cleanly.
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                           VK_COLOR_COMPONENT_B_BIT;
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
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
    pc.layout = waterPipeLayout;
    auto res =
        vkCreateGraphicsPipelines(device, {}, 1, &pc, nullptr, &waterPipeline);
    for (auto &st : stages)
      vkDestroyShaderModule(device, st.module, nullptr);
    check(res);
  }

  if (!waterVB.b || !waterIB.b) {
    constexpr uint32_t side = kWaterGrid + 1;
    std::vector<glm::vec2> verts(size_t(side) * side);
    for (uint32_t z = 0; z < side; ++z) {
      float vz = float(z) / float(kWaterGrid) - 0.5f;
      for (uint32_t x = 0; x < side; ++x) {
        float vx = float(x) / float(kWaterGrid) - 0.5f;
        verts[size_t(z) * side + x] = {vx, vz};
      }
    }
    std::vector<uint16_t> idx;
    idx.reserve(size_t(kWaterGrid) * kWaterGrid * 6);
    for (uint32_t z = 0; z < kWaterGrid; ++z) {
      for (uint32_t x = 0; x < kWaterGrid; ++x) {
        uint16_t i0 = uint16_t(z * side + x);
        uint16_t i1 = uint16_t(i0 + 1);
        uint16_t i2 = uint16_t(i0 + side);
        uint16_t i3 = uint16_t(i2 + 1);
        // CCW upward-facing (+Y normal) in right-handed Y-up coordinates.
        idx.push_back(i0);
        idx.push_back(i2);
        idx.push_back(i1);
        idx.push_back(i1);
        idx.push_back(i2);
        idx.push_back(i3);
      }
    }
    waterIndexCount = uint32_t(idx.size());
    VkDeviceSize vbBytes = verts.size() * sizeof(glm::vec2);
    VkDeviceSize ibBytes = idx.size() * sizeof(uint16_t);
    waterVB = buffer(vbBytes,
                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                         VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     false);
    waterIB = buffer(ibBytes,
                     VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                         VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     false);
    Buffer vbStg = buffer(vbBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    Buffer ibStg = buffer(ibBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    std::memcpy(vbStg.info.pMappedData, verts.data(), vbBytes);
    std::memcpy(ibStg.info.pMappedData, idx.data(), ibBytes);
    check(vmaFlushAllocation(allocator, vbStg.alloc, 0, vbBytes));
    check(vmaFlushAllocation(allocator, ibStg.alloc, 0, ibBytes));
    VkBufferCopy c0{0, 0, vbBytes};
    VkBufferCopy c1{0, 0, ibBytes};
    vkCmdCopyBuffer(cmd, vbStg.b, waterVB.b, 1, &c0);
    vkCmdCopyBuffer(cmd, ibStg.b, waterIB.b, 1, &c1);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
                       VK_ACCESS_TRANSFER_WRITE_BIT,
                       VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT |
                           VK_ACCESS_INDEX_READ_BIT};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, 1, &mb, 0,
                         nullptr, 0, nullptr);
    pendingBuffers.push_back({vbStg.b, vbStg.alloc});
    pendingBuffers.push_back({ibStg.b, ibStg.alloc});
  }

  if (!waterFallbackRipple) {
    waterFallbackRipple =
        makeTarget(1, 1, VK_FORMAT_R32_SFLOAT,
                   VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    waterFallbackReady = false;
  }
  if (!waterFallbackDye) {
    waterFallbackDye =
        makeTarget(1, 1, VK_FORMAT_R16G16B16A16_SFLOAT,
                   VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    waterFallbackReady = false;
  }
  if (!waterFallbackReady) {
    VkClearColorValue zero{{0.f, 0.f, 0.f, 0.f}};
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    transition(cmd, waterFallbackRipple->image, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
               0, VK_ACCESS_TRANSFER_WRITE_BIT);
    vkCmdClearColorImage(cmd, waterFallbackRipple->image,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range);
    transition(cmd, waterFallbackRipple->image,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT,
               VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
               VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);

    transition(cmd, waterFallbackDye->image, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
               0, VK_ACCESS_TRANSFER_WRITE_BIT);
    vkCmdClearColorImage(cmd, waterFallbackDye->image,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range);
    transition(cmd, waterFallbackDye->image,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT,
               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
               VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    waterFallbackReady = true;
  }
}

void Engine::Impl::snapshotRefraction(VkCommandBuffer cmd,
                                      const VkRect2D *region) {
  if (!refractColor || refractColor->width != extent.width ||
      refractColor->height != extent.height) {
    refractColor = makeTarget(extent.width, extent.height, hdrFormat,
                              VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                  VK_IMAGE_USAGE_SAMPLED_BIT);
    refractReady = false;
  }

  // First snapshot after create/resize must initialize the entire image.
  const bool usePartial = (region != nullptr && refractReady);
  VkOffset3D off{0, 0, 0};
  VkExtent3D ext{extent.width, extent.height, 1};
  if (usePartial) {
    const int32_t x0 = std::clamp<int32_t>(region->offset.x, 0, int32_t(extent.width));
    const int32_t y0 = std::clamp<int32_t>(region->offset.y, 0, int32_t(extent.height));
    const int32_t x1 = std::clamp<int32_t>(
        region->offset.x + int32_t(region->extent.width), 0, int32_t(extent.width));
    const int32_t y1 = std::clamp<int32_t>(
        region->offset.y + int32_t(region->extent.height), 0, int32_t(extent.height));
    if (x1 <= x0 || y1 <= y0)
      return;
    off = {x0, y0, 0};
    ext = {uint32_t(x1 - x0), uint32_t(y1 - y0), 1};
  }

  constexpr auto color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  constexpr auto readOnly = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  constexpr auto output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  // 1. Snapshot hdrTarget -> refractColor (avoids read-after-write hazard).
  transition(cmd, hdrTarget->image, color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
             output, VK_PIPELINE_STAGE_TRANSFER_BIT,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
  transition(cmd, refractColor->image,
             usePartial ? readOnly : VK_IMAGE_LAYOUT_UNDEFINED,
             VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
             usePartial ? VK_ACCESS_SHADER_READ_BIT : 0,
             VK_ACCESS_TRANSFER_WRITE_BIT);
  VkImageCopy copy{};
  copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.srcOffset = off;
  copy.dstOffset = off;
  copy.extent = ext;
  vkCmdCopyImage(cmd, hdrTarget->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 refractColor->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                 &copy);
  transition(cmd, refractColor->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
             readOnly, VK_PIPELINE_STAGE_TRANSFER_BIT,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
  transition(cmd, hdrTarget->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, color,
             VK_PIPELINE_STAGE_TRANSFER_BIT, output,
             VK_ACCESS_TRANSFER_READ_BIT,
             VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
  refractReady = true;
}

void Engine::Impl::waterPass(VkCommandBuffer cmd, Slot &s, const Camera &cam,
                             VkRect2D area) {
  if (waters.empty())
    return;
  snapshotRefraction(cmd);
  constexpr auto color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  constexpr auto readOnly = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  constexpr auto depthRead = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
  constexpr auto output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr auto tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                         VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  constexpr auto vtxFrag = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                           VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;

  ensureWaterResources(cmd);
  ++waterFrameCounter;
  usedWaterImages.clear();

  // 2. Upload any active dirty ripple heightfields BEFORE beginning rendering.
  const size_t maxCount = std::min<size_t>(waters.size(), 32);
  const size_t neededUbo = std::max<size_t>(1, maxCount) * size_t(waterUboStride);
  reserve(s.waterUbo, neededUbo, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);

  // Evict stale ripple caches (> 120 frames unused).
  for (auto it = waterCaches.begin(); it != waterCaches.end();) {
    if (waterFrameCounter - it->second.lastUsedFrame > 120) {
      for (int k = 0; k < 2; ++k)
        if (it->second.sets[k])
          vkFreeDescriptorSets(device, waterPool, 1, &it->second.sets[k]);
      it = waterCaches.erase(it);
    } else {
      ++it;
    }
  }

  const unsigned slotIdx = current;
  for (size_t i = 0; i < maxCount; ++i) {
    const auto &wd = waters[i];
    if (!wd.surface.enabled)
      continue;
    auto &cache = waterCaches[wd.id ? wd.id : (0x9e3779b97f4a7c15ULL + i)];
    cache.lastUsedFrame = waterFrameCounter;
    if (!cache.sets[slotIdx]) {
      VkDescriptorSetAllocateInfo ai{
          VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, waterPool, 1,
          &waterLayout};
      check(vkAllocateDescriptorSets(device, &ai, &cache.sets[slotIdx]));
    }
    const bool wantsRipple = wd.surface.ripplesEnabled && wd.rippleActive &&
                             wd.rippleHeights && wd.rippleRes >= 16;
    if (wantsRipple) {
      if (!cache.tex || cache.res != wd.rippleRes) {
        cache.tex = makeTarget(wd.rippleRes, wd.rippleRes, VK_FORMAT_R32_SFLOAT,
                               VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                   VK_IMAGE_USAGE_SAMPLED_BIT);
        cache.res = wd.rippleRes;
        cache.uploadedVersion = 0;
        cache.layoutReady = false;
      }
      if (cache.uploadedVersion != wd.rippleVersion) {
        VkDeviceSize nbytes = VkDeviceSize(wd.rippleRes) * wd.rippleRes * sizeof(float);
        Buffer stg = buffer(nbytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
        std::memcpy(stg.info.pMappedData, wd.rippleHeights, size_t(nbytes));
        check(vmaFlushAllocation(allocator, stg.alloc, 0, nbytes));
        transition(cmd, cache.tex->image,
                   cache.layoutReady ? readOnly : VK_IMAGE_LAYOUT_UNDEFINED,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   cache.layoutReady ? vtxFrag : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                   VK_PIPELINE_STAGE_TRANSFER_BIT,
                   cache.layoutReady ? VK_ACCESS_SHADER_READ_BIT : 0,
                   VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy bc{};
        bc.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        bc.imageExtent = {wd.rippleRes, wd.rippleRes, 1};
        vkCmdCopyBufferToImage(cmd, stg.b, cache.tex->image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bc);
        transition(cmd, cache.tex->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   readOnly, VK_PIPELINE_STAGE_TRANSFER_BIT, vtxFrag,
                   VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        pendingBuffers.push_back({stg.b, stg.alloc});
        cache.layoutReady = true;
        cache.uploadedVersion = wd.rippleVersion;
      }
      usedWaterImages.push_back(cache.tex);
    }

    const bool wantsDye = wd.dyeActive && wd.dyeRgba && wd.dyeRes >= 16;
    if (wantsDye) {
      if (!cache.dyeTex || cache.dyeRes != wd.dyeRes) {
        cache.dyeTex = makeTarget(wd.dyeRes, wd.dyeRes, VK_FORMAT_R16G16B16A16_SFLOAT,
                                  VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                      VK_IMAGE_USAGE_SAMPLED_BIT);
        cache.dyeRes = wd.dyeRes;
        cache.dyeUploadedVersion = 0;
        cache.dyeLayoutReady = false;
      }
      if (cache.dyeUploadedVersion != wd.dyeVersion) {
        const size_t pxCount = size_t(wd.dyeRes) * wd.dyeRes;
        const VkDeviceSize nbytes = VkDeviceSize(pxCount * sizeof(uint16_t) * 4);
        Buffer stg = buffer(nbytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
        auto *dst = static_cast<uint32_t *>(stg.info.pMappedData);
        for (size_t px = 0; px < pxCount; ++px) {
          const glm::vec4 &c = wd.dyeRgba[px];
          dst[px * 2 + 0] = glm::packHalf2x16(glm::vec2(c.r, c.g));
          dst[px * 2 + 1] = glm::packHalf2x16(glm::vec2(c.b, c.a));
        }
        check(vmaFlushAllocation(allocator, stg.alloc, 0, nbytes));
        transition(cmd, cache.dyeTex->image,
                   cache.dyeLayoutReady ? readOnly : VK_IMAGE_LAYOUT_UNDEFINED,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   cache.dyeLayoutReady ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                                        : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                   VK_PIPELINE_STAGE_TRANSFER_BIT,
                   cache.dyeLayoutReady ? VK_ACCESS_SHADER_READ_BIT : 0,
                   VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy bc{};
        bc.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        bc.imageExtent = {wd.dyeRes, wd.dyeRes, 1};
        vkCmdCopyBufferToImage(cmd, stg.b, cache.dyeTex->image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bc);
        transition(cmd, cache.dyeTex->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   readOnly, VK_PIPELINE_STAGE_TRANSFER_BIT,
                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        pendingBuffers.push_back({stg.b, stg.alloc});
        cache.dyeLayoutReady = true;
        cache.dyeUploadedVersion = wd.dyeVersion;
      }
      usedWaterImages.push_back(cache.dyeTex);
    }

    VkImageView rippleView =
        (wantsRipple && cache.tex) ? cache.tex->view : waterFallbackRipple->view;
    VkImageView dyeView =
        (wantsDye && cache.dyeTex) ? cache.dyeTex->view : waterFallbackDye->view;
    if (cache.boundRefract[slotIdx] != refractColor->view ||
        cache.boundDepth[slotIdx] != depthTarget->view ||
        cache.boundRipple[slotIdx] != rippleView ||
        cache.boundDye[slotIdx] != dyeView ||
        cache.boundUbo[slotIdx] != s.waterUbo.data.b ||
        cache.boundUboSize[slotIdx] != sizeof(WaterUniforms)) {
      VkDescriptorImageInfo i0{bloomSampler, refractColor->view, readOnly};
      VkDescriptorImageInfo i1{depthSampler, depthTarget->view, depthRead};
      VkDescriptorImageInfo i2{bloomSampler, rippleView, readOnly};
      VkDescriptorImageInfo i4{bloomSampler, dyeView, readOnly};
      VkDescriptorBufferInfo b3{s.waterUbo.data.b, 0, sizeof(WaterUniforms)};
      VkWriteDescriptorSet ws[] = {
          {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, cache.sets[slotIdx],
           0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &i0},
          {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, cache.sets[slotIdx],
           1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &i1},
          {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, cache.sets[slotIdx],
           2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &i2},
          {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, cache.sets[slotIdx],
           3, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, nullptr, &b3},
          {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, cache.sets[slotIdx],
           4, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &i4}};
      vkUpdateDescriptorSets(device, 5, ws, 0, nullptr);
      cache.boundRefract[slotIdx] = refractColor->view;
      cache.boundDepth[slotIdx] = depthTarget->view;
      cache.boundRipple[slotIdx] = rippleView;
      cache.boundDye[slotIdx] = dyeView;
      cache.boundUbo[slotIdx] = s.waterUbo.data.b;
      cache.boundUboSize[slotIdx] = sizeof(WaterUniforms);
    }
  }

  // 3. Transition depthTarget to DEPTH_STENCIL_READ_ONLY_OPTIMAL so hardware
  // Reverse-Z depth test AND fragment sampler2D reads work legally together.
  transition(cmd, depthTarget->image, readOnly, depthRead,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             tests | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             VK_ACCESS_SHADER_READ_BIT,
             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                 VK_ACCESS_SHADER_READ_BIT,
             true);

  const float aspect = area.extent.height
                           ? float(area.extent.width) / float(area.extent.height)
                           : 1.f;
  const glm::mat4 camVP = cameraProjection(cam, aspect) * cameraViewMatrix(cam);

  // Fill dynamic UBO for all water surfaces in this frame.
  for (size_t i = 0; i < maxCount; ++i) {
    const auto &wd = waters[i];
    const auto &ws = wd.surface;
    glm::vec2 flowDir = ws.flowDir;
    float fl = glm::length(flowDir);
    glm::vec2 flowVel = fl > 1e-5f ? (flowDir / fl) * ws.flowSpeed : glm::vec2(0.f);
    glm::vec2 wind = ws.windDir;
    float wl = glm::length(wind);
    wind = wl > 1e-5f ? wind / wl : glm::vec2(0.8f, 0.6f);
    const bool rActive = ws.ripplesEnabled && wd.rippleActive && wd.rippleRes >= 16;

    WaterUniforms u{};
    u.camVP = camVP;
    u.originTime = {glm::vec3(wd.position - cam.position), float(wd.time)};
    u.sizeFlow = {glm::max(ws.size, glm::vec2(0.1f)), flowVel};
    u.waveParams = {ws.waveAmplitude, ws.waveLength, ws.waveSpeed, ws.waveSteepness};
    u.windRipple = {wind, ws.rippleStrength, rActive ? 1.f : 0.f};
    u.shallowColor = {ws.shallowColor, ws.depthAbsorption};
    u.deepColor = {ws.deepColor, ws.refractionStrength};
    u.foamParams = {ws.foamDistance, ws.foamStrength, ws.reflectivity, ws.roughness};
    u.rippleBounds = {float(wd.rippleCenter.x - cam.position.x),
                      float(wd.rippleCenter.y - cam.position.z),
                      std::max(2.f, wd.rippleWorldSize),
                      rActive ? (1.f / float(wd.rippleRes)) : 1.f};
    const bool dActive = wd.dyeActive && wd.dyeRgba && wd.dyeRes >= 16;
    u.dyeBounds = {float(wd.dyeCenter.x - cam.position.x),
                   float(wd.dyeCenter.y - cam.position.z),
                   std::max(1.f, wd.dyeWorldSize),
                   dActive ? 1.f : 0.f};
    std::memcpy(static_cast<std::byte *>(s.waterUbo.mapped) + i * size_t(waterUboStride),
                &u, sizeof(u));
  }
  check(vmaFlushAllocation(allocator, s.waterUbo.data.alloc, 0,
                           maxCount * size_t(waterUboStride)));

  VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  a.imageView = hdrTarget->view;
  a.imageLayout = color;
  a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingAttachmentInfo z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  z.imageView = depthTarget->view;
  z.imageLayout = depthRead;
  z.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  // No depth writes in this pass. STORE would introduce a late depth
  // write before the transition back to shader-read layout.
  z.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea.extent = extent;
  info.layerCount = 1;
  info.colorAttachmentCount = 1;
  info.pColorAttachments = &a;
  info.pDepthAttachment = &z;
  vkCmdBeginRendering(cmd, &info);
  VkViewport vp{float(area.offset.x),
                float(area.offset.y),
                float(area.extent.width),
                float(area.extent.height),
                0,
                1};
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdSetScissor(cmd, 0, 1, &area);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterPipeline);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterPipeLayout,
                          0, 1, &s.lighting, 0, nullptr);
  VkDeviceSize zero = 0;
  vkCmdBindVertexBuffers(cmd, 0, 1, &waterVB.b, &zero);
  vkCmdBindIndexBuffer(cmd, waterIB.b, 0, VK_INDEX_TYPE_UINT16);

  for (size_t i = 0; i < maxCount; ++i) {
    const auto &wd = waters[i];
    if (!wd.surface.enabled)
      continue;
    auto it = waterCaches.find(wd.id ? wd.id : (0x9e3779b97f4a7c15ULL + i));
    if (it == waterCaches.end() || !it->second.sets[slotIdx])
      continue;
    uint32_t dynOffset = uint32_t(i * size_t(waterUboStride));
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            waterPipeLayout, 1, 1, &it->second.sets[slotIdx], 1,
                            &dynOffset);
    vkCmdDrawIndexed(cmd, waterIndexCount, 1, 0, 0, 0);
  }
  vkCmdEndRendering(cmd);

  // 4. Transition depthTarget back to SHADER_READ_ONLY_OPTIMAL.
  transition(cmd, depthTarget->image, depthRead, readOnly,
             tests | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                 VK_ACCESS_SHADER_READ_BIT,
             VK_ACCESS_SHADER_READ_BIT, true);
}

void Engine::setWaters(std::span<const WaterDraw> list) {
  p->waters.assign(list.begin(), list.end());
}

} // namespace fr
