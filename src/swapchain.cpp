#include "backend.hpp"
namespace fr {
constexpr uint32_t vert[] =
#include "world.vert.inc"
    ;
constexpr uint32_t opaqueFrag[] =
#include "world_opaque.frag.inc"
    ;
constexpr uint32_t opaqueNoSkinFrag[] =
#include "world_opaque_noskin.frag.inc"
    ;
constexpr uint32_t frag[] =
#include "world.frag.inc"
    ;
constexpr uint32_t shadowVert[] =
#include "shadow.vert.inc"
    ;
constexpr uint32_t shadowMaskFrag[] =
#include "shadow_mask.frag.inc"
    ;
constexpr uint32_t gridVert[] =
#include "grid.vert.inc"
    ;
constexpr uint32_t gridFrag[] =
#include "grid.frag.inc"
    ;
constexpr uint32_t postVert[] =
#include "post.vert.inc"
    ;
constexpr uint32_t bloomFrag[] =
#include "bloom.frag.inc"
    ;
constexpr uint32_t adaptFrag[] =
#include "adapt.frag.inc"
    ;
constexpr uint32_t shaftsFrag[] =
#include "shafts.frag.inc"
    ;
constexpr uint32_t postFrag[] =
#include "post.frag.inc"
    ;
constexpr uint32_t iblFrag[] =
#include "ibl.frag.inc"
    ;
constexpr uint32_t aoFrag[] =
#include "ao.frag.inc"
    ;
constexpr uint32_t decalVert[] =
#include "decal.vert.inc"
    ;
constexpr uint32_t decalFrag[] =
#include "decal.frag.inc"
    ;
void Engine::Impl::initPost() {
  VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  sc.magFilter = sc.minFilter = VK_FILTER_LINEAR;
  sc.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
  sc.addressModeU = sc.addressModeV = sc.addressModeW =
      VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sc.maxLod = 0;
  check(vkCreateSampler(device, &sc, nullptr, &bloomSampler));
  sc.magFilter = sc.minFilter = VK_FILTER_NEAREST;
  check(vkCreateSampler(device, &sc, nullptr, &depthSampler));

  VkDescriptorSetLayoutBinding bBind{
      0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
      VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo blc{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  blc.bindingCount = 1;
  blc.pBindings = &bBind;
  check(vkCreateDescriptorSetLayout(device, &blc, nullptr, &bloomLayout));

  VkDescriptorSetLayoutBinding aBind[] = {
      {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
  VkDescriptorSetLayoutCreateInfo alc{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  alc.bindingCount = 2;
  alc.pBindings = aBind;
  check(vkCreateDescriptorSetLayout(device, &alc, nullptr, &adaptLayout));

  VkDescriptorSetLayoutBinding pBind[] = {
      {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
       nullptr},
      {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
      {6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
  VkDescriptorSetLayoutCreateInfo plc{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  plc.bindingCount = 7;
  plc.pBindings = pBind;
  check(vkCreateDescriptorSetLayout(device, &plc, nullptr, &postLayout));

  VkPushConstantRange bPush{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(BloomPush)};
  VkPipelineLayoutCreateInfo bpl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  bpl.setLayoutCount = 1;
  bpl.pSetLayouts = &bloomLayout;
  bpl.pushConstantRangeCount = 1;
  bpl.pPushConstantRanges = &bPush;
  check(vkCreatePipelineLayout(device, &bpl, nullptr, &bloomPipeLayout));

  VkPushConstantRange aPush{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(AdaptPush)};
  VkPipelineLayoutCreateInfo apl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  apl.setLayoutCount = 1;
  apl.pSetLayouts = &adaptLayout;
  apl.pushConstantRangeCount = 1;
  apl.pPushConstantRanges = &aPush;
  check(vkCreatePipelineLayout(device, &apl, nullptr, &adaptPipeLayout));

  VkPipelineLayoutCreateInfo ppl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  ppl.setLayoutCount = 1;
  ppl.pSetLayouts = &postLayout;
  check(vkCreatePipelineLayout(device, &ppl, nullptr, &postPipeLayout));

  VkDescriptorPoolSize poolSizes[] = {
      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32},
      {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4}};
  VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pci.maxSets = 16;
  pci.poolSizeCount = 2;
  pci.pPoolSizes = poolSizes;
  check(vkCreateDescriptorPool(device, &pci, nullptr, &postPool));

  for (unsigned i = 0; i < bloomLevels; ++i) {
    VkDescriptorSetAllocateInfo ai{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, postPool, 1,
        &bloomLayout};
    check(vkAllocateDescriptorSets(device, &ai, &bloomDownSets[i]));
  }
  for (unsigned i = 0; i < bloomLevels - 1; ++i) {
    VkDescriptorSetAllocateInfo ai{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, postPool, 1,
        &bloomLayout};
    check(vkAllocateDescriptorSets(device, &ai, &bloomUpSets[i]));
  }
  for (unsigned i = 0; i < 2; ++i) {
    VkDescriptorSetAllocateInfo ai{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, postPool, 1,
        &adaptLayout};
    check(vkAllocateDescriptorSets(device, &ai, &adaptSets[i]));
  }
  {
    VkDescriptorSetAllocateInfo ai{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, postPool, 1,
        &adaptLayout};
    check(vkAllocateDescriptorSets(device, &ai, &adaptGridSet));
  }
  for (auto &s : slots) {
    VkDescriptorSetAllocateInfo ai{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, postPool, 1,
        &postLayout};
    check(vkAllocateDescriptorSets(device, &ai, &s.postSet));
  }
}
void Engine::Impl::cleanupPost() {
  vkDestroyPipeline(device, bloomDownPipeline, nullptr);
  bloomDownPipeline = {};
  vkDestroyPipeline(device, bloomUpPipeline, nullptr);
  bloomUpPipeline = {};
  vkDestroyPipeline(device, adaptPipeline, nullptr);
  adaptPipeline = {};
  vkDestroyPipeline(device, postPipeline, nullptr);
  postPipeline = {};
  vkDestroyPipeline(device, shaftsPipeline, nullptr);
  shaftsPipeline = {};
  vkDestroyPipeline(device, iblPipeline, nullptr);
  iblPipeline = {};
  vkDestroyPipeline(device, iblBrdfPipeline, nullptr);
  iblBrdfPipeline = {};
  vkDestroyPipeline(device, aoPipeline, nullptr);
  aoPipeline = {};
  vkDestroyPipeline(device, decalPipeline, nullptr);
  decalPipeline = {};
  decalSets.clear();
  if (decalPool)
    vkResetDescriptorPool(device, decalPool, 0);
  cleanupWaterTargets();
  cleanupFluidTargets();
  cleanupParticleTargets();
  msColor.reset();
  msDepth.reset();
  hdrTarget.reset();
  depthTarget.reset();
  aoRaw.reset();
  aoTex.reset();
  shaftsTex.reset();
  shaftsReady = false;
  lumGrid.reset();
  for (auto &a : adaptTex)
    a.reset();
  for (auto &m : bloomMips)
    m.reset();
  bloomReady = false;
  aoReady = false;
  adaptLayoutReady = false;
  adaptHistoryValid = false;
  hasPrevCam = false;
}
void Engine::Impl::updatePostSets() {
  for (unsigned i = 0; i < bloomLevels; ++i) {
    auto &src = i == 0 ? hdrTarget : bloomMips[i - 1];
    VkDescriptorImageInfo info{bloomSampler, src->view,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                           nullptr,
                           bloomDownSets[i],
                           0,
                           0,
                           1,
                           VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                           &info};
    vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
  }
  for (unsigned i = 0; i < bloomLevels - 1; ++i) {
    VkDescriptorImageInfo info{bloomSampler, bloomMips[i + 1]->view,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                           nullptr,
                           bloomUpSets[i],
                           0,
                           0,
                           1,
                           VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                           &info};
    vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
  }
  {
    VkDescriptorImageInfo hdrInfo{bloomSampler, hdrTarget->view,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo dummyInfo{bloomSampler, adaptTex[0]->view,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w[] = {
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, adaptGridSet, 0, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &hdrInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, adaptGridSet, 1, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &dummyInfo}};
    vkUpdateDescriptorSets(device, 2, w, 0, nullptr);
  }
  for (unsigned i = 0; i < 2; ++i) {
    VkDescriptorImageInfo lumInfo{bloomSampler, lumGrid->view,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo prevInfo{bloomSampler, adaptTex[1 - i]->view,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w[] = {
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, adaptSets[i], 0, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &lumInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, adaptSets[i], 1, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &prevInfo}};
    vkUpdateDescriptorSets(device, 2, w, 0, nullptr);
  }
  for (unsigned i = 0; i < 2; ++i) {
    auto &s = slots[i];
    VkDescriptorImageInfo hdrInfo{bloomSampler, hdrTarget->view,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo bloomInfo{bloomSampler, bloomMips[0]->view,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorBufferInfo envInfo{s.envBuf.data.b, 0, sizeof(EnvBlock)};
    VkDescriptorImageInfo depthInfo{depthSampler, depthTarget->view,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo adaptInfo{bloomSampler, adaptTex[i]->view,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo shaftsInfo{bloomSampler, shaftsTex->view,
                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo aoInfo{bloomSampler, aoTex->view,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet writes[] = {
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.postSet, 0, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &hdrInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.postSet, 1, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &bloomInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.postSet, 2, 0, 1,
         VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &envInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.postSet, 3, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depthInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.postSet, 4, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &adaptInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.postSet, 5, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &aoInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.postSet, 6, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &shaftsInfo}};
    vkUpdateDescriptorSets(device, 7, writes, 0, nullptr);
  }
  {
    VkDescriptorImageInfo depthInfo{depthSampler, depthTarget->view,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo aoRawInfo{bloomSampler, aoRaw->view,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo aoOutInfo{bloomSampler, aoTex->view,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet aw[] = {
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, aoSet0, 0, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depthInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, aoSet0, 1, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depthInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, aoSet1, 0, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &aoOutInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, aoSet1, 1, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depthInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, aoSet2, 0, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &aoRawInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, aoSet2, 1, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depthInfo}};
    vkUpdateDescriptorSets(device, 6, aw, 0, nullptr);
  }
}
void Engine::Impl::rebuildPost() {
  hdrTarget = makeTarget(extent.width, extent.height, hdrFormat,
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                             VK_IMAGE_USAGE_SAMPLED_BIT |
                             VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  depthTarget = makeTarget(extent.width, extent.height, VK_FORMAT_D32_SFLOAT,
                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                               VK_IMAGE_USAGE_SAMPLED_BIT);
  unsigned aw = std::max(1u, extent.width / 2),
           ah = std::max(1u, extent.height / 2);
  aoRaw = makeTarget(aw, ah, lumFormat,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                         VK_IMAGE_USAGE_SAMPLED_BIT);
  aoTex = makeTarget(aw, ah, lumFormat,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                         VK_IMAGE_USAGE_SAMPLED_BIT);
  aoReady = false;
  shaftsTex = makeTarget(std::max(1u, extent.width / 4),
                         std::max(1u, extent.height / 4), hdrFormat,
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
  lumGrid = makeTarget(16, 16, lumFormat,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                           VK_IMAGE_USAGE_SAMPLED_BIT);
  for (auto &a : adaptTex)
    a = makeTarget(1, 1, lumFormat,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                       VK_IMAGE_USAGE_SAMPLED_BIT);
  unsigned mw = extent.width, mh = extent.height;
  for (unsigned i = 0; i < bloomLevels; ++i) {
    mw = std::max(1u, mw / 2);
    mh = std::max(1u, mh / 2);
    bloomMips[i] = makeTarget(mw, mh, hdrFormat,
                              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                  VK_IMAGE_USAGE_SAMPLED_BIT);
  }
  bloomReady = false;
  adaptLayoutReady = false;
  adaptHistoryValid = false;
  hasPrevCam = false;
  updatePostSets();
  auto makeFsPipeline = [&](const uint32_t *fragCode, size_t fragSize,
                            VkFormat colorFmt, VkPipelineLayout pipeLayout,
                            bool additive, VkPipeline *out) {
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
    mod(0, postVert, sizeof(postVert), VK_SHADER_STAGE_VERTEX_BIT);
    try {
      mod(1, fragCode, fragSize, VK_SHADER_STAGE_FRAGMENT_BIT);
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
    rs.lineWidth = 1;
    rs.cullMode = VK_CULL_MODE_NONE;
    VkPipelineMultisampleStateCreateInfo ms{
        VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{
        VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = 15;
    if (additive) {
      blend.blendEnable = VK_TRUE;
      blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
      blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
      blend.colorBlendOp = VK_BLEND_OP_ADD;
      blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
      blend.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    VkPipelineColorBlendStateCreateInfo bs{
        VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    bs.attachmentCount = 1;
    bs.pAttachments = &blend;
    VkPipelineRenderingCreateInfo ri{
        VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &colorFmt;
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
    pc.layout = pipeLayout;
    auto res = vkCreateGraphicsPipelines(device, {}, 1, &pc, nullptr, out);
    for (auto &st : stages)
      vkDestroyShaderModule(device, st.module, nullptr);
    check(res);
  };
  makeFsPipeline(bloomFrag, sizeof(bloomFrag), hdrFormat, bloomPipeLayout,
                 false, &bloomDownPipeline);
  makeFsPipeline(bloomFrag, sizeof(bloomFrag), hdrFormat, bloomPipeLayout, true,
                 &bloomUpPipeline);
  makeFsPipeline(adaptFrag, sizeof(adaptFrag), lumFormat, adaptPipeLayout,
                 false, &adaptPipeline);
  makeFsPipeline(shaftsFrag, sizeof(shaftsFrag), hdrFormat, postPipeLayout,
                 false, &shaftsPipeline);
  makeFsPipeline(postFrag, sizeof(postFrag), format, postPipeLayout, false,
                 &postPipeline);
  makeFsPipeline(iblFrag, sizeof(iblFrag), VK_FORMAT_R16G16B16A16_SFLOAT,
                 iblPipeLayout, false, &iblPipeline);
  makeFsPipeline(iblFrag, sizeof(iblFrag), VK_FORMAT_R16G16_SFLOAT,
                 iblPipeLayout, false, &iblBrdfPipeline);
  makeFsPipeline(aoFrag, sizeof(aoFrag), lumFormat, aoPipeLayout, false,
                 &aoPipeline);
  // Decal projection pipeline: unit cube (no vertex buffer), FRONT cull so camera
  // inside decal box still renders, no depth test/write (uses sceneDepth texture),
  // alpha blend RGB only so hdrTarget.a (ambient ratio for GTAO) is preserved.
  {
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
    mod(0, decalVert, sizeof(decalVert), VK_SHADER_STAGE_VERTEX_BIT);
    try {
      mod(1, decalFrag, sizeof(decalFrag), VK_SHADER_STAGE_FRAGMENT_BIT);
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
    rs.lineWidth = 1;
    rs.cullMode = VK_CULL_MODE_FRONT_BIT;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineMultisampleStateCreateInfo ms{
        VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{
        VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_FALSE;
    ds.depthWriteEnable = VK_FALSE;
    VkPipelineColorBlendAttachmentState blend{};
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
    pc.layout = decalPipeLayout;
    auto res =
        vkCreateGraphicsPipelines(device, {}, 1, &pc, nullptr, &decalPipeline);
    for (auto &st : stages)
      vkDestroyShaderModule(device, st.module, nullptr);
    check(res);
  }
}
void Engine::Impl::cleanupSwap() {
  cleanupPost();
  vkDestroyPipeline(device, gridPipeline, nullptr);
  gridPipeline = {};
  vkDestroyPipeline(device, shadowPipeline, nullptr);
  shadowPipeline = {};
  vkDestroyPipeline(device, shadowPipelineDouble, nullptr);
  shadowPipelineDouble = {};
  vkDestroyPipeline(device, shadowMaskPipeline, nullptr);
  shadowMaskPipeline = {};
  vkDestroyPipeline(device, shadowMaskPipelineDouble, nullptr);
  shadowMaskPipelineDouble = {};
  vkDestroyPipeline(device, pipeline, nullptr);
  pipeline = {};
  vkDestroyPipeline(device, pipelineDouble, nullptr);
  pipelineDouble = {};
  vkDestroyPipeline(device, pipelineNoSkin, nullptr);
  pipelineNoSkin = {};
  vkDestroyPipeline(device, pipelineNoSkinDouble, nullptr);
  pipelineNoSkinDouble = {};
  vkDestroyPipeline(device, depthPrepassPipeline, nullptr);
  depthPrepassPipeline = {};
  vkDestroyPipeline(device, depthPrepassPipelineDouble, nullptr);
  depthPrepassPipelineDouble = {};
  vkDestroyPipeline(device, maskPipeline, nullptr);
  vkDestroyPipeline(device, maskPipelineDouble, nullptr);
  maskPipeline = maskPipelineDouble = {};
  vkDestroyPipeline(device, blendPipeline, nullptr);
  blendPipeline = {};
  vkDestroyPipeline(device, blendPipelineDouble, nullptr);
  blendPipelineDouble = {};
  for (auto &t : targets) {
    vkDestroySemaphore(device, t.finished, nullptr);
    vkDestroyImageView(device, t.view, nullptr);
  }
  targets.clear();
  vkDestroySwapchainKHR(device, swap, nullptr);
  swap = {};
}
VkImageView Engine::Impl::view(VkImage im, VkFormat fmt,
                               VkImageAspectFlags aspect) {
  VkImageViewCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  c.image = im;
  c.viewType = VK_IMAGE_VIEW_TYPE_2D;
  c.format = fmt;
  c.subresourceRange = {aspect, 0, 1, 0, 1};
  VkImageView v;
  check(vkCreateImageView(device, &c, nullptr, &v));
  return v;
}
void Engine::Impl::rebuild(int w, int h) {
  check(vkDeviceWaitIdle(device));
  cleanupSwap();
  flushAllRetired();
  VkSurfaceCapabilitiesKHR caps;
  check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps));
  uint32_t n;
  check(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &n, nullptr));
  std::vector<VkSurfaceFormatKHR> formats(n);
  check(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &n, formats.data()));
  auto it = std::find_if(formats.begin(), formats.end(), [](auto f) {
    return (f.format == VK_FORMAT_B8G8R8A8_SRGB ||
            f.format == VK_FORMAT_R8G8B8A8_SRGB) &&
           f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
  });
  require(it != formats.end(), "sRGB swapchain required");
  format = it->format;
  extent = caps.currentExtent;
  if (extent.width == UINT32_MAX)
    extent = {std::clamp(unsigned(w), caps.minImageExtent.width,
                         caps.maxImageExtent.width),
              std::clamp(unsigned(h), caps.minImageExtent.height,
                         caps.maxImageExtent.height)};
  VkSwapchainCreateInfoKHR c{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  c.surface = surface;
  c.minImageCount = caps.minImageCount + 1;
  if (caps.maxImageCount)
    c.minImageCount = std::min(c.minImageCount, caps.maxImageCount);
  c.imageFormat = format;
  c.imageColorSpace = it->colorSpace;
  c.imageExtent = extent;
  c.imageArrayLayers = 1;
  c.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  canRead = caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  if (canRead)
    c.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  c.preTransform = caps.currentTransform;
  c.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  c.clipped = true;
  c.presentMode = VK_PRESENT_MODE_FIFO_KHR;
  if (!cfg.vsync) {
    check(vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surface, &n, nullptr));
    std::vector<VkPresentModeKHR> modes(n);
    check(vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surface, &n,
                                                    modes.data()));
    for (auto m : modes)
      if (m == VK_PRESENT_MODE_IMMEDIATE_KHR) {
        c.presentMode = m;
        break;
      } else if (m == VK_PRESENT_MODE_MAILBOX_KHR)
        c.presentMode = m;
  }
  mode = c.presentMode;
#if defined(_WIN32) && defined(VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME)
  // Prevent NVIDIA/DXGI from silently promoting borderless full-monitor windows
  // into exclusive fullscreen / DirectFlip, which freezes Lightshot captures and
  // causes black leading frames in screen recorders.
  VkSurfaceFullScreenExclusiveInfoEXT fse{
      VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_INFO_EXT};
  if (fullScreenExclusive && windowMode != WindowMode::Fullscreen) {
    fse.fullScreenExclusive = VK_FULL_SCREEN_EXCLUSIVE_DISALLOWED_EXT;
    c.pNext = &fse;
  }
#endif
  check(vkCreateSwapchainKHR(device, &c, nullptr, &swap));
  check(vkGetSwapchainImagesKHR(device, swap, &n, nullptr));
  std::vector<VkImage> images(n);
  check(vkGetSwapchainImagesKHR(device, swap, &n, images.data()));
  targets.resize(n);
  for (unsigned i = 0; i < n; ++i) {
    auto &t = targets[i];
    t.image = images[i];
    t.view = view(t.image, format, VK_IMAGE_ASPECT_COLOR_BIT);
    t.finished = semaphore();
  }
  sceneSamples = environment.msaa4x && supportsMsaa4x ? VK_SAMPLE_COUNT_4_BIT
                                                      : VK_SAMPLE_COUNT_1_BIT;
  if (sceneSamples != VK_SAMPLE_COUNT_1_BIT) {
    constexpr auto transient = VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
    msColor = makeTarget(extent.width, extent.height, hdrFormat,
                         transient | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, sceneSamples);
    msDepth = makeTarget(extent.width, extent.height, VK_FORMAT_D32_SFLOAT,
                         transient | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, sceneSamples);
  }
  createWorldPipeline(false, false, false, false, &pipeline);
  createWorldPipeline(false, false, true, false, &pipelineDouble);
  createWorldPipeline(false, false, false, false, &pipelineNoSkin,
                      VK_SAMPLE_COUNT_FLAG_BITS_MAX_ENUM, true, false);
  createWorldPipeline(false, false, true, false, &pipelineNoSkinDouble,
                      VK_SAMPLE_COUNT_FLAG_BITS_MAX_ENUM, true, false);
  createWorldPipeline(false, false, false, false, &depthPrepassPipeline,
                      VK_SAMPLE_COUNT_FLAG_BITS_MAX_ENUM, false, true);
  createWorldPipeline(false, false, true, false, &depthPrepassPipelineDouble,
                      VK_SAMPLE_COUNT_FLAG_BITS_MAX_ENUM, false, true);
  createWorldPipeline(false, true, false, false, &maskPipeline);
  createWorldPipeline(false, true, true, false, &maskPipelineDouble);
  createWorldPipeline(false, false, false, true, &blendPipeline);
  createWorldPipeline(false, false, true, true, &blendPipelineDouble);
  createWorldPipeline(true, false, false, false, &shadowPipeline);
  createWorldPipeline(true, false, true, false, &shadowPipelineDouble);
  createWorldPipeline(true, true, false, false, &shadowMaskPipeline);
  createWorldPipeline(true, true, true, false, &shadowMaskPipelineDouble);
  createPipeline(false, true);
  rebuildPost();
  dirty = false;
}
void Engine::Impl::createWorldPipeline(bool shadow, bool alphaMask,
                                       bool doubleSided, bool blendEnable,
                                       VkPipeline *out,
                                       VkSampleCountFlagBits samplesOverride,
                                       bool noSkin, bool depthPrepass) {
  VkPipelineShaderStageCreateInfo stages[2]{};
  auto shader = [&](int i, const uint32_t *code, size_t size,
                    VkShaderStageFlagBits stage) {
    VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    c.pCode = code;
    c.codeSize = size;
    auto &s = stages[i];
    s.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    s.stage = stage;
    s.pName = "main";
    check(vkCreateShaderModule(device, &c, nullptr, &s.module));
  };
  const bool depthOnly = (shadow && !alphaMask) || depthPrepass;
  if (depthOnly)
    shader(0, shadowVert, sizeof(shadowVert), VK_SHADER_STAGE_VERTEX_BIT);
  else
    shader(0, vert, sizeof(vert), VK_SHADER_STAGE_VERTEX_BIT);
  try {
    if (shadow && alphaMask)
      shader(1, shadowMaskFrag, sizeof(shadowMaskFrag),
             VK_SHADER_STAGE_FRAGMENT_BIT);
    else if (!depthPrepass && !shadow && !alphaMask && !blendEnable && noSkin)
      shader(1, opaqueNoSkinFrag, sizeof(opaqueNoSkinFrag),
             VK_SHADER_STAGE_FRAGMENT_BIT);
    else if (!depthPrepass && !shadow && !alphaMask && !blendEnable)
      shader(1, opaqueFrag, sizeof(opaqueFrag), VK_SHADER_STAGE_FRAGMENT_BIT);
    else if (!depthPrepass && !shadow)
      shader(1, frag, sizeof(frag), VK_SHADER_STAGE_FRAGMENT_BIT);
  } catch (...) {
    vkDestroyShaderModule(device, stages[0].module, nullptr);
    throw;
  }
  VkVertexInputBindingDescription binding[] = {
      {0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX},
      {1, sizeof(InstanceData), VK_VERTEX_INPUT_RATE_INSTANCE}};
  VkVertexInputAttributeDescription attrs[16] = {
      {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
      {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)},
      {2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, color)}};
  for (unsigned k = 0; k < 4; ++k)
    attrs[3 + k] = {3 + k, 1, VK_FORMAT_R32G32B32A32_SFLOAT, k * 16};
  VkPipelineVertexInputStateCreateInfo vi{
      VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vi.vertexBindingDescriptionCount = 2;
  vi.pVertexBindingDescriptions = binding;
  attrs[7] = {7, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)};
  attrs[8] = {8, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, tangent)};
  attrs[9] = {9, 0, VK_FORMAT_R16G16B16A16_UINT, offsetof(Vertex, joints)};
  attrs[10] = {10, 0, VK_FORMAT_R16G16B16A16_UNORM, offsetof(Vertex, weights)};
  attrs[11] = {11, 1, VK_FORMAT_R32_UINT, offsetof(InstanceData, palette)};
  attrs[12] = {12, 0, VK_FORMAT_R16G16B16A16_UINT, offsetof(Vertex, joints1)};
  attrs[13] = {13, 0, VK_FORMAT_R16G16B16A16_UNORM, offsetof(Vertex, weights1)};
  attrs[14] = {14, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv1)};
  attrs[15] = {15, 1, VK_FORMAT_R32_UINT, offsetof(InstanceData, morph)};
  vi.vertexAttributeDescriptionCount = 16;
  vi.pVertexAttributeDescriptions = attrs;
  VkPipelineInputAssemblyStateCreateInfo ia{
      VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkViewport vp{0, 0, float(extent.width), float(extent.height), 0, 1};
  VkRect2D rect{{}, extent};
  VkPipelineViewportStateCreateInfo vs{
      VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  vs.viewportCount = vs.scissorCount = 1;
  vs.pViewports = &vp;
  vs.pScissors = &rect;
  VkPipelineRasterizationStateCreateInfo rs{
      VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rs.lineWidth = 1;
  rs.cullMode = doubleSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
  rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  VkPipelineMultisampleStateCreateInfo ms{
      VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  const VkSampleCountFlagBits effSamples =
      samplesOverride != VK_SAMPLE_COUNT_FLAG_BITS_MAX_ENUM ? samplesOverride
                                                            : sceneSamples;
  ms.rasterizationSamples =
      (shadow || blendEnable) ? VK_SAMPLE_COUNT_1_BIT : effSamples;
  const bool usesMainDepthPrepass =
      !shadow && !alphaMask && !blendEnable && !depthPrepass &&
      samplesOverride == VK_SAMPLE_COUNT_FLAG_BITS_MAX_ENUM;
  VkPipelineDepthStencilStateCreateInfo ds{
      VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  ds.depthTestEnable = VK_TRUE;
  ds.depthWriteEnable = (blendEnable || usesMainDepthPrepass) ? VK_FALSE : VK_TRUE;
  ds.depthCompareOp = usesMainDepthPrepass ? VK_COMPARE_OP_EQUAL
                                           : VK_COMPARE_OP_GREATER;
  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask = 15;
  if (blendEnable) {
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;
  }
  VkPipelineColorBlendStateCreateInfo bs{
      VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  bs.attachmentCount = 1;
  bs.pAttachments = &blend;
  VkPipelineRenderingCreateInfo ri{
      VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  ri.colorAttachmentCount = 1;
  ri.pColorAttachmentFormats = &hdrFormat;
  ri.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
  VkGraphicsPipelineCreateInfo pc{
      VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &ri};
  pc.stageCount = depthOnly ? 1 : 2;
  pc.pStages = stages;
  pc.pVertexInputState = &vi;
  pc.pInputAssemblyState = &ia;
  pc.pViewportState = &vs;
  pc.pRasterizationState = &rs;
  pc.pMultisampleState = &ms;
  pc.pDepthStencilState = &ds;
  pc.pColorBlendState = &bs;
  pc.layout = layout;
  VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT,
                             VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{
      VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = states;
  pc.pDynamicState = &dynamic;
  if (shadow || depthPrepass) {
    bs.attachmentCount = 0;
    ri.colorAttachmentCount = 0;
    if (shadow) {
      rs.depthBiasEnable = true;
      rs.depthBiasConstantFactor = -1.25f;
      rs.depthBiasSlopeFactor = -1.75f;
    }
  }
  auto result = vkCreateGraphicsPipelines(device, {}, 1, &pc, nullptr, out);
  for (unsigned i = 0; i < pc.stageCount; ++i)
    vkDestroyShaderModule(device, stages[i].module, nullptr);
  check(result);
}
void Engine::Impl::createPipeline(bool shadow, bool grid) {
  VkPipelineShaderStageCreateInfo stages[2]{};
  auto shader = [&](int i, auto &code, VkShaderStageFlagBits stage) {
    VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    c.pCode = code;
    c.codeSize = sizeof(code);
    auto &s = stages[i];
    s.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    s.stage = stage;
    s.pName = "main";
    check(vkCreateShaderModule(device, &c, nullptr, &s.module));
  };
  if (grid)
    shader(0, gridVert, VK_SHADER_STAGE_VERTEX_BIT);
  else
    shader(0, vert, VK_SHADER_STAGE_VERTEX_BIT);
  try {
    if (grid)
      shader(1, gridFrag, VK_SHADER_STAGE_FRAGMENT_BIT);
    else
      shader(1, frag, VK_SHADER_STAGE_FRAGMENT_BIT);
  } catch (...) {
    vkDestroyShaderModule(device, stages[0].module, nullptr);
    throw;
  }
  VkVertexInputBindingDescription binding[] = {
      {0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX},
      {1, sizeof(InstanceData), VK_VERTEX_INPUT_RATE_INSTANCE}};
  VkVertexInputAttributeDescription attrs[16] = {
      {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
      {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)},
      {2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, color)}};
  for (unsigned k = 0; k < 4; ++k)
    attrs[3 + k] = {3 + k, 1, VK_FORMAT_R32G32B32A32_SFLOAT, k * 16};
  VkPipelineVertexInputStateCreateInfo vi{
      VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vi.vertexBindingDescriptionCount = 2;
  vi.pVertexBindingDescriptions = binding;
  attrs[7] = {7, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)};
  attrs[8] = {8, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, tangent)};
  attrs[9] = {9, 0, VK_FORMAT_R16G16B16A16_UINT, offsetof(Vertex, joints)};
  attrs[10] = {10, 0, VK_FORMAT_R16G16B16A16_UNORM, offsetof(Vertex, weights)};
  attrs[11] = {11, 1, VK_FORMAT_R32_UINT, offsetof(InstanceData, palette)};
  attrs[12] = {12, 0, VK_FORMAT_R16G16B16A16_UINT, offsetof(Vertex, joints1)};
  attrs[13] = {13, 0, VK_FORMAT_R16G16B16A16_UNORM, offsetof(Vertex, weights1)};
  attrs[14] = {14, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv1)};
  attrs[15] = {15, 1, VK_FORMAT_R32_UINT, offsetof(InstanceData, morph)};
  vi.vertexAttributeDescriptionCount = 16;
  vi.pVertexAttributeDescriptions = attrs;
  VkPipelineInputAssemblyStateCreateInfo ia{
      VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkViewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
  VkRect2D rect{{}, extent};
  VkPipelineViewportStateCreateInfo vs{
      VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  vs.viewportCount = vs.scissorCount = 1;
  vs.pViewports = &viewport;
  vs.pScissors = &rect;
  VkPipelineRasterizationStateCreateInfo rs{
      VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rs.lineWidth = 1;
  rs.cullMode = VK_CULL_MODE_BACK_BIT;
  rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  VkPipelineMultisampleStateCreateInfo ms{
      VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  ms.rasterizationSamples = sceneSamples;
  VkPipelineDepthStencilStateCreateInfo ds{
      VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  ds.depthTestEnable = ds.depthWriteEnable = true;
  ds.depthCompareOp = VK_COMPARE_OP_GREATER;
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
  pc.layout = layout;
  VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT,
                             VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{
      VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = states;
  pc.pDynamicState = &dynamic;
  if (grid) {
    vi.vertexBindingDescriptionCount = vi.vertexAttributeDescriptionCount = 0;
    rs.cullMode = VK_CULL_MODE_NONE;
    // Run sky/clouds/grid after opaque geometry using Reverse-Z depth clear (0.0)
    // to eliminate overdraw under buildings and opaque props on GTX 1050.
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_FALSE;
    ds.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
  }
  if (shadow) {
    viewport.width = viewport.height = shadowSize;
    rect.extent = {shadowSize, shadowSize};
    pc.stageCount = 1;
    bs.attachmentCount = 0;
    ri.colorAttachmentCount = 0;
    rs.depthBiasEnable = true;
    rs.depthBiasConstantFactor = -1.25f;
    rs.depthBiasSlopeFactor = -1.75f;
  }
  auto result = vkCreateGraphicsPipelines(device, {}, 1, &pc, nullptr,
                                          grid     ? &gridPipeline
                                          : shadow ? &shadowPipeline
                                                   : &pipeline);
  for (auto &s : stages)
    vkDestroyShaderModule(device, s.module, nullptr);
  check(result);
}

} // namespace fr
