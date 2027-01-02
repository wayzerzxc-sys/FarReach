#include <FarReach.hpp>
#include <Particles.hpp>
#include <fstream>
#include <array>
#include <algorithm>
#include <cstdio>
#include <stdexcept>
int main(int argc, char **argv) try {
  const std::string_view mode = argc > 1 ? argv[1] : "";
  const bool ground = mode == "--bench-ground";
  const bool shadows = mode == "--bench-shadows";
  const bool bench = ground || shadows || mode == "--bench-bloom";
  fr::Engine engine({bench ? 1920 : 640, bench ? 1080 : 360, false,
                     !bench && argc > 1, true});
  printf("GPU: %s\n", engine.gpu().c_str());
  const fr::Vertex v[] = {{{-1, -1, 0}, {0, 0, 1}, {1, 0, 0}},
                          {{1, -1, 0}, {0, 0, 1}, {1, 0, 0}},
                          {{0, 1, 0}, {0, 0, 1}, {1, 0, 0}}};
  const uint32_t i[] = {0, 1, 2};
  auto id = engine.upload(v, i);
  fr::Camera c;
  c.position = {1e10, 0, 1e10};
  fr::Draw d[] = {{id, c.position + glm::dvec3(0, 0, -3)},
                  {id, c.position + glm::dvec3(50, 0, -3)}};
  if (bench) {
    fr::Environment env;
    env.bloom = true;
    env.bloomThreshold = 1.25f;
    env.bloomIntensity = .16f;
    env.bloomScatter = .74f;
    env.cloudSpeed = 0.f;
    if (ground) {
      c.position = {0, 5, 0};
      c.rotation = glm::angleAxis(glm::radians(-75.f), glm::vec3(1, 0, 0));
      env.groundStyle = fr::GroundStyle::WetAsphalt;
      env.groundRoughness = .56f;
      env.groundWetness = .18f;
      env.cloudCoverage = .44f;
      env.gridOpacity = 0.f;
      env.msaa4x = true;
    }
    if (shadows) {
      // A full-screen receiver and a narrow caster with an offset shadow.
      env.shadowResolution = 2048;
      env.msaa4x = true;
      c.position = {};
      d[0].position = {0, 0, -3};
      d[0].scale = glm::vec3(16);
      d[1].position = {.75, 0, -2};
      d[1].scale = {.04f, 1.f, 1.f};
    }
    engine.setEnvironment(env);
    fr::Lighting light;
    light.toSun = glm::normalize(glm::vec3(.35f, .15f, -1.f));
    light.sun = glm::vec3(5.f);
    if (shadows) {
      light.shadowRadius = 30.f;
      light.toSun = glm::normalize(glm::vec3(.75f, .15f, 1.f));
    }
    engine.setLighting(light);
    engine.setGrid(c, true);
    std::vector<double> times;
    for (int j = 0; j < 100; ++j) {
      engine.poll();
      auto frame = ground ? engine.render(c, {}) : engine.render(c, d);
      double ms = ground ? frame.gpuMs : shadows ? frame.passes.opaqueMs
                                                 : frame.passes.bloomMs;
      if (j >= 20 && frame.presented && ms > 0)
        times.push_back(ms);
    }
    if (times.empty())
      throw std::runtime_error("No GPU timestamps");
    std::sort(times.begin(), times.end());
    const auto [width, height] = engine.extent();
    printf("%s %ux%u GPU median %.4f ms, p90 %.4f ms (%zu frames)\n",
           ground ? "Ground (full frame)" : shadows ? "PBR + CSM" : "Bloom",
           width, height, times[times.size() / 2], times[times.size() * 9 / 10],
           times.size());
    if (argc == 3) {
      std::vector<uint8_t> pixels;
      engine.setCapture(&pixels);
      if (ground)
        engine.render(c, {}, true);
      else
        engine.render(c, d, true);
      engine.setCapture(nullptr);
      if (pixels.empty() || !std::ofstream(argv[2], std::ios::binary).write(
          reinterpret_cast<const char *>(pixels.data()), pixels.size()))
        throw std::runtime_error("Benchmark capture failed");
    }
    engine.release(id);
    return 0;
  }
  for (int j = 0; j < 20; ++j) {
    if (j == 10)
      engine.resize(800, 450);
    if (j == 12 || j == 16) {
      fr::Environment env;
      env.msaa4x = j == 16;
      engine.setEnvironment(env);
    }
    std::vector<uint8_t> pixels;
    if (j == 13 || j == 17)
      engine.setCapture(&pixels);
    engine.poll();
    auto f = engine.render(c, d, true);
    engine.setCapture(nullptr);
    if (!f.presented)
      continue;
    if (!pixels.empty()) {
      unsigned edgePixels = 0;
      for (size_t k = 0; k < pixels.size(); k += 4)
        edgePixels += pixels[k] > 60 && pixels[k] < 215;
      printf("Intermediate edge pixels (%s): %u\n",
             j == 13 ? "1x" : "requested 4x", edgePixels);
    }
    if (j == 0)
      printf("pixel %u %u %u visible %u\n", f.centerPixel.r, f.centerPixel.g,
             f.centerPixel.b, f.visible);
    if (f.visible != 1 || f.centerPixel.r < 150 || f.centerPixel.g > 35 ||
        f.centerPixel.b > 35)
      throw std::runtime_error("Draw or culling failed");
    if (j == 19) {
      engine.release(id);
      auto blank = engine.render({}, {}, true);
      if (!blank.presented || blank.visible || blank.centerPixel.r > 45 ||
          blank.centerPixel.b < 20)
        throw std::runtime_error("Clear failed");
      fr::Lighting sun;
      sun.toSun = glm::normalize(glm::vec3(.35f, .15f, -1.f));
      sun.sun = glm::vec3(5.f);
      engine.setLighting(sun);
      fr::Environment env;
      env.sunGlow = 2.f;
      engine.setEnvironment(env);
      engine.setGrid(c, true);
      auto base = engine.render(c, {}, true);
      env.godRays = 1.f;
      engine.setEnvironment(env);
      auto rays = engine.render(c, {}, true);
      if (!rays.presented || rays.centerPixel.r <= base.centerPixel.r)
        throw std::runtime_error("Sun shafts missing from composite");
      env.godRays = env.cloudSpeed = env.mountains = 0.f;
      c.rotation = glm::angleAxis(glm::radians(25.f), glm::vec3(1, 0, 0));
      auto sky = [&](double x, float coverage) {
        c.position = {x, 2, 0};
        env.cloudCoverage = coverage;
        engine.setEnvironment(env);
        engine.setGrid(c, false);
        std::vector<uint8_t> frame;
        engine.setCapture(&frame);
        auto result = engine.render(c, {}, true);
        engine.setCapture(nullptr);
        if (!result.presented || frame.empty())
          throw std::runtime_error("Missing sky readback");
        frame.resize(frame.size() / 2); // Ignore ground and horizon.
        return frame;
      };
      auto parallax = [&](float coverage) {
        auto a = sky(0, coverage);
        auto b = sky(300, coverage);
        if (a.size() != b.size())
          throw std::runtime_error("Sky readback size changed");
        size_t changed = 0;
        for (size_t k = 0; k < a.size(); k += 4)
          changed += std::abs(int(a[k]) - int(b[k])) > 8;
        return 4.0 * changed / a.size();
      };
      auto clear = parallax(0.f);
      auto cloudy = parallax(.56f);
      printf("Sky parallax: clear %.3f, cloudy %.3f\n", clear, cloudy);
      if (clear > .01 || cloudy < clear + .05)
        throw std::runtime_error("Cloud parallax failed");
      // Drain both in-flight slots after each turn. No timestamps should
      // survive for a hemisphere that is wholly outside the frustum.
      env.groundStyle = fr::GroundStyle::WetAsphalt;
      env.groundWetness = .18f;
      env.groundRoughness = .56f;
      engine.setEnvironment(env);
      for (float pitch : {-75.f, 0.f, 75.f}) {
        c.rotation = glm::angleAxis(glm::radians(pitch), glm::vec3(1, 0, 0)) *
                     glm::angleAxis(glm::radians(10.f), glm::vec3(0, 0, 1));
        engine.setGrid(c, false);
        fr::Frame result{};
        for (int k = 0; k < 5; ++k)
          result = engine.render(c, {}, true);
        auto &pt = result.passes;
        printf("Pitch %.0f: sky %.4f, ground %.4f ms\n", pitch, pt.skyMs, pt.groundMs);
        if (result.gpuMs > 0 && ((pitch < 0 && pt.skyMs != 0) ||
            (pitch > 0 && pt.groundMs != 0) ||
            (pitch == 0 && (pt.skyMs == 0 || pt.groundMs == 0))))
          throw std::runtime_error("Incorrect hemisphere timings");
      }
      // Exercise procedural particle pipelines and compare against the empty frame.
      c = {};
      c.position = {0, 1.4, 5};
      c.verticalFov = 39;
      engine.setLighting({});
      engine.setEnvironment({});
      auto capture = [&]() {
        std::vector<uint8_t> rgba;
        engine.setCapture(&rgba);
        engine.render(c, {}, true);
        engine.setCapture(nullptr);
        if (rgba.size() != 800 * 450 * 4)
          throw std::runtime_error("Particle capture failed");
        return rgba;
      };
      const auto empty = capture();
      fr::ParticleSystem ps;
      std::array<fr::ParticleEmitterFeed, 3> feeds{};
      const char *names[] = {"fire", "smoke", "sparks"};
      for (int k = 0; k < 3; ++k) {
        feeds[k].id = k + 1;
        feeds[k].worldPos = {(k - 1) * 2.05, 0., 0.};
        fr::applyParticlePreset(feeds[k].emitter, names[k]);
      }
      for (int k = 0; k < 45; ++k)
        ps.step(1.f / 60, feeds);
      engine.setParticles(ps.buildInstances(c.position).instances);
      const auto fx = capture();
      size_t changedPixels = 0;
      for (size_t k = 0; k < fx.size(); k += 4)
        changedPixels += std::abs(int(fx[k]) - int(empty[k])) > 20;
      if (changedPixels < 1000)
        throw std::runtime_error("Particle coverage too low");
      if (argc == 4 && std::string_view(argv[2]) == "--capture-particles")
        std::ofstream(argv[3], std::ios::binary).write(
            reinterpret_cast<const char *>(fx.data()), fx.size());
      ps.clear();
      ps.spawnEffect("explosion", {-1.5, 1.1, 0}, 0.65f);
      ps.spawnEffect("water_splash", {1.6, 0.25, 0});
      for (int k = 0; k < 13; ++k)
        ps.step(1.f / 60, {});
      engine.setParticles(ps.buildInstances(c.position).instances);
      const auto bursts = capture();
      if (bursts == empty || bursts == fx)
        throw std::runtime_error("Missing particle bursts");
      if (argc == 5 && std::string_view(argv[2]) == "--capture-preset") {
        ps.clear();
        fr::ParticleEmitterFeed f{};
        f.id = 1;
        if (!fr::applyParticlePreset(f.emitter, argv[3]))
          throw std::runtime_error("Unknown preset");
        c.position = {0, 1.8, 6};
        c.rotation = glm::angleAxis(glm::radians(-8.f), glm::vec3(1, 0, 0));
        engine.setGrid(c, true);
        for (int k = 0; k < 24; ++k)
          ps.step(1.f / 60, std::span{&f, 1});
        engine.setParticles(ps.buildInstances(c.position).instances);
        const auto frame = capture();
        std::ofstream(argv[4], std::ios::binary).write(
            reinterpret_cast<const char *>(frame.data()), frame.size());
      }
      puts("PASS: GPU readback, culling, large coordinates, resize, sun shafts, clouds, particles");
      return 0;
    }
  }
  return 1;
} catch (const std::exception &e) {
  puts(e.what());
  return 1;
}
