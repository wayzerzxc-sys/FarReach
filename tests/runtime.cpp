#include <Runtime.hpp>
#include <chrono>
#include <cstdio>
#include <stdexcept>
using namespace fr;
using Clock = std::chrono::steady_clock;
void expect(bool ok, const char *message) {
  if (!ok)
    throw std::runtime_error(message);
}
MeshData triangle(float r) {
  return {{{{-r, -r, 0}, {0, 0, 1}, {1, 0, 0}},
           {{r, -r, 0}, {0, 0, 1}, {1, 0, 0}},
           {{0, r, 0}, {0, 0, 1}, {1, 0, 0}}},
          {0, 1, 2}};
}
int main(int argc, char **) try {
  Engine e({1280, 720, false, argc > 1, true});
  Jobs pool(2);
  MeshStream stream(pool);
  auto async = stream.load({}, [](auto &) { return triangle(1); }, true);
  while (!stream.pump(e))
    std::this_thread::yield();
  auto a = async.get();
  auto data = triangle(.5f);
  auto b = e.upload(data.vertices, data.indices);
  Scene scene;
  auto &reg = scene.entities;
  auto make = [&](Mesh id) {
    auto entity = reg.create();
    reg.emplace<Pose>(entity, Pose{{0, 0, -10}});
    reg.emplace<Model>(entity, Model{id});
    return entity;
  };
  auto proxy = make(b);
  reg.emplace<Cluster>(proxy, Cluster{20});
  for (int j = 0; j < 3; j++)
    reg.emplace<Member>(make(a), Member{proxy});
  expect(scene.extract({}).size() == 3, "HLOD near");
  Camera farCam;
  farCam.position.z = 30;
  auto far = scene.extract(farCam);
  expect(far.size() == 1 && far.front().mesh == b, "HLOD far");
  Lod lod[] = {{6, b}};
  Draw items[] = {{a, {0, 0, -2}, {1, 0, 0, 0}, glm::vec3(1), {}, true},
                  {a, {0, 0, -10}, {1, 0, 0, 0}, glm::vec3(1), lod}};
  auto hidden = e.render({}, items, true);
  expect(hidden.visible == 1 && hidden.occluded == 1 && hidden.lodSwitches == 1,
         "Occlusion and LOD");
  items[0].occluder = false;
  auto both = e.render({}, items, true);
  expect(both.visible == 2 && both.batches == 2 && both.indirectCalls == 1 &&
             both.centerPixel.r > 150,
         "Indirect commands");
  std::vector<Draw> load;
  for (int y = 0; y < 100; ++y)
    for (int x = 0; x < 100; ++x) {
      Draw d{(x % 2) ? a : b, {(x - 50) * .18, (y - 50) * .1, -10}};
      d.scale = glm::vec3(.04f);
      load.push_back(d);
    }
  for (int i = 0; i < 20; ++i)
    e.render({}, load);
  unsigned n = 0;
  double cpu = 0, gpu = 0;
  auto start = Clock::now();
  Frame frame;
  do {
    frame = e.render({}, load);
    if (!frame.presented)
      continue;
    expect(frame.visible == 10000 && frame.batches == 2 &&
               frame.indirectCalls == 1,
           "Instancing");
    cpu += frame.cpuMs;
    gpu += frame.gpuMs;
    ++n;
  } while (Clock::now() - start <
           std::chrono::milliseconds(argc > 1 ? 100 : 1500));
  double seconds = std::chrono::duration<double>(Clock::now() - start).count();
  expect(n > 0, "No frames");
  printf("PASS %s %s 1280x720 | %u instances %u commands %u call | %.1f FPS | "
         "wall %.3f ms GPU %.3f ms | pages %llu MiB\n",
         e.gpu().c_str(), e.presentMode().c_str(), frame.visible, frame.batches,
         frame.indirectCalls, n / seconds, cpu / n, gpu / n,
         frame.geometryBytes >> 20);
  e.release(a);
  e.release(b);
  for (int i = 0; i < 4; i++)
    e.render({}, {});
  auto reused = e.upload(data.vertices, data.indices);
  Draw one{reused, {0, 0, -2}};
  expect(e.render({}, std::span(&one, 1), true).centerPixel.r > 150,
         "Recycled region");
  e.release(reused);
} catch (const std::exception &ex) {
  puts(ex.what());
  return 1;
}
