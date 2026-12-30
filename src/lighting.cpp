#include "backend.hpp"
namespace fr {
void Engine::Impl::updateLights(Slot &s, const Camera &cam) {
  auto &l = lighting;
  unsigned size = l.shadowRadius > 0 ? shadowSize : 1;
  if (!s.shadow || s.shadow->width != size) {
    s.shadow = makeImage(size, size, VK_FORMAT_D32_SFLOAT, true);
    VkDescriptorBufferInfo uniform{s.lights.data.b, 0, sizeof(LightBlock)};
    VkDescriptorBufferInfo envUniform{s.envBuf.data.b, 0, sizeof(EnvBlock)};
    VkDescriptorImageInfo shadow{
        comparison, s.shadow->view,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet writes[] = {
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 0, 0, 1,
         VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &uniform},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 1, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &shadow},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 2, 0, 1,
         VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &envUniform}};
    vkUpdateDescriptorSets(device, 3, writes, 0, nullptr);
  }
  LightBlock block{};
  auto z = glm::normalize(l.toSun);
  auto x = glm::normalize(glm::cross(
      std::abs(z.y) > .99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0), z));
  auto y = glm::cross(z, x);
  float r = l.shadowRadius > 0 ? l.shadowRadius : 1;
  block.lightVP = glm::transpose(
      glm::mat4(glm::vec4(x / r, 0), glm::vec4(-y / r, 0),
                glm::vec4(z / (2 * r), .5f), glm::vec4(0, 0, 0, 1)));
  casters.vp = block.lightVP;
  block.sunDir = {z, l.shadowRadius};
  block.sun = {l.sun, l.exposure};
  block.sky = {l.sky, float(l.points.size())};
  block.ground = {l.ground, 0};
  for (unsigned i = 0; i < l.points.size(); ++i) {
    auto &p = l.points[i];
    block.points[i] = {{glm::vec3(p.position - cam.position), p.range},
                       {p.intensity, 0}};
  }
  std::memcpy(s.lights.mapped, &block, sizeof(block));
  const auto &e = environment;
  const float time =
      std::chrono::duration<float>(std::chrono::steady_clock::now() - startTime)
          .count();
  VkRect2D area = viewport.extent.width ? viewport : VkRect2D{{}, extent};
  const float invW = extent.width ? 1.f / float(extent.width) : 1.f;
  const float invH = extent.height ? 1.f / float(extent.height) : 1.f;
  const float minU = (float(area.offset.x) + .5f) * invW;
  const float minV = (float(area.offset.y) + .5f) * invH;
  const float maxU = (float(area.offset.x + area.extent.width) - .5f) * invW;
  const float maxV = (float(area.offset.y + area.extent.height) - .5f) * invH;
  const float sunPower =
      std::max({l.sun.r, l.sun.g, l.sun.b, 0.f});
  EnvBlock env{};
  env.skyColor = {e.skyColor, e.cloudCoverage};
  env.zenithColor = {e.zenithColor, e.cloudSpeed};
  env.horizonColor = {e.horizonColor, e.cloudScale};
  env.groundColor = {e.groundColor, e.mountains};
  env.fogColor = {e.fogColor, e.fogDensity};
  env.fogParams = {e.fogStart, e.fogHeight, e.sunSize, e.sunGlow};
  env.gradeParams = {float(int(e.toneMap)), e.contrast, e.saturation, e.gamma};
  env.balanceParams = {e.temperature, e.tint, e.skyAmbient, time};
  env.postParams = {e.vignette, e.grain, e.chromaticAberration, e.sharpen};
  env.bloomParams = {e.bloom ? 1.f : 0.f, e.bloomThreshold, e.bloomIntensity,
                     e.bloomScatter};
  env.lift = {e.lift, l.exposure};
  env.gain = {e.gain, float(cam.position.y)};
  env.viewportUv = {minU, minV, std::max(minU, maxU), std::max(minV, maxV)};
  env.sunColor = {e.sunColor, sunPower};
  // Camera basis & previous-frame reprojection (camera-relative precision)
  const float aspect = area.extent.height
                           ? float(area.extent.width) / float(area.extent.height)
                           : 1.f;
  const float ty = std::tan(glm::radians(cam.verticalFov) * .5f);
  const float tx = ty * aspect;
  const glm::quat rot = glm::normalize(cam.rotation);
  const glm::mat3 camMat = glm::mat3_cast(rot);
  const glm::vec3 camRight = camMat[0];
  const glm::vec3 camUp = camMat[1];
  const glm::vec3 camFwd = -camMat[2];
  glm::mat4 proj(0);
  proj[0][0] = 1.f / tx;
  proj[1][1] = -1.f / ty;
  proj[2][3] = -1.f;
  proj[3][2] = cam.nearPlane;
  const glm::mat4 currVP = proj * glm::mat4_cast(glm::conjugate(rot));
  // Sun screen position in active viewport UV [0, 1]
  const glm::vec3 sunDir = glm::normalize(l.toSun);
  const glm::vec3 sunView = glm::conjugate(rot) * sunDir;
  const bool sunInFront = sunView.z < -0.01f;
  glm::vec2 sunVpUv{0.5f, 0.5f};
  if (sunInFront) {
    const float ndcX = sunView.x / (-sunView.z * tx);
    const float ndcY = -sunView.y / (-sunView.z * ty);
    sunVpUv = {ndcX * 0.5f + 0.5f, ndcY * 0.5f + 0.5f};
  }
  const auto now = std::chrono::steady_clock::now();
  lastDt = std::clamp(
      std::chrono::duration<float>(now - lastFrameTime).count(), 1e-4f, 0.25f);
  lastFrameTime = now;
  env.lensParams = {e.lensFlare, e.lensGhosts, e.lensStreak, e.motionBlur};
  env.sunScreen = {sunVpUv, sunInFront ? 1.f : 0.f, aspect};
  env.adaptParams = {e.autoExposure ? 1.f : 0.f, e.adaptKey, e.adaptMin,
                     e.adaptMax};
  env.adaptTiming = {e.adaptSpeedUp, e.adaptSpeedDown, lastDt, e.motionBlurMax};
  env.camBasis0 = {camRight * tx, cam.nearPlane};
  env.camBasis1 = {-camUp * ty, 0.f};
  env.camBasis2 = {camFwd, 0.f};
  env.camDelta = {hasPrevCam ? glm::vec3(cam.position - prevCamPos)
                             : glm::vec3(0.f),
                  hasPrevCam ? 1.f : 0.f};
  env.prevVP = hasPrevCam ? prevVP : currVP;
  env.groundParams = {float(int(e.groundStyle)), e.groundRoughness,
                      e.groundWetness, e.gridOpacity};
  const float b2Az = glm::radians(e.body2Azimuth);
  const float b2El = glm::radians(e.body2Elevation);
  const glm::vec3 b2Dir{std::sin(b2Az) * std::cos(b2El), std::sin(b2El),
                        std::cos(b2Az) * std::cos(b2El)};
  env.skyExtra = {e.starsDensity, e.starsBrightness, e.nebulaIntensity,
                  e.cloudGlow};
  env.nebulaColorA = {e.nebulaColorA, e.auroraIntensity};
  env.nebulaColorB = {e.nebulaColorB, e.auroraSpeed};
  env.auroraColorA = {e.auroraColorA, e.auroraHeight};
  env.auroraColorB = {e.auroraColorB, e.body2Enabled ? e.body2Size : 0.f};
  env.body2Dir = {b2Dir, e.body2Glow};
  env.body2Color = {e.body2Color, e.body2Crater};
  env.cloudTint = {e.cloudColor, e.body2Ring};
  env.skyOptics = {e.horizonSharpness, e.starsSize, e.starsTwinkle,
                   e.milkyWayIntensity};
  env.skyFX = {e.lightningIntensity, e.shootingStars, e.cloudAltitude,
               e.cloudThickness};
  env.skyDetail = {glm::radians(e.cloudWindAngle), e.mountainDetail,
                   e.auroraFold, e.godRays};
  env.mtnColor = {e.mountainColor, e.godRaysDecay};
  env.gradeExtra = {e.fxaa ? 1.f : 0.f, e.scanlines, e.dofFocus, e.dofBlur};
  env.shadowTint = {e.shadowTint, e.splitBalance};
  env.highlightTint = {e.highlightTint, e.vignetteSoftness};
  env.vignetteColor = {e.vignetteColor, e.emissiveBoost};
  prevVP = currVP;
  prevCamPos = cam.position;
  hasPrevCam = true;
  std::memcpy(s.envBuf.mapped, &env, sizeof(env));
}
void Engine::Impl::shadowPass(VkCommandBuffer cmd, Slot &s) {
  auto &t = *s.shadow;
  constexpr auto tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                         VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  constexpr auto depth = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  transition(cmd, t.image, VK_IMAGE_LAYOUT_UNDEFINED, depth,
             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, tests, 0,
             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, true);
  VkRenderingAttachmentInfo z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  z.imageView = t.view;
  z.imageLayout = depth;
  z.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  z.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.layerCount = 1;
  info.renderArea.extent = {t.width, t.height};
  info.pDepthAttachment = &z;
  vkCmdBeginRendering(cmd, &info);
  if (lighting.shadowRadius > 0) {
    Frame stats;
    encode(cmd, s, stats, true);
  }
  vkCmdEndRendering(cmd);
  transition(cmd, t.image, depth,
             VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, tests,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
             VK_ACCESS_SHADER_READ_BIT, true);
}
} // namespace fr
