#include <FarReach.hpp>
#include <Game.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace fr;

namespace {
void check(bool ok, const std::string &msg) {
  if (!ok)
    throw std::runtime_error("FAIL: " + msg);
}

std::vector<Vertex> makeBoxVerts(glm::vec3 half, glm::vec3 color) {
  std::vector<Vertex> v;
  auto face = [&](glm::vec3 n, glm::vec3 a, glm::vec3 b, glm::vec3 c,
                  glm::vec3 d) {
    v.push_back({a, n, color, {0, 0}});
    v.push_back({b, n, color, {1, 0}});
    v.push_back({c, n, color, {1, 1}});
    v.push_back({d, n, color, {0, 1}});
  };
  float x = half.x, y = half.y, z = half.z;
  face({0, 0, 1}, {-x, -y, z}, {x, -y, z}, {x, y, z}, {-x, y, z});
  face({0, 0, -1}, {x, -y, -z}, {-x, -y, -z}, {-x, y, -z}, {x, y, -z});
  face({1, 0, 0}, {x, -y, z}, {x, -y, -z}, {x, y, -z}, {x, y, z});
  face({-1, 0, 0}, {-x, -y, -z}, {-x, -y, z}, {-x, y, z}, {-x, y, -z});
  face({0, 1, 0}, {-x, y, z}, {x, y, z}, {x, y, -z}, {-x, y, -z});
  face({0, -1, 0}, {-x, -y, -z}, {x, -y, -z}, {x, -y, z}, {-x, -y, z});
  return v;
}

std::vector<uint32_t> makeBoxIndices() {
  std::vector<uint32_t> idx;
  for (uint32_t f = 0; f < 6; ++f) {
    uint32_t b = f * 4;
    idx.insert(idx.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
  }
  return idx;
}

MeshData makeSolidBox(glm::vec3 half, glm::vec3 color,
                      glm::vec3 emission = glm::vec3(0.f)) {
  MeshData md;
  md.vertices = makeBoxVerts(half, glm::vec3(1.f));
  md.indices = makeBoxIndices();
  auto mat = std::make_shared<Material>();
  mat->baseColor = color;
  mat->emission = emission;
  mat->roughness = 0.8f;
  md.material = mat;
  return md;
}

glm::u8vec4 pxAt(const std::vector<uint8_t> &rgba, uint32_t w, uint32_t x,
                 uint32_t y) {
  size_t i = (size_t(y) * w + x) * 4;
  return {rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]};
}

void testGpuCameraFeatures(bool validation) {
  Engine engine({640, 360, false, validation, true});
  Lighting light{};
  light.toSun = glm::normalize(glm::vec3(0.2f, 0.5f, 1.0f));
  light.sun = {1.8f, 1.8f, 1.8f};
  light.sky = {0.3f, 0.3f, 0.3f};
  light.ground = {0.1f, 0.1f, 0.1f};
  light.exposure = 1.0f;
  light.shadowRadius = 0.f;
  engine.setLighting(light);

  Environment env{};
  env.msaa4x = false;
  env.fxaa = false;
  env.bloom = false;
  env.toneMap = ToneMap::Linear;
  engine.setEnvironment(env);

  Mesh redCube = engine.upload(makeSolidBox({0.8f, 0.8f, 0.8f}, {1.f, 0.05f, 0.05f}, {0.8f, 0.02f, 0.02f}));
  Mesh blueCube = engine.upload(makeSolidBox({0.8f, 0.8f, 0.8f}, {0.05f, 0.1f, 1.f}, {0.02f, 0.05f, 0.8f}));
  Mesh whiteQuad = engine.upload(makeSolidBox({1.2f, 1.2f, 0.05f}, {1.f, 1.f, 1.f}, {0.9f, 0.9f, 0.9f}));

  // Warm up swapchain before querying extent().
  Camera warmup{};
  engine.render(warmup, {}, false);
  auto [ew, eh] = engine.extent();
  check(ew > 0 && eh > 0, "Swapchain extent initialized");

  // 1. True Reverse-Z Orthographic parallel size invariance
  {
    Camera ortho{};
    ortho.position = {0, 0, 0};
    ortho.rotation = glm::quat(1, 0, 0, 0);
    ortho.orthographic = true;
    ortho.orthoSize = 4.f;
    ortho.nearPlane = 0.1f;
    ortho.orthoDepth = 200.f;
    Draw draws[2]{
        {redCube, {-2.5, 0.0, -5.0}},
        {blueCube, {2.5, 0.0, -15.0}},
    };
    std::vector<uint8_t> rgba;
    engine.render(ortho, draws, true);
    engine.setCapture(&rgba);
    auto f = engine.render(ortho, draws, true);
    check(f.presented || !rgba.empty(), "Ortho capture produced image");
    uint32_t midY = eh / 2;
    int redCount = 0, blueCount = 0;
    for (uint32_t x = 0; x < ew; ++x) {
      auto c = pxAt(rgba, ew, x, midY);
      if (c.r > 150 && int(c.r) > int(c.b) * 2)
        ++redCount;
      if (c.b > 150 && int(c.b) > int(c.r) * 2)
        ++blueCount;
    }
    std::cout << "[Ortho] red width=" << redCount << " px, blue width=" << blueCount << " px\n";
    check(redCount > 40 && blueCount > 40,
          "Ortho cubes visible (got " + std::to_string(redCount) + ", " +
              std::to_string(blueCount) + ")");
    check(std::abs(redCount - blueCount) <= 2,
          "Ortho parallel invariance failed: " + std::to_string(redCount) +
              " vs " + std::to_string(blueCount));
  }

  // 2. Offscreen RenderTarget create -> render -> read -> destroy
  {
    auto rt = engine.createRenderTarget(128, 128);
    check(bool(rt), "createRenderTarget succeeded");
    check(rt.uiTextureId != 0 && engine.uiTexture(rt.uiTextureId).id == rt.uiTextureId,
          "RenderTarget registered as UI texture");
    Camera cam{};
    cam.position = {0, 0, 0};
    cam.rotation = glm::quat(1, 0, 0, 0);
    cam.verticalFov = 55.f;
    Draw draws[1]{{redCube, {0.0, 0.0, -3.5}}};
    check(engine.renderToTarget(rt.id, cam, draws), "renderToTarget succeeded");
    std::vector<uint8_t> rtPx;
    check(engine.readRenderTarget(rt.id, rtPx), "readRenderTarget succeeded");
    check(rtPx.size() == 128 * 128 * 4, "RenderTarget byte size matches");
    auto center = pxAt(rtPx, 128, 64, 64);
    std::cout << "[RenderTarget] center=(" << int(center.r) << "," << int(center.g) << ","
              << int(center.b) << ")\n";
    check(center.r > 150 && int(center.r) > int(center.b) * 2,
          "RenderTarget center is red cube");
    engine.destroyRenderTarget(rt.id);
    check(engine.uiTexture(rt.uiTextureId).id == 0,
          "Destroyed RenderTarget unregistered from UI textures");
    // Flush deferred retirement cleanly through normal frame.
    engine.render(cam, {});
    engine.render(cam, {});
  }

  // 3. Split-Screen (2 side-by-side cameras)
  {
    Camera leftCam{};
    leftCam.position = {-20, 0, 0};
    leftCam.rotation = glm::quat(1, 0, 0, 0);
    leftCam.verticalFov = 55.f;
    Camera rightCam{};
    rightCam.position = {20, 0, 0};
    rightCam.rotation = glm::quat(1, 0, 0, 0);
    rightCam.verticalFov = 55.f;
    Draw draws[2]{
        {redCube, {-20.0, 0.0, -3.5}},
        {blueCube, {20.0, 0.0, -3.5}},
    };
    CameraView views[2]{
        {leftCam, 0, 0, ew / 2, eh, true},
        {rightCam, int(ew / 2), 0, ew - ew / 2, eh, true},
    };
    std::vector<uint8_t> rgba;
    engine.setCapture(&rgba);
    engine.renderSplit(views, draws, true);
    auto leftPx = pxAt(rgba, ew, ew / 4, eh / 2);
    auto rightPx = pxAt(rgba, ew, (ew * 3) / 4, eh / 2);
    std::cout << "[SplitScreen] left=(" << int(leftPx.r) << "," << int(leftPx.b)
              << ") right=(" << int(rightPx.r) << "," << int(rightPx.b) << ")\n";
    check(leftPx.r > 150 && int(leftPx.r) > int(leftPx.b) * 2,
          "SplitScreen left shows red cube");
    check(rightPx.b > 150 && int(rightPx.b) > int(rightPx.r) * 2,
          "SplitScreen right shows blue cube");
  }

  // 4. Real FXAA 3.11 edge smoothing & flat region preservation
  {
    Camera cam{};
    cam.position = {0, 0, 0};
    cam.rotation = glm::quat(1, 0, 0, 0);
    cam.verticalFov = 55.f;
    Draw tilted[1]{
        {whiteQuad, {0.0, 0.0, -4.0},
         glm::angleAxis(glm::radians(22.f), glm::vec3(0, 0, 1))}};
    std::vector<uint8_t> noAa, withAa;
    env.fxaa = false;
    engine.setEnvironment(env);
    engine.setCapture(&noAa);
    engine.render(cam, tilted, true);

    env.fxaa = true;
    engine.setEnvironment(env);
    engine.setCapture(&withAa);
    engine.render(cam, tilted, true);

    auto flatNo = pxAt(noAa, ew, ew / 2, eh / 2);
    auto flatAa = pxAt(withAa, ew, ew / 2, eh / 2);
    int flatDiff = std::max({std::abs(int(flatNo.r) - int(flatAa.r)),
                             std::abs(int(flatNo.g) - int(flatAa.g)),
                             std::abs(int(flatNo.b) - int(flatAa.b))});
    int changedEdgePixels = 0;
    for (uint32_t y = 1; y + 1 < eh; ++y) {
      for (uint32_t x = 1; x + 1 < ew; ++x) {
        auto a = pxAt(noAa, ew, x, y);
        auto b = pxAt(withAa, ew, x, y);
        int d = std::abs(int(a.r) - int(b.r));
        if (d >= 4)
          ++changedEdgePixels;
      }
    }
    std::cout << "[FXAA] flatDiff=" << flatDiff
              << " changedEdgePixels=" << changedEdgePixels << "\n";
    check(flatDiff <= 1, "FXAA preserves flat interior");
    check(changedEdgePixels > 20,
          "FXAA actively smooths high-contrast diagonal edges");
  }

  engine.release(redCube);
  engine.release(blueCube);
  engine.release(whiteQuad);
}

void testLuaCameraFeatures() {
  namespace fs = std::filesystem;
  const fs::path tempDir = fs::temp_directory_path() / "farreach_camera_test";
  fs::create_directories(tempDir);
  const fs::path scriptPath = tempDir / "cam_test.lua";

  {
    std::ofstream out(scriptPath);
    out << R"LUA(
function start()
  -- 1. world_to_screen / screen_to_world round-trip (perspective)
  camera.ortho(false)
  camera.fov(60)
  camera.set(2.5, 3.0, 5.0, -25.0, -10.0, 0.0)
  local wx, wy, wz = 4.2, 1.7, -3.5
  local nx, ny, vis, depth = camera.world_to_screen(wx, wy, wz)
  assert(vis, "perspective point must be visible")
  local px, py, pz = camera.screen_to_world(nx, ny, depth)
  local errP = math.sqrt((px-wx)^2 + (py-wy)^2 + (pz-wz)^2)
  assert(errP < 1e-4, "persp round-trip err=" .. errP)
  story.set("err_persp", errP)

  -- 2. world_to_screen / screen_to_world round-trip (orthographic)
  camera.ortho(true, 6.0)
  local onx, ony, ovis, odepth = camera.world_to_screen(wx, wy, wz)
  assert(ovis, "ortho point must be visible")
  local opx, opy, opz, odx, ody, odz = camera.screen_to_world(onx, ony, odepth)
  local errO = math.sqrt((opx-wx)^2 + (opy-wy)^2 + (opz-wz)^2)
  assert(errO < 1e-4, "ortho round-trip err=" .. errO)
  story.set("err_ortho", errO)

  -- 3. Spline eval endpoints & shortest-arc yaw wraparound (350 -> 10)
  local pts = {
    { pos = {0, 2, 10}, yaw = 350, pitch = -5, roll = 0, fov = 60 },
    { pos = {5, 3, 5},  yaw = 10,  pitch = 5,  roll = 10, fov = 45 },
    { pos = {10, 4, 0}, yaw = 20,  pitch = 0,  roll = -5, fov = 70 },
  }
  local x0, y0, z0 = camera.spline_eval(pts, 0.0, false)
  local x1, y1, z1 = camera.spline_eval(pts, 1.0, false)
  assert(math.abs(x0 - 0) < 1e-5 and math.abs(z0 - 10) < 1e-5, "spline start")
  assert(math.abs(x1 - 10) < 1e-5 and math.abs(z1 - 0) < 1e-5, "spline end")
  local _, _, _, midYaw = camera.spline_eval(pts, 0.25, false)
  assert(math.abs(midYaw) < 15.0, "shortest-arc yaw wrap failed: " .. midYaw)
  story.set("mid_yaw", midYaw)

  -- Test spline loop wrap
  local lx0, _, lz0 = camera.spline_eval(pts, 0.0, true)
  local lx1, _, lz1 = camera.spline_eval(pts, 1.0, true)
  assert(math.abs(lx0 - lx1) < 1e-5 and math.abs(lz0 - lz1) < 1e-5, "spline loop seam")

  -- 4. Test DoF direct control
  camera.dof(12.5, 1.75)
  local f, b = camera.dof()
  assert(math.abs(f - 12.5) < 1e-3 and math.abs(b - 1.75) < 1e-3, "camera.dof")
end

function update(dt)
  local step = (story.get("step") or 0) + 1
  story.set("step", step)
  if step == 1 then
    local pts = {
      { pos = {0, 0, 0}, yaw = 0, pitch = 0, fov = 60 },
      { pos = {10, 0, 0}, yaw = 0, pitch = 0, fov = 50 },
    }
    camera.play_spline(pts, 0.5, { ease = "linear", auto_release = true })
  elseif step == 5 then
    local st = camera.spline_state()
    story.set("spline_active_mid", st.active)
    story.set("spline_t_mid", st.t)
  elseif step == 40 then
    local st = camera.spline_state()
    story.set("spline_active_end", st.active)
    -- Enable autofocus toward static wall at z=-10 (camera at 0,0,0 facing -Z)
    camera.ortho(false)
    camera.set(0, 0, 0, 0, 0, 0)
    camera.dof(50.0, 2.0)
    camera.autofocus(true, 60.0, 20.0)
  end
end
)LUA";
  }

  Object scriptObj{};
  scriptObj.name = "CamTest";
  scriptObj.script = scriptPath;
  scriptObj.enabled = true;

  Object wall{};
  wall.name = "Wall";
  wall.pos = {0.0, 0.0, -10.0};
  wall.body = Body::Static;
  wall.collider = Collider::Box;
  wall.size = {10.f, 10.f, 1.f};
  wall.enabled = true;

  Camera initCam{};
  initCam.position = {0, 0, 0};
  initCam.verticalFov = 60.f;

  std::string errors;
  Game game({scriptObj, wall}, initCam,
            [&](const std::string &m) { errors += m + "\n"; }, tempDir, false,
            tempDir);
  Actions none{};
  for (int i = 0; i < 80; ++i)
    game.tick(1.f / 60.f, none);

  if (!game.runtimeErrors().empty()) {
    for (const auto &e : game.runtimeErrors())
      std::cerr << "Lua error: " << e.message << " (line " << e.line << ")\n";
    throw std::runtime_error("Lua runtime errors occurred");
  }
  const auto &st = game.story();
  check(st.contains("err_persp") && std::get<double>(st.at("err_persp")) < 1e-4,
        "Perspective round-trip < 1e-4");
  check(st.contains("err_ortho") && std::get<double>(st.at("err_ortho")) < 1e-4,
        "Orthographic round-trip < 1e-4");
  check(st.contains("spline_active_mid") &&
            std::get<bool>(st.at("spline_active_mid")) == true,
        "Spline active mid-playback");
  check(st.contains("spline_active_end") &&
            std::get<bool>(st.at("spline_active_end")) == false,
        "Spline auto-released at end");

  const float focus = game.envState().env.dofFocus;
  std::cout << "[Lua] errPersp=" << std::get<double>(st.at("err_persp"))
            << " errOrtho=" << std::get<double>(st.at("err_ortho"))
            << " midYaw=" << std::get<double>(st.at("mid_yaw"))
            << " autofocus=" << focus << "m\n";
  check(std::abs(focus - 9.5f) < 0.8f,
        "Autofocus converged near wall surface 9.5m (got " +
            std::to_string(focus) + ")");
  fs::remove_all(tempDir);
}
} // namespace

int main(int argc, char **argv) {
  bool validation = false;
  for (int i = 1; i < argc; ++i)
    if (std::string(argv[i]) == "--validation")
      validation = true;
  try {
    testGpuCameraFeatures(validation);
    testLuaCameraFeatures();
    std::cout << "CameraFeaturesTest PASSED\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
}
