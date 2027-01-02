#include <Game.hpp>
#include "../game/audio_decoder.hpp"
#include "../game/audio.hpp"
#include <fstream>
#include <cstdio>
#include <thread>

using namespace fr;
void expect(bool, const char *);

namespace {
void terrain(const fs::path &temp) {
  // 4x4 grid on the plane y=x, with duplicated vertices and no indices.
  auto model = temp / "hill.gltf";
  std::ofstream file(temp / "hill.bin", std::ios::binary);
  for (int z = 0; z < 3; ++z)
    for (int x = 0; x < 3; ++x) {
      for (int corner : {0, 2, 3, 0, 3, 1}) {
        float u = float(x + (corner & 1));
        float pos[]{u, u, float(z + (corner >> 1))};
        file.write(reinterpret_cast<char *>(pos), sizeof pos);
      }
    }
  file.close();
  std::ofstream(model) << R"({
    "asset":{"version":"2.0"},"buffers":[{"uri":"hill.bin","byteLength":648}],
    "bufferViews":[{"buffer":0,"byteLength":648}],
    "accessors":[{"bufferView":0,"componentType":5126,"type":"VEC3","count":54}],
    "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
    "nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0})";
  for (auto shape : {Collider::Mesh, Collider::HeightField}) {
    Object hill;
    hill.source = model;
    hill.pos = {1e9, 3, 4};
    hill.offset = {.5f, 0, 0};
    hill.scale = {2, 1, 1};
    hill.body = Body::Static;
    hill.collider = shape;
    Project doc;
    doc.objects.push_back(hill);
    writeProject(temp / "terrain.frproj", doc);
    auto loaded = readProject(temp / "terrain.frproj");
    expect(loaded.objects.front().collider == shape, "terrain persistence");
    Game game(loaded.objects, {}, [](auto) {});
    auto hit = game.raycastFull({1e9 + 4, 10, 5.25}, {0, -10, 0});
    expect(hit.hit && std::abs(hit.point.y - 4.5) < .02 && hit.normal.x < -.3,
           "sloped collider");
    expect(!game.raycastFull({1e9, 10, 5.25}, {0, -10, 0}).hit,
           "terrain offset");
  }
  puts("PASS Mesh and HeightField terrain");
}

void navigation(const fs::path &temp) {
  Object floor, wall;
  floor.pos = {1e9, -.5, 0};
  floor.body = Body::Static;
  floor.size = {18, 1, 14};
  wall.pos = {1e9, 1.5, 0};
  wall.body = Body::Static;
  wall.size = {1, 3, 7};
  glm::dvec3 start{1e9 - 6, 0, 0}, end{1e9 + 6, 0, 0};
  Object npc;
  npc.pos = start;
  npc.body = Body::Character;
  npc.angles.y = 35;
  npc.script = temp / "follow.lua";
  std::ofstream(npc.script) << R"(
    local path, index
    function start()
      assert(world.build_navmesh())
      path=world.find_path(999999994,0,0,1000000006,0,0)
    end
    function fixed_update()
      index,state.arrived=world.follow_path(path,index,4)
    end
  )";
  Game game({floor, wall, npc}, {}, [](auto) {});
  expect(game.buildNavMesh(), "NavMesh bake");
  auto path = game.findPath(start, end);
  bool detour = false;
  for (auto p : path)
    detour |= std::abs(p.z) > 3.5;
  expect(path.size() >= 3 && detour && std::abs(path.back().x - end.x) < .1,
         "route around wall");
  for (int i = 0; i < 300; ++i)
    game.tickFixed(1.f / 60, {});
  auto pos = game.registry().get<Transform>(game.findByGuid(npc.guid)).position;
  expect(game.runtimeErrors().empty() && glm::distance(pos, end) < .25,
         "NPC follows route");
  auto id = game.findByGuid(wall.guid);
  game.mutableRegistry().get<PhysicsBody>(id).size.z = 16;
  game.markPhysicsRebuild(id);
  game.tickFixed(1.f / 60, {});
  expect(game.findPath(start, end).empty(),
         "outdated path must be invalidated");
  expect(game.buildNavMesh() && game.findPath(start, end).empty(),
         "partial route rejected");
  puts("PASS NavMesh routing, invalidation and disconnected islands");
}

void ragdoll() {
  auto rig = std::make_shared<Rig>();
  for (int i = 0; i < 3; ++i) {
    auto &node = rig->nodes.emplace_back();
    node.name = "joint_" + std::to_string(i);
    node.parent = i - 1;
    node.rest.translation.y = .45f;
    rig->order.push_back(i);
  }
  rig->buildIndices();
  auto skin = std::make_shared<Skin>();
  skin->rig = rig;
  skin->joints = {0, 1, 2};
  skin->inverseBind.resize(3, glm::mat4(1));
  Object obj;
  obj.body = Body::Character;
  obj.pos.y = 5;
  Game game({obj}, {}, [](auto) {});
  auto id = game.findByGuid(obj.guid);
  game.bindSkin(id, skin);
  expect(game.setRagdoll(id, true), "ragdoll activation");
  expect(game.raycast({0, 7, 0}, {0, -3, 0}).first == id &&
         game.raycast({0, 7, 0}, {0, -3, 0}, id).first == entt::null,
         "raycast ignores all parts of one ragdoll");
  expect(game.physicsStats().dynamicBodies == 3 &&
             !game.physicsStats().characters,
         "ragdoll body ownership");
  for (int i = 0; i < 20; ++i)
    game.tickFixed(1.f / 60, {});
  auto *rt = game.animationRuntime(id);
  expect(rt && rt->skinPalette.size() == 3 &&
             std::isfinite(rt->skinPalette[2][3].y) &&
             game.registry().get<Transform>(id).position.y < 4.8,
         "ragdoll simulation and palette");
  expect(game.setRagdoll(id, false) && game.physicsStats().characters == 1 &&
             !game.physicsStats().dynamicBodies,
         "ragdoll cleanup");
  puts("PASS ragdoll simulation and character recovery");
}

void environments(const fs::path &temp) {
  std::ofstream(temp / "counter.lua") << "return {value=0}";
  auto file = temp / "isolated.lua";
  std::ofstream(file) << R"(
    local m=require("counter")
    assert(isolated==nil and math.owner==nil and string.owner==nil and m.value==0)
    isolated=params.id
    math.owner=isolated
    string.owner=isolated
    m.value=isolated
    function start()
      state.n=0
      world.run(function() state.x=entity.position() end)
    end
    function update()
      assert(isolated==params.id and math.owner==isolated and m.value==isolated)
      state.n=state.n+1
      state.id=isolated
    end
    function on_reload() state.n=state.n+10 end
  )";
  std::vector<Object> objects(512);
  for (int i = 0; i < int(objects.size()); ++i) {
    objects[i].parameters["id"] = i + 1;
    objects[i].pos.x = i + 1;
    objects[i].script = file;
  }
  Game game(objects, {}, [](auto) {}, temp / "Saves", false, temp);
  game.tick(.02f, {});
  auto first = game.findByGuid(objects[0].guid);
  game.reloadScriptForEntity(first);
  game.tick(.02f, {});
  expect(game.runtimeErrors().empty(), "shared VM runtime errors");
  for (int i = 0; i < int(objects.size()); ++i) {
    ReflectMap state;
    expect(game.readScriptState(game.findByGuid(objects[i].guid), state) &&
               state.at("id").asDouble() == i + 1 &&
               state.at("x").asDouble() == i + 1 &&
               state.at("n").asDouble() == (i ? 2 : 12),
           "shared VM script leakage");
  }
  std::ofstream(file)
      << "function on_reload() state.n=99 error('rollback') end";
  game.reloadScriptForEntity(first);
  game.tick(.02f, {});
  ReflectMap state;
  expect(game.readScriptState(first, state) && state.at("n").asDouble() == 13,
         "rollback after failed reload");
  puts("PASS 512 isolated environments, module cache, coroutines and reload");
}

void audio() {
  auto dir = fs::path(__FILE__).parent_path() / "fixtures";
  AudioEngine player([](auto) {});
  for (auto name : {"silence.mp3", "silence.ogg"}) {
    auto path = dir / name;
    AudioDecoder decoder(path);
    expect(decoder.channels() > 0, "compressed audio decoder");
    std::vector<float> block(32768 * decoder.channels());
    unsigned n = decoder.read(block, false);
    expect(n > 1000 && n < 32768 && !decoder.read(block, false), "audio EOF");
    expect(decoder.read(block, true) == 32768, "audio loop");
    if (auto h = player.play3D(path, {}, 0, 10, true)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      player.update({});
      player.stop(h);
    }
  }
  puts("PASS MP3 and Ogg Vorbis decoding and loops");
}
} // namespace
void testEngineFeatures(const fs::path &temp) {
  audio();
  terrain(temp);
  navigation(temp);
  ragdoll();
  environments(temp);
}
