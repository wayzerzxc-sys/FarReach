#include "backend.hpp"
#include "Water.hpp"
namespace fr {
namespace {
void transitionArray(VkCommandBuffer cmd, VkImage im, uint32_t layers,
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
glm::mat4 lookAtDir(const glm::vec3 &eye, const glm::vec3 &fwd,
                    const glm::vec3 &upHint) {
  glm::vec3 f = glm::normalize(fwd);
  glm::vec3 s = glm::normalize(glm::cross(f, upHint));
  glm::vec3 u = glm::cross(s, f);
  glm::mat4 v(1.f);
  v[0][0] = s.x; v[1][0] = s.y; v[2][0] = s.z;
  v[0][1] = u.x; v[1][1] = u.y; v[2][1] = u.z;
  v[0][2] = -f.x; v[1][2] = -f.y; v[2][2] = -f.z;
  v[3][0] = -glm::dot(s, eye);
  v[3][1] = -glm::dot(u, eye);
  v[3][2] = glm::dot(f, eye);
  return v;
}
} // namespace
void Engine::Impl::updateLights(Slot &s, const Camera &cam) {
  auto &l = lighting;
  const auto &e = environment;
  const uint32_t wantCascades =
      uint32_t(std::clamp(e.shadowCascades, 1, 3));
  const unsigned csmRes =
      l.shadowRadius > 0
          ? unsigned(std::clamp(e.shadowResolution, 256, 4096))
          : 1u;
  const uint32_t csmLayers = l.shadowRadius > 0 ? wantCascades : 1u;

  // Sort lights by squared distance to camera (double precision) so the 16
  // closest lights always win, and pick closest shadow casters.
  std::vector<size_t> order(l.points.size());
  for (size_t i = 0; i < order.size(); ++i)
    order[i] = i;
  std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    glm::dvec3 da = l.points[a].position - cam.position;
    glm::dvec3 db = l.points[b].position - cam.position;
    return glm::dot(da, da) < glm::dot(db, db);
  });
  const unsigned activeCount = unsigned(std::min<size_t>(order.size(), 16));
  unsigned wantSpotShadows = 0, wantPointShadows = 0;
  for (unsigned i = 0; i < activeCount; ++i) {
    const auto &pl = l.points[order[i]];
    if (!pl.castShadows)
      continue;
    if (pl.type == LightType::Spot && wantSpotShadows < maxSpotShadows)
      ++wantSpotShadows;
    else if (pl.type == LightType::Point && wantPointShadows < maxPointShadows)
      ++wantPointShadows;
  }
  s.spotShadowCount = wantSpotShadows;
  s.pointShadowCount = wantPointShadows;

  const unsigned spotRes = wantSpotShadows > 0 ? spotShadowSize : 1u;
  const uint32_t spotLayers = wantSpotShadows > 0 ? wantSpotShadows : 1u;
  const unsigned ptRes = wantPointShadows > 0 ? pointShadowSize : 1u;
  const uint32_t ptLayers = wantPointShadows > 0 ? wantPointShadows * 6u : 1u;

  bool updateDesc = false;
  if (!s.shadow || s.shadow->width != csmRes || s.shadow->layers != csmLayers) {
    s.shadow = makeShadowArray(csmRes, csmLayers, VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    s.staticShadow.reset();
    s.staticShadowReady = false;
    s.staticShadowSnapshot.valid = false;
    updateDesc = true;
  }
  if (l.shadowRadius > 0) {
    if (!s.staticShadow || s.staticShadow->width != csmRes ||
        s.staticShadow->layers != csmLayers) {
      s.staticShadow =
          makeShadowArray(csmRes, csmLayers, VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
      s.staticShadowReady = false;
      s.staticShadowSnapshot.valid = false;
    }
  } else if (s.staticShadow) {
    s.staticShadow.reset();
    s.staticShadowReady = false;
    s.staticShadowSnapshot.valid = false;
  }
  if (!s.spotShadow || s.spotShadow->width != spotRes ||
      s.spotShadow->layers != spotLayers) {
    s.spotShadow = makeShadowArray(spotRes, spotLayers);
    updateDesc = true;
  }
  if (!s.pointShadow || s.pointShadow->width != ptRes ||
      s.pointShadow->layers != ptLayers) {
    s.pointShadow = makeShadowArray(ptRes, ptLayers);
    updateDesc = true;
  }
  if (updateDesc) {
    s.shadowSnapshot.valid = false;
    s.staticShadowSnapshot.valid = false;
    VkDescriptorBufferInfo uniform{s.lights.data.b, 0, sizeof(LightBlock)};
    VkDescriptorBufferInfo envUniform{s.envBuf.data.b, 0, sizeof(EnvBlock)};
    VkDescriptorImageInfo shadowInfo{
        comparison, s.shadow->view,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo spotInfo{
        comparison, s.spotShadow->view,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo pointInfo{
        comparison, s.pointShadow->view,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet writes[] = {
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 0, 0, 1,
         VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &uniform},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 1, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &shadowInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 2, 0, 1,
         VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &envUniform},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 4, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &spotInfo},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.lighting, 5, 0, 1,
         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &pointInfo}};
    vkUpdateDescriptorSets(device, 5, writes, 0, nullptr);
  }

  LightBlock block{};
  const glm::vec3 z = glm::normalize(l.toSun);
  const glm::vec3 x = glm::normalize(glm::cross(
      std::abs(z.y) > .99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0), z));
  const glm::vec3 y = glm::cross(z, x);

  VkRect2D area = viewport.extent.width ? viewport : VkRect2D{{}, extent};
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

  // Build Cascaded Shadow Map ortho matrices with texel snapping.
  const float maxDist = l.shadowRadius > 0 ? l.shadowRadius : 1.f;
  const bool useMultiCascade = (wantCascades > 1 && maxDist >= 10.f);
  s.activeCascades = useMultiCascade ? wantCascades : 1u;
  float splits[3] = {maxDist, maxDist, maxDist};
  if (useMultiCascade) {
    const float zNear = std::max(cam.nearPlane, 0.25f);
    const float lambda = std::clamp(e.shadowSplitLambda, 0.f, 1.f);
    for (uint32_t c = 0; c < s.activeCascades; ++c) {
      float p = float(c + 1) / float(s.activeCascades);
      float logSplit = zNear * std::pow(maxDist / zNear, p);
      float linSplit = zNear + (maxDist - zNear) * p;
      splits[c] = glm::mix(linSplit, logSplit, lambda);
    }
    // Keep Cascade 0 tight around the hero/foreground for crisp close-up shadows,
    // while Cascade 1 covers mid-ground props without giant texel blocks.
    if (s.activeCascades == 3) {
      splits[0] = std::clamp(splits[0], std::min(5.5f, maxDist * 0.25f),
                             std::max(6.0f, maxDist * 0.14f));
      splits[1] = std::max(splits[1], std::min(maxDist * 0.72f, splits[0] * 2.8f));
    }
    splits[s.activeCascades - 1] = maxDist;
  }
  // All cascades must see the same sunward casters, including walls well
  // outside the near split. Visibility::prepare gathers at least 2 * maxDist.
  constexpr float normalMargin = 0.06f;
  const float casterDepth = 2.f * maxDist + normalMargin;
  for (uint32_t c = 0; c < 3; ++c) {
    if (c >= s.activeCascades) {
      block.cascadeVP[c] = block.cascadeVP[0];
      s.cascadeVP[c] = s.cascadeVP[0];
      s.cascadeRadii[c] = s.cascadeRadii[0];
      continue;
    }
    // Shaders select by length(cameraRelativePos), including the blend into
    // the next cascade. Each map must cover the entire split sphere even at
    // grazing view angles. Keep its footprint independent of camera rotation.
    const float receiverRadius = splits[c] + normalMargin;
    // Reserve five texels per side for PCF (3.6), bilinear and grid snapping.
    const float radius = l.shadowRadius > 0
                             ? receiverRadius / (1.f - 10.f / float(csmRes))
                             : receiverRadius;
    const double texel = 2.0 * radius / csmRes;
    auto snappedOffset = [&](glm::vec3 axis) {
      const double world = glm::dot(cam.position, glm::dvec3(axis));
      return float(std::round(world / texel) * texel - world);
    };
    // Reverse Z maps [-receiverRadius, casterDepth] to [0, 1].
    const float depthSpan = receiverRadius + casterDepth;
    glm::mat4 m(0.f);
    m[0] = glm::vec4(x / radius, -snappedOffset(x) / radius);
    m[1] = glm::vec4(-y / radius, snappedOffset(y) / radius);
    m[2] = glm::vec4(z / depthSpan, receiverRadius / depthSpan);
    m[3] = glm::vec4(0, 0, 0, 1);
    glm::mat4 vp = glm::transpose(m);
    block.cascadeVP[c] = vp;
    s.cascadeVP[c] = vp;
    s.cascadeRadii[c] = radius;
  }
  block.cascadeSplits = {splits[0], splits[1], splits[2],
                         float(s.activeCascades)};
  block.sunDir = {z, l.shadowRadius};
  block.sun = {l.sun, l.exposure};
  block.sky = {l.sky, float(activeCount)};
  block.ground = {l.ground, float(wantSpotShadows)};

  unsigned spotIdx = 0, pointIdx = 0;
  static const glm::vec3 cubeDirs[6] = {
      {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
  static const glm::vec3 cubeUps[6] = {
      {0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};

  for (unsigned i = 0; i < activeCount; ++i) {
    const auto &p = l.points[order[i]];
    glm::vec3 rel = glm::vec3(p.position - cam.position);
    glm::vec3 dir = glm::length(p.direction) > 1e-5f
                        ? glm::normalize(p.direction)
                        : glm::vec3(0.f, 0.f, -1.f);
    float shadowIdx = -1.f;
    if (p.castShadows && p.type == LightType::Spot &&
        spotIdx < wantSpotShadows) {
      shadowIdx = float(spotIdx);
      float outerRad = std::acos(std::clamp(p.outerConeCos, -1.f, 1.f));
      float fov = std::clamp(outerRad * 2.f, glm::radians(5.f), glm::radians(160.f));
      glm::vec3 upHint = std::abs(dir.y) > 0.98f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
      glm::mat4 proj = reverseZPerspective(fov, 1.f, 0.1f, std::max(p.range, 0.5f));
      glm::mat4 view = lookAtDir(rel, dir, upHint);
      block.spotVP[spotIdx] = proj * view;
      s.spotVP[spotIdx] = block.spotVP[spotIdx];
      s.spotRanges[spotIdx] = p.range;
      s.spotPos[spotIdx] = p.position;
      ++spotIdx;
    } else if (p.castShadows && p.type == LightType::Point &&
               pointIdx < wantPointShadows) {
      shadowIdx = float(pointIdx);
      glm::mat4 proj =
          reverseZPerspective(glm::radians(90.f), 1.f, 0.1f, std::max(p.range, 0.5f));
      for (int f = 0; f < 6; ++f) {
        glm::mat4 vp = proj * lookAtDir(rel, cubeDirs[f], cubeUps[f]);
        block.pointShadowVP[pointIdx * 6 + f] = vp;
        s.pointShadowVP[pointIdx * 6 + f] = vp;
      }
      s.pointShadowPos[pointIdx] = p.position;
      s.pointShadowRanges[pointIdx] = p.range;
      ++pointIdx;
    }
    block.points[i] = {
        {rel, p.range},
        {p.intensity, float(int(p.type))},
        {dir, p.innerConeCos},
        {shadowIdx, p.outerConeCos, p.castShadows ? 1.f : 0.f, 0.f}};
  }
  std::memcpy(s.lights.mapped, &block, sizeof(block));

  const float time =
      std::chrono::duration<float>(std::chrono::steady_clock::now() - startTime)
          .count();
  const float invW = extent.width ? 1.f / float(extent.width) : 1.f;
  const float invH = extent.height ? 1.f / float(extent.height) : 1.f;
  const float minU = (float(area.offset.x) + .5f) * invW;
  const float minV = (float(area.offset.y) + .5f) * invH;
  const float maxU = (float(area.offset.x + area.extent.width) - .5f) * invW;
  const float maxV = (float(area.offset.y + area.extent.height) - .5f) * invH;
  const float sunPower = std::max({l.sun.r, l.sun.g, l.sun.b, 0.f});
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
  const float orthoFlag = cam.orthographic ? 1.f : 0.f;
  const float orthoSpan = std::max(std::isfinite(cam.orthoDepth) ? cam.orthoDepth : 1000.f, 1.f);
  const float bx = cam.orthographic ? std::max(cam.orthoSize, 0.01f) * aspect : tx;
  const float by = cam.orthographic ? std::max(cam.orthoSize, 0.01f) : ty;
  const glm::mat4 currVP = cameraProjection(cam, aspect) * cameraViewMatrix(cam);
  // Sun screen position in active viewport UV [0, 1]
  const glm::vec3 sunDir = glm::normalize(l.toSun);
  const glm::vec3 sunView = glm::conjugate(rot) * sunDir;
  const bool sunInFront = !cam.orthographic && sunView.z < -0.01f;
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
  env.camBasis0 = {camRight * bx, cam.nearPlane};
  env.camBasis1 = {-camUp * by, orthoFlag};
  env.camBasis2 = {camFwd, orthoSpan};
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
  env.iblParams = {std::max(0.f, e.iblIntensity),
                   e.aoEnabled ? 1.f : 0.f,
                   std::max(0.f, e.aoIntensity),
                   std::max(0.25f, e.aoPower)};
  float underwaterDepth = 0.f;
  float underwaterAbs = 0.85f;
  glm::vec3 underwaterTint{0.08f, 0.48f, 0.62f};
  glm::vec4 waterPlane{0.f};
  glm::vec4 waterCenter{0.f};
  glm::vec4 waterWave{0.f};
  glm::vec4 waterWind{0.8f, 0.6f, 0.f, 0.f};
  float bestSub = -1e9f;
  for (const auto &wd : waters) {
    if (!wd.surface.enabled)
      continue;
    const double hx = double(std::max(0.01f, wd.surface.size.x)) * 0.5 + 0.08;
    const double hz = double(std::max(0.01f, wd.surface.size.y)) * 0.5 + 0.08;
    const bool insideMargin =
        std::abs(cam.position.x - wd.position.x) <= hx &&
        std::abs(cam.position.z - wd.position.z) <= hz;
    if (!insideMargin)
      continue;
    const auto ws = sampleWaterHeight(wd.surface, wd.position, cam.position.x,
                                      cam.position.z, wd.time);
    const float sub = float(ws.height - cam.position.y);
    const bool insideExact =
        pointInsideWater(wd.surface, wd.position, cam.position.x, cam.position.z);
    if (insideExact && sub > underwaterDepth)
      underwaterDepth = sub;
    // Enable per-pixel waterline optics whenever submerged or the near plane can cross waves.
    const float activeMargin =
        -(cam.nearPlane * std::max(ty, tx) * 1.6f + wd.surface.waveAmplitude + 0.14f);
    if (sub > activeMargin && sub > bestSub) {
      bestSub = sub;
      underwaterAbs = std::max(wd.surface.depthAbsorption, 0.05f);
      const float t = std::clamp(std::max(sub, 0.f) * 0.35f, 0.f, 0.85f);
      underwaterTint = glm::mix(wd.surface.shallowColor, wd.surface.deepColor, t);
      glm::vec2 wind = wd.surface.windDir;
      const float wl = glm::length(wind);
      wind = wl > 1e-5f ? wind / wl : glm::vec2(0.8f, 0.6f);
      glm::vec2 flow = wd.surface.flowDir;
      const float fl = glm::length(flow);
      const glm::vec2 flowVel =
          fl > 1e-5f ? (flow / fl) * wd.surface.flowSpeed : glm::vec2(0.f);
      waterPlane = {float(wd.position.y - cam.position.y),
                    wd.surface.size.x * 0.5f, wd.surface.size.y * 0.5f, 1.f};
      waterCenter = {glm::vec3(wd.position - cam.position), float(wd.time)};
      waterWave = {wd.surface.waveAmplitude, wd.surface.waveLength,
                   wd.surface.waveSpeed, wd.surface.waveSteepness};
      waterWind = {wind, flowVel};
    }
  }
  env.aoParams = {std::max(0.05f, e.aoRadius),
                  sceneSamples == VK_SAMPLE_COUNT_4_BIT ? 1.f : 0.f,
                  underwaterDepth, underwaterAbs};
  env.underwaterColor = {underwaterTint, underwaterDepth > 0.f ? 1.f : 0.f};
  env.waterPlane = waterPlane;
  env.waterCenter = waterCenter;
  env.waterWave = waterWave;
  env.waterWind = waterWind;
  writeProbeEnv(env, cam);
  env.cloudOrigin = computeCloudOrigin(cam, z, sunPower, time);
  updateIblDirty(z, sunPower);
  prevVP = currVP;
  prevCamPos = cam.position;
  hasPrevCam = true;
  std::memcpy(s.envBuf.mapped, &env, sizeof(env));
}
void Engine::Impl::updateIblDirty(const glm::vec3 &sunDir, float sunPower) {
  const auto &e = environment;
  const auto diff3 = [](const glm::vec3 &a, const glm::vec3 &b) {
    glm::vec3 d = a - b;
    return glm::dot(d, d) > 1e-5f;
  };
  if (diff3(e.skyColor, lastIblSky) || diff3(e.zenithColor, lastIblZenith) ||
      diff3(e.horizonColor, lastIblHorizon) || diff3(e.groundColor, lastIblGround) ||
      diff3(e.sunColor, lastIblSunColor) || diff3(sunDir, lastIblSunDir) ||
      diff3(e.cloudColor, lastIblCloudColor) ||
      std::abs(sunPower - lastIblSunPower) > 1e-3f ||
      std::abs(e.cloudCoverage - lastIblCloudCoverage) > 1e-3f ||
      std::abs(e.cloudThickness - lastIblCloudThickness) > 1e-3f ||
      std::abs(e.cloudAltitude - lastIblCloudAltitude) > 1e-3f ||
      std::abs(e.cloudScale - lastIblCloudScale) > 1e-3f ||
      std::abs(e.cloudGlow - lastIblCloudGlow) > 1e-3f) {
    lastIblSky = e.skyColor;
    lastIblZenith = e.zenithColor;
    lastIblHorizon = e.horizonColor;
    lastIblGround = e.groundColor;
    lastIblSunColor = e.sunColor;
    lastIblSunDir = sunDir;
    lastIblCloudColor = e.cloudColor;
    lastIblSunPower = sunPower;
    lastIblCloudCoverage = e.cloudCoverage;
    lastIblCloudThickness = e.cloudThickness;
    lastIblCloudAltitude = e.cloudAltitude;
    lastIblCloudScale = e.cloudScale;
    lastIblCloudGlow = e.cloudGlow;
    iblDirty = true;
  }
}
glm::vec4 Engine::Impl::computeCloudOrigin(const Camera &cam,
                                           const glm::vec3 &sunDir,
                                           float sunPower, float time) const {
  const auto &e = environment;
  const double scale = double(std::max(e.cloudScale, 0.15f));
  const double freqXZ = 0.119 * scale;
  const double u = (cam.position.x * 0.001) * freqXZ;
  const double v = (cam.position.z * 0.001) * freqXZ;
  const float wrappedU = float(u - std::floor(u));
  const float wrappedV = float(v - std::floor(v));
  const float camSunTrans =
      sampleCloudSunTransmittanceCpu(e, cam.position, sunDir, time);
  const float cov = std::clamp(e.cloudCoverage, 0.f, 1.f);
  const float thick = std::clamp(e.cloudThickness, 0.2f, 2.5f);
  const float dayGate = glm::smoothstep(0.f, 0.18f, sunDir.y);
  const float cloudCover = glm::smoothstep(0.30f, 0.95f, cov);
  const float deckTransmit = 1.f / (1.f + 0.32f * std::max(thick - 0.6f, 0.f));
  const float solarFlux = std::min(sunPower, 12.f) * std::max(sunDir.y, 0.f);
  const float overcastFill =
      solarFlux * 0.18f * deckTransmit * dayGate * cloudCover;
  return {wrappedU, wrappedV, camSunTrans, overcastFill};
}
void Engine::Impl::shadowPass(VkCommandBuffer cmd, Slot &s, const Camera &,
                              std::span<const Draw>) {
  constexpr auto tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                         VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  constexpr auto depthLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  constexpr auto readLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

  // Only reuse images from this completed slot. Even a single changed
  // pose, mask, light matrix or caster forces an immediate redraw.
  std::array<glm::mat4, 3 + maxSpotShadows + 6 * maxPointShadows> matrices;
  unsigned count = 0;
  if (lighting.shadowRadius > 0)
    for (unsigned c = 0; c < s.activeCascades; ++c)
      matrices[count++] = s.cascadeVP[c];
  for (unsigned i = 0; i < s.spotShadowCount; ++i)
    matrices[count++] = s.spotVP[i];
  for (unsigned i = 0; i < 6 * s.pointShadowCount; ++i)
    matrices[count++] = s.pointShadowVP[i];
  auto views = std::span(matrices).first(count);
  if (casters.reuseShadows(s.shadowSnapshot, views, skins))
    return;

  const unsigned csmCount = lighting.shadowRadius > 0 ? s.activeCascades : 0u;
  auto csmViews = std::span(matrices).first(csmCount);
  const bool hasStaticCache = (csmCount > 0 && s.staticShadow != nullptr);
  const bool staticHit =
      hasStaticCache && s.staticShadowReady &&
      casters.reuseStaticShadows(s.staticShadowSnapshot, csmViews);
  const bool hasDyn = hasStaticCache && casters.hasDynamicCasters();

  std::array<int, 3> staticLayers{{-1, -1, -1}};
  std::array<int, 3> dynLayers{{-1, -1, -1}};
  std::array<int, maxSpotShadows> spotLayers{{-1, -1, -1, -1}};
  std::array<int, 6 * maxPointShadows> pointLayers{};
  pointLayers.fill(-1);

  if (hasStaticCache && !staticHit) {
    for (uint32_t c = 0; c < csmCount; ++c)
      staticLayers[c] = casters.appendShadowLayerFiltered(s.cascadeVP[c], 1);
  }
  if (hasDyn) {
    for (uint32_t c = 0; c < csmCount; ++c)
      dynLayers[c] = casters.appendShadowLayerFiltered(s.cascadeVP[c], 2);
  }
  for (unsigned i = 0; i < s.spotShadowCount; ++i)
    spotLayers[i] = casters.appendShadowLayerFiltered(s.spotVP[i], 0);
  for (unsigned i = 0; i < 6 * s.pointShadowCount; ++i)
    pointLayers[i] = casters.appendShadowLayerFiltered(s.pointShadowVP[i], 0);

  bool needUploadDraw = true;
  auto drawLayer = [&](VkImageView lv, uint32_t res, const glm::mat4 &vp,
                       int layerIdx, bool clearDepth = true,
                       bool enabled = true) {
    VkRenderingAttachmentInfo z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    z.imageView = lv;
    z.imageLayout = depthLayout;
    z.loadOp = clearDepth ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    z.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    z.clearValue.depthStencil = {0.f, 0};
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.layerCount = 1;
    info.renderArea.extent = {res, res};
    info.pDepthAttachment = &z;
    vkCmdBeginRendering(cmd, &info);
    VkViewport viewport{0, 0, float(res), float(res), 0, 1};
    VkRect2D scissor{{}, {res, res}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    if (enabled && layerIdx >= 0 && !casters.commands.empty()) {
      casters.vp = vp;
      Frame stats;
      encode(cmd, s, stats, layerIdx, needUploadDraw);
      needUploadDraw = false;
    }
    vkCmdEndRendering(cmd);
  };

  // 1. Sun Cascaded Shadow Maps (CSM): cached static array -> copy -> dynamic overlay
  {
    auto &t = *s.shadow;
    if (hasStaticCache) {
      auto &st = *s.staticShadow;
      if (!staticHit) {
        transitionArray(
            cmd, st.image, st.layers,
            s.staticShadowReady ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
                                : VK_IMAGE_LAYOUT_UNDEFINED,
            depthLayout,
            s.staticShadowReady ? VK_PIPELINE_STAGE_TRANSFER_BIT
                                : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            tests, s.staticShadowReady ? VK_ACCESS_TRANSFER_READ_BIT : 0,
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        for (uint32_t c = 0; c < st.layers; ++c) {
          const bool active = c < s.activeCascades;
          drawLayer(st.layerViews[c], st.width,
                    active ? s.cascadeVP[c] : glm::mat4(1.f),
                    active ? staticLayers[c] : -1, true, active);
        }
        transitionArray(cmd, st.image, st.layers, depthLayout,
                        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, tests,
                        VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                        VK_ACCESS_TRANSFER_READ_BIT);
        s.staticShadowReady = true;
      }

      transitionArray(cmd, t.image, t.layers, VK_IMAGE_LAYOUT_UNDEFINED,
                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                      VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                      VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                      VK_ACCESS_TRANSFER_WRITE_BIT);
      VkImageCopy copy{};
      copy.srcSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, t.layers};
      copy.dstSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, t.layers};
      copy.extent = {t.width, t.height, 1};
      vkCmdCopyImage(cmd, st.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

      if (hasDyn) {
        transitionArray(cmd, t.image, t.layers,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, depthLayout,
                        VK_PIPELINE_STAGE_TRANSFER_BIT, tests,
                        VK_ACCESS_TRANSFER_WRITE_BIT,
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        for (uint32_t c = 0; c < s.activeCascades && c < t.layers; ++c)
          drawLayer(t.layerViews[c], t.width, s.cascadeVP[c], dynLayers[c],
                    false, true);
        transitionArray(cmd, t.image, t.layers, depthLayout, readLayout, tests,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                        VK_ACCESS_SHADER_READ_BIT);
      } else {
        transitionArray(cmd, t.image, t.layers,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, readLayout,
                        VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                        VK_ACCESS_TRANSFER_WRITE_BIT,
                        VK_ACCESS_SHADER_READ_BIT);
      }
    } else {
      transitionArray(cmd, t.image, t.layers, VK_IMAGE_LAYOUT_UNDEFINED,
                      depthLayout, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, tests, 0,
                      VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
      drawLayer(t.layerViews[0], t.width, glm::mat4(1.f), -1, true, false);
      transitionArray(cmd, t.image, t.layers, depthLayout, readLayout, tests,
                      VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                      VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                      VK_ACCESS_SHADER_READ_BIT);
    }
  }

  // 2. Spot Light Shadows (skipped entirely if none enabled)
  {
    auto &t = *s.spotShadow;
    transitionArray(cmd, t.image, t.layers, VK_IMAGE_LAYOUT_UNDEFINED,
                    depthLayout, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, tests, 0,
                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    if (s.spotShadowCount > 0) {
      for (uint32_t i = 0; i < s.spotShadowCount && i < t.layers; ++i)
        drawLayer(t.layerViews[i], t.width, s.spotVP[i], spotLayers[i], true,
                  true);
    } else {
      // Clear 1x1 dummy so validation sees initialized layout.
      VkRenderingAttachmentInfo z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      z.imageView = t.layerViews[0];
      z.imageLayout = depthLayout;
      z.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      z.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      z.clearValue.depthStencil = {0.f, 0};
      VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
      info.layerCount = 1;
      info.renderArea.extent = {t.width, t.height};
      info.pDepthAttachment = &z;
      vkCmdBeginRendering(cmd, &info);
      vkCmdEndRendering(cmd);
    }
    transitionArray(cmd, t.image, t.layers, depthLayout, readLayout, tests,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                    VK_ACCESS_SHADER_READ_BIT);
  }

  // 3. Point Light Shadows (skipped entirely if none enabled)
  {
    auto &t = *s.pointShadow;
    transitionArray(cmd, t.image, t.layers, VK_IMAGE_LAYOUT_UNDEFINED,
                    depthLayout, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, tests, 0,
                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    if (s.pointShadowCount > 0) {
      for (uint32_t i = 0; i < s.pointShadowCount * 6u && i < t.layers; ++i)
        drawLayer(t.layerViews[i], t.width, s.pointShadowVP[i], pointLayers[i],
                  true, true);
    } else {
      VkRenderingAttachmentInfo z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      z.imageView = t.layerViews[0];
      z.imageLayout = depthLayout;
      z.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      z.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      z.clearValue.depthStencil = {0.f, 0};
      VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
      info.layerCount = 1;
      info.renderArea.extent = {t.width, t.height};
      info.pDepthAttachment = &z;
      vkCmdBeginRendering(cmd, &info);
      vkCmdEndRendering(cmd);
    }
    transitionArray(cmd, t.image, t.layers, depthLayout, readLayout, tests,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                    VK_ACCESS_SHADER_READ_BIT);
  }
}
} // namespace fr
