#include <Game.hpp>
#include <Water.hpp>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace {
void require(bool cond, const char *msg) {
  if (!cond)
    throw std::runtime_error(msg);
}

void testGerstnerWaves() {
  fr::WaterSurface w;
  w.size = {40.f, 40.f};
  w.waveAmplitude = 0.25f;
  w.waveLength = 6.0f;
  w.waveSpeed = 1.0f;
  w.waveSteepness = 0.5f;
  w.windDir = {1.f, 0.f};
  glm::dvec3 origin{100.0, 2.0, -50.0};

  // Determinism
  auto s1 = fr::sampleWaterHeight(w, origin, 103.2, -47.7, 1.5);
  auto s2 = fr::sampleWaterHeight(w, origin, 103.2, -47.7, 1.5);
  require(std::abs(s1.height - s2.height) < 1e-12, "Gerstner height not deterministic");
  require(glm::length(s1.normal - s2.normal) < 1e-6f, "Gerstner normal not deterministic");
  require(std::isfinite(s1.height) && std::isfinite(s1.normal.y) && s1.normal.y > 0.2f,
          "Gerstner sample invalid");

  // Analytical normal matches finite-difference derivative of displaced surface.
  const double eps = 0.02;
  auto sd = fr::sampleWaterDisplaced(w, origin, 102.5, -48.0, 2.3);
  auto sx = fr::sampleWaterDisplaced(w, origin, 102.5 + eps, -48.0, 2.3);
  auto sz = fr::sampleWaterDisplaced(w, origin, 102.5, -48.0 + eps, 2.3);
  glm::vec3 tx((1.0 * eps + (sx.displacement.x - sd.displacement.x)) / eps,
               (sx.height - sd.height) / eps,
               (sx.displacement.z - sd.displacement.z) / eps);
  glm::vec3 tz((sz.displacement.x - sd.displacement.x) / eps,
               (sz.height - sd.height) / eps,
               (1.0 * eps + (sz.displacement.z - sd.displacement.z)) / eps);
  glm::vec3 fdN = glm::normalize(glm::cross(tz, tx));
  require(glm::dot(fdN, sd.normal) > 0.995f,
          "Gerstner analytical normal disagrees with finite difference");

  // Zero amplitude -> flat water at origin.y
  w.waveAmplitude = 0.f;
  auto flat = fr::sampleWaterHeight(w, origin, 105.0, -45.0, 4.0);
  require(std::abs(flat.height - origin.y) < 1e-9, "Flat water height mismatch");
  require(flat.normal.y > 0.9999f, "Flat water normal mismatch");

  // Point-in-water bounds
  require(fr::pointInsideWater(w, origin, 119.0, -50.0), "Point inside failed");
  require(!fr::pointInsideWater(w, origin, 125.0, -50.0), "Point outside failed");

  std::puts("PASS: Gerstner waves determinism, normal accuracy, flat, bounds");
}

void testRippleGrid() {
  fr::WaterRippleGrid g(128, 32.f);
  g.recenter(0.0, 0.0);
  require(!g.active(), "Fresh ripple grid should be calm");
  g.splash(0.0, 0.0, 0.6f, 0.8f);
  require(g.active(), "Splash should activate ripple grid");
  float hCenter0 = g.sample(0.0, 0.0);
  require(hCenter0 < -0.1f && std::isfinite(hCenter0), "Splash should create dimple");

  // Propagate outward
  for (int i = 0; i < 18; ++i)
    g.step(1.f / 60.f);
  float maxRing = 0.f;
  for (double r = 0.8; r <= 4.5; r += 0.25)
    maxRing = std::max(maxRing, std::abs(g.sample(r, 0.0)));
  require(maxRing > 0.01f, "Ripple failed to propagate outward");

  // Integer-texel recenter preserves peak world position without smearing.
  double testX = 1.0, testZ = 0.5;
  g.reset({0.0, 0.0});
  g.splash(testX, testZ, 0.5f, 0.7f);
  float beforeShift = g.sample(testX, testZ);
  g.recenter(2.0, -1.0); // shifts several integer cells
  float afterShift = g.sample(testX, testZ);
  require(std::abs(afterShift - beforeShift) < 0.02f,
          "Ripple integer-cell recenter smeared world peak");

  // Damping settles without NaN
  for (int i = 0; i < 800; ++i)
    g.step(1.f / 60.f);
  for (uint32_t i = 0; i < g.resolution() * g.resolution(); ++i)
    require(std::isfinite(g.data()[i]), "NaN in ripple heightfield");
  require(std::abs(g.sample(testX, testZ)) < 0.02f, "Ripple did not damp out");

  std::puts("PASS: WaterRippleGrid splash, propagation, recenter, damping, no NaN");
}

void testBuoyancyAndLua() {
  namespace fs = std::filesystem;
  fs::path tempDir = fs::temp_directory_path() / "farreach_water_test";
  std::error_code ec;
  fs::remove_all(tempDir, ec);
  fs::create_directories(tempDir);
  fs::path scriptPath = tempDir / "water_check.lua";
  {
    std::ofstream out(scriptPath);
    out << R"LUA(
function start()
  local list = water.list()
  state.water_count = #list
  local h = water.height(0, 0)
  state.h0 = h or -999
  local hOut = water.height(500, 500)
  state.h_out_nil = (hOut == nil)
  water.splash(0, 0, 0.5, 0.9)
  if #list > 0 then
    water.set_waves(list[1], { amplitude = 0.05, length = 8.0, speed = 1.0, steepness = 0.3, wind = {1, 0} })
  end
  state.ran = true
end
function fixed_update(dt)
  local sub, depth = water.is_submerged(world.self)
  state.sub = sub
  state.depth = depth
end
)LUA";
  }

  fr::Object waterObj;
  waterObj.name = "Pond";
  waterObj.pos = {0.0, 0.0, 0.0};
  fr::WaterSurface ws;
  ws.size = {30.f, 30.f};
  ws.waveAmplitude = 0.0f; // deterministic flat buoyancy equilibrium first
  ws.buoyancy = 1.0f;
  ws.drag = 2.5f;
  fr::writeWaterSurface(waterObj, ws);

  // Submerged dynamic box (starts deep underwater at y = -3.0)
  fr::Object floatBox;
  floatBox.name = "FloatBox";
  floatBox.pos = {0.0, -3.0, 0.0};
  floatBox.body = fr::Body::Dynamic;
  floatBox.size = {1.f, 1.f, 1.f};
  floatBox.mass = 2.0f;
  floatBox.script = scriptPath;

  // Dry dynamic box far outside the water (should fall under gravity)
  fr::Object dryBox;
  dryBox.name = "DryBox";
  dryBox.pos = {40.0, 0.0, 0.0};
  dryBox.body = fr::Body::Dynamic;
  dryBox.size = {1.f, 1.f, 1.f};
  dryBox.mass = 2.0f;

  // Verify extension round-trip through ReflectionRegistry spawn/export
  fr::Game game({waterObj, floatBox, dryBox}, {},
                [](std::string m) { std::puts(("LOG: " + m).c_str()); },
                tempDir, false, tempDir);

  auto we = game.waterEntities();
  require(we.size() == 1, "Expected 1 water entity");
  entt::entity floatEnt = entt::null, dryEnt = entt::null;
  for (auto e : game.registry().view<fr::Identity>()) {
    auto &n = game.registry().get<fr::Identity>(e).name;
    if (n == "FloatBox") floatEnt = e;
    if (n == "DryBox") dryEnt = e;
  }
  require(floatEnt != entt::null && dryEnt != entt::null, "Missing test boxes");

  for (int i = 0; i < 240; ++i)
    game.tickFixed(1.f / 60.f, {});

  double floatY = game.registry().get<fr::Transform>(floatEnt).position.y;
  double dryY = game.registry().get<fr::Transform>(dryEnt).position.y;
  std::printf("Buoyancy result: floatY=%.3f dryY=%.3f\n", floatY, dryY);
  require(floatY > -0.35 && floatY < 0.35, "Buoyant box did not rise and settle near surface");
  require(dryY < -20.0, "Dry box should have fallen freely under gravity");

  fr::ReflectMap st;
  require(game.readScriptState(floatEnt, st), "Failed reading Lua script state");
  require(st["ran"].asBool(), "Lua script did not run");
  require(st["water_count"].asInt() == 1, "Lua water.list count mismatch");
  require(st["h_out_nil"].asBool(), "Lua water.height outside should be nil");
  require(st["sub"].asBool(), "Lua water.is_submerged should report true");
  require(game.waterSurface(we[0])->waveAmplitude > 0.04f &&
              game.waterSurface(we[0])->waveAmplitude < 0.06f,
          "Lua water.set_waves did not update WaterSurface");

  fs::remove_all(tempDir, ec);
  std::puts("PASS: Jolt buoyancy equilibrium, dry body unaffected, Lua water.* API");
}

void testVulkanWaterRender(bool validation) {
  fr::Engine engine({640, 360, false, validation, true});
  // Solid light-gray submerged floor at y = -1.5
  const float s = 30.f;
  const fr::Vertex floorV[] = {
      {{-s, -1.5f, -s}, {0, 1, 0}, {0.75f, 0.72f, 0.65f}},
      {{-s, -1.5f,  s}, {0, 1, 0}, {0.75f, 0.72f, 0.65f}},
      {{ s, -1.5f,  s}, {0, 1, 0}, {0.75f, 0.72f, 0.65f}},
      {{ s, -1.5f, -s}, {0, 1, 0}, {0.75f, 0.72f, 0.65f}}};
  const uint32_t floorI[] = {0, 1, 2, 0, 2, 3};
  auto floorMesh = engine.upload(floorV, floorI);

  fr::Camera cam;
  cam.position = {0.0, 4.0, 9.0};
  cam.rotation = glm::angleAxis(glm::radians(-24.f), glm::vec3(1, 0, 0));
  fr::Lighting sun;
  sun.toSun = glm::normalize(glm::vec3(0.45f, 0.75f, 0.35f));
  sun.sun = glm::vec3(4.5f, 4.2f, 3.8f);
  sun.shadowRadius = 25.f;
  engine.setLighting(sun);
  fr::Environment env;
  env.iblIntensity = 1.0f;
  engine.setEnvironment(env);
  engine.setGrid(cam, false);

  fr::Draw draws[] = {{floorMesh, {0.0, 0.0, 0.0}}};

  // Render without water (zero cost path)
  engine.setWaters({});
  fr::Frame dryFrame;
  for (int i = 0; i < 4; ++i) {
    engine.poll();
    dryFrame = engine.render(cam, draws, true);
  }
  auto dryMem = engine.memoryStats();
  require(dryFrame.presented, "Dry frame failed to present");

  // Render with water + active ripple grid
  fr::WaterRippleGrid ripples(128, 36.f);
  ripples.recenter(0.0, 0.0);
  ripples.splash(0.0, 0.0, 0.7f, 1.2f);
  for (int i = 0; i < 6; ++i)
    ripples.step(1.f / 60.f);

  fr::WaterDraw wd{};
  wd.id = 42;
  wd.position = {0.0, 0.0, 0.0};
  wd.surface.size = {40.f, 40.f};
  wd.surface.waveAmplitude = 0.16f;
  wd.time = 1.2;
  wd.rippleHeights = ripples.data();
  wd.rippleRes = ripples.resolution();
  wd.rippleVersion = ripples.version();
  wd.rippleActive = ripples.active();
  wd.rippleCenter = ripples.center();
  wd.rippleWorldSize = ripples.worldSize();
  engine.setWaters({&wd, 1});

  fr::Frame wetFrame;
  for (int i = 0; i < 4; ++i) {
    engine.poll();
    wetFrame = engine.render(cam, draws, true);
  }
  auto wetMem = engine.memoryStats();
  require(wetFrame.presented, "Wet frame failed to present");
  int diff = std::abs(int(wetFrame.centerPixel.r) - int(dryFrame.centerPixel.r)) +
             std::abs(int(wetFrame.centerPixel.g) - int(dryFrame.centerPixel.g)) +
             std::abs(int(wetFrame.centerPixel.b) - int(dryFrame.centerPixel.b));
  std::printf("Vulkan pixel dry=(%u,%u,%u) wet=(%u,%u,%u) diff=%d | GPU dry=%.3fms wet=%.3fms | VRAM dry=%.2fMiB wet=%.2fMiB (+%.2fMiB)\n",
              dryFrame.centerPixel.r, dryFrame.centerPixel.g, dryFrame.centerPixel.b,
              wetFrame.centerPixel.r, wetFrame.centerPixel.g, wetFrame.centerPixel.b,
              diff, dryFrame.gpuMs, wetFrame.gpuMs,
              dryMem.allocated / 1048576.0, wetMem.allocated / 1048576.0,
              (double(wetMem.allocated) - double(dryMem.allocated)) / 1048576.0);
  require(diff > 12, "Water rendering did not visibly differ from dry floor");

  // Disable water again and confirm clean empty path
  engine.setWaters({});
  auto backDry = engine.render(cam, draws, true);
  require(backDry.presented, "Return-to-dry frame failed");
  engine.release(floorMesh);
  std::puts("PASS: Vulkan WaterSurface render, ripple upload, dry/wet visual diff");
}
} // namespace

int main(int argc, char **argv) try {
  bool validation = false;
  for (int i = 1; i < argc; ++i)
    if (std::string(argv[i]) == "--validation")
      validation = true;
  testGerstnerWaves();
  testRippleGrid();
  testBuoyancyAndLua();
  testVulkanWaterRender(validation);
  std::puts("ALL WATER TESTS PASSED");
  return 0;
} catch (const std::exception &e) {
  std::printf("WATER TEST FAILED: %s\n", e.what());
  return 1;
}
