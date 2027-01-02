#include <Game.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <json.hpp>
#include <stdexcept>
#include <string>
#include <vector>

using namespace fr;

namespace {
void expect(bool cond, const std::string &msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg.c_str());
    std::exit(1);
  }
}

void expectThrows(const std::function<void()> &fn, const std::string &msg) {
  bool threw = false;
  try {
    fn();
  } catch (const std::exception &) {
    threw = true;
  }
  expect(threw, msg + " (expected exception)");
}

void writeVec3Gltf(const fs::path &gltfPath, const std::vector<float> &xyz) {
  fs::path binPath = gltfPath;
  binPath.replace_extension(".bin");
  std::ofstream bin(binPath, std::ios::binary | std::ios::trunc);
  bin.write(reinterpret_cast<const char *>(xyz.data()),
            static_cast<std::streamsize>(xyz.size() * sizeof(float)));
  bin.close();

  const size_t byteLen = xyz.size() * sizeof(float);
  const size_t vertCount = xyz.size() / 3;
  std::ofstream out(gltfPath, std::ios::trunc);
  out << R"({"asset":{"version":"2.0"},"buffers":[{"uri":")"
      << utf(binPath.filename()) << R"(","byteLength":)" << byteLen
      << R"(}],"bufferViews":[{"buffer":0,"byteLength":)" << byteLen
      << R"(}],"accessors":[{"bufferView":0,"componentType":5126,"type":"VEC3","count":)"
      << vertCount
      << R"(}],"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],"nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0})";
}

Object makeFloor(double size = 40.0) {
  Object f;
  f.name = "Floor";
  f.pos = {0.0, -0.5, 0.0};
  f.body = Body::Static;
  f.collider = Collider::Box;
  f.size = {float(size), 1.f, float(size)};
  return f;
}

void stepGame(Game &game, int ticks = 180) {
  for (int i = 0; i < ticks; ++i)
    game.tickFixed(1.f / 60.f, {});
}

bool near(double a, double b, double eps = 0.08) {
  return std::isfinite(a) && std::abs(a - b) <= eps;
}

void testDynamicAndStaticPrimitives() {
  struct Case {
    const char *label;
    Collider shape;
    glm::vec3 size;
    double expectedRestY;
    double expectedTopRayY;
  };
  const std::vector<Case> cases = {
      {"Sphere", Collider::Sphere, {1.2f, 99.f, 99.f}, 0.6, 1.2},
      {"Capsule", Collider::Capsule, {0.8f, 2.2f, 99.f}, 1.1, 2.2},
      {"Cylinder", Collider::Cylinder, {1.0f, 1.6f, 99.f}, 0.8, 1.6},
  };

  for (const auto &c : cases) {
    // Dynamic drop onto floor at y = 0.
    Object obj;
    obj.name = c.label;
    obj.pos = {0.0, 4.0, 0.0};
    obj.body = Body::Dynamic;
    obj.collider = c.shape;
    obj.size = c.size;
    obj.mass = 2.0f;
    Game dyn({makeFloor(), obj}, {}, [](auto) {});
    stepGame(dyn, 200);
    const auto &tr = dyn.registry().get<Transform>(dyn.findByGuid(obj.guid));
    expect(near(tr.position.y, c.expectedRestY, 0.12),
           std::string(c.label) + " dynamic rest Y=" +
               std::to_string(tr.position.y) + " expected=" +
               std::to_string(c.expectedRestY));

    // Static raycast from above hits top surface at y = expectedTopRayY.
    Object st = obj;
    st.guid = newGuid();
    st.pos = {0.0, c.expectedRestY, 0.0};
    st.body = Body::Static;
    Game stat({st}, {}, [](auto) {});
    auto hit = stat.raycastFull({0.0, 6.0, 0.0}, {0.0, -10.0, 0.0});
    expect(hit.hit && near(hit.point.y, c.expectedTopRayY, 0.05),
           std::string(c.label) + " static top raycast Y=" +
               std::to_string(hit.point.y));
  }
  std::puts("PASS: Dynamic & static Sphere, Capsule, Cylinder");
}

void testDegeneratePrimitiveGuards() {
  // Short capsule (height < diameter) degenerates cleanly to sphere of radius = size.x * 0.5.
  Object shortCap;
  shortCap.name = "ShortCapsule";
  shortCap.pos = {0.0, 3.0, 0.0};
  shortCap.body = Body::Dynamic;
  shortCap.collider = Collider::Capsule;
  shortCap.size = {1.4f, 0.4f, 1.f};
  Game g1({makeFloor(), shortCap}, {}, [](auto) {});
  stepGame(g1, 180);
  auto capY = g1.registry().get<Transform>(g1.findByGuid(shortCap.guid)).position.y;
  expect(near(capY, 0.7, 0.1),
         "Short capsule sphere-degeneration rest Y=" + std::to_string(capY));

  // Very thin cylinder disk (convexRadius clamped safely, no Jolt assert).
  Object thinCyl;
  thinCyl.name = "ThinCylinder";
  thinCyl.pos = {0.0, 2.5, 0.0};
  thinCyl.body = Body::Dynamic;
  thinCyl.collider = Collider::Cylinder;
  thinCyl.size = {2.0f, 0.01f, 2.0f};
  Game g2({makeFloor(), thinCyl}, {}, [](auto) {});
  stepGame(g2, 180);
  auto cylY = g2.registry().get<Transform>(g2.findByGuid(thinCyl.guid)).position.y;
  expect(std::isfinite(cylY) && cylY > -0.1 && cylY < 0.2,
         "Thin cylinder rest Y=" + std::to_string(cylY));
  std::puts("PASS: Short Capsule & thin Cylinder edge cases");
}

void testConvexHullAndNonUniformScale(const fs::path &temp) {
  // Octahedron-like convex hull mesh (6 distinct non-coplanar vertices).
  const fs::path hullModel = temp / "octa.gltf";
  const std::vector<float> octa = {
      0.f,  1.f,  0.f,  -1.f, 0.f, 0.f,  0.f, 0.f, 1.f,
      0.f,  1.f,  0.f,  0.f,  0.f, 1.f,  1.f, 0.f, 0.f,
      0.f,  1.f,  0.f,  1.f,  0.f, 0.f,  0.f, 0.f, -1.f,
      0.f,  1.f,  0.f,  0.f,  0.f, -1.f, -1.f, 0.f, 0.f,
      0.f,  -1.f, 0.f,  0.f,  0.f, 1.f,  -1.f, 0.f, 0.f,
      0.f,  -1.f, 0.f,  1.f,  0.f, 0.f,  0.f, 0.f, 1.f,
      0.f,  -1.f, 0.f,  0.f,  0.f, -1.f, 1.f, 0.f, 0.f,
      0.f,  -1.f, 0.f,  -1.f, 0.f, 0.f,  0.f, 0.f, -1.f,
  };
  writeVec3Gltf(hullModel, octa);

  // Non-uniform scale on ConvexHull, Box, Sphere, Capsule, Cylinder, Compound.
  Object hullObj;
  hullObj.name = "Hull";
  hullObj.source = hullModel;
  hullObj.pos = {0.0, 4.0, 0.0};
  hullObj.scale = {1.5f, 0.8f, 2.0f};
  hullObj.body = Body::Dynamic;
  hullObj.collider = Collider::ConvexHull;
  hullObj.mass = 3.0f;

  Object boxObj;
  boxObj.name = "ScaledBox";
  boxObj.pos = {5.0, 3.0, 0.0};
  boxObj.scale = {1.0f, 2.0f, 0.5f};
  boxObj.size = {1.0f, 1.0f, 1.0f};
  boxObj.body = Body::Dynamic;
  boxObj.collider = Collider::Box;

  Object sphereObj;
  sphereObj.name = "ScaledSphere";
  sphereObj.pos = {-5.0, 3.0, 0.0};
  sphereObj.scale = {1.0f, 2.0f, 0.5f}; // max scale = 2.0 => radius = 0.5 * 2.0 = 1.0
  sphereObj.size = {1.0f, 1.0f, 1.0f};
  sphereObj.body = Body::Dynamic;
  sphereObj.collider = Collider::Sphere;

  Object capObj;
  capObj.name = "ScaledCap";
  capObj.pos = {10.0, 3.0, 0.0};
  capObj.scale = {1.0f, 2.0f, 1.5f};
  capObj.size = {0.6f, 1.5f, 1.0f}; // totalH = 3.0, radius = 0.45 => restY = 1.5
  capObj.body = Body::Dynamic;
  capObj.collider = Collider::Capsule;

  Object cylObj;
  cylObj.name = "ScaledCyl";
  cylObj.pos = {-10.0, 3.0, 0.0};
  cylObj.scale = {1.2f, 2.5f, 0.8f};
  cylObj.size = {1.0f, 0.8f, 1.0f}; // totalH = 2.0 => restY = 1.0
  cylObj.body = Body::Dynamic;
  cylObj.collider = Collider::Cylinder;

  Game game({makeFloor(80.0), hullObj, boxObj, sphereObj, capObj, cylObj}, {},
            [](auto) {});
  stepGame(game, 240);

  auto hy = game.registry().get<Transform>(game.findByGuid(hullObj.guid)).position.y;
  auto by = game.registry().get<Transform>(game.findByGuid(boxObj.guid)).position.y;
  auto sy = game.registry().get<Transform>(game.findByGuid(sphereObj.guid)).position.y;
  auto cy = game.registry().get<Transform>(game.findByGuid(capObj.guid)).position.y;
  auto ly = game.registry().get<Transform>(game.findByGuid(cylObj.guid)).position.y;
  expect(std::isfinite(hy) && hy > 0.1 && hy < 2.0, "ConvexHull landed stably: " + std::to_string(hy));
  expect(near(by, 1.0, 0.1), "ScaledBox rest Y=" + std::to_string(by));
  expect(near(sy, 1.0, 0.1), "ScaledSphere rest Y=" + std::to_string(sy));
  expect(near(cy, 1.5, 0.12), "ScaledCapsule rest Y=" + std::to_string(cy));
  expect(near(ly, 1.0, 0.12), "ScaledCylinder rest Y=" + std::to_string(ly));

  // Degenerate hulls: too few vertices, collinear, coplanar.
  const fs::path fewModel = temp / "few.gltf";
  writeVec3Gltf(fewModel, {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f});
  Object fewObj = hullObj;
  fewObj.source = fewModel;
  expectThrows([&] { Game g({fewObj}, {}, [](auto) {}); }, "ConvexHull <4 verts");

  const fs::path lineModel = temp / "line.gltf";
  writeVec3Gltf(lineModel, {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 2.f, 0.f, 0.f, 3.f, 0.f, 0.f, 4.f, 0.f, 0.f, 5.f, 0.f, 0.f});
  Object lineObj = hullObj;
  lineObj.source = lineModel;
  expectThrows([&] { Game g({lineObj}, {}, [](auto) {}); }, "ConvexHull collinear");

  const fs::path planeModel = temp / "plane.gltf";
  writeVec3Gltf(planeModel, {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 1.f, 0.f, 0.f, 1.f});
  Object planeObj = hullObj;
  planeObj.source = planeModel;
  expectThrows([&] { Game g({planeObj}, {}, [](auto) {}); }, "ConvexHull coplanar");

  std::puts("PASS: ConvexHull, non-uniform scale, and degenerate hull guards");
}

void testCompoundAndStaticOnlyGuards(const fs::path &temp) {
  Object comp;
  comp.name = "CompoundDyn";
  comp.pos = {0.0, 3.5, 0.0};
  comp.scale = {1.0f, 1.5f, 1.0f};
  comp.body = Body::Dynamic;
  comp.collider = Collider::Compound;
  comp.mass = 4.0f;
  comp.compoundShapes = {
      {Collider::Box, {2.f, 0.5f, 2.f}, {0.f, 0.f, 0.f}, {0.f, 15.f, 0.f}},
      {Collider::Sphere, {0.8f, 0.8f, 0.8f}, {0.f, 0.8f, 0.f}, {0.f, 0.f, 0.f}},
      {Collider::Capsule, {0.5f, 1.2f, 0.5f}, {1.2f, 0.2f, 0.f}, {0.f, 0.f, 90.f}},
      {Collider::Cylinder, {0.6f, 0.8f, 0.6f}, {-1.2f, 0.2f, 0.f}, {0.f, 0.f, 0.f}},
  };
  Game gDyn({makeFloor(), comp}, {}, [](auto) {});
  stepGame(gDyn, 200);
  auto y = gDyn.registry().get<Transform>(gDyn.findByGuid(comp.guid)).position.y;
  expect(std::isfinite(y) && y > 0.0 && y < 3.0, "Compound dynamic landed: " + std::to_string(y));

  // Static compound raycast hits upper sphere child.
  Object compStat = comp;
  compStat.guid = newGuid();
  compStat.pos = {0.0, 1.0, 0.0};
  compStat.scale = {1.f, 1.f, 1.f};
  compStat.body = Body::Static;
  Game gStat({compStat}, {}, [](auto) {});
  auto hit = gStat.raycastFull({0.0, 5.0, 0.0}, {0.0, -10.0, 0.0});
  expect(hit.hit && near(hit.point.y, 1.0 + 0.8 + 0.4, 0.05),
         "Static compound upper sphere raycast Y=" + std::to_string(hit.point.y));

  // Empty compound rejected.
  Object emptyComp = comp;
  emptyComp.compoundShapes.clear();
  expectThrows([&] { Game g({emptyComp}, {}, [](auto) {}); }, "Empty compound");

  // Recursive compound child rejected.
  Object recComp = comp;
  recComp.compoundShapes = {{Collider::Compound, {1.f, 1.f, 1.f}, {}, {}}};
  expectThrows([&] { Game g({recComp}, {}, [](auto) {}); }, "Recursive compound child");

  // Mesh and HeightField rejected on Dynamic bodies.
  const fs::path dummy = temp / "dummy.gltf";
  writeVec3Gltf(dummy, {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f});
  Object dynMesh;
  dynMesh.source = dummy;
  dynMesh.body = Body::Dynamic;
  dynMesh.collider = Collider::Mesh;
  expectThrows([&] { Game g({dynMesh}, {}, [](auto) {}); }, "Dynamic Mesh");

  Object dynHf = dynMesh;
  dynHf.collider = Collider::HeightField;
  expectThrows([&] { Game g({dynHf}, {}, [](auto) {}); }, "Dynamic HeightField");

  std::puts("PASS: Compound shapes and Static-only guards");
}

void testSerializationAndBackwardCompat(const fs::path &temp) {
  Project p;
  for (int i = 0; i < kColliderCount; ++i) {
    Object o;
    o.name = std::string("Shape_") + colliderLabel(Collider(i));
    o.body = isStaticOnlyCollider(Collider(i)) ? Body::Static : Body::Dynamic;
    o.collider = Collider(i);
    if (o.collider == Collider::Compound) {
      o.compoundShapes = {
          {Collider::Box, {1.f, 2.f, 3.f}, {0.5f, 0.f, -0.5f}, {10.f, 20.f, 30.f}},
          {Collider::Sphere, {1.5f, 1.f, 1.f}, {0.f, 2.f, 0.f}, {}},
      };
    }
    p.objects.push_back(o);
  }
  const fs::path projPath = temp / "shapes.frproj";
  writeProject(projPath, p);
  // Ensure "compound" key is omitted for non-compound objects.
  {
    std::ifstream in(projPath);
    nlohmann::json raw = nlohmann::json::parse(in);
    expect(!raw.at("objects").at(0).contains("compound"),
           "Box object should omit empty compound array");
    expect(raw.at("objects").at(int(Collider::Compound)).contains("compound"),
           "Compound object should serialize compound array");
  }
  Project loaded = readProject(projPath);
  expect(loaded.objects.size() == size_t(kColliderCount), "All collider types loaded");
  for (int i = 0; i < kColliderCount; ++i) {
    expect(loaded.objects[i].collider == Collider(i), "Collider enum round-trip");
  }
  const auto &parts = loaded.objects[int(Collider::Compound)].compoundShapes;
  expect(parts.size() == 2 && parts[0].shape == Collider::Box &&
             parts[1].shape == Collider::Sphere &&
             near(parts[0].rotation.z, 30.0, 0.01) &&
             near(parts[0].offset.x, 0.5, 0.01),
         "Compound parts round-trip");

  // Backward compatibility: legacy object with collider: 0..2 and no "compound" key.
  const fs::path legacyPath = temp / "legacy.frproj";
  std::ofstream(legacyPath) << R"({
    "version": 1,
    "guid": "11111111-1111-1111-1111-111111111111",
    "camera": [0, 2, 5],
    "view": [0, 0, 60],
    "sun": [30, 45, 4],
    "exposure": 1,
    "shadows": false,
    "objects": [{
      "name": "Legacy",
      "model": "",
      "lua": "",
      "position": [0, 0, 0],
      "angles": [0, 0, 0],
      "scale": [1, 1, 1],
      "spin": 0,
      "enabled": true,
      "light": false,
      "color": [1, 1, 1],
      "power": 1,
      "radius": 1,
      "body": 1,
      "collider": 2,
      "size": [1, 1, 1],
      "offset": [0, 0, 0],
      "mass": 1,
      "speed": 5,
      "jump": 5,
      "height": 1.8,
      "width": 0.35,
      "follow": 4
    }]
  })";
  Project legacy = readProject(legacyPath);
  expect(legacy.objects.size() == 1 &&
             legacy.objects[0].collider == Collider::HeightField &&
             legacy.objects[0].compoundShapes.empty(),
         "Legacy .frproj backward compatibility");
  std::puts("PASS: .frproj round-trip & backward compatibility");
}

void testLuaColliderApi(const fs::path &temp) {
  const fs::path script = temp / "collider_test.lua";
  std::ofstream(script) << R"(
    function start()
      assert(world.get(world.self, "collider") == "box")
      for _, kind in ipairs({"sphere", "capsule", "cylinder", "box"}) do
        world.set(world.self, "collider", kind)
        assert(world.get(world.self, "collider") == kind, "mismatch for " .. kind)
      end
      local okMesh = pcall(world.set, world.self, "collider", "mesh")
      assert(not okMesh, "dynamic mesh should fail")
      local okHf = pcall(world.set, world.self, "collider", "heightfield")
      assert(not okHf, "dynamic heightfield should fail")
      local okBad = pcall(world.set, world.self, "collider", "torus")
      assert(not okBad, "unknown collider should fail")
      world.set(world.self, "collider", "sphere")
    end
  )";
  Object obj;
  obj.name = "LuaBody";
  obj.pos = {0.0, 2.0, 0.0};
  obj.body = Body::Dynamic;
  obj.collider = Collider::Box;
  obj.script = script;
  Game game({makeFloor(), obj}, {}, [](auto) {});
  game.tickFixed(1.f / 60.f, {});
  expect(game.runtimeErrors().empty(),
         "Lua collider script errors: " +
             (game.runtimeErrors().empty() ? "" : game.runtimeErrors().front().message));
  auto id = game.findByGuid(obj.guid);
  expect(game.registry().get<PhysicsBody>(id).collider == Collider::Sphere,
         "Lua set collider persisted on PhysicsBody");
  std::puts("PASS: Lua world.get/world.set collider API");
}
} // namespace

int main() {
  const fs::path temp =
      fs::temp_directory_path() / ("farreach-physics-shapes-" + newGuid());
  fs::create_directories(temp);
  struct Cleanup {
    fs::path dir;
    ~Cleanup() {
      std::error_code ec;
      fs::remove_all(dir, ec);
    }
  } cleanup{temp};

  try {
    testDynamicAndStaticPrimitives();
    testDegeneratePrimitiveGuards();
    testConvexHullAndNonUniformScale(temp);
    testCompoundAndStaticOnlyGuards(temp);
    testSerializationAndBackwardCompat(temp);
    testLuaColliderApi(temp);
  } catch (const std::exception &e) {
    std::fprintf(stderr, "UNCAUGHT EXCEPTION: %s\n", e.what());
    return 1;
  }
  std::puts("ALL physics_shapes tests passed");
  return 0;
}
