#include <FarReach.hpp>
#include <Game.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string_view>
#include <vector>

using namespace fr;

namespace {
void expect(bool ok, const char *msg) {
  if (!ok)
    throw std::runtime_error(msg);
}

float srgbLuma(uint8_t r, uint8_t g, uint8_t b) {
  return 0.2126f * float(r) + 0.7152f * float(g) + 0.0722f * float(b);
}

Mesh makeQuad(Engine &engine, glm::vec3 a, glm::vec3 b, glm::vec3 c,
              glm::vec3 d, glm::vec3 n, glm::vec3 baseColor,
              float roughness = 0.95f, bool doubleSided = false) {
  auto mat = std::make_shared<Material>();
  mat->baseColor = baseColor;
  mat->roughness = roughness;
  mat->metallic = 0.f;
  mat->doubleSided = doubleSided;
  MeshData md;
  md.material = mat;
  md.vertices = {{a, n, {1, 1, 1}},
                 {b, n, {1, 1, 1}},
                 {c, n, {1, 1, 1}},
                 {d, n, {1, 1, 1}}};
  md.indices = {0, 1, 2, 0, 2, 3};
  return engine.upload(md);
}

std::vector<uint8_t> captureFrame(Engine &engine, const Camera &cam,
                                  std::span<const Draw> draws) {
  // Render twice so any IBL/shadow update settles and double-buffered slots sync.
  engine.render(cam, draws, false);
  std::vector<uint8_t> rgba;
  engine.setCapture(&rgba);
  auto f = engine.render(cam, draws, true);
  engine.setCapture(nullptr);
  expect(f.presented && !rgba.empty(), "Capture readback failed");
  return rgba;
}

glm::ivec2 projectWorldToPixel(const Camera &cam, uint32_t w, uint32_t h,
                               const glm::dvec3 &wp) {
  const float aspect = float(w) / float(std::max(1u, h));
  const glm::mat4 vp = cameraProjection(cam, aspect) * cameraViewMatrix(cam);
  const glm::vec4 clip = vp * glm::vec4(glm::vec3(wp - cam.position), 1.f);
  expect(clip.w > 1e-4f, "Projected point behind camera");
  const glm::vec2 ndc = glm::vec2(clip) / clip.w;
  return {int(std::round((ndc.x * 0.5f + 0.5f) * float(w))),
          int(std::round((ndc.y * 0.5f + 0.5f) * float(h)))};
}

float samplePatchLuma(const std::vector<uint8_t> &rgba, uint32_t w, uint32_t h,
                      int cx, int cy, int halfRadius = 2) {
  float sum = 0.f;
  int count = 0;
  for (int dy = -halfRadius; dy <= halfRadius; ++dy) {
    for (int dx = -halfRadius; dx <= halfRadius; ++dx) {
      int px = std::clamp(cx + dx, 0, int(w) - 1);
      int py = std::clamp(cy + dy, 0, int(h) - 1);
      size_t o = (size_t(py) * size_t(w) + size_t(px)) * 4u;
      sum += srgbLuma(rgba[o], rgba[o + 1], rgba[o + 2]);
      ++count;
    }
  }
  return count > 0 ? sum / float(count) : 0.f;
}
} // namespace

int main(int argc, char **argv) try {
  const bool runValidation =
      argc > 1 && std::string_view(argv[1]) == "--validation";
  Engine engine({640, 360, false, runValidation, true});

  // Large flat ground receiver + elevated roof blocker casting shadow onto X < 0.
  Mesh groundMesh =
      makeQuad(engine, {-400.f, 0.f, 400.f}, {400.f, 0.f, 400.f},
               {400.f, 0.f, -400.f}, {-400.f, 0.f, -400.f}, {0.f, 1.f, 0.f},
               {0.78f, 0.78f, 0.78f}, 0.95f, false);
  // Roof blocker hovering at Y = 4.0 over X in [-1, 5], Z in [-4, 4].
  // With sun at azimuth=90 deg (+X), elevation=45 deg, its shadow lands at X in [-5, 1], Z in [-4, 4].
  // Camera at (-2, 12, 16) has a clear line of sight to both ptShad (-3,0,0) and ptLit (8,0,0).
  Mesh blockerMesh =
      makeQuad(engine, {-1.f, 4.f, 4.f}, {5.f, 4.f, 4.f}, {5.f, 4.f, -4.f},
               {-1.f, 4.f, -4.f}, {0.f, 1.f, 0.f}, {0.15f, 0.15f, 0.15f},
               0.9f, true);
  // Enclosed box floor pad inside a zero-skyVis DDGI probe volume at X = +20.
  Mesh indoorPadMesh =
      makeQuad(engine, {18.f, 0.05f, 2.f}, {22.f, 0.05f, 2.f},
               {22.f, 0.05f, -2.f}, {18.f, 0.05f, -2.f}, {0.f, 1.f, 0.f},
               {0.78f, 0.78f, 0.78f}, 0.95f, false);

  std::vector<Draw> shadowDraws = {{groundMesh}, {blockerMesh}};

  Environment env;
  env.bloom = false;
  env.autoExposure = false;
  env.aoEnabled = false;
  env.fogDensity = 0.f;
  env.cloudSpeed = 0.f;
  env.cloudScale = 1.f;
  env.cloudThickness = 1.f;
  env.iblIntensity = 1.f;
  env.skyAmbient = 1.f;

  Lighting dayLight;
  sunlight(dayLight, 90.f, 45.f, 4.5f, true, env.sunColor); // Sun from +X, 45 deg up
  dayLight.sky = {0.22f, 0.26f, 0.34f};
  dayLight.ground = {0.08f, 0.06f, 0.05f};
  dayLight.shadowRadius = 40.f;

  Camera cam;
  cam.position = {2.0, 14.0, 18.0};
  cam.rotation = glm::quatLookAt(
      glm::normalize(glm::vec3(2.0f, 0.0f, 0.0f) - glm::vec3(cam.position)),
      glm::vec3(0.f, 1.f, 0.f));

  const glm::dvec3 ptLit{8.0, 0.0, 0.0};     // Well outside blocker shadow
  const glm::dvec3 ptShad{-3.0, 0.0, 0.0};   // Deep inside blocker shadow (cast from X=+1,Y=4)
  // ── 1. Clear Sky (coverage = 0.0): crisp shadow contrast ──────────────────
  env.cloudCoverage = 0.0f;
  engine.setEnvironment(env);
  engine.setLighting(dayLight);
  auto clearPx = captureFrame(engine, cam, shadowDraws);
  const auto [fbW, fbH] = engine.extent();
  expect(fbW > 0 && fbH > 0, "Invalid framebuffer extent");
  const glm::ivec2 pxLit = projectWorldToPixel(cam, fbW, fbH, ptLit);
  const glm::ivec2 pxShad = projectWorldToPixel(cam, fbW, fbH, ptShad);
  const float clearLit = samplePatchLuma(clearPx, fbW, fbH, pxLit.x, pxLit.y);
  const float clearShad = samplePatchLuma(clearPx, fbW, fbH, pxShad.x, pxShad.y);
  const float clearContrast = clearLit - clearShad;
  auto pxAt = [&](const std::vector<uint8_t> &buf, glm::ivec2 p) {
    size_t o = (size_t(std::clamp(p.y, 0, int(fbH) - 1)) * fbW +
                size_t(std::clamp(p.x, 0, int(fbW) - 1))) * 4u;
    return glm::u8vec3(buf[o], buf[o + 1], buf[o + 2]);
  };
  auto rgbLit = pxAt(clearPx, pxLit), rgbShad = pxAt(clearPx, pxShad);
  printf("[1] Clear sky (cov=0.0):    lit=%.1f (%u,%u,%u @ %d,%d) shad=%.1f (%u,%u,%u @ %d,%d) contrast=%.1f vis=%u\n",
         clearLit, rgbLit.r, rgbLit.g, rgbLit.b, pxLit.x, pxLit.y,
         clearShad, rgbShad.r, rgbShad.g, rgbShad.b, pxShad.x, pxShad.y,
         clearContrast, engine.lastFrame().visible);
  expect(clearLit > 165.f, "Clear sunlit ground too dark");
  expect(clearContrast > 45.f,
         "Clear sky must produce crisp contrast between sunlit and shadowed zones");

  // ── 2. Overcast Day (coverage = 1.0): shadowless, bright outdoors, dark indoors ──
  env.cloudCoverage = 1.0f;
  engine.setEnvironment(env);
  engine.setLighting(dayLight);
  auto overcastPx = captureFrame(engine, cam, shadowDraws);
  const float ovLit = samplePatchLuma(overcastPx, fbW, fbH, pxLit.x, pxLit.y);
  const float ovShad = samplePatchLuma(overcastPx, fbW, fbH, pxShad.x, pxShad.y);
  const float ovContrast = std::abs(ovLit - ovShad);
  printf("[2] Overcast day (cov=1.0): lit=%.1f shad=%.1f |diff|=%.1f\n",
         ovLit, ovShad, ovContrast);
  expect(ovContrast < 6.0f,
         "Overcast day (coverage=1.0) must eliminate sharp direct sun shadows");
  expect(ovLit > 140.f && ovShad > 140.f && ovShad > clearShad + 25.f,
         "Overcast open ground must stay bright via overcast sky diffusion");

  // Closed-room DDGI skyVis = 0 check under overcast daylight:
  // Center the volume around indoorPadMesh (Y=0.05) so insideWeight == 1.0.
  ProbeVolumeData darkBox;
  darkBox.enabled = true;
  darkBox.center = {20.0, 0.05, 0.0};
  darkBox.size = {8.0f, 8.0f, 8.0f};
  darkBox.dims = {4, 4, 4};
  darkBox.bounceStrength = 1.0f;
  darkBox.texels.assign(size_t(4 * 4 * 4), glm::vec4(0.f, 0.f, 0.f, 0.f)); // skyVis = 0
  engine.setProbeVolume(darkBox);

  Camera indoorCam;
  indoorCam.position = {20.0, 3.0, 0.01};
  indoorCam.rotation = glm::quatLookAt(
      glm::normalize(glm::vec3(0.f, -1.f, -0.003f)), glm::vec3(0.f, 1.f, 0.f));
  std::vector<Draw> indoorDraws = {{indoorPadMesh}};
  auto indoorPx = captureFrame(engine, indoorCam, indoorDraws);
  const float indoorLum =
      samplePatchLuma(indoorPx, fbW, fbH, int(fbW / 2), int(fbH / 2), 4);
  printf("    Overcast closed room (skyVis=0): lum=%.1f\n", indoorLum);
  expect(indoorLum < 12.f,
         "Closed room (DDGI skyVis=0) must remain dark under overcast daylight");
  engine.clearProbeVolume();

  // ── 3. Overcast Night (coverage = 1.0, elevation = -15 deg): dark ─────────
  Environment nightEnv = env;
  nightEnv.cloudCoverage = 1.0f;
  nightEnv.skyColor = {0.01f, 0.015f, 0.03f};
  nightEnv.zenithColor = {0.005f, 0.008f, 0.018f};
  nightEnv.horizonColor = {0.02f, 0.028f, 0.045f};
  nightEnv.groundColor = {0.01f, 0.01f, 0.012f};
  Lighting nightLight;
  // Even if sun strength were left non-zero while elevation < 0, clouds must not glow!
  sunlight(nightLight, 90.f, -15.f, 4.5f, false, nightEnv.sunColor);
  nightLight.sky = {0.02f, 0.025f, 0.04f};
  nightLight.ground = {0.01f, 0.01f, 0.012f};
  engine.setEnvironment(nightEnv);
  engine.setLighting(nightLight);
  auto nightPx = captureFrame(engine, cam, shadowDraws);
  const float nightLum = samplePatchLuma(nightPx, fbW, fbH, pxLit.x, pxLit.y);
  printf("[3] Overcast night (cov=1.0, el=-15): openGround=%.1f\n", nightLum);
  expect(nightLum < 25.f,
         "Overcast night (elevation=-15 deg) must remain dark (clouds must not self-glow)");

  // ── 4. Partly Cloudy (coverage = 0.55): spatial shadows + world-space lock ─
  Environment pcEnv = env;
  pcEnv.cloudCoverage = 0.55f;
  pcEnv.cloudScale = 6.0f; // Several cloud cells across a 600 m ground patch
  pcEnv.cloudSpeed = 0.0f; // Freeze wind so camera motion tests world lock cleanly
  Lighting pcLight = dayLight;
  pcLight.shadowRadius = 0.f; // No geometry blocker; isolate pure cloud shadows
  engine.setEnvironment(pcEnv);
  engine.setLighting(pcLight);

  std::vector<Draw> openGroundDraws = {{groundMesh}};
  // Downward-looking camera to inspect a wide swath of ground for cloud shadows.
  Camera topCam;
  topCam.position = {0.0, 260.0, 0.0};
  topCam.rotation = glm::quatLookAt(glm::vec3(0.f, -1.f, 0.f),
                                    glm::vec3(0.f, 0.f, -1.f));
  auto pcPx = captureFrame(engine, topCam, openGroundDraws);
  float minCloudLum = 255.f, maxCloudLum = 0.f;
  glm::dvec3 bestShadowWorld{0.0};
  glm::dvec3 bestSunlitWorld{0.0};
  for (int gx = -6; gx <= 6; ++gx) {
    for (int gz = -4; gz <= 4; ++gz) {
      glm::dvec3 wp{double(gx) * 28.0, 0.0, double(gz) * 28.0};
      glm::ivec2 px = projectWorldToPixel(topCam, fbW, fbH, wp);
      if (px.x < 8 || px.x >= int(fbW) - 8 || px.y < 8 || px.y >= int(fbH) - 8)
        continue;
      float lv = samplePatchLuma(pcPx, fbW, fbH, px.x, px.y, 1);
      if (lv < minCloudLum) {
        minCloudLum = lv;
        bestShadowWorld = wp;
      }
      if (lv > maxCloudLum) {
        maxCloudLum = lv;
        bestSunlitWorld = wp;
      }
    }
  }
  const float spatialRange = maxCloudLum - minCloudLum;
  printf("[4] Partly cloudy (cov=0.55): minLum=%.1f maxLum=%.1f spread=%.1f\n",
         minCloudLum, maxCloudLum, spatialRange);
  expect(spatialRange > 25.f,
         "Partly cloudy sky (cov=0.55) must cast visible spatial cloud shadows on ground");

  // World-space lock check: view the exact same shadowed & sunlit world points
  // from two symmetric cameras separated by 120 m in XZ (identical view angle/distance!).
  auto testWorldLock = [&](const char *label, const glm::dvec3 &wp) {
    const glm::dvec3 offset{60.0, 0.0, -40.0};
    Camera camA = topCam;
    camA.position = {wp.x - offset.x, 180.0, wp.z - offset.z};
    Camera camB = topCam;
    camB.position = {wp.x + offset.x, 180.0, wp.z + offset.z};
    auto pxA = captureFrame(engine, camA, openGroundDraws);
    auto pxB = captureFrame(engine, camB, openGroundDraws);
    const glm::ivec2 pA = projectWorldToPixel(camA, fbW, fbH, wp);
    const glm::ivec2 pB = projectWorldToPixel(camB, fbW, fbH, wp);
    const float lA = samplePatchLuma(pxA, fbW, fbH, pA.x, pA.y, 1);
    const float lB = samplePatchLuma(pxB, fbW, fbH, pB.x, pB.y, 1);
    printf("    World-lock (%s @ %.0f,%.0f): camA=%.1f camB=%.1f |diff|=%.2f\n",
           label, wp.x, wp.z, lA, lB, std::abs(lA - lB));
    expect(std::abs(lA - lB) < 3.0f,
           "Cloud shadow shifted when camera moved (not locked to world coordinates!)");
    return 0.5f * (lA + lB);
  };
  const float lockShadow = testWorldLock("cloudShadow", bestShadowWorld);
  const float lockSunlit = testWorldLock("sunlitGap", bestSunlitWorld);
  expect(lockSunlit - lockShadow > 20.f,
         "World-locked shadow and sunlit points lost contrast after camera shift");

  // Exercise RenderTarget and SplitView under validation to verify binding 9 (weatherNoise).
  if (runValidation) {
    auto rt = engine.createRenderTarget(128, 128);
    expect(bool(rt), "createRenderTarget failed");
    expect(engine.renderToTarget(rt.id, cam, shadowDraws),
           "renderToTarget with cloud shadows failed");
    CameraView views[2] = {{cam, 0, 0, fbW / 2, fbH, true},
                           {topCam, int(fbW / 2), 0, fbW / 2, fbH, true}};
    engine.renderSplit(views, openGroundDraws, true);
    engine.destroyRenderTarget(rt.id);
    printf("    RenderTarget + SplitView validation OK\n");
  }

  for (Mesh m : {groundMesh, blockerMesh, indoorPadMesh})
    engine.release(m);
  engine.waitIdle();
  puts("PASS: CloudLightingTest (clear, overcast day/indoor, overcast night, partly cloudy world-lock)");
  return 0;
} catch (const std::exception &e) {
  fprintf(stderr, "CloudLightingTest FAILED: %s\n", e.what());
  return 1;
}
