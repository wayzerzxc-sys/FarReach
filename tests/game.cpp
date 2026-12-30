#include <Game.hpp>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <windows.h>
using namespace fr;
void expect(bool ok, const char *message) {
  if (!ok)
    throw std::runtime_error(message);
}
int main(int argc, char **argv) try {
  auto temp =
      fs::temp_directory_path() /
      ("fr-check-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directory(temp);
  auto script = temp / "test.lua";
  auto write = [&](const char *text) { std::ofstream(script) << text; };
  write("function start() state.n=7 end function update(dt) "
        "entity.set_position(state.n,0,0) end");
  Object slab;
  slab.name = "slab";
  slab.body = Body::Static;
  slab.size = {20, 1, 20};
  slab.pos.y = -.5f;
  Object cube;
  cube.name = "cube";
  cube.body = Body::Dynamic;
  cube.pos = {3, 4, 0};
  Object controller;
  controller.name = "player";
  controller.body = Body::Character;
  controller.pos.y = 1;
  Object logic;
  logic.name = "logic";
  logic.script = script;
  std::vector<Object> original{slab, cube, controller, logic};
  auto logger = [](auto line) { puts(line.c_str()); };
  Game game(original, {}, logger);
  auto cubeId = game.findByGuid(cube.guid);
  auto playerId = game.playerEntity();
  auto logicId = game.findByGuid(logic.guid);
  expect(cubeId != entt::null && playerId != entt::null &&
             logicId != entt::null,
         "Entity GUID lookup");
  auto posOf = [&](entt::entity e) {
    return game.scene().entities.get<Transform>(e).position;
  };
  auto steps = [&](int count, Actions a = {}) {
    for (int i = 0; i < count; i++)
      game.tick(1.f / 60, a);
  };
  steps(120);
  printf("Jolt y %.3f feet %.3f grounded %d Lua %.2f\n", posOf(cubeId).y,
         posOf(playerId).y, int(game.grounded(playerId)), posOf(logicId).x);
  expect(std::abs(posOf(cubeId).y - .5f) < .05f && game.grounded(playerId),
         "Contact failure");
  expect(original[1].pos.y == 4 && posOf(logicId).x == 7,
         "Play isolation or Lua start");
  Actions jump;
  jump.jump = true;
  steps(1, jump);
  Actions move;
  move.move.y = 1;
  steps(12, move);
  expect(posOf(playerId).y > .4f && posOf(playerId).z < -.5f, "Jump and walk");
  write("function on_reload() state.n=state.n+4 end function update(dt) "
        "entity.set_position(state.n,0,0) end");
  steps(18);
  expect(posOf(logicId).x == 11, "Hot reload");
  write("function broken(");
  steps(18);
  expect(posOf(logicId).x == 11, "Compile rollback");
  write(
      "function on_reload() entity.set_position(42,0,0) error('expected') end");
  steps(18);
  expect(posOf(logicId).x == 11, "Reload rollback");
  write("function fixed_update(dt) entity.set_position(12,0,0) end");
  steps(18);
  expect(posOf(logicId).x == 12, "Recovery");
  // Verify generational entity handle safety via spawn/destroy.
  write("function on_reload() local a = world.spawn('temp') "
        "state.stale = a world.destroy(a) end "
        "function update(dt) if state.stale then "
        "local b = world.spawn('temp2') "
        "if b == state.stale then error('ID reused') end "
        "state.stale = nil entity.set_position(99,0,0) end end");
  steps(18);
  expect(posOf(logicId).x == 99, "Generational entity ID safety");
  // Verify double precision at large world coordinates (1,000,000 m).
  {
    constexpr double originX = 1000000.0;
    Object farSlab;
    farSlab.body = Body::Static;
    farSlab.size = {20, 1, 20};
    farSlab.pos = {originX, -0.5, 0.0};
    Object farCube;
    farCube.body = Body::Dynamic;
    farCube.pos = {originX, 2.0, 0.0};
    Game farGame({farSlab, farCube}, {}, logger);
    for (int i = 0; i < 120; i++)
      farGame.tick(1.f / 60, {});
    auto fCube = farGame.findByGuid(farCube.guid);
    auto fp = farGame.scene().entities.get<Transform>(fCube).position;
    expect(std::abs(fp.y - 0.5) < 0.05 && std::abs(fp.x - originX) < 0.01,
           "Large coordinate double precision physics");
  }
  Project p;
  p.objects = {logic};
  writeProject(temp / "test.frproj", p);
  auto roundtrip = readProject(temp / "test.frproj");
  expect(roundtrip.objects[0].script == script, "Project serialization");
  exportGame(fs::absolute(argv[1]), temp / "out", roundtrip);
  auto packed = readProject(temp / "out" / "Data.frproj");
  expect(fs::exists(packed.objects[0].script) &&
             packed.objects[0].script != script,
         "Packaged script");
  auto exe = (temp / "out" / "Game.exe").wstring();
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::wstring cmd = L"\"" + exe + L"\" --smoke";
  expect(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi),
         "Start exported player");
  WaitForSingleObject(pi.hProcess, 15000);
  DWORD code;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  expect(code == 0, "Standalone player failed");
  fs::remove_all(temp);
  puts("PASS Jolt controller Lua reload Play isolation export and player");
} catch (const std::exception &e) {
  puts(e.what());
  return 1;
}
