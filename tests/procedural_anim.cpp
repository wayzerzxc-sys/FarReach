#include <AnimationSystem.hpp>
#include <FarReach.hpp>
#include <Game.hpp>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <stdexcept>
#include <vector>
#include <visibility.hpp>

using namespace fr;

namespace {

void expect(bool ok, const char *msg) {
  if (!ok)
    throw std::runtime_error(msg);
}

bool near(float a, float b, float eps = 1e-3f) {
  return std::isfinite(a) && std::abs(a - b) <= eps;
}

bool nearV(glm::vec3 a, glm::vec3 b, float eps = 1e-2f) {
  return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z) &&
         glm::length(a - b) <= eps;
}

bool isFiniteVec(glm::vec3 v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

std::shared_ptr<Skin> makeFaceTestSkin() {
  auto rig = std::make_shared<Rig>();
  auto addNode = [&](const char *name, int parent, glm::vec3 pos,
                     glm::quat rot = {1, 0, 0, 0}) {
    int idx = int(rig->nodes.size());
    Rig::Node n;
    n.name = name;
    n.parent = parent;
    n.rest.translation = pos;
    n.rest.rotation = rot;
    rig->nodes.push_back(std::move(n));
    rig->order.push_back(idx);
    if (parent >= 0)
      rig->nodes[size_t(parent)].children.push_back(idx);
    return idx;
  };

  int root = addNode("Root", -1, {0, 0, 0});
  int head = addNode("Head", root, {0, 1.5f, 0});
  // Intentionally rotate Jaw's rest frame by 90 deg around Z to prove Space::Model
  // rotates around armature/model axes independently of local joint roll.
  glm::quat jawRestRot = glm::angleAxis(glm::radians(90.f), glm::vec3(0, 0, 1));
  int jaw = addNode("Jaw", head, {0, 0.0f, 0.02f}, jawRestRot);
  // Child bones in Jaw's local rotated frame.
  addNode("Teeth", jaw, {0.0f, -0.05f, 0.04f});
  int t1 = addNode("Tongue01", jaw, {0.0f, -0.04f, 0.03f});
  addNode("Tongue02", t1, {0.0f, -0.02f, 0.03f});
  rig->buildIndices();

  auto skin = std::make_shared<Skin>();
  skin->rig = rig;
  for (size_t i = 0; i < rig->nodes.size(); ++i) {
    skin->joints.push_back(int(i));
    skin->inverseBind.emplace_back(1.0f);
  }
  return skin;
}

MeshData makeStaticCube() {
  MeshData md;
  auto pushFace = [&](glm::vec3 n, glm::vec3 u, glm::vec3 v, glm::vec3 c) {
    uint32_t base = uint32_t(md.vertices.size());
    glm::vec3 p0 = n * 0.5f - u * 0.5f - v * 0.5f;
    glm::vec3 p1 = n * 0.5f + u * 0.5f - v * 0.5f;
    glm::vec3 p2 = n * 0.5f + u * 0.5f + v * 0.5f;
    glm::vec3 p3 = n * 0.5f - u * 0.5f + v * 0.5f;
    // Shift cube up so bottom sits at y=0, top at y=1.
    glm::vec3 shift{0.f, 0.5f, 0.f};
    md.vertices.push_back({p0 + shift, n, c, {0, 0}, {u, 1.f}});
    md.vertices.push_back({p1 + shift, n, c, {1, 0}, {u, 1.f}});
    md.vertices.push_back({p2 + shift, n, c, {1, 1}, {u, 1.f}});
    md.vertices.push_back({p3 + shift, n, c, {0, 1}, {u, 1.f}});
    md.indices.push_back(base + 0);
    md.indices.push_back(base + 1);
    md.indices.push_back(base + 2);
    md.indices.push_back(base + 0);
    md.indices.push_back(base + 2);
    md.indices.push_back(base + 3);
  };
  pushFace({0, 0, 1}, {1, 0, 0}, {0, 1, 0}, {0.8f, 0.3f, 0.25f});
  pushFace({0, 0, -1}, {-1, 0, 0}, {0, 1, 0}, {0.25f, 0.6f, 0.85f});
  pushFace({1, 0, 0}, {0, 0, -1}, {0, 1, 0}, {0.3f, 0.8f, 0.4f});
  pushFace({-1, 0, 0}, {0, 0, 1}, {0, 1, 0}, {0.85f, 0.75f, 0.25f});
  pushFace({0, 1, 0}, {1, 0, 0}, {0, 0, -1}, {0.9f, 0.9f, 0.95f});
  pushFace({0, -1, 0}, {1, 0, 0}, {0, 0, 1}, {0.4f, 0.4f, 0.45f});
  return md;
}

void testBoneOverrides() {
  auto skin = makeFaceTestSkin();
  Animator anim;
  AnimationRuntime rt;
  rt.bindSkin(skin);
  BoneMapping mapping;
  AnimationLodConfig lod;
  lod.enabled = false;
  std::vector<IKConstraintDesc> iks;
  FootPlacementConfig footCfg;
  std::vector<SocketConfig> sockets;
  SocketConfig jawSocket;
  jawSocket.name = "MouthTip";
  jawSocket.boneName = "Tongue02";
  jawSocket.localOffset = {0.f, 0.f, 0.02f};
  sockets.push_back(jawSocket);

  auto evalPose = [&]() {
    AnimationSystem::finalizePoseAndIK(
        anim, rt, mapping, iks, footCfg, sockets, lod, 2.0, glm::dvec3(0),
        glm::quat(1, 0, 0, 0), 1.f, true, 1.f / 60.f, {}, {}, 1.f);
  };

  evalPose();
  glm::dvec3 baseJawPos, baseTeethPos, baseTonguePos, baseSocketPos;
  glm::quat baseJawRot, baseTeethRot, baseTongueRot;
  expect(AnimationSystem::getBoneWorldTransform(rt, "Jaw", {}, {1, 0, 0, 0}, 1.f,
                                                baseJawPos, baseJawRot),
         "Jaw base transform missing");
  expect(AnimationSystem::getBoneWorldTransform(rt, "Teeth", {}, {1, 0, 0, 0}, 1.f,
                                                baseTeethPos, baseTeethRot),
         "Teeth base transform missing");
  expect(AnimationSystem::getBoneWorldTransform(rt, "Tongue02", {}, {1, 0, 0, 0}, 1.f,
                                                baseTonguePos, baseTongueRot),
         "Tongue02 base transform missing");
  expect(rt.socketPoses.size() == 1 && rt.socketPoses[0].valid,
         "MouthTip socket missing");
  baseSocketPos = rt.socketPoses[0].position;

  // Weight = 0 must be an exact no-op.
  BoneOverride zeroOv;
  zeroOv.boneName = "Jaw";
  zeroOv.rotDeg = {30.f, 0.f, 0.f};
  zeroOv.pos = {0.f, 0.5f, 0.f};
  zeroOv.weight = 0.f;
  zeroOv.space = BoneOverride::Space::Model;
  rt.setBoneOverride(zeroOv);
  evalPose();
  glm::dvec3 p;
  glm::quat q;
  AnimationSystem::getBoneWorldTransform(rt, "Teeth", {}, {1, 0, 0, 0}, 1.f, p, q);
  expect(nearV(glm::vec3(p), glm::vec3(baseTeethPos), 1e-5f),
         "weight=0 bone override altered child pose");

  // Model-space additive rotation around +X should pitch child Teeth & Tongue02 downward (-Y).
  BoneOverride jawOv;
  jawOv.boneName = "Jaw";
  jawOv.rotDeg = {30.f, 0.f, 0.f};
  jawOv.weight = 1.f;
  jawOv.space = BoneOverride::Space::Model;
  jawOv.additive = true;
  rt.setBoneOverride(jawOv);

  // Also test order-independence: register Tongue01 override AFTER Jaw (parent).
  BoneOverride tongueOv;
  tongueOv.boneName = "Tongue01";
  tongueOv.pos = {0.f, 0.f, 0.05f}; // +0.05m forward in model space
  tongueOv.rotDeg = {15.f, 0.f, 0.f};
  tongueOv.weight = 1.f;
  tongueOv.space = BoneOverride::Space::Model;
  tongueOv.additive = true;
  rt.setBoneOverride(tongueOv);

  evalPose();
  glm::dvec3 newTeethPos, newTonguePos;
  glm::quat newTeethRot, newTongueRot;
  AnimationSystem::getBoneWorldTransform(rt, "Teeth", {}, {1, 0, 0, 0}, 1.f,
                                         newTeethPos, newTeethRot);
  AnimationSystem::getBoneWorldTransform(rt, "Tongue02", {}, {1, 0, 0, 0}, 1.f,
                                         newTonguePos, newTongueRot);
  expect(newTeethPos.y < baseTeethPos.y - 0.005,
         "Model-space +X Jaw rotation did not move child Teeth downward");
  expect(newTonguePos.z > baseTonguePos.z + 0.03,
         "Model-space +Z Tongue01 offset did not move child Tongue02 forward");
  expect(rt.socketPoses[0].position.z > baseSocketPos.z + 0.03,
         "MouthTip socket did not follow procedural bone overrides");

  // Local-space additive position offset.
  rt.clearBoneOverrides();
  BoneOverride localOv;
  localOv.boneName = "Head";
  localOv.pos = {0.2f, 0.1f, -0.05f};
  localOv.space = BoneOverride::Space::Local;
  localOv.additive = true;
  localOv.weight = 1.f;
  rt.setBoneOverride(localOv);
  evalPose();
  AnimationSystem::getBoneWorldTransform(rt, "Jaw", {}, {1, 0, 0, 0}, 1.f, p, q);
  expect(nearV(glm::vec3(p - baseJawPos), {0.2f, 0.1f, -0.05f}, 1e-4f),
         "Local-space additive offset did not propagate to child Jaw");

  // Clearing overrides restores exact base pose.
  rt.clearBoneOverrides();
  evalPose();
  AnimationSystem::getBoneWorldTransform(rt, "Teeth", {}, {1, 0, 0, 0}, 1.f, p, q);
  expect(nearV(glm::vec3(p), glm::vec3(baseTeethPos), 1e-5f),
         "clearBoneOverrides did not restore Teeth base pose");
  AnimationSystem::getBoneWorldTransform(rt, "Tongue02", {}, {1, 0, 0, 0}, 1.f, p, q);
  expect(nearV(glm::vec3(p), glm::vec3(baseTonguePos), 1e-5f),
         "clearBoneOverrides did not restore Tongue02 base pose");
  expect(nearV(glm::vec3(rt.socketPoses[0].position), glm::vec3(baseSocketPos), 1e-5f),
         "clearBoneOverrides did not restore socket base pose");

  std::printf("[ok] bone overrides (local, model, hierarchy, sockets, weight=0, clear)\n");
}

void testSkinFrameZeroCostAndPacking() {
  Geometry g{};
  g.region.offset = 64 * sizeof(Vertex);
  g.boundsCenter = {0.f, 0.5f, 0.f};
  g.boundsExtent = {0.5f, 0.5f, 0.5f};
  g.radius = std::sqrt(0.75f);
  g.vertexCount = 24;
  MeshTable meshes;
  meshes[1] = g;

  SkinFrame sf;
  ProceduralDeform inactive;
  inactive.enabled = true;
  inactive.squash = 0.f;
  expect(!inactive.isActive(), "Zero ProceduralDeform reported active");

  Draw d0{1, {}, {1, 0, 0, 0}, {1, 1, 1}};
  d0.deform = &inactive;
  sf.prepare(std::span(&d0, 1), meshes);
  expect(sf.matrices.size() == 1 && sf.ranges[0].morph == 0,
         "Inactive ProceduralDeform allocated SSBO matrices");

  ProceduralDeform active;
  active.enabled = true;
  active.weight = 1.f;
  active.squash = 0.5f;
  active.bendAngle = glm::radians(35.f);
  active.twistAngle = glm::radians(45.f);
  active.taper = -0.3f;
  active.waveAmp = 0.25f;
  active.jelly = {0.1f, -0.2f, 0.05f};
  expect(active.isActive(), "Active ProceduralDeform reported inactive");

  Draw d1{1, {}, {1, 0, 0, 0}, {1, 1, 1}};
  d1.deform = &active;
  sf.prepare(std::span(&d1, 1), meshes);
  expect(sf.matrices.size() == 4, "Procedural-only deform should allocate 1 header + 2 param mat4s");
  expect(sf.ranges[0].morph == 1, "Procedural-only morph offset mismatch");
  expect(sf.matrices[1][0].x == 64.f, "Header firstVertex mismatch");
  expect(sf.matrices[1][0].y == 0.f, "Header hasMorphVerts should be 0 for procedural-only");
  expect(sf.matrices[1][0].z == 2.f, "Header procOffset mismatch");
  expect(near(sf.matrices[2][0].y, 0.5f), "Packed squash mismatch");
  expect(near(sf.matrices[3][0].z, 0.f) && near(sf.matrices[3][0].w, 1.f),
         "Auto-filled minY/maxY bounds mismatch");
  expect(sf.ranges[0].radius > g.radius,
         "Culling radius was not expanded for active ProceduralDeform");

  std::printf("[ok] SkinFrame zero-cost inactive check & 2-mat4 procedural packing\n");
}

void testGpuStaticCubeDeform(bool validation) {
  Engine engine({320, 240, false, validation, true});
  auto cube = makeStaticCube();
  Mesh mesh = engine.upload(cube);

  Camera cam;
  cam.position = {0.0, 0.9, 3.0};
  cam.rotation = glm::quatLookAt(glm::normalize(glm::vec3(0.f, -0.15f, -1.f)),
                                 glm::vec3(0.f, 1.f, 0.f));

  Lighting lighting;
  lighting.toSun = glm::normalize(glm::vec3(0.4f, 0.8f, 0.5f));
  lighting.sun = {4.f, 3.8f, 3.4f};
  lighting.sky = {0.28f, 0.34f, 0.48f};
  lighting.ground = {0.1f, 0.1f, 0.12f};
  lighting.shadowRadius = 15.f; // Exercise shadow.vert path too!
  engine.setLighting(lighting);

  std::vector<uint8_t> basePixels, deformPixels;
  ProceduralDeform def;
  def.enabled = true;
  def.weight = 1.f;

  // Baseline undeformed render.
  engine.setCapture(&basePixels);
  Draw draw{mesh, {0.0, 0.0, 0.0}, {1, 0, 0, 0}, {1, 1, 1}};
  Frame f0 = engine.render(cam, std::span(&draw, 1), true);
  expect(f0.visible == 1, "Baseline cube not visible");

  // Render with combined squash + bend + twist + taper + wave + jelly.
  def.squash = 0.45f;
  def.bendAngle = glm::radians(40.f);
  def.bendDir = glm::radians(25.f);
  def.twistAngle = glm::radians(65.f);
  def.taper = -0.35f;
  def.waveAmp = 0.18f;
  def.waveFreq = 1.5f;
  def.wavePhase = 0.8f;
  def.jelly = {0.22f, -0.18f, 0.08f};
  def.jellyWobble = 0.35f;
  def.jellyFreq = 7.f;
  def.jellyPhase = 1.1f;
  draw.deform = &def;

  engine.setCapture(&deformPixels);
  Frame f1 = engine.render(cam, std::span(&draw, 1), true);
  engine.setCapture(nullptr);
  expect(f1.visible == 1, "Deformed cube not visible");
  expect(!basePixels.empty() && basePixels.size() == deformPixels.size(),
         "Capture buffer mismatch");

  size_t diffPixels = 0;
  for (size_t i = 0; i + 3 < basePixels.size(); i += 4) {
    int d = std::abs(int(basePixels[i + 0]) - int(deformPixels[i + 0])) +
            std::abs(int(basePixels[i + 1]) - int(deformPixels[i + 1])) +
            std::abs(int(basePixels[i + 2]) - int(deformPixels[i + 2]));
    if (d > 12)
      ++diffPixels;
  }
  expect(diffPixels > 100,
         "GPU procedural deform produced no visible change on static cube");

  engine.release(mesh);
  std::printf("[ok] GPU static cube deform + shadows (diffPixels=%zu, validation=%s)\n",
              diffPixels, validation ? "on" : "off");
}

void testSpringAndLuaRoundTrip() {
  // 1. Pure C++ spring damping stability.
  DeformState ds;
  ds.deform.enabled = true;
  ds.stiffness = 100.f;
  ds.damping = 8.f;
  ds.impulse({3.f, 4.f, -2.f}, 0.5f);
  float peak = 0.f;
  for (int i = 0; i < 60; ++i) {
    ds.step(1.f / 60.f);
    expect(isFiniteVec(ds.jellyPos) && isFiniteVec(ds.jellyVel),
           "DeformState spring produced NaN/Inf");
    peak = std::max(peak, glm::length(ds.jellyPos));
  }
  expect(peak > 0.05f, "DeformState impulse did not displace jellyPos");
  for (int i = 0; i < 240; ++i)
    ds.step(1.f / 60.f);
  expect(glm::length(ds.jellyPos) < 0.01f && ds.deform.jellyWobble < 0.01f,
         "DeformState spring did not settle toward zero under damping");

  // 2. Full Lua API round-trip inside Game.
  auto dir = std::filesystem::temp_directory_path() /
             ("fr-proc-anim-" +
              std::to_string(
                  std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directories(dir);
  auto luaPath = dir / "proc_test.lua";
  std::ofstream(luaPath) << R"(
function start()
    animation.bone_offset(world.self, "Jaw", { pos = {0.0, -0.02, 0.01}, rot = {25, 0, 0}, scale = {1, 1, 1}, weight = 0.75, space = "model", additive = true })
    animation.bone_offset(world.self, "Head", { rot = {0, 15, 0}, weight = 1.5, space = "local", additive = false })
    local list = animation.bone_offsets(world.self)
    if #list ~= 2 then error("Expected 2 bone offsets, got " .. #list) end
    local foundJaw, foundHead = false, false
    for _, o in ipairs(list) do
        if o.bone == "Jaw" then
            foundJaw = (o.space == "model" and o.additive == true and math.abs(o.weight - 0.75) < 1e-4 and math.abs(o.rot[1] - 25) < 1e-4)
        elseif o.bone == "Head" then
            foundHead = (o.space == "local" and o.additive == false and math.abs(o.weight - 1.0) < 1e-4)
        end
    end
    if not foundJaw or not foundHead then error("bone_offsets round-trip mismatch") end
    animation.clear_bone_offsets(world.self, "Head")
    if #animation.bone_offsets(world.self) ~= 1 then error("single clear_bone_offsets failed") end
    animation.clear_bone_offsets(world.self)
    if #animation.bone_offsets(world.self) ~= 0 then error("full clear_bone_offsets failed") end

    deform.set(world.self, { squash = 0.3, bend = 20, bend_dir = 45, twist = 30, taper = -0.2, wave_amp = 0.1, wave_freq = 2, wave_speed = 3 })
    local d = deform.get(world.self)
    if not d or not d.active or math.abs(d.squash - 0.3) > 1e-4 or math.abs(d.bend - 20) > 1e-3 or math.abs(d.twist - 30) > 1e-3 then
        error("deform.set/get round-trip mismatch")
    end
    deform.jelly(world.self, 0.5, 9.0, 6.0)
    deform.impulse(world.self, 2.0, 3.0, -1.0)
    state.stage = 1
end

function fixed_update(dt)
    if state.stage == 1 then
        state.frames = (state.frames or 0) + 1
        if state.frames == 30 then
            local d = deform.get(world.self)
            if not d or (d.jelly[1] == 0 and d.jelly[2] == 0) then
                error("deform.impulse did not advance jelly spring in fixed_update")
            end
            deform.clear(world.self)
            if deform.get(world.self) ~= nil then
                error("deform.clear did not remove DeformState")
            end
            state.done = 1
        end
    end
end
)";

  Object obj;
  obj.name = "Tester";
  obj.script = luaPath;
  std::vector<std::string> logs;
  Game game({obj}, {}, [&](std::string msg) { logs.push_back(std::move(msg)); },
            {}, false, dir);
  Actions empty{};
  for (int i = 0; i < 40; ++i)
    game.tickFixed(1.f / 60.f, empty);

  std::filesystem::remove_all(dir);

  auto errs = game.runtimeErrors();
  if (!errs.empty()) {
    std::string msg = "Lua runtime error: " + errs.front().message;
    throw std::runtime_error(msg);
  }
  auto e = game.registry().view<Identity>().front();
  ReflectMap st;
  expect(game.readScriptState(e, st), "Failed to read Lua script state");
  auto it = st.find("done");
  expect(it != st.end() && it->second.asDouble() == 1.0,
         "Lua procedural anim round-trip did not reach completion");
  expect(game.registry().try_get<DeformState>(e) == nullptr,
         "deform.clear left DeformState component attached");

  std::printf("[ok] spring damping + Lua animation.bone_offset* & deform.* round-trip\n");
}

} // namespace

int main(int argc, char **argv) {
  bool validation = false;
  for (int i = 1; i < argc; ++i)
    if (std::strcmp(argv[i], "--validation") == 0)
      validation = true;

  try {
    testBoneOverrides();
    testSkinFrameZeroCostAndPacking();
    testSpringAndLuaRoundTrip();
    testGpuStaticCubeDeform(validation);
    std::printf("ProceduralAnimTest PASSED\n");
    return 0;
  } catch (const std::exception &ex) {
    std::fprintf(stderr, "ProceduralAnimTest FAILED: %s\n", ex.what());
    return 1;
  }
}
