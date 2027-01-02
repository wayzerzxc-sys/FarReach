#include "backend.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shobjidl.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif
namespace fr {
#ifdef _WIN32
static void markTaskbarFullscreen(HWND hwnd, bool fullscreen) {
  if (!hwnd)
    return;
  ITaskbarList2 *taskbar = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
                                IID_ITaskbarList2,
                                reinterpret_cast<void **>(&taskbar));
  if (hr == CO_E_NOTINITIALIZED) {
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(coHr) || coHr == RPC_E_CHANGED_MODE) {
      hr = CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
                            IID_ITaskbarList2,
                            reinterpret_cast<void **>(&taskbar));
    }
  }
  if (SUCCEEDED(hr) && taskbar) {
    if (SUCCEEDED(taskbar->HrInit()))
      taskbar->MarkFullscreenWindow(hwnd, fullscreen ? TRUE : FALSE);
    taskbar->Release();
  }
}
#endif
void Engine::Impl::updateIblPass(VkCommandBuffer cmd) {
  constexpr auto color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  constexpr auto readOnly = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  constexpr auto output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr auto frag = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  auto barrierSub = [&](VkImage im, uint32_t baseMip, uint32_t mipCount,
                        uint32_t layers, VkImageLayout old, VkImageLayout to,
                        VkPipelineStageFlags src, VkPipelineStageFlags dst,
                        VkAccessFlags from, VkAccessFlags access) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.image = im;
    b.oldLayout = old;
    b.newLayout = to;
    b.srcAccessMask = from;
    b.dstAccessMask = access;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, baseMip, mipCount, 0,
                          layers};
    vkCmdPipelineBarrier(cmd, src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
  };

  if (!iblReady) {
    // Transition irradianceCube once so iblEnvSet's unused binding is in a valid layout.
    barrierSub(irradianceCube->image, 0, irradianceCube->levels, 6,
               VK_IMAGE_LAYOUT_UNDEFINED, readOnly,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, frag, 0,
               VK_ACCESS_SHADER_READ_BIT);
    // Compute BRDF LUT (128x128 RG16F) exactly once at startup.
    transition(cmd, brdfLut->image, VK_IMAGE_LAYOUT_UNDEFINED, color,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    a.imageView = brdfLut->view;
    a.imageLayout = color;
    a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea.extent = {brdfLut->width, brdfLut->height};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &a;
    vkCmdBeginRendering(cmd, &info);
    VkViewport vp{0, 0, float(brdfLut->width), float(brdfLut->height), 0, 1};
    VkRect2D sc{{}, {brdfLut->width, brdfLut->height}};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, iblBrdfPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, iblPipeLayout,
                            0, 1, &iblEnvSet, 0, nullptr);
    IblPush push{};
    push.params = {3.f, 0.f, 0.f, 0.f};
    vkCmdPushConstants(cmd, iblPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    transition(cmd, brdfLut->image, color, readOnly, output, frag,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
               VK_ACCESS_SHADER_READ_BIT);
    iblReady = true;
    iblDirty = true;
  }

  if (!iblDirty)
    return;

  const auto &e = environment;
  const glm::vec3 sunDir = glm::normalize(lighting.toSun);
  const float sunPow =
      std::max({lighting.sun.r, lighting.sun.g, lighting.sun.b, 0.f});
  IblPush base{};
  base.sky = {e.skyColor, e.cloudCoverage};
  base.zenith = {e.zenithColor, e.cloudThickness};
  base.horizon = {e.horizonColor, e.cloudScale};
  base.ground = {e.groundColor, e.cloudAltitude};
  base.sunColor = {e.sunColor, 0.f};
  base.sunDir = {sunDir, 0.f};
  base.cloudTint = {e.cloudColor, e.cloudGlow};

  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, iblPipeline);
  auto renderCube = [&](GpuImage &cube, VkDescriptorSet set, float mode) {
    barrierSub(cube.image, 0, cube.levels, 6, VK_IMAGE_LAYOUT_UNDEFINED, color,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, iblPipeLayout,
                            0, 1, &set, 0, nullptr);
    for (unsigned m = 0; m < cube.levels; ++m) {
      unsigned mw = std::max(1u, cube.width >> m);
      unsigned mh = std::max(1u, cube.height >> m);
      float rough = cube.levels > 1 ? float(m) / float(cube.levels - 1) : 0.f;
      VkViewport vp{0, 0, float(mw), float(mh), 0, 1};
      VkRect2D sc{{}, {mw, mh}};
      vkCmdSetViewport(cmd, 0, 1, &vp);
      vkCmdSetScissor(cmd, 0, 1, &sc);
      for (unsigned f = 0; f < 6; ++f) {
        VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        a.imageView = cube.layerViews[m * 6 + f];
        a.imageLayout = color;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
        info.renderArea.extent = {mw, mh};
        info.layerCount = 1;
        info.colorAttachmentCount = 1;
        info.pColorAttachments = &a;
        vkCmdBeginRendering(cmd, &info);
        IblPush pc = base;
        pc.params = {mode, float(f), rough, sunPow};
        vkCmdPushConstants(cmd, iblPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(pc), &pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
      }
    }
    barrierSub(cube.image, 0, cube.levels, 6, color, readOnly, output, frag,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
               VK_ACCESS_SHADER_READ_BIT);
  };

  renderCube(*envCube, iblEnvSet, 0.f);
  renderCube(*irradianceCube, iblIrrSet, 1.f);
  renderCube(*prefilterCube, iblPrefSet, 2.f);
  iblDirty = false;
}
void Engine::Impl::aoPass(VkCommandBuffer cmd, const Camera &cam) {
  constexpr auto color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  constexpr auto readOnly = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  constexpr auto output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr auto frag = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  if (!environment.aoEnabled || environment.aoIntensity <= 1e-4f) {
    if (!aoReady) {
      // Transition & clear aoTex to 1.0 once so post descriptor read is valid.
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
                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_ACCESS_SHADER_READ_BIT);
      aoReady = true;
    }
    return;
  }
  VkRect2D area = viewport.extent.width ? viewport : VkRect2D{{}, extent};
  const float invW = extent.width ? 1.f / float(extent.width) : 1.f;
  const float invH = extent.height ? 1.f / float(extent.height) : 1.f;
  const float minU = (float(area.offset.x) + .5f) * invW;
  const float minV = (float(area.offset.y) + .5f) * invH;
  const float maxU = (float(area.offset.x + area.extent.width) - .5f) * invW;
  const float maxV = (float(area.offset.y + area.extent.height) - .5f) * invH;
  const float aspect = area.extent.height
                           ? float(area.extent.width) / float(area.extent.height)
                           : 1.f;
  const float ty = cam.orthographic
                       ? std::max(cam.orthoSize, 0.01f)
                       : std::tan(glm::radians(cam.verticalFov) * .5f);
  const float tx = ty * aspect;
  const unsigned aw = aoTex->width, ah = aoTex->height;
  const glm::vec4 texel{1.f / float(aw), 1.f / float(ah), minU, minV};
  const glm::vec4 bounds{std::max(minU, maxU), std::max(minV, maxV),
                         cam.orthographic ? 1.f : 0.f,
                         std::max(cam.orthoDepth, 1.f)};

  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, aoPipeline);
  VkViewport vp{0, 0, float(aw), float(ah), 0, 1};
  VkRect2D sc{{}, {aw, ah}};
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdSetScissor(cmd, 0, 1, &sc);
  auto runAo = [&](GpuImage &dst, VkDescriptorSet set, float mode) {
    transition(cmd, dst.image, VK_IMAGE_LAYOUT_UNDEFINED, color,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    a.imageView = dst.view;
    a.imageLayout = color;
    a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea.extent = {aw, ah};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &a;
    vkCmdBeginRendering(cmd, &info);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, aoPipeLayout,
                            0, 1, &set, 0, nullptr);
    AoPush push{{mode, environment.aoRadius, environment.aoIntensity,
                 environment.aoPower},
                {tx, ty, cam.nearPlane, aspect},
                texel,
                bounds};
    vkCmdPushConstants(cmd, aoPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    transition(cmd, dst.image, color, readOnly, output, frag,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
               VK_ACCESS_SHADER_READ_BIT);
  };
  runAo(*aoTex, aoSet0, 0.f); // half-res GTAO (depth -> aoTex)
  runAo(*aoRaw, aoSet1, 1.f); // horizontal bilateral blur (aoTex -> aoRaw)
  runAo(*aoTex, aoSet2, 2.f); // vertical bilateral blur (aoRaw -> aoTex)
  aoReady = true;
}
namespace {
const Texture &defaultDecalWhite() {
  static Texture tex =
      std::make_shared<Image>(Image{1, 1, {255, 255, 255, 255}});
  return tex;
}
const Texture &defaultDecalNormal() {
  static Texture tex =
      std::make_shared<Image>(Image{1, 1, {128, 128, 255, 255}});
  return tex;
}
} // namespace
void Engine::Impl::decalPass(VkCommandBuffer cmd, Slot &s, const Camera &cam,
                             VkRect2D area) {
  if (decals.empty())
    return;
  constexpr auto color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  a.imageView = hdrTarget->view;
  a.imageLayout = color;
  a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea.extent = extent;
  info.layerCount = 1;
  info.colorAttachmentCount = 1;
  info.pColorAttachments = &a;
  vkCmdBeginRendering(cmd, &info);
  VkViewport vp{float(area.offset.x),
                float(area.offset.y),
                float(area.extent.width),
                float(area.extent.height),
                0,
                1};
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdSetScissor(cmd, 0, 1, &area);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, decalPipeline);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, decalPipeLayout,
                          0, 1, &s.lighting, 0, nullptr);
  const Texture &white = defaultDecalWhite();
  const Texture &flatNormal = defaultDecalNormal();
  const float aspect = area.extent.height
                           ? float(area.extent.width) / float(area.extent.height)
                           : 1.f;
  const glm::mat4 camVP = cameraProjection(cam, aspect) * cameraViewMatrix(cam);

  for (const auto &d : decals) {
    if (d.opacity <= 0.001f || d.size.x <= 1e-4f || d.size.y <= 1e-4f ||
        d.size.z <= 1e-4f)
      continue;
    const Texture &alb = d.albedoTex ? d.albedoTex : white;
    const Texture &nrm = d.normalTex ? d.normalTex : flatNormal;
    DecalSetKey key{alb.get(), nrm.get(), depthTarget->view};
    auto it = decalSets.find(key);
    if (it == decalSets.end())
      continue;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            decalPipeLayout, 1, 1, &it->second.set, 0, nullptr);
    glm::vec3 rel = glm::vec3(d.position - cam.position);
    glm::mat4 model = glm::mat4_cast(glm::normalize(d.rotation));
    model[0] *= d.size.x;
    model[1] *= d.size.y;
    model[2] *= d.size.z;
    model[3] = glm::vec4(rel, 1.f);
    DecalPush pc{};
    pc.mvp = camVP * model;
    pc.invModel = glm::inverse(model);
    pc.colorOp = {d.color, std::clamp(d.opacity, 0.f, 1.f)};
    pc.params = {std::clamp(d.roughness, 0.05f, 1.f),
                 d.normalTex ? d.normalStrength : 0.f, d.fadeDistance,
                 cam.nearPlane};
    vkCmdPushConstants(cmd, decalPipeLayout,
                       VK_SHADER_STAGE_VERTEX_BIT |
                           VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(pc), &pc);
    vkCmdDraw(cmd, 36, 1, 0, 0);
  }
  vkCmdEndRendering(cmd);
}
void Engine::Impl::bloomPass(VkCommandBuffer cmd) {
  constexpr auto color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  constexpr auto readOnly = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  constexpr auto output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr auto frag = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  if (!environment.bloom || environment.bloomIntensity <= 0.f) {
    if (!bloomReady) {
      transition(cmd, bloomMips[0]->image, VK_IMAGE_LAYOUT_UNDEFINED, readOnly,
                 VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, frag, 0,
                 VK_ACCESS_SHADER_READ_BIT);
      bloomReady = true;
    }
    return;
  }
  VkRect2D area = viewport.extent.width ? viewport : VkRect2D{{}, extent};
  const float invW = extent.width ? 1.f / float(extent.width) : 1.f;
  const float invH = extent.height ? 1.f / float(extent.height) : 1.f;
  const glm::vec4 vpClamp{(float(area.offset.x) + .5f) * invW,
                          (float(area.offset.y) + .5f) * invH,
                          (float(area.offset.x + area.extent.width) - .5f) * invW,
                          (float(area.offset.y + area.extent.height) - .5f) * invH};
  const glm::vec4 fullClamp{0.f, 0.f, 1.f, 1.f};
  // Downsample pyramid
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bloomDownPipeline);
  for (unsigned i = 0; i < bloomLevels; ++i) {
    auto &dst = *bloomMips[i];
    auto &src = i == 0 ? *hdrTarget : *bloomMips[i - 1];
    transition(cmd, dst.image, VK_IMAGE_LAYOUT_UNDEFINED, color,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    a.imageView = dst.view;
    a.imageLayout = color;
    a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea.extent = {dst.width, dst.height};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &a;
    vkCmdBeginRendering(cmd, &info);
    VkViewport vp{0, 0, float(dst.width), float(dst.height), 0, 1};
    VkRect2D sc{{}, {dst.width, dst.height}};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            bloomPipeLayout, 0, 1, &bloomDownSets[i], 0,
                            nullptr);
    BloomPush push{{1.f / float(src.width), 1.f / float(src.height),
                    environment.bloomThreshold, i == 0 ? 0.f : 1.f},
                   vpClamp};
    vkCmdPushConstants(cmd, bloomPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    transition(cmd, dst.image, color, readOnly, output, frag,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
  }
  // Upsample pyramid (additive tent blend)
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bloomUpPipeline);
  for (int i = int(bloomLevels) - 2; i >= 0; --i) {
    auto &dst = *bloomMips[i];
    auto &src = *bloomMips[i + 1];
    transition(cmd, dst.image, readOnly, color, frag, output,
               VK_ACCESS_SHADER_READ_BIT,
               VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    a.imageView = dst.view;
    a.imageLayout = color;
    a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea.extent = {dst.width, dst.height};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &a;
    vkCmdBeginRendering(cmd, &info);
    VkViewport vp{0, 0, float(dst.width), float(dst.height), 0, 1};
    VkRect2D sc{{}, {dst.width, dst.height}};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            bloomPipeLayout, 0, 1, &bloomUpSets[i], 0, nullptr);
    BloomPush push{{1.f / float(src.width), 1.f / float(src.height),
                    environment.bloomScatter, 2.f},
                   i == int(bloomLevels) - 2 ? fullClamp : vpClamp};
    vkCmdPushConstants(cmd, bloomPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    transition(cmd, dst.image, color, readOnly, output, frag,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
  }
  bloomReady = true;
}
void Engine::Impl::adaptPass(VkCommandBuffer cmd, Slot &) {
  constexpr auto color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  constexpr auto readOnly = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  constexpr auto output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr auto frag = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  if (!adaptLayoutReady) {
    // Clear both history ping-pong textures to 1.0 EV so neither holds garbage.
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
    adaptHistoryValid = false;
  }
  if (!environment.autoExposure) {
    adaptHistoryValid = false;
    return;
  }
  VkRect2D area = viewport.extent.width ? viewport : VkRect2D{{}, extent};
  const float invW = extent.width ? 1.f / float(extent.width) : 1.f;
  const float invH = extent.height ? 1.f / float(extent.height) : 1.f;
  const glm::vec4 bounds{(float(area.offset.x) + .5f) * invW,
                         (float(area.offset.y) + .5f) * invH,
                         (float(area.offset.x + area.extent.width) - .5f) * invW,
                         (float(area.offset.y + area.extent.height) - .5f) * invH};
  const glm::vec4 limits{environment.adaptMin, environment.adaptMax,
                         environment.adaptSpeedUp, environment.adaptSpeedDown};
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, adaptPipeline);
  // Step 0: hdr -> 16x16 log-luminance grid
  transition(cmd, lumGrid->image, VK_IMAGE_LAYOUT_UNDEFINED, color,
             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
  VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  a.imageView = lumGrid->view;
  a.imageLayout = color;
  a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea.extent = {16, 16};
  info.layerCount = 1;
  info.colorAttachmentCount = 1;
  info.pColorAttachments = &a;
  vkCmdBeginRendering(cmd, &info);
  VkViewport vp0{0, 0, 16, 16, 0, 1};
  VkRect2D sc0{{}, {16, 16}};
  vkCmdSetViewport(cmd, 0, 1, &vp0);
  vkCmdSetScissor(cmd, 0, 1, &sc0);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, adaptPipeLayout,
                          0, 1, &adaptGridSet, 0, nullptr);
  AdaptPush p0{
      {0.f, adaptHistoryValid ? 1.f : 0.f, lastDt, environment.adaptKey},
      bounds,
      limits};
  vkCmdPushConstants(cmd, adaptPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                     sizeof(p0), &p0);
  vkCmdDraw(cmd, 3, 1, 0, 0);
  vkCmdEndRendering(cmd);
  transition(cmd, lumGrid->image, color, readOnly, output, frag,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
  // Step 1: 16x16 grid + adaptTex[1-current] -> adaptTex[current] (1x1)
  auto &dst = *adaptTex[current];
  transition(cmd, dst.image, readOnly, color, frag, output,
             VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
  a.imageView = dst.view;
  info.renderArea.extent = {1, 1};
  vkCmdBeginRendering(cmd, &info);
  VkViewport vp1{0, 0, 1, 1, 0, 1};
  VkRect2D sc1{{}, {1, 1}};
  vkCmdSetViewport(cmd, 0, 1, &vp1);
  vkCmdSetScissor(cmd, 0, 1, &sc1);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, adaptPipeLayout,
                          0, 1, &adaptSets[current], 0, nullptr);
  AdaptPush p1{
      {1.f, adaptHistoryValid ? 1.f : 0.f, lastDt, environment.adaptKey},
      bounds,
      limits};
  vkCmdPushConstants(cmd, adaptPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                     sizeof(p1), &p1);
  vkCmdDraw(cmd, 3, 1, 0, 0);
  vkCmdEndRendering(cmd);
  transition(cmd, dst.image, color, readOnly, output, frag,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
  adaptHistoryValid = true;
}
void Engine::Impl::shaftsPass(VkCommandBuffer cmd, Slot &s) {
  constexpr auto color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  constexpr auto read = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  constexpr auto output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr auto frag = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  auto &dst = *shaftsTex;
  // Disabled shaders still need a valid descriptor layout on the first frame.
  if (environment.godRays <= 1e-4f) {
    if (!shaftsReady) {
      transition(cmd, dst.image, VK_IMAGE_LAYOUT_UNDEFINED, read,
                 VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, frag, 0, VK_ACCESS_SHADER_READ_BIT);
      shaftsReady = true;
    }
    return;
  }
  shaftsReady = true;
  transition(cmd, dst.image, VK_IMAGE_LAYOUT_UNDEFINED, color,
             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
  VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  attachment.imageView = dst.view;
  attachment.imageLayout = color;
  attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea.extent = {dst.width, dst.height};
  info.layerCount = info.colorAttachmentCount = 1;
  info.pColorAttachments = &attachment;
  vkCmdBeginRendering(cmd, &info);
  VkViewport vp{0, 0, float(dst.width), float(dst.height), 0, 1};
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdSetScissor(cmd, 0, 1, &info.renderArea);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shaftsPipeline);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, postPipeLayout,
                          0, 1, &s.postSet, 0, nullptr);
  vkCmdDraw(cmd, 3, 1, 0, 0);
  vkCmdEndRendering(cmd);
  transition(cmd, dst.image, color, read, output, frag,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
}

void Engine::Impl::postPass(VkCommandBuffer cmd, Slot &s, Target &t,
                            VkRect2D area) {
  constexpr auto color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  constexpr auto output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  transition(cmd, t.image, VK_IMAGE_LAYOUT_UNDEFINED, color, output, output, 0,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
  VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  a.imageView = t.view;
  a.imageLayout = color;
  a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  a.clearValue.color = {{.009f, .013f, .02f, 1}};
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea.extent = extent;
  info.layerCount = 1;
  info.colorAttachmentCount = 1;
  info.pColorAttachments = &a;
  vkCmdBeginRendering(cmd, &info);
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
                          0, 1, &s.postSet, 0, nullptr);
  vkCmdDraw(cmd, 3, 1, 0, 0);
  vkCmdEndRendering(cmd);
}
void Engine::Impl::transition(VkCommandBuffer cmd, VkImage im,
                              VkImageLayout old, VkImageLayout to,
                              VkPipelineStageFlags src,
                              VkPipelineStageFlags dst, VkAccessFlags from,
                              VkAccessFlags access, bool depth) {
  VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  b.image = im;
  b.oldLayout = old;
  b.newLayout = to;
  b.srcAccessMask = from;
  b.dstAccessMask = access;
  b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.subresourceRange = {VkImageAspectFlags(depth ? VK_IMAGE_ASPECT_DEPTH_BIT
                                                 : VK_IMAGE_ASPECT_COLOR_BIT),
                        0, 1, 0, 1};
  vkCmdPipelineBarrier(cmd, src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
}
void Engine::Impl::encodeDepthPrepass(VkCommandBuffer cmd,
                                      VkDescriptorSet lightingSet,
                                      HostBuffer &drawBuf) {
  auto &stream = visible;
  if (stream.commands.empty())
    return;
  constexpr size_t stride = sizeof(VkDrawIndexedIndirectCommand);
  const size_t offset = stream.instances.size() * sizeof(InstanceData);
  const size_t size = stream.commands.size() * stride;
  reserve(drawBuf, offset + size,
          VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
              VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
  std::memcpy(drawBuf.mapped, stream.instances.data(), offset);
  std::memcpy(static_cast<std::byte *>(drawBuf.mapped) + offset,
              stream.commands.data(), size);
  check(vmaFlushAllocation(allocator, drawBuf.data.alloc, 0, offset + size));

  VkPipeline activePipe = VK_NULL_HANDLE;
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1,
                          &lightingSet, 0, nullptr);
  vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                     sizeof(glm::mat4), &stream.vp);
  VkDeviceSize zero = 0;
  vkCmdBindVertexBuffers(cmd, 1, 1, &drawBuf.data.b, &zero);
  for (auto &batch : stream.batches) {
    if (batch.alphaMode != AlphaMode::Opaque)
      continue;
    VkPipeline targetPipe =
        batch.doubleSided ? depthPrepassPipelineDouble : depthPrepassPipeline;
    if (targetPipe != activePipe) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, targetPipe);
      activePipe = targetPipe;
    }
    auto remaining = batch.count, first = batch.first;
    auto b = pages[batch.page].buffer.b;
    vkCmdBindVertexBuffers(cmd, 0, 1, &b, &zero);
    vkCmdBindIndexBuffer(cmd, b, 0, VK_INDEX_TYPE_UINT32);
    while (remaining) {
      auto n = std::min(remaining, maxCommands);
      vkCmdDrawIndexedIndirect(cmd, drawBuf.data.b, offset + first * stride, n,
                               stride);
      remaining -= n;
      first += n;
    }
  }
}
void Engine::Impl::encode(VkCommandBuffer cmd, Slot &s, Frame &frame,
                          int shadowLayer, bool uploadShadowDraw) {
  const bool shadow = shadowLayer >= 0;
  auto &stream = shadow ? casters : visible;
  auto &draw = shadow ? s.shadowDraw : s.draw;
  if (stream.commands.empty())
    return;
  constexpr size_t stride = sizeof(VkDrawIndexedIndirectCommand);
  size_t offset = stream.instances.size() * sizeof(InstanceData);
  auto size = stream.commands.size() * stride;
  auto batches = std::span(stream.batches);
  if (shadow && uploadShadowDraw) {
    reserve(draw, offset + size,
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
    std::memcpy(draw.mapped, stream.instances.data(), offset);
    std::memcpy(static_cast<std::byte *>(draw.mapped) + offset,
                stream.commands.data(), size);
    check(vmaFlushAllocation(allocator, draw.data.alloc, 0, offset + size));
  }
  if (shadow) {
    auto first = stream.layerOffsets[shadowLayer];
    batches = batches.subspan(first, stream.layerOffsets[shadowLayer + 1] - first);
    if (batches.empty())
      return;
  }
  VkPipeline activePipe = VK_NULL_HANDLE;
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1,
                            &s.lighting, 0, nullptr);
  vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                     sizeof(glm::mat4), &stream.vp);
  VkDeviceSize zero = 0;
  vkCmdBindVertexBuffers(cmd, 1, 1, &draw.data.b, &zero);
  for (auto &batch : batches) {
    const uint32_t sssByte =
        (std::bit_cast<uint32_t>(batch.factors[1].w) >> 8u) & 255u;
    const bool noSkin = (sssByte <= 1u);
    VkPipeline targetPipe =
        shadow ? ((batch.alphaMode == AlphaMode::Mask)
                      ? (batch.doubleSided ? shadowMaskPipelineDouble
                                           : shadowMaskPipeline)
                      : (batch.doubleSided ? shadowPipelineDouble
                                           : shadowPipeline))
               : (batch.alphaMode == AlphaMode::Mask
                      ? (batch.doubleSided ? maskPipelineDouble : maskPipeline)
                      : (noSkin ? (batch.doubleSided ? pipelineNoSkinDouble
                                                     : pipelineNoSkin)
                                : (batch.doubleSided ? pipelineDouble
                                                     : pipeline)));
    if (targetPipe != activePipe) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, targetPipe);
      activePipe = targetPipe;
    }
    if (!shadow || batch.alphaMode == AlphaMode::Mask) {
      auto &mat = *batch.surface;
      s.used.push_back(batch.surface);
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1,
                              1, &mat.set, 0, nullptr);
      vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 64, 64,
                         batch.factors.data());
    }
    auto remaining = batch.count, first = batch.first;
    auto b = pages[batch.page].buffer.b;
    vkCmdBindVertexBuffers(cmd, 0, 1, &b, &zero);
    vkCmdBindIndexBuffer(cmd, b, 0, VK_INDEX_TYPE_UINT32);
    while (remaining) {
      auto n = std::min(remaining, maxCommands);
      vkCmdDrawIndexedIndirect(cmd, draw.data.b, offset + first * stride, n,
                               stride);
      remaining -= n;
      first += n;
      ++frame.indirectCalls;
    }
  }
}
void Engine::Impl::encodeTransparent(VkCommandBuffer cmd, Slot &s,
                                     Frame &frame) {
  auto &stream = visible;
  if (stream.transparentBatches.empty())
    return;
  constexpr size_t stride = sizeof(VkDrawIndexedIndirectCommand);
  size_t offset = stream.instances.size() * sizeof(InstanceData);
  VkPipeline activePipe = VK_NULL_HANDLE;
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1,
                            &s.lighting, 0, nullptr);
  vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                     sizeof(glm::mat4), &stream.vp);
  VkDeviceSize zero = 0;
  vkCmdBindVertexBuffers(cmd, 1, 1, &s.draw.data.b, &zero);
  for (auto &batch : stream.transparentBatches) {
    VkPipeline targetPipe =
        batch.doubleSided ? blendPipelineDouble : blendPipeline;
    if (targetPipe != activePipe) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, targetPipe);
      activePipe = targetPipe;
    }
    auto &mat = *batch.surface;
    s.used.push_back(batch.surface);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 1,
                            &mat.set, 0, nullptr);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 64, 64,
                       batch.factors.data());
    auto b = pages[batch.page].buffer.b;
    vkCmdBindVertexBuffers(cmd, 0, 1, &b, &zero);
    vkCmdBindIndexBuffer(cmd, b, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexedIndirect(cmd, s.draw.data.b, offset + batch.first * stride,
                             batch.count, stride);
    ++frame.indirectCalls;
  }
}
Frame Engine::Impl::render(const Camera &cam, std::span<const Draw> list,
                           bool read) {
  using Clock = std::chrono::steady_clock;
  auto start = Clock::now();
  Frame frame;
  int w, h;
  glfwGetFramebufferSize(window, &w, &h);
  if (!w || !h) {
    glfwWaitEventsTimeout(.1);
    return {};
  }
  if (dirty || extent.width != w || extent.height != h)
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
  // This slot's fence covers the last copy. Retain small streaming buffers
  // and reuse large ones if another upload is already queued.
  if (s.staging.capacity > (16u << 20) && bytes.empty())
    destroy(s.staging);
  s.used.clear();
  s.uploaded.clear();
  syncProbeBinding(s.lighting, s.boundProbe, s.boundProbeView,
                   s.boundProbeDepth, s.boundProbeDepthView);
  if (s.measured) {
    const uint64_t mask = UINT64_MAX >> (64 - timestampBits);
    auto readPair = [&](uint32_t first) -> double {
      uint64_t stamp[2]{};
      addWait([&] {
        check(vkGetQueryPoolResults(device, s.timer, first, 2, sizeof(stamp),
                                    stamp, 8,
                                    VK_QUERY_RESULT_64_BIT |
                                        VK_QUERY_RESULT_WAIT_BIT));
      });
      return double((stamp[1] - stamp[0]) & mask) * period / 1e6;
    };
    frame.gpuMs = readPair(0);
    auto readPass = [&](GpuPass gp) -> double {
      return (s.passWritten & (1u << gp)) ? readPair(2 + gp * 2) : 0.0;
    };
    frame.passes.shadowMs = readPass(GpuPassShadow);
    frame.passes.opaqueMs = readPass(GpuPassOpaque);
    frame.passes.skyMs = readPass(GpuPassSky);
    frame.passes.groundMs = readPass(GpuPassGround);
    frame.passes.aoMs = readPass(GpuPassAo);
    frame.passes.waterMs = readPass(GpuPassWater);
    frame.passes.fluidMs = readPass(GpuPassFluid);
    frame.passes.particlesMs = readPass(GpuPassParticles);
    frame.passes.shaftsMs = readPass(GpuPassShafts);
    frame.passes.bloomMs = readPass(GpuPassBloom);
    frame.passes.postMs = readPass(GpuPassPost);
  }
  frame.geometryBytes = geometryBytes;
  VkRect2D area = viewport.extent.width ? viewport : VkRect2D{{}, extent};
  skins.prepare(list, meshes);
  const size_t boneBytes = skins.matrices.size() * sizeof(glm::mat4);
  require(boneBytes <= 128u*1024*1024, "Skin palette exceeds portable SSBO range");
  if (boneBytes > s.bones.capacity) {
    reserve(s.bones, boneBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    VkDescriptorBufferInfo info{s.bones.data.b, 0, std::min<size_t>(s.bones.capacity, 128u*1024*1024)};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr,
        s.lighting, 3, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &info};
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
  }
  std::memcpy(s.bones.mapped, skins.matrices.data(), boneBytes);
  check(vmaFlushAllocation(allocator, s.bones.data.alloc, 0, boneBytes));
  auto ovFn = [this](const Geometry &g, const MaterialOverride *ov,
                     std::array<glm::vec4, 4> &factors, AlphaMode &am,
                     bool &ds) {
    return resolveOverride(g, ov, factors, am, ds);
  };
  visible.prepare(cam, float(area.extent.width) / area.extent.height, list,
                  meshes, skins, frame, 0, ovFn);
  updateLights(s, cam);
  Frame unused;
  if (lighting.shadowRadius > 0 || s.spotShadowCount > 0 ||
      s.pointShadowCount > 0)
    casters.prepare(cam, 1, list, meshes, skins, unused,
                    std::max(lighting.shadowRadius, 60.f), ovFn);
  else {
    casters.clear();
  }
  // Prepare decal textures & descriptor sets before Pass::Upload runs.
  usedDecalImages.clear();
  if (!decals.empty()) {
    std::stable_sort(decals.begin(), decals.end(),
                     [](const DecalDraw &a, const DecalDraw &b) {
                       return a.layer < b.layer;
                     });
    const Texture &white = defaultDecalWhite();
    const Texture &flatNormal = defaultDecalNormal();
    if (decalSets.size() > 96) {
      for (auto &[_, entry] : decalSets)
        if (entry.set)
          vkFreeDescriptorSets(device, decalPool, 1, &entry.set);
      decalSets.clear();
    }
    for (const auto &d : decals) {
      const Texture &alb = d.albedoTex ? d.albedoTex : white;
      const Texture &nrm = d.normalTex ? d.normalTex : flatNormal;
      DecalSetKey key{alb.get(), nrm.get(), depthTarget->view};
      auto it = decalSets.find(key);
      if (it == decalSets.end()) {
        DecalSetEntry entry{};
        VkDescriptorSetAllocateInfo ai{
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, decalPool,
            1, &decalLayout};
        check(vkAllocateDescriptorSets(device, &ai, &entry.set));
        entry.albedo = texture(alb, TextureUsage::Albedo);
        entry.normal = texture(nrm, TextureUsage::Normal);
        VkDescriptorImageInfo i0{sampler, entry.albedo->view,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo i1{sampler, entry.normal->view,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo i2{depthSampler, depthTarget->view,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet ws[] = {
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, entry.set, 0, 0,
             1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &i0},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, entry.set, 1, 0,
             1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &i1},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, entry.set, 2, 0,
             1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &i2}};
        vkUpdateDescriptorSets(device, 3, ws, 0, nullptr);
        it = decalSets.emplace(key, std::move(entry)).first;
      }
      usedDecalImages.push_back(it->second.albedo);
      usedDecalImages.push_back(it->second.normal);
    }
  }
  prepareParticleTextures();
  uint32_t index;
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
  constexpr auto output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr auto tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                         VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  s.passWritten = 0;
  if (s.timer) {
    vkCmdResetQueryPool(cmd, s.timer, 0, kFrameQueries);
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, s.timer, 0);
  }
  // Use the same pipeline stage at both boundaries. A top-of-pipe start
  // would also charge work still draining from the preceding pass.
  auto markBegin = [&](GpuPass gp) {
    if (s.timer)
      vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.timer,
                          2 + gp * 2);
  };
  auto markEnd = [&](GpuPass gp) {
    if (s.timer) {
      vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.timer,
                          2 + gp * 2 + 1);
      s.passWritten |= (1u << gp);
    }
  };
  (read ? captureGraph : normalGraph).execute([&](Pass pass) {
    switch (pass) {
    case Pass::Upload:
      transfer(cmd, s);
      updateIblPass(cmd);
      break;
    case Pass::Shadow:
      if (lighting.shadowRadius > 0 || s.spotShadowCount > 0 ||
          s.pointShadowCount > 0) {
        markBegin(GpuPassShadow);
        shadowPass(cmd, s, cam, list);
        markEnd(GpuPassShadow);
      } else {
        shadowPass(cmd, s, cam, list);
      }
      break;
    case Pass::Opaque: {
      const bool msaa = sceneSamples != VK_SAMPLE_COUNT_1_BIT;
      // Depth resolve writes in the color output stage, unlike depth testing.
      const auto depthStage = msaa ? output : tests;
      const auto depthWrite = msaa ? VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
                                   : VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
      transition(cmd, hdrTarget->image, VK_IMAGE_LAYOUT_UNDEFINED, color,
                 VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
      transition(cmd, depthTarget->image, VK_IMAGE_LAYOUT_UNDEFINED, depth,
                 VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, depthStage, 0,
                 msaa ? depthWrite : (depthWrite | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT),
                 true);
      VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      a.imageView = hdrTarget->view;
      a.imageLayout = color;
      a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      a.clearValue.color = {{.009f, .013f, .02f, 1}};
      VkRenderingAttachmentInfo z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      z.imageView = depthTarget->view;
      z.imageLayout = depth;
      z.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      z.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      if (msaa) {
        transition(cmd, msColor->image, VK_IMAGE_LAYOUT_UNDEFINED, color,
                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, output, 0,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        transition(cmd, msDepth->image, VK_IMAGE_LAYOUT_UNDEFINED, depth,
                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, tests, 0,
                   VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                       VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, true);
        a.resolveImageView = a.imageView;
        a.resolveImageLayout = color;
        a.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
        a.imageView = msColor->view;
        z.resolveImageView = z.imageView;
        z.resolveImageLayout = depth;
        z.resolveMode = VK_RESOLVE_MODE_MAX_BIT; // Reverse Z: nearest surface
        z.imageView = msDepth->view;
        a.storeOp = z.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
      }
      VkViewport vp{float(area.offset.x),
                    float(area.offset.y),
                    float(area.extent.width),
                    float(area.extent.height),
                    0,
                    1};
      // Minimal depth-only pre-pass for opaque batches so heavy PBR/CSM executes with zero overdraw.
      markBegin(GpuPassOpaque);
      if (!visible.commands.empty()) {
        VkRenderingAttachmentInfo zPre{
            VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        zPre.imageView = msaa ? msDepth->view : depthTarget->view;
        zPre.imageLayout = depth;
        zPre.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        zPre.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        zPre.clearValue.depthStencil = {0.f, 0};
        VkRenderingInfo preInfo{VK_STRUCTURE_TYPE_RENDERING_INFO};
        preInfo.renderArea.extent = extent;
        preInfo.layerCount = 1;
        preInfo.colorAttachmentCount = 0;
        preInfo.pDepthAttachment = &zPre;
        vkCmdBeginRendering(cmd, &preInfo);
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &area);
        encodeDepthPrepass(cmd, s.lighting, s.draw);
        vkCmdEndRendering(cmd);
        VkImageMemoryBarrier db{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        db.image = msaa ? msDepth->image : depthTarget->image;
        db.oldLayout = depth;
        db.newLayout = depth;
        db.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        db.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        db.srcQueueFamilyIndex = db.dstQueueFamilyIndex =
            VK_QUEUE_FAMILY_IGNORED;
        db.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(cmd, tests, tests, 0, 0, nullptr, 0, nullptr, 1,
                             &db);
        z.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
      }
      VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
      info.renderArea.extent = extent;
      info.layerCount = 1;
      info.colorAttachmentCount = 1;
      info.pColorAttachments = &a;
      info.pDepthAttachment = &z;
      vkCmdBeginRendering(cmd, &info);
      vkCmdSetViewport(cmd, 0, 1, &vp);
      vkCmdSetScissor(cmd, 0, 1, &area);
      encode(cmd, s, frame);
      markEnd(GpuPassOpaque);
      // Draw procedural sky/clouds/grid AFTER opaque geometry so Reverse-Z
      // depth test skips occluded sky pixels (big fillrate win on GTX 1050).
      if (showGrid) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gridPipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0,
                                1, &s.lighting, 0, nullptr);
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, 64,
                           &gridData);
        // ray.y is affine over the viewport, including camera roll.
        // Skip a hemisphere when even the extreme corner cannot reach it.
        const float span = std::abs(gridData[0].y) + std::abs(gridData[1].y);
        auto hemisphere = [&](GpuPass pass, uint32_t firstInstance) {
          markBegin(pass);
          vkCmdDraw(cmd, 3, 1, 0, firstInstance);
          markEnd(pass);
        };
        if (gridData[2].y + span >= 0.f)
          hemisphere(GpuPassSky, 0);
        if (gridData[2].y - span < 0.f)
          hemisphere(GpuPassGround, 1);
      }
      if (decals.empty() && waters.empty() && fluids.empty() &&
          particles.empty() &&
          (!msaa || visible.transparentBatches.empty())) {
        if (!msaa)
          encodeTransparent(cmd, s, frame);
        vkCmdEndRendering(cmd);
        transition(cmd, hdrTarget->image, color,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, output,
                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_ACCESS_SHADER_READ_BIT);
        transition(cmd, depthTarget->image, depth,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, depthStage,
                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                   depthWrite,
                   VK_ACCESS_SHADER_READ_BIT, true);
      } else {
        vkCmdEndRendering(cmd);
        // Transition depth for screen-space decal projection and water depth sampling.
        transition(cmd, depthTarget->image, depth,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, depthStage,
                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                   depthWrite,
                   VK_ACCESS_SHADER_READ_BIT, true);
        transition(cmd, hdrTarget->image, color, color, output, output,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                       VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        decalPass(cmd, s, cam, area);
        if (!waters.empty()) {
          markBegin(GpuPassWater);
          waterPass(cmd, s, cam, area);
          markEnd(GpuPassWater);
        }
        if (!fluids.empty()) {
          markBegin(GpuPassFluid);
          fluidPass(cmd, s, cam, area);
          markEnd(GpuPassFluid);
        }
        if (!particles.empty()) {
          markBegin(GpuPassParticles);
          particlePass(cmd, s, cam, area);
          markEnd(GpuPassParticles);
        }
        if (!visible.transparentBatches.empty()) {
          transition(cmd, depthTarget->image,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, depth,
                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, tests,
                     VK_ACCESS_SHADER_READ_BIT,
                     VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                     true);
          VkRenderingAttachmentInfo ta{
              VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
          ta.imageView = hdrTarget->view;
          ta.imageLayout = color;
          ta.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
          ta.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
          VkRenderingAttachmentInfo tz{
              VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
          tz.imageView = depthTarget->view;
          tz.imageLayout = depth;
          tz.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
          tz.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
          VkRenderingInfo ti{VK_STRUCTURE_TYPE_RENDERING_INFO};
          ti.renderArea.extent = extent;
          ti.layerCount = 1;
          ti.colorAttachmentCount = 1;
          ti.pColorAttachments = &ta;
          ti.pDepthAttachment = &tz;
          vkCmdBeginRendering(cmd, &ti);
          vkCmdSetViewport(cmd, 0, 1, &vp);
          vkCmdSetScissor(cmd, 0, 1, &area);
          encodeTransparent(cmd, s, frame);
          vkCmdEndRendering(cmd);
          transition(cmd, depthTarget->image, depth,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, tests,
                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                     VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                     VK_ACCESS_SHADER_READ_BIT, true);
        }
        transition(cmd, hdrTarget->image, color,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, output,
                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_ACCESS_SHADER_READ_BIT);
      }
      break;
    }
    case Pass::Bloom:
      if (environment.aoEnabled && environment.aoIntensity > 1e-4f) {
        markBegin(GpuPassAo);
        aoPass(cmd, cam);
        markEnd(GpuPassAo);
      } else {
        aoPass(cmd, cam);
      }
      if (environment.bloom && environment.bloomIntensity > 0.f) {
        markBegin(GpuPassBloom);
        bloomPass(cmd);
        markEnd(GpuPassBloom);
      } else {
        bloomPass(cmd);
      }
      break;
    case Pass::Adapt:
      adaptPass(cmd, s);
      break;
    case Pass::Post:
      if (environment.godRays > 1e-4f) {
        markBegin(GpuPassShafts);
        shaftsPass(cmd, s);
        markEnd(GpuPassShafts);
      } else {
        shaftsPass(cmd, s);
      }
      markBegin(GpuPassPost);
      postPass(cmd, s, t, area);
      markEnd(GpuPassPost);
      break;
    case Pass::Overlay: {
      if (!overlay)
        break;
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
      break;
    }
    case Pass::Readback: {
      transition(cmd, t.image, color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 output, VK_PIPELINE_STAGE_TRANSFER_BIT,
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
        vkCmdCopyImageToBuffer(cmd, t.image,
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, pixels.b,
                               1, &copy);
      }
      VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
                           VK_ACCESS_TRANSFER_WRITE_BIT,
                           VK_ACCESS_HOST_READ_BIT};
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, nullptr,
                           0, nullptr);
      break;
    }
    case Pass::Present:
      transition(cmd, t.image,
                 read ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : color,
                 VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                 read ? VK_PIPELINE_STAGE_TRANSFER_BIT : output,
                 VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                 read ? VK_ACCESS_TRANSFER_READ_BIT
                      : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                 0);
      break;
    default:
      break;
    }
  });
  if (s.timer) {
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.timer, 1);
    s.measured = true;
  }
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
  // GPU-side timeline semaphore serializes access to shared hdrTarget,
  // depthTarget, bloomMips, lumGrid, and ping-ponged adaptTex across frames in
  // flight without any CPU stall or vkDeviceWaitIdle.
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
const Frame &Engine::lastFrame() const { return p->lastFrame; }
PassTimings Engine::passTimings() const { return p->lastFrame.passes; }
Engine::Engine(Config cfg) : p(std::make_unique<Impl>()) { p->init(cfg); }
Engine::~Engine() = default;
std::string Engine::gpu() const {
  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(p->gpu, &props);
  return props.deviceName;
}
std::string Engine::presentMode() const {
  return p->mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "IMMEDIATE"
         : p->mode == VK_PRESENT_MODE_MAILBOX_KHR ? "MAILBOX"
                                                  : "FIFO";
}
bool Engine::vsync() const { return p->cfg.vsync; }
void Engine::setVsync(bool enabled) {
  if (p->cfg.vsync != enabled) {
    p->cfg.vsync = enabled;
    p->dirty = true;
  }
}
std::pair<uint32_t, uint32_t> Engine::extent() const {
  return {p->extent.width, p->extent.height};
}
void Engine::setViewport(int x, int y, uint32_t w, uint32_t h) {
  p->viewport = {{x, y}, {w, h}};
}
Engine::MemoryStats Engine::memoryStats() const {
  VkPhysicalDeviceMemoryProperties m;
  vkGetPhysicalDeviceMemoryProperties(p->gpu, &m);
  VmaBudget budgets[VK_MAX_MEMORY_HEAPS]{};
  vmaGetHeapBudgets(p->allocator, budgets);
  MemoryStats s;
  for (unsigned i = 0; i < m.memoryHeapCount; i++)
    if (m.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
      s.used += p->budget ? budgets[i].usage : budgets[i].statistics.blockBytes;
      s.budget += budgets[i].budget;
      s.allocated += budgets[i].statistics.allocationBytes;
    }
  return s;
}
void *Engine::nativeWindow() const { return p->window; }
Engine::OverlayTarget Engine::overlayTarget() const {
  return {p->instance,
          p->gpu,
          p->device,
          p->queue,
          p->family,
          uint32_t(p->targets.size()),
          uint32_t(p->format)};
}
void Engine::setOverlay(std::function<void(void *commandBuffer)> cb) {
  if (!cb) {
    p->overlay = {};
    return;
  }
  p->overlay = [fn = std::move(cb)](VkCommandBuffer cmd) { fn(cmd); };
}
void Engine::setCapture(std::vector<uint8_t> *target) { p->capture = target; }
void Engine::waitIdle() {
  if (p->device)
    vkDeviceWaitIdle(p->device);
}
bool Engine::poll(bool quitOnEscape) {
  glfwPollEvents();
  return !glfwWindowShouldClose(p->window) &&
         (!quitOnEscape || glfwGetKey(p->window, GLFW_KEY_ESCAPE) != GLFW_PRESS);
}
void Engine::resize(int w, int h) { glfwSetWindowSize(p->window, w, h); }
WindowMode Engine::windowMode() const { return p->windowMode; }
void Engine::setWindowMode(WindowMode mode, int width, int height) {
  if (!p->window || p->cfg.hidden)
    return;
  if (p->windowMode == WindowMode::Windowed) {
    glfwGetWindowPos(p->window, &p->windowedX, &p->windowedY);
    glfwGetWindowSize(p->window, &p->windowedW, &p->windowedH);
  }
  // Pick the monitor currently containing the window center (multi-monitor safe).
  GLFWmonitor *monitor = glfwGetPrimaryMonitor();
  {
    int wx = 0, wy = 0, ww = 0, wh = 0;
    glfwGetWindowPos(p->window, &wx, &wy);
    glfwGetWindowSize(p->window, &ww, &wh);
    int cx = wx + ww / 2, cy = wy + wh / 2;
    int mCount = 0;
    GLFWmonitor **mons = glfwGetMonitors(&mCount);
    for (int i = 0; i < mCount; ++i) {
      int mx = 0, my = 0;
      glfwGetMonitorPos(mons[i], &mx, &my);
      const GLFWvidmode *mv = glfwGetVideoMode(mons[i]);
      if (mv && cx >= mx && cx < mx + mv->width && cy >= my &&
          cy < my + mv->height) {
        monitor = mons[i];
        break;
      }
    }
  }
  const GLFWvidmode *vid = monitor ? glfwGetVideoMode(monitor) : nullptr;
  int mx = 0, my = 0;
  if (monitor)
    glfwGetMonitorPos(monitor, &mx, &my);
  int targetW = width > 0 ? width : p->windowedW;
  int targetH = height > 0 ? height : p->windowedH;
  if (mode == WindowMode::Windowed) {
#ifdef _WIN32
    markTaskbarFullscreen(glfwGetWin32Window(p->window), false);
#endif
    int x = p->windowedX;
    int y = p->windowedY;
    if (vid && (x < mx || y < my || x >= mx + vid->width ||
                y >= my + vid->height)) {
      x = mx + std::max(0, (vid->width - targetW) / 2);
      y = my + std::max(0, (vid->height - targetH) / 2);
    }
    if (glfwGetWindowMonitor(p->window))
      glfwSetWindowMonitor(p->window, nullptr, x, y, std::max(320, targetW),
                           std::max(240, targetH), 0);
    else {
      glfwSetWindowAttrib(p->window, GLFW_DECORATED, GLFW_TRUE);
      glfwSetWindowPos(p->window, x, y);
      glfwSetWindowSize(p->window, std::max(320, targetW),
                        std::max(240, targetH));
    }
  } else if (mode == WindowMode::Borderless && vid) {
    // True DWM Composed-Flip borderless window:
    // On Windows 10/11 + NVIDIA/hybrid graphics, an undecorated window matching
    // the exact monitor rect still gets promoted to MPO / Independent Flip,
    // which causes black flashes and stale Lightshot frames from F11 press.
    // Sizing height to (monitorHeight - 1) forces DWM Composed Flip so capture
    // tools always receive live frames, while ITaskbarList2 keeps the taskbar hidden.
    if (glfwGetWindowMonitor(p->window))
      glfwSetWindowMonitor(p->window, nullptr, mx, my, vid->width, vid->height,
                           0);
    glfwSetWindowAttrib(p->window, GLFW_FLOATING, GLFW_FALSE);
    glfwSetWindowAttrib(p->window, GLFW_DECORATED, GLFW_FALSE);
#ifdef _WIN32
    if (HWND hwnd = glfwGetWin32Window(p->window)) {
      HMONITOR hm = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
      MONITORINFO mi{sizeof(mi)};
      if (GetMonitorInfoW(hm, &mi)) {
        int rmx = mi.rcMonitor.left;
        int rmy = mi.rcMonitor.top;
        int rmw = mi.rcMonitor.right - mi.rcMonitor.left;
        int rmh = mi.rcMonitor.bottom - mi.rcMonitor.top;
        SetWindowPos(hwnd, HWND_NOTOPMOST, rmx, rmy, rmw,
                     std::max(240, rmh - 1),
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        markTaskbarFullscreen(hwnd, true);
      } else {
        glfwSetWindowPos(p->window, mx, my);
        glfwSetWindowSize(p->window, vid->width,
                          std::max(240, vid->height - 1));
        markTaskbarFullscreen(hwnd, true);
      }
    } else {
      glfwSetWindowPos(p->window, mx, my);
      glfwSetWindowSize(p->window, vid->width, std::max(240, vid->height - 1));
    }
#else
    glfwSetWindowPos(p->window, mx, my);
    glfwSetWindowSize(p->window, vid->width, vid->height);
#endif
  } else if (mode == WindowMode::Fullscreen && monitor && vid) {
    glfwSetWindowAttrib(p->window, GLFW_DECORATED, GLFW_TRUE);
    int fw = width > 0 ? width : vid->width;
    int fh = height > 0 ? height : vid->height;
    glfwSetWindowMonitor(p->window, monitor, mx, my, fw, fh, vid->refreshRate);
  }
  p->windowMode = mode;
  p->dirty = true;
}
std::vector<VideoMode> Engine::videoModes() const {
  std::vector<VideoMode> out;
  GLFWmonitor *monitor = glfwGetPrimaryMonitor();
  if (!monitor)
    return out;
  int count = 0;
  const GLFWvidmode *modes = glfwGetVideoModes(monitor, &count);
  for (int i = 0; i < count; ++i) {
    if (modes[i].width < 640 || modes[i].height < 360)
      continue;
    auto it = std::find_if(out.begin(), out.end(), [&](const VideoMode &m) {
      return m.width == modes[i].width && m.height == modes[i].height;
    });
    if (it == out.end())
      out.push_back({modes[i].width, modes[i].height, modes[i].refreshRate});
    else if (modes[i].refreshRate > it->refresh)
      it->refresh = modes[i].refreshRate;
  }
  std::sort(out.begin(), out.end(), [](const VideoMode &a, const VideoMode &b) {
    if (a.width != b.width)
      return a.width < b.width;
    return a.height < b.height;
  });
  return out;
}
std::pair<float, float> Engine::contentScale() const {
  float sx = 1.f, sy = 1.f;
  if (p->window)
    glfwGetWindowContentScale(p->window, &sx, &sy);
  return {sx > 0.f ? sx : 1.f, sy > 0.f ? sy : 1.f};
}
GpuTextureHandle Engine::createUITexture(uint32_t width, uint32_t height,
                                         const uint8_t *rgba, bool srgb) {
  require(width > 0 && height > 0 && width <= 8192 && height <= 8192 && rgba,
          "Invalid UI texture");
  auto tex = p->makeImage(
      width, height,
      srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM, false);
  const size_t nbytes = size_t(width) * height * 4;
  auto offset = p->bytes.size();
  p->bytes.resize(offset + nbytes);
  std::memcpy(p->bytes.data() + offset, rgba, nbytes);
  p->pending.push_back({tex, offset});
  uint64_t id = p->nextUITex++;
  p->uiTextures[id] = tex;
  return {id, static_cast<void *>(tex->view),
          static_cast<void *>(p->uiSampler), width, height};
}
GpuTextureHandle Engine::uiTexture(uint64_t id) const {
  auto it = p->uiTextures.find(id);
  if (it == p->uiTextures.end() || !it->second)
    return {};
  return {id, static_cast<void *>(it->second->view),
          static_cast<void *>(p->uiSampler), it->second->width,
          it->second->height};
}
void Engine::destroyUITexture(uint64_t id) { p->uiTextures.erase(id); }
void Engine::clearUITextures() { p->uiTextures.clear(); }
Mesh Engine::upload(std::span<const Vertex> v, std::span<const uint32_t> i,
                    bool retain) {
  return p->upload(v, i, retain);
}
Mesh Engine::upload(const MeshData &data, bool retain) {
  auto id = p->upload(data.vertices, data.indices, retain, data.material);
  p->meshes.at(id).skin = data.skin;
  p->meshes.at(id).morph = data.morph;
  return id;
}
const Rig *Engine::rig(Mesh id) const {
  auto it = p->meshes.find(id);
  return it != p->meshes.end() && it->second.skin ? it->second.skin->rig.get() : nullptr;
}
std::shared_ptr<const Skin> Engine::skin(Mesh id) const {
  auto it = p->meshes.find(id);
  return it != p->meshes.end() ? it->second.skin : nullptr;
}
std::shared_ptr<const MorphData> Engine::morph(Mesh id) const {
  auto it = p->meshes.find(id);
  return it != p->meshes.end() ? it->second.morph : nullptr;
}
glm::mat4 Engine::Impl::makeGridMatrix(const Camera &cam, VkRect2D area) const {
  const float w = float(std::max(1u, area.extent.width));
  const float h = float(std::max(1u, area.extent.height));
  float t = std::tan(glm::radians(cam.orthographic ? 45.f : cam.verticalFov) * .5f);
  glm::mat4 m = glm::mat4_cast(glm::normalize(cam.rotation));
  m[0] *= t * w / h;
  m[1] *= -t;
  m[2] *= -1;
  const float sunLen = glm::length(lighting.toSun);
  const float sunPower =
      std::max({lighting.sun.r, lighting.sun.g, lighting.sun.b, 0.f});
  const glm::vec3 sun =
      sunLen > 0 ? (lighting.toSun / sunLen) * sunPower : glm::vec3(0);
  for (int i = 0; i < 3; ++i)
    m[i].w = sun[i];
  m[3] = {glm::vec3(cam.position), showGrid ? 4.f : 3.f};
  return m;
}
void Engine::setGrid(const Camera &cam, bool enabled) {
  int w = int(p->viewport.extent.width), h = int(p->viewport.extent.height);
  if (!w || !h)
    glfwGetFramebufferSize(p->window, &w, &h);
  if (!w || !h) {
    p->showGrid = false;
    return;
  }
  p->showGrid = true;
  p->gridData = p->makeGridMatrix(cam, {{0, 0}, {uint32_t(w), uint32_t(h)}});
  p->gridData[3].w = enabled ? 4.f : 3.f;
}
void Engine::setLighting(Lighting l) {
  require(glm::length(l.toSun) > 0 && l.points.size() <= 128 && l.exposure > 0 &&
              l.shadowRadius >= 0,
          "Invalid lighting");
  for (auto &point : l.points)
    require(point.range > 0, "Invalid light range");
  p->lighting = std::move(l);
}
void Engine::setEnvironment(const Environment &e) {
  if (p->supportsMsaa4x && p->environment.msaa4x != e.msaa4x)
    p->dirty = true;
  p->environment = e;
}
void Engine::setProbeVolume(const ProbeVolumeData &data) {
  if (!data.enabled || data.dims.x < 1 || data.dims.y < 1 || data.dims.z < 1 ||
      data.dims.x > 64 || data.dims.y > 32 || data.dims.z > 64 ||
      !std::isfinite(data.center.x) || !std::isfinite(data.center.y) ||
      !std::isfinite(data.center.z) || !std::isfinite(data.size.x) ||
      !std::isfinite(data.size.y) || !std::isfinite(data.size.z) ||
      data.size.x <= 1e-3f || data.size.y <= 1e-3f || data.size.z <= 1e-3f) {
    clearProbeVolume();
    return;
  }
  const size_t count =
      size_t(data.dims.x) * size_t(data.dims.y) * size_t(data.dims.z);
  if (data.texels.size() != count) {
    clearProbeVolume();
    return;
  }
  auto tex = p->makeVolume3D(uint32_t(data.dims.x), uint32_t(data.dims.y),
                             uint32_t(data.dims.z),
                             VK_FORMAT_R16G16B16A16_SFLOAT);
  const size_t off = (p->bytes.size() + 15u) & ~size_t(15u);
  if (off > p->bytes.size())
    p->bytes.resize(off, std::byte{0});
  const size_t byteSize = count * sizeof(uint32_t) * 2u;
  p->bytes.resize(off + byteSize);
  auto *dst = reinterpret_cast<uint32_t *>(p->bytes.data() + off);
  for (size_t i = 0; i < count; ++i) {
    const glm::vec4 &t = data.texels[i];
    auto clampF = [](float v, float hi) {
      return std::isfinite(v) ? std::clamp(v, 0.f, hi) : 0.f;
    };
    const float a = std::isfinite(t.a) ? std::clamp(t.a, 0.f, 1.f) : 1.f;
    dst[i * 2 + 0] = glm::packHalf2x16(
        glm::vec2(clampF(t.r, 65504.f), clampF(t.g, 65504.f)));
    dst[i * 2 + 1] = glm::packHalf2x16(glm::vec2(clampF(t.b, 65504.f), a));
  }
  p->pending.push_back({tex, off, {}});
  std::shared_ptr<GpuImage> depthTex;
  int octRes = 0;
  if (data.depthOctRes >= 1 && data.depthOctRes <= 8) {
    const size_t bins = size_t(data.depthOctRes) * size_t(data.depthOctRes);
    if (data.depthMoments.size() == count * bins) {
      octRes = data.depthOctRes;
      const uint32_t tilePitch = uint32_t(octRes + 2);
      const uint32_t atlasW = uint32_t(data.dims.x) * tilePitch;
      const uint32_t atlasH =
          uint32_t(data.dims.y * data.dims.z) * tilePitch;
      depthTex = p->makeImage(atlasW, atlasH, VK_FORMAT_R16G16_SFLOAT, false, 1,
                              false, 1);
      const size_t dOff = (p->bytes.size() + 15u) & ~size_t(15u);
      if (dOff > p->bytes.size())
        p->bytes.resize(dOff, std::byte{0});
      const size_t dBytes = size_t(atlasW) * size_t(atlasH) * sizeof(uint32_t);
      p->bytes.resize(dOff + dBytes);
      auto *ddst = reinterpret_cast<uint32_t *>(p->bytes.data() + dOff);
      const uint32_t invalidHalf = glm::packHalf2x16(glm::vec2(-1.f, 0.f));
      auto packMoment = [](const glm::vec2 &m) -> uint32_t {
        const float mean =
            std::isfinite(m.x) ? std::clamp(m.x, -1.f, 64.f) : -1.f;
        const float mean2 = (mean >= 0.f && std::isfinite(m.y))
                                ? std::clamp(m.y, 0.f, 4096.f)
                                : 0.f;
        return glm::packHalf2x16(glm::vec2(mean, mean2));
      };
      for (int z = 0; z < data.dims.z; ++z) {
        for (int y = 0; y < data.dims.y; ++y) {
          for (int x = 0; x < data.dims.x; ++x) {
            const size_t pIdx =
                size_t(x) + size_t(data.dims.x) *
                                (size_t(y) + size_t(data.dims.y) * size_t(z));
            const uint32_t baseX = uint32_t(x) * tilePitch;
            const uint32_t baseY = uint32_t(y + z * data.dims.y) * tilePitch;
            const glm::vec2 *src = &data.depthMoments[pIdx * bins];
            const bool isInvalid = !std::isfinite(src[0].x) || src[0].x < 0.f;
            if (isInvalid) {
              for (uint32_t ly = 0; ly < tilePitch; ++ly)
                for (uint32_t lx = 0; lx < tilePitch; ++lx)
                  ddst[size_t(baseY + ly) * atlasW + (baseX + lx)] = invalidHalf;
              continue;
            }
            // Fill interior octRes x octRes texels.
            for (int oy = 0; oy < octRes; ++oy) {
              for (int ox = 0; ox < octRes; ++ox) {
                ddst[size_t(baseY + uint32_t(oy + 1)) * atlasW +
                     (baseX + uint32_t(ox + 1))] =
                    packMoment(src[size_t(oy * octRes + ox)]);
              }
            }
            // Seamless 1-px octahedral gutter borders (Majercik 2019).
            for (int i = 0; i < octRes; ++i) {
              const int mir = octRes - 1 - i;
              // Top & bottom edges (mirrored horizontally).
              ddst[size_t(baseY) * atlasW + (baseX + uint32_t(i + 1))] =
                  packMoment(src[size_t(mir)]);
              ddst[size_t(baseY + uint32_t(octRes + 1)) * atlasW +
                   (baseX + uint32_t(i + 1))] =
                  packMoment(src[size_t((octRes - 1) * octRes + mir)]);
              // Left & right edges (mirrored vertically).
              ddst[size_t(baseY + uint32_t(i + 1)) * atlasW + baseX] =
                  packMoment(src[size_t(mir * octRes)]);
              ddst[size_t(baseY + uint32_t(i + 1)) * atlasW +
                   (baseX + uint32_t(octRes + 1))] =
                  packMoment(src[size_t(mir * octRes + (octRes - 1))]);
            }
            // 4 diagonal corners copy opposite interior corners.
            ddst[size_t(baseY) * atlasW + baseX] =
                packMoment(src[size_t((octRes - 1) * octRes + (octRes - 1))]);
            ddst[size_t(baseY) * atlasW + (baseX + uint32_t(octRes + 1))] =
                packMoment(src[size_t((octRes - 1) * octRes)]);
            ddst[size_t(baseY + uint32_t(octRes + 1)) * atlasW + baseX] =
                packMoment(src[size_t(octRes - 1)]);
            ddst[size_t(baseY + uint32_t(octRes + 1)) * atlasW +
                 (baseX + uint32_t(octRes + 1))] = packMoment(src[0]);
          }
        }
      }
      p->pending.push_back({depthTex, dOff, {}});
    }
  }
  p->probeTex = std::move(tex);
  p->probeDepthTex = std::move(depthTex);
  p->probeDepthOctRes = octRes;
  p->probeEnabled = true;
  p->probeCenter = data.center;
  p->probeSize = data.size;
  p->probeDims = data.dims;
  p->probeBounceStrength =
      std::isfinite(data.bounceStrength) ? std::max(0.f, data.bounceStrength) : 1.f;
}
void Engine::clearProbeVolume() {
  p->probeEnabled = false;
  p->probeTex.reset();
  p->probeDepthTex.reset();
  p->probeDepthOctRes = 0;
  p->probeCenter = {};
  p->probeSize = glm::vec3(1.f);
  p->probeDims = glm::ivec3(0);
  p->probeBounceStrength = 1.f;
}
void Engine::setDecals(std::span<const DecalDraw> list) {
  p->decals.assign(list.begin(), list.end());
}
namespace {
std::string assetKey(const std::filesystem::path &path) {
  std::error_code ec;
  auto canonical = std::filesystem::weakly_canonical(path, ec);
  auto u = (ec ? path.lexically_normal() : canonical).u8string();
  return {u.begin(), u.end()};
}
std::pair<std::filesystem::file_time_type, uintmax_t>
assetStamp(const std::filesystem::path &path) {
  std::error_code ec;
  auto t = std::filesystem::last_write_time(path, ec);
  auto s = std::filesystem::file_size(path, ec);
  return {t, s};
}
} // namespace
std::vector<Mesh>
Engine::Impl::tryAcquireAsset(const std::filesystem::path &path) {
  if (path.empty())
    return {};
  auto key = assetKey(path);
  auto it = assetCache.find(key);
  if (it == assetCache.end())
    return {};
  auto [mtime, size] = assetStamp(path);
  if (it->second.mtime != mtime || it->second.fileSize != size) {
    assetCache.erase(it);
    return {};
  }
  for (auto id : it->second.meshes)
    if (!meshes.contains(id)) {
      assetCache.erase(it);
      return {};
    }
  for (auto id : it->second.meshes)
    ++meshes.at(id).refs;
  return it->second.meshes;
}
std::vector<Mesh> Engine::Impl::uploadAsset(
    const std::filesystem::path &path, const std::vector<MeshData> &parts,
    bool retain, const PrecompressedTextures *precompressed) {
  if (auto existing = tryAcquireAsset(path); !existing.empty())
    return existing;
  struct PrecompGuard {
    const PrecompressedTextures *&slot;
    const PrecompressedTextures *prev;
    PrecompGuard(const PrecompressedTextures *&s,
                 const PrecompressedTextures *next)
        : slot(s), prev(s) {
      slot = next;
    }
    ~PrecompGuard() { slot = prev; }
  } guard(activePrecompressed, precompressed);
  std::vector<Mesh> ids;
  ids.reserve(parts.size());
  auto key = assetKey(path);
  try {
    for (auto &part : parts) {
      auto id = upload(part.vertices, part.indices, retain, part.material);
      meshes.at(id).skin = part.skin;
      meshes.at(id).morph = part.morph;
      meshes.at(id).assetKey = key;
      ids.push_back(id);
    }
  } catch (...) {
    for (auto id : ids) {
      auto it = meshes.find(id);
      if (it != meshes.end()) {
        retired.push_back(it->second.region);
        meshes.erase(it);
      }
    }
    throw;
  }
  auto [mtime, size] = assetStamp(path);
  assetCache[key] = {ids, mtime, size};
  return ids;
}
void Engine::Impl::invalidateAsset(const std::filesystem::path &path) {
  assetCache.erase(assetKey(path));
}
bool Engine::supportsTextureCompression() const { return p->supportsBC; }
std::vector<Mesh> Engine::tryAcquireAsset(const std::filesystem::path &path) {
  return p->tryAcquireAsset(path);
}
std::vector<Mesh> Engine::acquireAsset(const std::filesystem::path &path,
                                       bool retain) {
  if (auto existing = p->tryAcquireAsset(path); !existing.empty())
    return existing;
  return p->uploadAsset(path, loadGltf(path), retain);
}
std::vector<Mesh> Engine::uploadAsset(const std::filesystem::path &path,
                                      const std::vector<MeshData> &parts,
                                      bool retain) {
  return p->uploadAsset(path, parts, retain, nullptr);
}
std::vector<Mesh> Engine::uploadAsset(const std::filesystem::path &path,
                                      const PreparedAsset &prepared,
                                      bool retain) {
  return p->uploadAsset(path, prepared.parts, retain, prepared.textures.get());
}
void Engine::invalidateAsset(const std::filesystem::path &path) {
  p->invalidateAsset(path);
}
bool Engine::retain(Mesh id) {
  auto it = p->meshes.find(id);
  if (it == p->meshes.end() || it->second.refs == UINT32_MAX)
    return false;
  ++it->second.refs;
  return true;
}
void Engine::release(Mesh id) {
  auto it = p->meshes.find(id);
  if (it == p->meshes.end())
    return;
  if (it->second.refs > 1) {
    --it->second.refs;
    return;
  }
  if (!it->second.assetKey.empty()) {
    if (auto cit = p->assetCache.find(it->second.assetKey);
        cit != p->assetCache.end() &&
        std::find(cit->second.meshes.begin(), cit->second.meshes.end(), id) !=
            cit->second.meshes.end())
      p->assetCache.erase(cit);
  }
  p->retired.push_back(it->second.region);
  p->meshes.erase(it);
}
Frame Engine::render(const Camera &c, std::span<const Draw> d, bool read) {
  require(c.verticalFov > 0 && c.verticalFov < 180 && c.nearPlane > 0 &&
              glm::length(c.rotation) > 0,
          "Invalid camera");
  for (auto &item : d)
    require(item.scale.x > 0 && item.scale.y > 0 && item.scale.z > 0 &&
                std::isfinite(item.scale.x) && std::isfinite(item.scale.y) &&
                std::isfinite(item.scale.z) && glm::length(item.rotation) > 0,
            "Invalid draw");
  return p->render(c, d, read);
}

} // namespace fr
