#include <Game.hpp>
#include <chrono>
#include <cstdio>
#include <windows.h>
int main(int argc, char **argv) try {
  using namespace fr;
  wchar_t exe[32768]{};
  GetModuleFileNameW(nullptr, exe, 32768);
  auto p = readProject(fs::path(exe).parent_path() / "Data.frproj");
  Engine engine({p.width, p.height, p.vsync, false});
  Input input;
  input.title(engine, p.title.c_str());
  for (auto &o : p.objects)
    if (!o.source.empty())
      for (auto &part : loadGltf(o.source))
        o.meshes.push_back(engine.upload(part));
  Game game(
      std::move(p.objects), p.camera,
      [](auto text) { printf("%s\n", text.c_str()); },
      fs::path(exe).parent_path() / "Saves" / p.guid);
  Lighting lighting;
  lighting.exposure = p.exposure;
  sunlight(lighting, p.azimuth, p.elevation, p.strength, p.shadows,
           p.env.sunColor);
  engine.setEnvironment(p.env);
  std::vector<Draw> draws;
  using Clock = std::chrono::steady_clock;
  auto last = Clock::now();
  bool smoke = argc > 1 && std::string_view(argv[1]) == "--smoke";
  for (int i = 0; engine.poll() && (!smoke || i < 12); ++i) {
    auto now = Clock::now();
    float dt = std::chrono::duration<float>(now - last).count();
    last = now;
    game.tick(dt, input.poll(engine, dt, true, game.firstPerson()));
    submitWorld(engine, game.objects(), lighting, draws);
    engine.setGrid(game.camera(), p.runtimeGrid);
    engine.render(game.camera(), draws);
  }
} catch (const std::exception &e) {
  fprintf(stderr, "%s\n", e.what());
  return 1;
}
