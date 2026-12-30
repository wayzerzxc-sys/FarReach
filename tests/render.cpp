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
    engine.poll();
    auto f = engine.render(c, d, true);
    if (!f.presented)
      continue;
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
      puts("PASS: GPU readback, culling, large coordinates, resize");
      return 0;
    }
  }
  return 1;
} catch (const std::exception &e) {
  puts(e.what());
  return 1;
}
