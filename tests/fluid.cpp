#include <Fluid.hpp>
#include <Game.hpp>
#include <Water.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace {
void require(bool cond, const char *msg) {
  if (!cond)
    throw std::runtime_error(msg);
}

void testPbfStabilityAndSpecies() {
  // 1. Gravity, floor rest, and parallel Jobs path (>= 256 particles).
  fr::FluidSystem sys(2048);
  sys.setFloorY(0.0, true);
  fr::FluidSpawnOptions opts;
  opts.count = 320;
  opts.radius = 0.065f;
  opts.density = 1000.f;
  opts.viscosity = 0.1f;
  opts.lifetime = 15.f;
  opts.spread = 15.f;
  uint32_t spawned = sys.spawn({0.0, 2.0, 0.0}, {0.f, 0.f, 0.f}, opts);
  require(spawned == 320, "Failed to spawn 320 particles");
  for (int i = 0; i < 120; ++i)
    sys.step(1.f / 60.f, {});
  require(sys.activeCount() == 320, "Particles expired unexpectedly");
  double meanY = 0.0, minY = 1e9, maxY = -1e9;
  for (const auto &p : sys.particles()) {
    require(std::isfinite(p.pos.x) && std::isfinite(p.pos.y) &&
                std::isfinite(p.pos.z),
            "NaN/Inf in PBF position");
    require(std::isfinite(p.vel.x) && std::isfinite(p.vel.y) &&
                std::isfinite(p.vel.z),
            "NaN/Inf in PBF velocity");
    double wy = sys.anchor().y + double(p.pos.y);
    require(wy >= -0.01, "Particle tunneled below analytic floor");
    meanY += wy;
    minY = std::min(minY, wy);
    maxY = std::max(maxY, wy);
  }
  meanY /= double(sys.activeCount());
  std::printf("PBF rest: count=%u minY=%.3f meanY=%.3f maxY=%.3f stepMs=%.3f\n",
              sys.activeCount(), minY, meanY, maxY, sys.stats().stepMs);
  require(meanY > 0.04 && meanY < 1.0, "Particles did not settle on floor");

  // 2. Multi-species density layering inside a small basin (light oil rises above heavy syrup).
  fr::FluidSystem multi(1024);
  multi.setFloorY(0.0, true);
  fr::FluidCallbacks boxCb;
  boxCb.collideSphere = [](glm::dvec3 c, float r) -> fr::FluidWorldCollision {
    fr::FluidWorldCollision col;
    constexpr double half = 0.42;
    glm::dvec3 p = c;
    glm::vec3 n(0.f);
    if (p.x - r < -half) { p.x = -half + r; n += glm::vec3(1, 0, 0); col.hit = true; }
    if (p.x + r >  half) { p.x =  half - r; n += glm::vec3(-1, 0, 0); col.hit = true; }
    if (p.z - r < -half) { p.z = -half + r; n += glm::vec3(0, 0, 1); col.hit = true; }
    if (p.z + r >  half) { p.z =  half - r; n += glm::vec3(0, 0, -1); col.hit = true; }
    if (col.hit) {
      col.pushPos = p;
      col.normal = glm::normalize(n);
    }
    return col;
  };
  fr::FluidSpawnOptions heavyOpts;
  heavyOpts.count = 160;
  heavyOpts.radius = 0.08f;
  heavyOpts.density = 2200.f;
  heavyOpts.viscosity = 0.06f;
  heavyOpts.lifetime = 20.f;
  heavyOpts.spread = 20.f;
  heavyOpts.owner = 1;
  multi.spawn({0.0, 0.55, 0.0}, {0.f, -0.4f, 0.f}, heavyOpts);

  fr::FluidSpawnOptions lightOpts = heavyOpts;
  lightOpts.density = 450.f;
  lightOpts.owner = 2;
  // Intentionally spawn light oil LOWER than heavy liquid so buoyancy must invert them!
  multi.spawn({0.0, 0.12, 0.0}, {0.f, 0.4f, 0.f}, lightOpts);

  for (int i = 0; i < 200; ++i)
    multi.step(1.f / 60.f, {}, boxCb);

  double lightY = 0.0, heavyY = 0.0;
  int lc = 0, hc = 0;
  for (const auto &p : multi.particles()) {
    double wy = multi.anchor().y + double(p.pos.y);
    if (p.owner == 2) {
      lightY += wy;
      ++lc;
    } else if (p.owner == 1) {
      heavyY += wy;
      ++hc;
    }
  }
  require(lc == 160 && hc == 160, "Multi-species particles missing");
  lightY /= lc;
  heavyY /= hc;
  std::printf("Multi-species layering: lightY=%.3f heavyY=%.3f (delta=%.3f)\n",
              lightY, heavyY, lightY - heavyY);
  require(lightY > heavyY + 0.03,
          "Light fluid did not float above heavy fluid");

  // 3. Viscosity delta (low viscosity spreads/moves more than high viscosity).
  auto measureSpread = [](float visc) {
    fr::FluidSystem s(512);
    s.setFloorY(0.0, true);
    fr::FluidSpawnOptions o;
    o.count = 100;
    o.radius = 0.07f;
    o.density = 1000.f;
    o.viscosity = visc;
    o.spread = 35.f;
    o.lifetime = 10.f;
    s.spawn({0.0, 1.0, 0.0}, {4.0f, 0.f, 0.f}, o);
    for (int i = 0; i < 60; ++i)
      s.step(1.f / 60.f, {});
    double sumAbsSpeed = 0.0;
    for (const auto &p : s.particles())
      sumAbsSpeed += glm::length(p.vel);
    return sumAbsSpeed / s.activeCount();
  };
  double spdWatery = measureSpread(0.02f);
  double spdHoney = measureSpread(0.95f);
  std::printf("Viscosity mean speed: watery=%.3f honey=%.3f\n", spdWatery,
              spdHoney);
  require(spdWatery > spdHoney + 0.1,
          "Higher viscosity did not damp particle motion");

  std::puts("PASS: PBF stability, multi-species buoyancy layering, viscosity delta, Jobs path");
}

void testJetContinuity() {
  // Compare identical outlets at different solver and sampling rates.
  // Reference solution for dv/dt = g - k v, from a horizontal nozzle.
  for (int hz : {30, 60, 120}) {
    for (int rate : {90, 225}) {
      fr::FluidSystem fs(256);
      fr::FluidEmitterFeed feed{};
      feed.id = 7;
      auto &jet = feed.emitter;
      jet.speed = 3.2f;
      jet.radius = 0.014f;
      jet.particleRadius = 0.03f;
      jet.spread = 0.f;
      jet.viscosity = 0.f;
      jet.rate = float(rate);
      jet.direction = {1, 0, 0};
      for (int tick = 0; tick < hz * 2 / 5; ++tick)
        fs.step(1.f / float(hz), {&feed, 1});
      require(fs.activeCount() == rate * 2 / 5, "Emission count depends on tick rate");
      auto gpu = fs.buildInstances({});
      double volume = 0, maxError = 0;
      constexpr double drag = 0.08;
      for (size_t i = 0; i < gpu.size(); ++i) {
        const auto &p = fs.particles()[i];
        const double age = 0.4 - double(i + 1) / rate;
        const double t = -std::expm1(-drag * age) / drag;
        glm::dvec3 expected(jet.speed * t, -9.81 * (age - t) / drag, 0.);
        maxError = std::max(maxError, glm::length(glm::dvec3(p.pos) - expected));
        volume += p.restVolume;
        const double r = gpu[i].posRadius.w;
        const double flux = r * r * glm::length(p.vel);
        require(std::abs(flux / (jet.radius * jet.radius * jet.speed) - 1.) < 0.002,
                "Falling jet did not conserve cross-sectional flux");
      }
      const double reference = 3.141592653589793 * jet.radius * jet.radius * jet.speed * 0.4;
      std::printf("Jet %d Hz, %d/s: %.3f mL, trajectory error %.3f mm\n",
                  hz, rate, volume * 1e6, maxError * 1000.);
      require(std::abs(volume / reference - 1.) < 0.001, "Jet volume depends on sample rate");
      require(maxError < 0.003, "Ballistic trajectory drifted by more than 3 mm");
    }
  }
}

void testMovingOutletAndBuoyancy() {
  fr::FluidSystem fs(256);
  fr::FluidEmitterFeed nozzle{};
  nozzle.id = 73;
  nozzle.emitter.rate = 120.f;
  nozzle.emitter.speed = 3.f;
  nozzle.emitter.spread = 0.f;
  nozzle.emitter.viscosity = 0.f;
  nozzle.emitter.direction = {1, 0, 0};
  nozzle.emitter.radius = 0.012f;
  for (int i = 0; i < 12; ++i) {
    nozzle.worldPos.z = 2.0 * i / 60.0;
    fs.step(1.f / 60.f, {&nozzle, 1});
  }
  // Starting with tick two the outlet has an observed transverse speed.
  require(fs.activeCount() == 24, "Moving outlet lost samples");
  double maxLag = 0;
  for (const auto &p : fs.particles().subspan(2)) {
    const auto world = fs.anchor() + glm::dvec3(p.pos);
    maxLag = std::max(maxLag, std::abs(world.z - nozzle.worldPos.z));
  }
  require(maxLag < 0.006, "Moving outlet left a gap in its wake");

  auto immersedSpeed = [](float density) {
    fr::FluidSystem liquid(16);
    fr::FluidSpawnOptions opts;
    opts.density = density;
    opts.dyeStrength = 0;
    opts.splashStrength = 0;
    liquid.spawn({0., -3., 0.}, {}, opts);
    fr::FluidCallbacks water;
    water.queryWater = [](double, double) { return fr::FluidWaterQuery{true, 1, 0.0}; };
    for (int i = 0; i < 60; ++i)
      liquid.step(1.f / 60.f, {}, water);
    return liquid.particles().front().vel.y;
  };
  const float light = immersedSpeed(800.f);
  const float neutral = immersedSpeed(1000.f);
  const float heavy = immersedSpeed(1250.f);
  std::printf("Outlet lag %.3f mm, submerged velocities %.3f / %.3f / %.3f m/s\n",
              maxLag * 1000., light, neutral, heavy);
  require(light > 0.1f && std::abs(neutral) < 0.02f && heavy < -0.1f,
          "Incorrect buoyancy for fully submerged parcels");
}

void testStreamImpacts() {
  fr::FluidSystem fs(512);
  fr::FluidEmitterFeed jet{};
  jet.id = 1;
  jet.worldPos = {0.0, 1.0, 0.0};
  jet.emitter.direction = {1.f, 0.22f, 0.f};
  jet.emitter.speed = 3.35f;
  jet.emitter.rate = 260.f;
  jet.emitter.radius = 0.025f;
  jet.emitter.particleRadius = 0.082f;
  jet.emitter.spread = 2.5f;
  int hits = 0, onTarget = 0, stains = 0;
  fr::FluidCallbacks cb;
  cb.queryWater = [](double, double) { return fr::FluidWaterQuery{true, 1, 0.0}; };
  cb.splashWater = [&](uint64_t, double x, double z, float strength, float) {
    ++hits;
    if (strength > 0 && x > 1.1 && x < 2.2 && std::abs(z) < 0.35)
      ++onTarget;
  };
  cb.addWaterDye = [&](uint64_t, double, double, glm::vec3, float strength, float) {
    if (strength > 0)
      ++stains;
  };
  for (int i = 0; i < 60; ++i)
    fs.step(1.f / 60.f, {&jet, 1}, cb);
  std::printf("Stream impacts: %d/%d on target, %d dye deposits\n", onTarget, hits, stains);
  require(hits > 80 && onTarget > hits * 0.8 && stains >= hits,
          "Dense stream dispersed or failed to inject ripples and dye");
}

void testWaterDyeGrid() {
  fr::WaterDyeGrid dye(128, 20.f);
  dye.configure({0.0, 0.0}, 20.f);
  require(!dye.allocated() && !dye.active() && dye.byteSize() == 0,
          "Fresh WaterDyeGrid must be lazy (0 bytes allocated)");

  // Yellow + Blue -> Green pigment mixing!
  dye.addDye(0.0, 0.0, {1.0f, 0.92f, 0.05f}, 0.7f, 1.2f);
  require(dye.allocated() && dye.active() && dye.byteSize() > 0,
          "addDye should lazily allocate grid");
  dye.addDye(0.0, 0.0, {0.05f, 0.25f, 1.0f}, 0.7f, 1.2f);
  glm::vec4 mix = dye.sample(0.0, 0.0);
  require(mix.a > 0.3f, "Mixed dye alpha should be strong");
  glm::vec3 rgb = glm::vec3(mix) / mix.a;
  std::printf("Dye mix yellow+blue -> rgb=(%.3f, %.3f, %.3f) a=%.3f\n", rgb.r,
              rgb.g, rgb.b, mix.a);
  require(rgb.g > rgb.r * 1.2f && rgb.g > rgb.b * 1.2f,
          "Yellow + Blue dye mix should turn visibly green");

  // Diffusion spreads outward and advection shifts along flow velocity.
  float farBefore = dye.sample(2.5, 0.0).a;
  float peakBefore = dye.sample(0.0, 0.0).a;
  for (int i = 0; i < 60; ++i)
    dye.step(1.f / 60.f, {2.5f, 0.f}, 0.05f);
  float farAfter = dye.sample(2.5, 0.0).a;
  float peakAfter = dye.sample(0.0, 0.0).a;
  std::printf("Dye advection/decay: peak %.3f->%.3f, downstream(2.5m) %.3f->%.3f\n",
              peakBefore, peakAfter, farBefore, farAfter);
  require(farAfter > farBefore + 0.05f, "Dye did not advect/diffuse downstream");
  require(peakAfter < peakBefore, "Dye did not dilute/decay over time");

  // With no current, a central pulse should curl, conserve concentration
  // away from boundaries, and stay bounded even at a sharp front.
  fr::WaterDyeGrid pulse(192, 8.f);
  pulse.addDye(0, 0, {1.f, 0.8f, 0.1f}, 1.f, 0.55f);
  auto total = [&] {
    double sum = 0.;
    for (unsigned i = 0; i < 192 * 192; ++i) {
      float a = pulse.data()[i].a;
      require(a >= 0.f && a <= 1.f, "Unbounded dye concentration");
      sum += a;
    }
    return sum;
  };
  const double initial = total();
  for (int i = 0; i < 120; ++i)
    pulse.step(1.f / 60.f, {}, 0.f);
  double cx = 0., cz = 0.;
  for (int i = 0; i < 192 * 192; ++i) {
    cx += (i % 192) * pulse.data()[i].a;
    cz += (i / 192) * pulse.data()[i].a;
  }
  cx /= initial;
  cz /= initial;
  double moment = 0.;
  for (int i = 0; i < 192 * 192; ++i) {
    double x = i % 192 - cx, z = i / 192 - cz;
    moment += (x*x + z*z) * pulse.data()[i].a;
  }
  double rms = std::sqrt(moment / initial) * 8. / 192.;
  std::printf("Dye pulse: retained %.6f, RMS radius %.3f m\n", total()/initial, rms);
  require(std::abs(total()/initial - 1.) < 0.0001, "Closed dye pulse lost mass");
  require(rms > 0.33, "Dye stayed concentrated around its centroid");

  // Clear resets active state cleanly.
  dye.clear();
  require(!dye.active() && dye.sample(2.5, 0.0).a == 0.f,
          "clear() failed to clear dye grid");
  std::puts("PASS: WaterDyeGrid lazy alloc, yellow+blue->green mix, advection, diffusion, decay, clear");
}

void testJoltCollisionAndLua() {
  namespace fs = std::filesystem;
  fs::path tempDir = fs::temp_directory_path() / "farreach_fluid_test";
  std::error_code ec;
  fs::remove_all(tempDir, ec);
  fs::create_directories(tempDir);
  fs::path scriptPath = tempDir / "fluid_check.lua";
  {
    std::ofstream out(scriptPath);
    out << R"LUA(
function start()
  local ws = water.list()
  if #ws > 0 then
    water.add_dye(ws[1], 0, 0, 1.0, 0.9, 0.05, 0.8, 1.2)
    water.add_dye(ws[1], 0, 0, 0.05, 0.25, 1.0, 0.8, 1.2)
  end
  fluid.emitter(world.self, {
    enabled = true,
    rate = 90,
    speed = 3.0,
    spread = 8,
    particle_radius = 0.07,
    density = 1000,
    viscosity = 0.08,
    color = {1.0, 0.55, 0.1},
    direction = {1, -0.3, 0},
    mode = "stream",
    dye_strength = 0.8,
    splash_strength = 0.8
  })
  local b = fluid.burst(world.self, 20)
  local sp = fluid.spawn(0, 2.0, 0, 0, -2.0, 0, { count = 15, color = {0.1, 0.7, 1.0} })
  state.bursted = b
  state.spawned = sp
  state.ran = true
end
function fixed_update(dt)
  local st = fluid.stats()
  state.count = st.count
  state.emitters = st.emitters
end
)LUA";
  }

  // Verify ReflectionRegistry auto-discovered FluidEmitter.
  fr::registerEngineExtensionComponents();
  require(fr::ReflectionRegistry::instance().findComponent("FluidEmitter") !=
              nullptr,
          "FluidEmitter not registered in ReflectionRegistry");

  fr::Object floorObj;
  floorObj.name = "Floor";
  floorObj.pos = {0.0, -0.5, 0.0};
  floorObj.body = fr::Body::Static;
  floorObj.size = {20.f, 1.f, 20.f};

  fr::Object wallObj;
  wallObj.name = "Wall";
  wallObj.pos = {1.5, 5.0, 0.0};
  wallObj.body = fr::Body::Static;
  wallObj.size = {1.f, 12.f, 20.f};

  fr::Object waterObj;
  waterObj.name = "Pool";
  waterObj.pos = {0.0, -0.2, 0.0};
  fr::WaterSurface ws;
  ws.size = {16.f, 16.f};
  ws.waveAmplitude = 0.0f;
  fr::writeWaterSurface(waterObj, ws);

  fr::Object emitterObj;
  emitterObj.name = "Nozzle";
  emitterObj.pos = {-1.0, 1.5, 0.0};
  emitterObj.script = scriptPath;
  fr::FluidEmitter fe;
  fe.color = {0.95f, 0.65f, 0.1f};
  fr::writeFluidEmitter(emitterObj, fe);

  fr::Game game({floorObj, wallObj, waterObj, emitterObj}, {},
                [](std::string m) { std::puts(("LOG: " + m).c_str()); },
                tempDir, false, tempDir);

  entt::entity nozzleEnt = entt::null;
  for (auto e : game.registry().view<fr::Identity>()) {
    if (game.registry().get<fr::Identity>(e).name == "Nozzle")
      nozzleEnt = e;
  }
  require(nozzleEnt != entt::null, "Missing Nozzle entity");

  for (int i = 0; i < 90; ++i)
    game.tickFixed(1.f / 60.f, {});

  fr::ReflectMap st;
  require(game.readScriptState(nozzleEnt, st), "Failed reading Lua state");
  require(st["ran"].asBool(), "Lua fluid script did not run");
  require(st["bursted"].asInt() == 20, "fluid.burst count mismatch");
  require(st["spawned"].asInt() == 15, "fluid.spawn count mismatch");
  require(st["count"].asInt() > 10, "Expected live particles during simulation");

  // Confirm Jolt static wall/floor prevents particles from tunneling past wall x >= 1.0 or floor y <= 0.
  auto positions = game.fluidWorldPositions();
  require(!positions.empty(), "Expected live fluid particle positions");
  double minPy = 1e9, maxPx = -1e9;
  glm::dvec3 worst{};
  for (const auto &wp : positions) {
    minPy = std::min(minPy, wp.y);
    if (wp.x > maxPx) { maxPx = wp.x; worst = wp; }
  }
  std::printf("Jolt collision bounds: count=%zu minY=%.3f maxX=%.3f worst=(%.3f,%.3f,%.3f) (floor=0.0 wall=1.0)\n",
              positions.size(), minPy, maxPx, worst.x, worst.y, worst.z);
  for (const auto &wp : positions) {
    require(wp.y >= -0.05, "Fluid particle tunneled through Jolt static floor");
    require(wp.x <= 1.05, "Fluid particle tunneled through Jolt static wall");
  }

  // Test clear API
  game.clearFluid(nozzleEnt);
  game.clearAllFluids();
  require(game.fluidCount() == 0, "clearAllFluids did not empty pool");

  // Confirm FluidEmitter round-trip via exportObject
  fr::Object exported = fr::exportObject(game.registry(), nozzleEnt);
  fr::FluidEmitter feBack{};
  require(fr::readFluidEmitter(exported, feBack),
          "FluidEmitter exportObject round-trip failed");
  require(feBack.rate == 90.f, "FluidEmitter Lua rate change did not round-trip");

  fs::remove_all(tempDir, ec);
  std::puts("PASS: Jolt static floor/wall collisions, Lua fluid.* & water.* dye API, ReflectionRegistry round-trip");
}

void testVulkanFluidAndDyeRender(bool validation, const std::string &shotDir) {
  fr::Engine engine({800, 450, false, validation, true});
  // Light ceramic pool basin floor at y = -1.2
  const float s = 20.f;
  const fr::Vertex floorV[] = {
      {{-s, -1.2f, -s}, {0, 1, 0}, {0.78f, 0.78f, 0.74f}},
      {{-s, -1.2f,  s}, {0, 1, 0}, {0.78f, 0.78f, 0.74f}},
      {{ s, -1.2f,  s}, {0, 1, 0}, {0.78f, 0.78f, 0.74f}},
      {{ s, -1.2f, -s}, {0, 1, 0}, {0.78f, 0.78f, 0.74f}}};
  const uint32_t floorI[] = {0, 1, 2, 0, 2, 3};
  auto floorMesh = engine.upload(floorV, floorI);

  fr::Camera cam;
  cam.position = {0.0, 2.8, 6.2};
  cam.rotation = glm::angleAxis(glm::radians(-24.f), glm::vec3(1, 0, 0));
  fr::Lighting sun;
  sun.toSun = glm::normalize(glm::vec3(0.45f, 0.72f, 0.38f));
  sun.sun = glm::vec3(4.8f, 4.4f, 3.9f);
  sun.shadowRadius = 20.f;
  engine.setLighting(sun);
  fr::Environment env;
  env.iblIntensity = 1.0f;
  engine.setEnvironment(env);
  engine.setGrid(cam, false);
  fr::Draw draws[] = {{floorMesh, {0.0, 0.0, 0.0}}};

  // Baseline: clean water (no fluid, no dye)
  fr::WaterDraw wd{};
  wd.id = 77;
  wd.position = {0.0, 0.0, 0.0};
  wd.surface.size = {24.f, 24.f};
  wd.surface.waveAmplitude = 0.08f;
  wd.time = 1.0;
  engine.setWaters({&wd, 1});
  engine.setFluids({});
  // Skip pipeline warm-up and delayed timestamps from the previous pass.
  auto measure = [&] {
    fr::Frame frame;
    std::vector<double> samples;
    for (int i = 0; i < 13; ++i) {
      engine.poll();
      frame = engine.render(cam, draws, true);
      if (i >= 4)
        samples.push_back(frame.gpuMs);
    }
    std::sort(samples.begin(), samples.end());
    frame.gpuMs = samples[samples.size() / 2];
    return frame;
  };
  auto baseFrame = measure();
  auto baseMem = engine.memoryStats();
  require(baseFrame.presented, "Baseline frame failed to present");

  // Active: dye mixing (yellow + blue -> green) + 2 arcing PBF streams
  fr::WaterDyeGrid dye(128, 24.f);
  dye.configure({0.0, 0.0}, 24.f);
  dye.addDye(-0.6, 0.0, {1.0f, 0.88f, 0.05f}, 0.85f, 1.5f);
  dye.addDye( 0.6, 0.0, {0.05f, 0.35f, 1.0f}, 0.85f, 1.5f);
  dye.addDye( 0.0, 0.0, {1.0f, 0.88f, 0.05f}, 0.75f, 1.3f);
  dye.addDye( 0.0, 0.0, {0.05f, 0.35f, 1.0f}, 0.75f, 1.3f);
  wd.dyeRgba = dye.data();
  wd.dyeRes = dye.resolution();
  wd.dyeVersion = dye.version();
  wd.dyeActive = dye.active();
  wd.dyeCenter = dye.center();
  wd.dyeWorldSize = dye.worldSize();

  fr::FluidSystem fs(1024);
  fr::FluidEmitterFeed e1{};
  e1.id = 1;
  e1.worldPos = {-2.2, 2.0, 0.0};
  e1.emitter.color = {1.0f, 0.72f, 0.08f};
  e1.emitter.direction = {1.0f, 0.3f, 0.0f};
  e1.emitter.speed = 4.2f;
  e1.emitter.rate = 180.f;
  e1.emitter.particleRadius = 0.075f;
  fr::FluidEmitterFeed e2{};
  e2.id = 2;
  e2.worldPos = {2.2, 2.0, 0.0};
  e2.emitter.color = {0.08f, 0.62f, 1.0f};
  e2.emitter.direction = {-1.0f, 0.3f, 0.0f};
  e2.emitter.speed = 4.2f;
  e2.emitter.rate = 180.f;
  e2.emitter.particleRadius = 0.075f;
  fr::FluidEmitterFeed feeds[2] = {e1, e2};
  for (int i = 0; i < 65; ++i)
    fs.step(1.f / 60.f, feeds, {});

  engine.setWaters({&wd, 1});
  engine.setFluids(fs.buildInstances(cam.position));
  auto fluidFrame = measure();
  auto fluidMem = engine.memoryStats();
  require(fluidFrame.presented, "Fluid frame failed to present");

  int diff = std::abs(int(fluidFrame.centerPixel.r) - int(baseFrame.centerPixel.r)) +
             std::abs(int(fluidFrame.centerPixel.g) - int(baseFrame.centerPixel.g)) +
             std::abs(int(fluidFrame.centerPixel.b) - int(baseFrame.centerPixel.b));
  std::printf("Vulkan pixel base=(%u,%u,%u) fluid+dye=(%u,%u,%u) diff=%d | particles=%u | GPU median base=%.3fms fluid=%.3fms | VRAM base=%.2fMiB fluid=%.2fMiB (+%.2fMiB)\n",
              baseFrame.centerPixel.r, baseFrame.centerPixel.g, baseFrame.centerPixel.b,
              fluidFrame.centerPixel.r, fluidFrame.centerPixel.g, fluidFrame.centerPixel.b,
              diff, fs.activeCount(), baseFrame.gpuMs, fluidFrame.gpuMs,
              baseMem.allocated / 1048576.0, fluidMem.allocated / 1048576.0,
              (double(fluidMem.allocated) - double(baseMem.allocated)) / 1048576.0);
  require(diff > 15, "Fluid + dye rendering did not visibly differ from clean pool");

  engine.setFluids({});
  engine.setWaters({});
  auto cleanFrame = engine.render(cam, draws, true);
  require(cleanFrame.presented, "Return-to-empty frame failed");
  // A dry solid floor exercises the Jolt contact path independently of WaterSurface.
  fr::Object floor;
  floor.name = "Ceramic";
  floor.body = fr::Body::Static;
  floor.pos = {0.0, -0.5, 0.0};
  floor.size = {20.f, 1.f, 20.f};
  fr::Object source;
  source.name = "Jet";
  source.pos = {-1.25, 1.15, 0.0};
  fr::FluidEmitter jet;
  jet.direction = {1.f, 0.04f, 0.05f};
  jet.rate = 175.f;
  jet.speed = 2.45f;
  jet.radius = 0.022f;
  jet.particleRadius = 0.045f;
  jet.color = {0.96f, 0.60f, 0.038f};
  jet.spread = 1.7f;
  jet.opacity = 0.76f;
  fr::writeFluidEmitter(source, jet);
  cam.position = {0., 1.9, 3.2};
  cam.rotation = glm::angleAxis(glm::radians(-25.f), glm::vec3(1, 0, 0));
  cam.verticalFov = 43.f;
  fr::Game game({floor, source}, cam, [](std::string) {}, {}, false, {});
  game.bindEngine(engine);
  std::vector<fr::Draw> scene;
  // Grout lines make refraction and any gaps in the film visible.
  std::vector<fr::Vertex> verts;
  std::vector<uint32_t> indices;
  auto quad = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 color) {
    auto n = glm::normalize(glm::cross(b - a, c - a));
    auto k = uint32_t(verts.size());
    for (auto v : {a, b, c, d})
      verts.push_back({v, n, color});
    indices.insert(indices.end(), {k, k+1, k+2, k, k+2, k+3});
  };
  quad({-20,-0.002f,-20}, {-20,-0.002f,20}, {20,-0.002f,20}, {20,-0.002f,-20},
       glm::vec3(0.048f));
  for (int i = -10; i < 10; ++i)
    for (int j = -18; j < 8; ++j) {
      float x = float(i) * 0.5f, z = float(j) * 0.5f;
      constexpr float w = 0.496f;
      quad({x,0,z}, {x,0,z+w}, {x+w,0,z+w}, {x+w,0,z},
           glm::vec3(0.14f,0.17f,0.20f) * (1.f + 0.035f * float((i+j)&1)));
    }
  for (int i = -6; i < 6; ++i) {
    float x = i * 0.5f;
    quad({x,0,-1.65f}, {x+0.5f,0,-1.65f}, {x+0.5f,3,-1.65f}, {x,3,-1.65f},
         glm::vec3((i & 1) ? 0.09f : 0.24f));
  }
  auto tiles = engine.upload(verts, indices);
  sun.toSun = glm::normalize(glm::vec3(-0.2f, 0.6f, -0.85f));
  auto capture = [&](const char *name, bool grid = false) {
    game.mutableRegistry().ctx().insert_or_assign<fr::Camera>(fr::Camera(cam));
    fr::submitWorld(engine, game.scene(), sun, scene);
    engine.setGrid(cam, grid);
    if (!grid)
      scene.push_back({tiles, {0., 0., 0.}});
    std::vector<uint8_t> pixels;
    for (int i = 0; i < 4; ++i) {
      engine.poll();
      engine.setCapture(i == 3 ? &pixels : nullptr);
      require(engine.render(cam, scene, i == 3).presented, "Floor film frame failed");
    }
    engine.setCapture(nullptr);
    auto [width, height] = engine.extent();
    require(width && height && pixels.size() == size_t(width) * height * 4,
            "Incomplete floor capture");
    if (!shotDir.empty()) {
      std::filesystem::create_directories(shotDir);
      auto path = (std::filesystem::path(shotDir) / name).string();
      require(stbi_write_png(path.c_str(), int(width), int(height), 4, pixels.data(), 0),
              "Cannot save floor capture");
    }
    return pixels;
  };
  auto dry = capture("floor_dry.png");
  // Two depth-separated drops project onto the same pixel. Only the near
  // pigment should contribute, independent of submission order.
  glm::vec3 forward = cam.rotation * glm::vec3(0, 0, -1);
  fr::FluidInstance layers[] = {
      {{forward * 1.3f, 0.12f}, {0, 0, 0, 1}, {1, 0.035f, 0.01f, 1}},
      {{forward * 2.3f, 0.12f}, {0, 0, 0, 1}, {0.01f, 0.05f, 1, 1}}};
  auto sampleLayers = [&]() {
    engine.setFluids(layers);
    fr::Frame frame;
    for (int i = 0; i < 3; ++i) {
      engine.poll();
      frame = engine.render(cam, scene, true);
    }
    require(frame.presented, "Fluid layer frame failed");
    return glm::ivec3(frame.centerPixel);
  };
  auto nearRed = sampleLayers();
  std::swap(layers[0], layers[1]);
  auto reversed = sampleLayers();
  std::swap(layers[0].posRadius, layers[1].posRadius);
  auto nearBlue = sampleLayers();
  require(nearRed.r > nearRed.b + 30 && nearBlue.b > nearBlue.r + 30,
          "Front fluid layer did not isolate the nearest pigment");
  require(glm::all(glm::lessThanEqual(glm::abs(nearRed - reversed), glm::ivec3(5))),
          "Fluid layer color depends on draw order");
  std::puts("PASS: screen-space fluid depth separation and order independence");
  for (int i = 0; i < 100; ++i)
    game.tickFixed(1.f / 60.f, {});
  auto wet = capture("floor_jet.png");
  // Verify coverage above the impact, independently of the floor film.
  auto [jetWidth, jetHeight] = engine.extent();
  int coveredRows = 0;
  for (uint32_t y = jetHeight / 3; y < jetHeight / 2; ++y) {
    for (uint32_t x = 0; x < jetWidth; ++x) {
      size_t k = (size_t(y) * jetWidth + x) * 4;
      if (int(wet[k]) - wet[k+2] > int(dry[k]) - dry[k+2] + 25) {
        ++coveredRows;
        break;
      }
    }
  }
  require(coveredRows >= int(jetHeight / 2 - jetHeight / 3) - 1,
          "Airborne stream has gaps");
  auto filmFrame = engine.render(cam, scene, true);
  std::printf("Floor film GPU frame %.3f ms, allocated %.2f MiB\n",
              filmFrame.gpuMs, engine.memoryStats().allocated / 1048576.0);
  size_t changed = 0;
  for (size_t i = 0; i < dry.size(); i += 4)
    if (int(wet[i]) - wet[i + 2] > int(dry[i]) - dry[i + 2] + 25)
      ++changed;
  std::printf("Jolt floor: %u particles, %zu tinted pixels\n", game.fluidCount(), changed);
  require(changed > 800, "Jet and film did not tint floor");
  game.clearAllFluids();
  auto &reg = game.mutableRegistry();
  for (auto e : reg.view<fr::FluidEmitter>()) {
    auto &thin = reg.get<fr::FluidEmitter>(e);
    thin.radius = 0.009f;
    thin.direction = {1.f, 0.02f, 0.f};
    thin.speed = 3.2f;
    thin.spread = 6.f;
    thin.rate = 90.f;
    reg.get<fr::Transform>(e).position = {-0.68, 0.95, 0.0};
  }
  cam.position = {0.32, 1.18, 2.45};
  cam.rotation = glm::angleAxis(glm::radians(-16.f), glm::vec3(1, 0, 0));
  cam.verticalFov = 34.f;
  auto narrowDry = capture("floor_narrow_dry.png");
  for (int i = 0; i < 80; ++i)
    game.tickFixed(1.f / 60.f, {});
  auto narrow = capture("floor_narrow.png");
  int gaps = 0;
  for (unsigned x = jetWidth / 5; x < jetWidth * 3 / 5; ++x) {
    bool found = false;
    for (unsigned y = 0; y < jetHeight * 4 / 5; ++y) {
      size_t k = (size_t(y) * jetWidth + x) * 4;
      if (int(narrow[k]) - narrow[k+2] > int(narrowDry[k]) - narrowDry[k+2] + 15) {
        found = true;
        break;
      }
    }
    gaps += !found;
  }
  std::printf("Narrow stream: %d unfilled columns\n", gaps);
  require(gaps < 4, "Thin jet broke into regularly spaced dashes");
  for (auto e : reg.view<fr::FluidEmitter>())
    reg.get<fr::FluidEmitter>(e).enabled = false;
  game.clearAllFluids();
  game.spawnFluid({0., 0.55, 0.}, {0.f, -1.2f, 0.f}, jet.color,
                  260, 1000.f, 0.08f, 0.043f, 8.f, 5.f);
  for (int i = 0; i < 100; ++i)
    game.tickFixed(1.f / 60.f, {});
  cam.verticalFov = 43.f;
  cam.position = {0., 2.65, 2.65};
  cam.rotation = glm::angleAxis(glm::radians(-45.f), glm::vec3(1, 0, 0));
  auto spill = capture("floor_spill.png");
  auto grid = capture("floor_grid.png", true);
  // A solid center region catches a regression to separated beads, even
  // if the number of colored pixels across the whole screen is high.
  auto [width, height] = engine.extent();
  for (const auto *frame : {&spill, &grid}) {
    int covered = 0;
    for (int y = -24; y < 24; ++y)
      for (int x = -24; x < 24; ++x) {
        size_t k = ((height / 2 + y) * width + width / 2 + x) * 4;
        if (int((*frame)[k]) > int((*frame)[k+2]) + 20)
          ++covered;
      }
    std::printf("Connected floor film: %d/2304 center pixels\n", covered);
    require(covered > 2073, "Settled film contains holes");
  }
  engine.release(tiles);
  engine.setFluids({});
  engine.release(floorMesh);
  std::puts("PASS: Vulkan FluidSystem + WaterDyeGrid render, zero errors, visual diff");
}
} // namespace

void captureProjectDemo(const std::string &projPath,
                        const std::string &shotDir, bool validation) {
  namespace fs = std::filesystem;
  fs::create_directories(shotDir);
  fr::Project proj = fr::readProject(fs::u8path(projPath));
  fr::Engine engine({1280, 720, false, validation, true});
  engine.render({}, {});

  std::vector<fr::Mesh> owned;
  for (auto &o : proj.objects) {
    if (!o.source.empty()) {
      o.meshes = engine.acquireAsset(o.source);
      owned.insert(owned.end(), o.meshes.begin(), o.meshes.end());
    }
  }
  fr::Lighting lighting;
  lighting.exposure = proj.exposure;
  fr::sunlight(lighting, proj.azimuth, proj.elevation, proj.strength,
               proj.shadows, proj.env.sunColor);
  engine.setEnvironment(proj.env);

  fr::Game game(std::move(proj.objects), proj.camera,
                [](std::string m) { std::puts(("DEMO: " + m).c_str()); },
                fs::path(shotDir), false, fs::u8path(projPath).parent_path());
  game.bindEngine(engine);

  // Tick 2.2 seconds of real Play Mode physics (PBF particles + Jolt + WaterDyeGrid mixing).
  for (int i = 0; i < 132; ++i)
    game.tickFixed(1.f / 60.f, {});

  std::vector<fr::Draw> draws;
  auto saveShot = [&](const std::string &name, const fr::Camera &cam) {
    game.mutableRegistry().ctx().insert_or_assign<fr::Camera>(fr::Camera(cam));
    fr::submitWorld(engine, game.scene(), lighting, draws);
    engine.setGrid(cam, proj.runtimeGrid);
    std::vector<uint8_t> pixels;
    for (int i = 0; i < 3; ++i) {
      engine.poll();
      engine.setCapture(i == 2 ? &pixels : nullptr);
      engine.render(cam, draws, i == 2);
    }
    engine.setCapture(nullptr);
    auto [w, h] = engine.extent();
    std::string out = (fs::path(shotDir) / name).string();
    require(w && h && pixels.size() == size_t(w) * h * 4, "Incomplete demo capture");
    require(stbi_write_png(out.c_str(), int(w), int(h), 4, pixels.data(), 0) != 0,
            "Failed saving demo PNG");
    std::printf("Saved %s (%ux%u, particles=%u, stepMs=%.3f)\n", out.c_str(), w,
                h, game.fluidCount(), game.fluidStepMs());
  };

  auto lookAt = [](glm::dvec3 eye, glm::dvec3 target) {
    fr::Camera c;
    c.position = eye;
    glm::vec3 f = glm::normalize(glm::vec3(target - eye));
    float yaw = glm::degrees(std::atan2(-f.x, -f.z));
    float pitch = glm::degrees(std::asin(std::clamp(f.y, -1.f, 1.f)));
    c.rotation = fr::orientation(yaw, pitch, 0.f);
    c.verticalFov = 58.f;
    return c;
  };

  // 1. Hero 3/4 view of the pool with two glossy liquid arcs & mixed dye
  saveShot("pool_fluid_hero.png", lookAt({2.6, 2.55, -1.4}, {5.6, 0.9, 2.0}));
  // 2. Close-up of streams hitting the water surface & dye mixing
  saveShot("pool_fluid_closeup.png", lookAt({5.8, 2.25, 0.12}, {5.6, 0.78, 2.0}));
  // 3. Elevated top-down view clearly showing mixed dye colors inside the pool
  saveShot("pool_fluid_top.png", lookAt({5.6, 5.2, 1.3}, {5.6, 0.72, 2.0}));

  // 4. Advance another 1.0s to confirm continued mixing & clean stability
  for (int i = 0; i < 60; ++i)
    game.tickFixed(1.f / 60.f, {});
  saveShot("pool_fluid_after_3s.png", lookAt({2.6, 2.55, -1.4}, {5.6, 0.9, 2.0}));

  // 5. Underwater view looking up at the mixed dye ceiling + Snell's window + pouring streams
  saveShot("pool_fluid_underwater.png", lookAt({5.55, 0.35, 3.05}, {5.6, 0.95, 1.5}));

  // Isolate a single dose in the lit part of the demo pool.
  auto &reg = game.mutableRegistry();
  for (auto e : reg.view<fr::FluidEmitter>())
    reg.get<fr::FluidEmitter>(e).enabled = false;
  game.clearAllFluids();
  for (auto e : reg.view<fr::WaterSurface>()) {
    game.clearWaterDye(e);
    game.addWaterDye(e, 5.2, 2.85, {1.f, 0.86f, 0.06f}, 1.f, 0.7f);
  }
  auto plume = lookAt({5.2, 2.95, 2.7}, {5.2, 0.72, 2.85});
  for (int tick = 0; tick <= 180; ++tick) {
    if (tick > 0) game.tickFixed(1.f / 60.f, {});
    if (tick % 60 == 0)
      saveShot("pool_dye_" + std::to_string(tick / 60) + "s.png", plume);
  }

  for (auto m : owned)
    engine.release(m);
}

int main(int argc, char **argv) try {
  bool validation = false;
  std::string shotDir;
  std::string projectPath;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--validation")
      validation = true;
    else if (a == "--shot-dir" && i + 1 < argc)
      shotDir = argv[++i];
    else if (a == "--project" && i + 1 < argc)
      projectPath = argv[++i];
  }
  if (!projectPath.empty() && !shotDir.empty()) {
    captureProjectDemo(projectPath, shotDir, validation);
    return 0;
  }
  testPbfStabilityAndSpecies();
  testJetContinuity();
  testMovingOutletAndBuoyancy();
  testStreamImpacts();
  testWaterDyeGrid();
  testJoltCollisionAndLua();
  testVulkanFluidAndDyeRender(validation, shotDir);
  std::puts("ALL FLUID TESTS PASSED");
  return 0;
} catch (const std::exception &e) {
  std::printf("FLUID TEST FAILED: %s\n", e.what());
  return 1;
}
