#include "backend.hpp"
#include <algorithm>
#include <cmath>
#include <tuple>

namespace fr {
constexpr uint32_t fluidVert[] =
#include "fluid.vert.inc"
    ;
constexpr uint32_t fluidFrag[] =
#include "fluid.frag.inc"
    ;

namespace {
constexpr uint32_t frontCode[] =
#include "fluid_front.frag.inc"
;
constexpr uint32_t massCode[] =
#include "fluid_mass.frag.inc"
;
constexpr uint32_t resolveCode[] =
#include "fluid_resolve.frag.inc"
;
constexpr uint32_t screenCode[] =
#include "post.vert.inc"
;
constexpr VkFormat massFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
struct FluidPush {
  glm::mat4 camVP;
  glm::vec4 camRight; // xyz = right, w = nearPlane
  glm::vec4 camUp;    // xyz = up, w = aspect
};
// Each horizontal tile is shaded once. Its compact list of contributing
// samples follows the draw records in the same frame-slot storage buffer.
struct FilmLink {
  int x, y, z;
  uint32_t sample;
  auto key() const { return std::tie(x, y, z); }
};

static float filmRadius(float r) {
  return std::clamp(r * 3.4f, 0.025f, 1.2f);
}

static size_t prepareFluid(std::span<const FluidInstance> input,
                           std::vector<FluidInstance> &data) {
  constexpr float tile = 0.4f;
  constexpr float layer = 0.02f;
  std::vector<FilmLink> links;
  for (size_t i = 0; i < input.size(); ++i) {
    const auto &p = input[i];
    if (p.velLife.w >= 0.f)
      continue;
    const glm::vec3 c(p.posRadius);
    if (!std::isfinite(glm::dot(c, c)) || glm::dot(c, c) > 40000.f * 40000.f ||
        !std::isfinite(p.posRadius.w))
      continue;
    const float r = filmRadius(p.posRadius.w);
    const int y = int(std::round(c.y / layer));
    for (int z = int(std::floor((c.z - r) / tile)); z <= int(std::floor((c.z + r) / tile)); ++z)
      for (int x = int(std::floor((c.x - r) / tile)); x <= int(std::floor((c.x + r) / tile)); ++x)
        links.push_back({x, y, z, uint32_t(i)});
  }
  std::sort(links.begin(), links.end(), [](const auto &a, const auto &b) {
    return a.key() < b.key();
  });
  data.reserve(input.size() + links.size());
  for (size_t i = 0; i < links.size();) {
    const auto &t = links[i];
    size_t end = i + 1;
    while (end < links.size() && links[end].key() == t.key())
      ++end;
    FluidInstance q{};
    q.posRadius = {(t.x + 0.5f) * tile, input[t.sample].posRadius.y + 0.004f,
                   (t.z + 0.5f) * tile, tile * 0.5f};
    q.velLife = {float(i), float(end - i), 0.f, -1.f};
    data.push_back(q);
    i = end;
  }
  const size_t tileCount = data.size();
  for (const auto &p : input)
    if (p.velLife.w >= 0.f)
      data.push_back(p);
  const size_t drawCount = data.size();
  for (size_t i = 0; i < tileCount; ++i)
    data[i].velLife.x += float(drawCount);
  for (const auto &link : links) {
    auto p = input[link.sample];
    const float r = filmRadius(p.posRadius.w);
    p.posRadius.w = 1.f / (r * r);
    data.push_back(p);
  }
  return drawCount;
}
} // namespace

void Engine::Impl::initFluid() {
  VkDescriptorSetLayoutBinding bind[] = {
      {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
  VkDescriptorSetLayoutCreateInfo lc{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  lc.bindingCount = 5;
  lc.pBindings = bind;
  check(vkCreateDescriptorSetLayout(device, &lc, nullptr, &fluidLayout));

  VkPushConstantRange pr{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(FluidPush)};
  VkDescriptorSetLayout layArr[] = {sets[0], fluidLayout};
  VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pl.setLayoutCount = 2;
  pl.pSetLayouts = layArr;
  pl.pushConstantRangeCount = 1;
  pl.pPushConstantRanges = &pr;
  check(vkCreatePipelineLayout(device, &pl, nullptr, &fluidPipeLayout));

  VkDescriptorPoolSize poolSize[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8},
                                     {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2}};
  VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pci.maxSets = 2;
  pci.poolSizeCount = 2;
  pci.pPoolSizes = poolSize;
  check(vkCreateDescriptorPool(device, &pci, nullptr, &fluidPool));
}

void Engine::Impl::cleanupFluidTargets() {
  for (auto *pipeline : {&fluidPipeline, &fluidFrontPipeline, &fluidMassPipeline,
                         &fluidResolvePipeline}) {
    if (*pipeline)
      vkDestroyPipeline(device, *pipeline, nullptr);
    *pipeline = {};
  }
  fluidFront.reset();
  fluidMass.reset();
  for (int k = 0; k < 2; ++k)
    fluidBoundDepth[k] = {};
}

void Engine::Impl::shutdownFluid() {
  cleanupFluidTargets();
  fluids.clear();
  if (fluidVB.b) {
    freeBuffer(fluidVB);
    fluidVB = {};
  }
  if (fluidIB.b) {
    freeBuffer(fluidIB);
    fluidIB = {};
  }
  for (auto &s : slots)
    destroy(s.fluidBuf);
  if (fluidPool) {
    vkDestroyDescriptorPool(device, fluidPool, nullptr);
    fluidPool = {};
  }
  if (fluidPipeLayout) {
    vkDestroyPipelineLayout(device, fluidPipeLayout, nullptr);
    fluidPipeLayout = {};
  }
  if (fluidLayout) {
    vkDestroyDescriptorSetLayout(device, fluidLayout, nullptr);
    fluidLayout = {};
  }
  fluidSets[0] = fluidSets[1] = {};
}

void Engine::Impl::ensureFluidResources(VkCommandBuffer cmd) {
  if (!fluidPipeline || !fluidFrontPipeline || !fluidMassPipeline || !fluidResolvePipeline) {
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
    VkVertexInputBindingDescription binds[] = {
        {0, sizeof(glm::vec2), VK_VERTEX_INPUT_RATE_VERTEX},
        {1, sizeof(FluidInstance), VK_VERTEX_INPUT_RATE_INSTANCE}};
    VkVertexInputAttributeDescription attrs[] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, 0},
        {1, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
         offsetof(FluidInstance, posRadius)},
        {2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(FluidInstance, velLife)},
        {3, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
         offsetof(FluidInstance, colorOpacity)}};
    VkPipelineVertexInputStateCreateInfo vi{
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 2;
    vi.pVertexBindingDescriptions = binds;
    vi.vertexAttributeDescriptionCount = 4;
    vi.pVertexAttributeDescriptions = attrs;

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
    // Hardware Reverse-Z depth test against opaque scene using analytic gl_FragDepth.
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_FALSE;
    ds.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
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
    pc.layout = fluidPipeLayout;
    auto create = [&](VkPipeline &pipeline, const auto &vert, const auto &frag) {
      if (pipeline)
        return;
      mod(0, vert, sizeof(vert), VK_SHADER_STAGE_VERTEX_BIT);
      try {
        mod(1, frag, sizeof(frag), VK_SHADER_STAGE_FRAGMENT_BIT);
      } catch (...) {
        vkDestroyShaderModule(device, stages[0].module, nullptr);
        throw;
      }
      auto res = vkCreateGraphicsPipelines(device, {}, 1, &pc, nullptr, &pipeline);
      for (auto &st : stages)
        vkDestroyShaderModule(device, st.module, nullptr);
      check(res);
    };
    create(fluidPipeline, fluidVert, fluidFrag);
    auto particleInput = vi;
    vi.vertexBindingDescriptionCount = vi.vertexAttributeDescriptionCount = 0;
    create(fluidResolvePipeline, screenCode, resolveCode);
    vi = particleInput;
    ds.depthWriteEnable = VK_TRUE;
    ri.colorAttachmentCount = bs.attachmentCount = 0;
    create(fluidFrontPipeline, fluidVert, frontCode);
    ds.depthTestEnable = ds.depthWriteEnable = VK_FALSE;
    ri.depthAttachmentFormat = VK_FORMAT_UNDEFINED;
    ri.colorAttachmentCount = bs.attachmentCount = 1;
    ri.pColorAttachmentFormats = &massFormat;
    blend.colorWriteMask |= VK_COLOR_COMPONENT_A_BIT;
    blend.srcColorBlendFactor = blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.srcAlphaBlendFactor = blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    create(fluidMassPipeline, fluidVert, massCode);
  }

  if (!fluidVB.b || !fluidIB.b) {
    const glm::vec2 verts[4] = {{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}};
    const uint16_t idx[6] = {0, 1, 2, 0, 2, 3};
    fluidVB = buffer(sizeof(verts),
                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                         VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     false);
    fluidIB = buffer(sizeof(idx),
                     VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                         VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     false);
    Buffer vbStg = buffer(sizeof(verts), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    Buffer ibStg = buffer(sizeof(idx), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    std::memcpy(vbStg.info.pMappedData, verts, sizeof(verts));
    std::memcpy(ibStg.info.pMappedData, idx, sizeof(idx));
    check(vmaFlushAllocation(allocator, vbStg.alloc, 0, sizeof(verts)));
    check(vmaFlushAllocation(allocator, ibStg.alloc, 0, sizeof(idx)));
    VkBufferCopy c0{0, 0, sizeof(verts)};
    VkBufferCopy c1{0, 0, sizeof(idx)};
    vkCmdCopyBuffer(cmd, vbStg.b, fluidVB.b, 1, &c0);
    vkCmdCopyBuffer(cmd, ibStg.b, fluidIB.b, 1, &c1);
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
}

void Engine::Impl::fluidPass(VkCommandBuffer cmd, Slot &s, const Camera &cam,
                             VkRect2D area) {
  if (fluids.empty())
    return;

  ensureFluidResources(cmd);

  const unsigned slotIdx = current;
  if (!fluidSets[slotIdx]) {
    VkDescriptorSetAllocateInfo ai{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, fluidPool, 1,
        &fluidLayout};
    check(vkAllocateDescriptorSets(device, &ai, &fluidSets[slotIdx]));
  }
  if (fluidBoundDepth[slotIdx] != depthTarget->view) {
    VkDescriptorImageInfo di{depthSampler, depthTarget->view,
                             VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet ws{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                            nullptr,
                            fluidSets[slotIdx],
                            0,
                            0,
                            1,
                            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                            &di};
    vkUpdateDescriptorSets(device, 1, &ws, 0, nullptr);
    fluidBoundDepth[slotIdx] = depthTarget->view;
  }

  std::vector<FluidInstance> film;
  auto records = std::span<const FluidInstance>(fluids).first(std::min<size_t>(fluids.size(), 4096));
  size_t count = records.size();
  if (std::any_of(records.begin(), records.end(), [](const auto &p) { return p.velLife.w < 0.f; })) {
    count = prepareFluid(records, film);
    records = film;
  }
  if (!count)
    return;
  const size_t nbytes = records.size() * sizeof(FluidInstance);
  reserve(s.fluidBuf, nbytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
  VkDescriptorBufferInfo samples{s.fluidBuf.data.b, 0, nbytes};
  VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr,
                             fluidSets[slotIdx], 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                             nullptr, &samples, nullptr};
  size_t tiles = 0;
  while (tiles < count && records[tiles].velLife.w < 0.f)
    ++tiles;
  const uint32_t drops = uint32_t(count - tiles);
  // Films refract the ground. Jets must also see rendered water and films.
  if (waters.empty())
    snapshotRefraction(cmd);
  if (drops && !fluidFront)
    fluidFront = makeTarget(extent.width, extent.height, VK_FORMAT_D32_SFLOAT,
                            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
  if (drops && !fluidMass)
    fluidMass = makeTarget(extent.width, extent.height, massFormat,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
  constexpr auto readOnly = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  VkDescriptorImageInfo images[] = {
      {bloomSampler, refractColor->view, readOnly},
      {depthSampler, drops ? fluidFront->view : refractColor->view, readOnly},
      {bloomSampler, drops ? fluidMass->view : refractColor->view, readOnly}};
  VkWriteDescriptorSet writes[4] = {write};
  for (unsigned i = 0; i < 3; ++i)
    writes[i + 1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, fluidSets[slotIdx], i + 2,
                     0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &images[i], nullptr, nullptr};
  vkUpdateDescriptorSets(device, 4, writes, 0, nullptr);
  std::memcpy(s.fluidBuf.mapped, records.data(), nbytes);
  check(vmaFlushAllocation(allocator, s.fluidBuf.data.alloc, 0, nbytes));

  const float aspect = area.extent.height
                           ? float(area.extent.width) / float(area.extent.height)
                           : 1.f;
  const float ty = std::tan(glm::radians(cam.verticalFov) * .5f);
  const float tx = ty * aspect;
  glm::mat4 proj(0.f);
  proj[0][0] = 1.f / tx;
  proj[1][1] = -1.f / ty;
  proj[2][3] = -1.f;
  proj[3][2] = cam.nearPlane;
  const glm::quat rot = glm::normalize(cam.rotation);

  FluidPush pc{};
  pc.camVP = proj * glm::mat4_cast(glm::conjugate(rot));
  pc.camRight = {rot * glm::vec3(1.f, 0.f, 0.f), cam.nearPlane};
  pc.camUp = {rot * glm::vec3(0.f, 1.f, 0.f), aspect};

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
  // No depth writes in this pass. STORE would introduce a late depth
  // write before the transition back to shader-read layout.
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
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdSetScissor(cmd, 0, 1, &area);
  VkDescriptorSet descSets[] = {s.lighting, fluidSets[slotIdx]};
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fluidPipeLayout,
                          0, 2, descSets, 0, nullptr);
  vkCmdPushConstants(cmd, fluidPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                     sizeof(pc), &pc);
  VkBuffer vbs[] = {fluidVB.b, s.fluidBuf.data.b};
  VkDeviceSize offs[] = {0, 0};
  vkCmdBindVertexBuffers(cmd, 0, 2, vbs, offs);
  vkCmdBindIndexBuffer(cmd, fluidIB.b, 0, VK_INDEX_TYPE_UINT16);
  if (drops) {
    // Reuse the two scratch images across frames. The previous resolve
    // must finish sampling each image before its next attachment write.
    auto raster = [&](GpuImage &target, VkPipeline pipeline, bool depth) {
      const auto layout = depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      const VkPipelineStageFlags stage = depth ? VkPipelineStageFlags(tests)
                                              : VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
      const VkAccessFlags access = depth ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
                                         : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
      transition(cmd, target.image, VK_IMAGE_LAYOUT_UNDEFINED, layout,
                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, stage,
                 VK_ACCESS_SHADER_READ_BIT, access, depth);
      VkRenderingAttachmentInfo dst{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      dst.imageView = target.view;
      dst.imageLayout = layout;
      dst.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      dst.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      VkRenderingInfo pass{VK_STRUCTURE_TYPE_RENDERING_INFO};
      pass.renderArea = area;
      pass.layerCount = 1;
      if (depth)
        pass.pDepthAttachment = &dst;
      else {
        pass.colorAttachmentCount = 1;
        pass.pColorAttachments = &dst;
      }
      vkCmdBeginRendering(cmd, &pass);
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
      vkCmdDrawIndexed(cmd, 6, drops, 0, 0, uint32_t(tiles));
      vkCmdEndRendering(cmd);
      transition(cmd, target.image, layout, readOnly, stage,
                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, access, VK_ACCESS_SHADER_READ_BIT, depth);
    };
    raster(*fluidFront, fluidFrontPipeline, true);
    raster(*fluidMass, fluidMassPipeline, false);
  }
  if (tiles) {
    vkCmdBeginRendering(cmd, &info);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fluidPipeline);
    vkCmdDrawIndexed(cmd, 6, uint32_t(tiles), 0, 0, 0);
    vkCmdEndRendering(cmd);
  }
  if (drops) {
    if (tiles || !waters.empty())
      snapshotRefraction(cmd);
    vkCmdBeginRendering(cmd, &info);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fluidResolvePipeline);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
  }

  transition(cmd, depthTarget->image, depthRead, readOnly,
             tests | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                 VK_ACCESS_SHADER_READ_BIT,
             VK_ACCESS_SHADER_READ_BIT, true);
}

void Engine::setFluids(std::span<const FluidInstance> list) {
  p->fluids.assign(list.begin(), list.end());
}

} // namespace fr
