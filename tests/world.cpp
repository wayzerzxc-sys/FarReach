#include "save_store.hpp"
#include <Game.hpp>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

namespace {
using namespace fr;
void check(bool ok, const char *why) {
  if (!ok)
    throw std::runtime_error(why);
}
void logWorld(std::string msg) { std::cerr << msg << "\n"; }
void waitFor(Game &g, const std::string &key) {
  for (int i = 0; i < 500; ++i) {
    g.tickFixed(1.f / 60, {});
    if (g.chunkStatus(key) == ChunkStatus::Loaded)
      return;
    if (g.chunkStatus(key) == ChunkStatus::Failed)
      break;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  throw std::runtime_error("Chunk did not load");
}
struct Counter {
  int value = 0;
};
struct Preview {
  int value = 0;
};
template <class T> void registerCounter(const std::string &name, bool persist) {
  ComponentDesc d;
  d.name = name;
  d.persistable = persist;
  ReflectionRegistry::bindCustomStorage<T>(
      d, [](const T &v) { return ReflectMap{{"value", v.value}}; },
      [](T &v, const ReflectMap &m, ReflectError &) {
        v.value = int(m.at("value").asInt());
        return true;
      });
  ReflectionRegistry::instance().registerComponent(std::move(d));
}
void roundTrip(const fs::path &root) {
  registerCounter<Counter>("Counter", true);
  registerCounter<Preview>("TransientPreview", false);
  Object floor, box, marker, removed, actor;
  floor.body = Body::Static;
  floor.pos = {0, -.5, 0};
  floor.size = {18, 1, 18};
  box.body = Body::Dynamic;
  box.pos = {0, 2, 0};
  marker.name = "marker";
  writeDecal(marker, Decal{});
  actor.script = root / "actor.lua";
  std::ofstream(actor.script) << R"LUA(
local s=state
function start() s.n=0 end
function update()
  if s.n==0 then
    s.data={[2]="ok",[99]=true,["#2"]=17}
    s.n=1
  elseif s.n==1 then
    assert(s.data[2]=="ok" and s.data[99] and s.data["#2"]==17)
    s.n=2
  end
end
)LUA";
  std::vector<Object> base{floor, box, actor, marker, removed};
  glm::dvec3 pos{1000000000.123456, 100, 200};
  auto storage = root / "storage";
  Object extra;
  extra.name = "runtime";
  {
    Game g(base, {}, logWorld, storage, false, root);
    for (int i = 0; i < 240; ++i)
      g.tickFixed(1.f / 60, {});
    check(g.isSleeping(g.findByGuid(box.guid)), "sleep before save");
    check(g.saveWorld("initial"), "save baseline");
    auto &reg = g.mutableRegistry();
    auto e = g.findByGuid(marker.guid);
    reg.get<Transform>(e) = {pos, {5, 6, 7}, {2, 3, 4}, 0};
    reg.get<Decal>(e).opacity = .375f;
    reg.emplace<Counter>(e, 29);
    reg.emplace<Preview>(e, 7);
    reg.emplace<PendingDestroy>(g.findByGuid(removed.guid));
    spawnObject(reg, extra);
    check(g.saveWorld("a") && g.saveWorld("a"), "save slot");
    SlotReadResult data;
    check(readSlot(storage / "world", "a", 3, &data) &&
              data.data.find(floor.guid) == std::string::npos,
          "unchanged floor omitted");
    check(!g.saveWorld("../bad") && !g.loadWorld("missing"), "bad slots");
    g.tickFixed(1.f / 60, {});
    check(g.loadWorld("initial"), "rewind");
    check(g.findByGuid(extra.guid) == entt::null &&
              g.findByGuid(removed.guid) != entt::null,
          "undo spawn and deletion");
    check(g.findByGuid(marker.guid) == e && reg.get<Decal>(e).opacity == 1,
          "restore defaults in place");
  }
  std::ofstream(slotFilePath(storage / "world", "a"), std::ios::binary)
      << "FRSVbad";
  std::reverse(base.begin(), base.end());
  Game g(base, {}, logWorld, storage, false, root);
  check(g.loadWorld("a"), "new game backup restore");
  auto e = g.findByGuid(marker.guid);
  auto &reg = g.mutableRegistry();
  auto &tr = reg.get<Transform>(e);
  check(tr.position == pos && tr.angles == glm::vec3(5, 6, 7) &&
            tr.scale == glm::vec3(2, 3, 4),
        "precise transform");
  check(reg.get<Decal>(e).opacity == .375f, "reflection delta");
  check(reg.get<Counter>(e).value == 29 && !reg.all_of<Preview>(e),
        "persistable opt-in only");
  check(g.findByGuid(extra.guid) != entt::null &&
            g.findByGuid(removed.guid) == entt::null,
        "persist spawn and tombstone");
  check(g.isSleeping(g.findByGuid(box.guid)), "restored sleep");
  ReflectMap values;
  check(g.readScriptState(g.findByGuid(actor.guid), values) &&
            values.at("n").asInt() == 2,
        "Lua restore");
  g.setVelocity(g.findByGuid(box.guid), {1, 2, 3});
  check(g.saveWorld("velocity"), "save velocity");
  g.tickFixed(1.f / 60, {});
  check(g.loadWorld("velocity") &&
            g.velocity(g.findByGuid(box.guid)) == glm::vec3(1, 2, 3),
        "restore velocity");
  reg.remove<Decal>(e);
  check(g.saveWorld("noDecal") && g.loadWorld("a") && reg.all_of<Decal>(e) &&
            g.loadWorld("noDecal") && !reg.all_of<Decal>(e),
        "component removal");
}
void streaming(const fs::path &root) {
  Object floor;
  floor.pos = {0, -.5, 0};
  floor.size = {16, 1, 10};
  floor.body = Body::Static;
  Object extension = floor;
  extension.guid = newGuid();
  extension.pos.x = 16;
  Object token, npc, driver;
  driver.body = Body::Character;
  driver.pos = {12, 0, 2};
  npc.script = root / "npc.lua";
  std::ofstream(npc.script) << R"LUA(
local s=state
function start() s.n=s.n or 0 end
function update() s.n=s.n+1 end
)LUA";
  Project p;
  p.objects = {extension, token, npc, driver};
  const std::string path = "east.frproj";
  writeProject(root / path, p);
  auto storage = root / "storage";
  const WorldChunk east{path, 16, 0, 10, 14};
  const glm::dvec3 center{16, 0, 0};
  {
    Game g({floor}, {}, logWorld, storage, false, root);
    check(g.buildNavMesh(), "base navigation");
    int initial = g.navStats().tiles;
    auto obstacle = g.addNavObstacleCylinder({-5, 0, 3}, .3f, 1);
    check(obstacle != 0, "obstacle");
    check(g.registerChunk(east) && !g.registerChunk({"../bad.frproj"}),
          "register");
    g.setStreamingFocus(center);
    waitFor(g, path);
    check(g.navStats().tiles > initial &&
              !g.findPath({0, 0, 0}, {21, 0, 0}).empty(),
          "path across streamed tiles");
    g.mutableRegistry().emplace<PendingDestroy>(g.findByGuid(token.guid));
    auto e = g.findByGuid(npc.guid);
    g.mutableRegistry().get<Transform>(e).position.x = 18.375;
    g.setStreamingFocus(glm::dvec3{4, 0, 0});
    g.tickFixed(1.f / 60, {});
    check(g.chunkStatus(path) == ChunkStatus::Loaded, "hysteresis");
    g.setStreamingFocus(glm::dvec3{});
    g.tickFixed(1.f / 60, {});
    check(!g.registry().valid(e) && g.physicsStats().staticBodies == 1,
          "unload ECS and Jolt");
    check(g.navStats().built && g.navStats().obstacles == 1 &&
              !g.findPath({-4, 0, 0}, {4, 0, 0}).empty() &&
              g.findPath({0, 0, 0}, {21, 0, 0}).empty(),
          "keep unrelated tiles and obstacles");
    check(g.saveWorld("stream"), "save unloaded chunk");
    g.setStreamingFocus(center);
    waitFor(g, path);
    check(g.findByGuid(token.guid) == entt::null, "no resurrection");
    g.setPlayerEntity(g.findByGuid(driver.guid));
    check(g.saveWorld("driver"), "save player in secondary scene");
    g.setStreamingFocus(glm::dvec3{});
    g.tickFixed(1.f / 60, {});
    check(g.chunkStatus(path) == ChunkStatus::Loaded, "pin active player");
    g.setPlayerEntity(entt::null);
    check(g.unregisterChunk(path), "explicit unload");
    g.tickFixed(1.f / 60, {});
    check(g.findByGuid(npc.guid) == entt::null, "unregistered");
  }
  {
    Game g({floor}, {}, logWorld, storage, false, root);
    check(g.registerChunk(east) && g.loadWorld("driver"),
          "resume streamed player");
    g.setStreamingFocus(glm::dvec3{});
    waitFor(g, path);
    check(g.playerEntity() != entt::null &&
              g.playerEntity() == g.findByGuid(driver.guid),
          "restore player by GUID");
  }
  Game g({floor}, {}, logWorld, storage, false, root);
  check(g.registerChunk(east) && g.loadWorld("stream"),
        "restore dormant world");
  g.setStreamingFocus(center);
  waitFor(g, path);
  auto e = g.findByGuid(npc.guid);
  check(g.registry().get<Transform>(e).position.x == 18.375 &&
            g.findByGuid(token.guid) == entt::null,
        "restore dormant chunk");
  ReflectMap values;
  check(g.readScriptState(e, values) && values.at("n").asInt() == 2,
        "restore chunk script");
  check(g.runtimeErrors().empty(), "no Lua errors");
}
void badChunks(const fs::path &root) {
  Object permanent;
  Game g({permanent}, {}, logWorld, root / "storage", false, root);
  Project chunk;
  chunk.objects = {permanent};
  writeProject(root / "duplicate.frproj", chunk);
  Object good, invalid;
  good.body = Body::Static;
  invalid.body = Body::Character;
  invalid.height = .1f;
  chunk.objects = {good, invalid};
  writeProject(root / "broken.frproj", chunk);
  for (auto path : {"duplicate.frproj", "broken.frproj", "missing.frproj"}) {
    check(g.registerChunk({path}), "register test chunk");
    for (int i = 0; i < 500 && g.chunkStatus(path) != ChunkStatus::Failed;
         ++i) {
      g.tickFixed(1.f / 60, {});
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    check(g.chunkStatus(path) == ChunkStatus::Failed &&
              g.registry().view<Identity>().size() == 1 &&
              g.findByGuid(permanent.guid) != entt::null &&
              g.physicsStats().staticBodies == 0,
          "failed chunk leaves live scene intact");
  }
}
void luaRequest(const fs::path &root) {
  Object obj;
  obj.script = root / "control.lua";
  std::ofstream(obj.script) << R"LUA(
local frame=0
local s=state
function start()
  assert(world.register_chunk("east.frproj",16,0,5,7))
  world.stream_focus(0,0)
end
function update()
  frame=frame+1
  if frame==1 then
    local clone=world.spawn("copy",world.self)
    s.copy=world.get(clone,"guid")
    s.items={[42]=true,["#42"]="foo",vals={1.5,2}}
    assert(world.save_world("lua"))
  elseif frame==2 then
    assert(world.save_status()=="ok")
    world.destroy(world.by_guid(s.copy))
    s.items=nil
    assert(world.load_world("lua"))
  elseif frame==3 then
    assert(world.get(world.by_guid(s.copy),"name")=="copy")
    assert(s.items[42] and s.items["#42"]=="foo" and s.items.vals[1]==1.5)
    assert(world.chunk_status("east.frproj")=="unloaded")
    assert(world.unregister_chunk("east.frproj"))
    s.loop=s
    assert(world.save_world("lua"))
  elseif frame==4 then
    assert(world.save_status()=="failed")
    s.loop=nil
    assert(world.load_world("lua"))
  elseif frame==5 then
    assert(world.save_status()=="ok" and s.items[42])
    s.done=true
  end
end
)LUA";
  Game g({obj}, {}, logWorld, root / "storage", false, root);
  for (int i = 0; i < 5; ++i)
    g.tick(.02f, {});
  ReflectMap values;
  check(g.runtimeErrors().empty() &&
            g.readScriptState(g.findByGuid(obj.guid), values) &&
            values.at("done").asBool(),
        "deferred Lua save/load");
}
} // namespace
void testWorld(const std::filesystem::path &temp) {
  auto root = temp / "world";
  std::filesystem::create_directories(root);
  roundTrip(root);
  streaming(root);
  badChunks(root);
  luaRequest(root);
}
