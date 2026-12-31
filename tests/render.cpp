#include <FarReach.hpp>
#include <array>
#include <cstdio>
#include <stdexcept>
int main(int argc, char **) try {
  fr::Engine engine({640, 360, false, argc > 1});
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
      puts("PASS: GPU readback, culling, large coordinates, resize, sun shafts, clouds");
      return 0;
    }
  }
  return 1;
} catch (const std::exception &e) {
  puts(e.what());
  return 1;
}
