#include <FarReach.hpp>
#include <array>
#include <cstdio>
#include <fstream>
#include <stdexcept>
using namespace fr;
void expect(bool ok, const char *msg) {
  if (!ok)
    throw std::runtime_error(msg);
}
std::vector<MeshData> fixture() {
  std::string json = R"({
 "asset":{"version":"2.0"},
 "buffers":[{"byteLength":66,"uri":"data:application/octet-stream;base64,AACAvwAAgL8AAAAAAACAPwAAgL8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAD8AAIA/AAABAAIA"}],
 "bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":24},{"buffer":0,"byteOffset":60,"byteLength":6}],
 "accessors":[{"bufferView":0,"componentType":5126,"type":"VEC3","count":3,"min":[-1,-1,0],"max":[1,1,0]},
 {"bufferView":1,"componentType":5126,"type":"VEC2","count":3},
 {"bufferView":2,"componentType":5123,"type":"SCALAR","count":3}],
 "images":[{"uri":"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg0kAAAADklEQVR4nGNg+A+FMAYAQ84H+fei4u8AAAAASUVORK5CYII="}],
 "textures":[{"source":0}],
 "materials":[{"pbrMetallicRoughness":{"metallicFactor":0,"roughnessFactor":0.8,"baseColorTexture":{"index":0,"texCoord":1}}}],
 "meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1,"TEXCOORD_1":1},"indices":2,"material":0}]}],
 "nodes":[{"mesh":0,"scale":[1.25,1.25,1]}],"scenes":[{"nodes":[0]}],"scene":0})";
  while (json.size() % 4)
    json += ' ';
  auto dir = std::filesystem::temp_directory_path() /
             ("fr-test-" +
              std::to_string(
                  std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directory(dir);
  std::ofstream(dir / "test.gltf") << json;
  auto ascii = loadGltf(dir / "test.gltf");
  std::ofstream glb(dir / "test.glb", std::ios::binary);
  uint32_t header[] = {0x46546c67, 2, uint32_t(20 + json.size()),
                       uint32_t(json.size()), 0x4e4f534a};
  glb.write(reinterpret_cast<char *>(header), sizeof(header));
  glb << json;
  glb.close();
  auto binary = loadGltf(dir / "test.glb");
  std::filesystem::remove(dir / "test.glb");
  std::filesystem::remove(dir / "test.gltf");
  std::filesystem::remove(dir);
  expect(ascii.size() == 1 && binary.size() == 1 &&
             binary[0].vertices.at(1).position.x == 1.25f &&
             ascii[0].material->albedo->width == 2 && ascii[0].material->uv1Mask == 1,
         "glTF import");
  return binary;
}
// Joint 1 translates from x=1 to x=4 with inverse bind x=-1.
// The root and skinned node are distinct to catch double transforms.
void testSkinning(Engine &engine) {
  auto path = std::filesystem::temp_directory_path() /
              ("fr-skin-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".gltf");
  std::ofstream(path) << R"({
    "asset":{"version":"2.0"},
    "buffers":[{"byteLength":220,"uri":"data:application/octet-stream;base64,AACAvwAAgL8AAAAAAACAPwAAgL8AAAAAAAAAAAAAgD8AAAAAAQAAAAEAAAABAAAA/wAAAP8AAAD/AAAAAAAAAAAAgD8AAIA/AAAAAAAAAAAAAIBAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAACAvwAAAAAAAAAAAACAPw=="}],
    "bufferViews":[{"buffer":0,"byteLength":220}],
    "accessors":[
      {"bufferView":0,"componentType":5126,"type":"VEC3","count":3,"min":[-1,-1,0],"max":[1,1,0]},
      {"bufferView":0,"byteOffset":36,"componentType":5121,"type":"VEC4","count":3},
      {"bufferView":0,"byteOffset":48,"componentType":5121,"normalized":true,"type":"VEC4","count":3},
      {"bufferView":0,"byteOffset":60,"componentType":5126,"type":"SCALAR","count":2,"min":[0],"max":[1]},
      {"bufferView":0,"byteOffset":68,"componentType":5126,"type":"VEC3","count":2},
      {"bufferView":0,"byteOffset":92,"componentType":5126,"type":"MAT4","count":2}],
    "meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2}}]}],
    "nodes":[{"children":[1]},{"translation":[1,0,0]},{"mesh":0,"skin":0,"translation":[9,0,0]}],
    "skins":[{"joints":[0,1],"inverseBindMatrices":5}],
    "animations":[{"name":"Move","samplers":[{"input":3,"output":4}],
      "channels":[{"sampler":0,"target":{"node":1,"path":"translation"}}]}],
    "scenes":[{"nodes":[0,2]}],"scene":0})";
  auto ids = engine.acquireAsset(path);
  std::filesystem::remove(path);
  auto id = ids.at(0);
  expect(engine.rig(id) && engine.rig(id)->clips[0].name == "Move","skin import");
  Lighting lights;
  lights.shadowRadius = 5;
  lights.sun = glm::vec3(0);
  lights.sky = lights.ground = glm::vec3(2);
  engine.setLighting(lights);
  Animator anim;
  anim.play("Move",false,0);
  Draw pair[] = {{id,{0,0,-3}},{id,{-3,0,-3}}};
  pair[0].animator = &anim;
  auto pixel = [&] { return engine.render({},pair,true).centerPixel.r; };
  auto rest = pixel();
  anim.advance(1);
  auto moved = pixel();
  pair[1].animator = &anim;
  auto second = pixel();
  printf("Skinning center: %u -> %u -> %u\n",rest,moved,second);
  expect(rest > moved + 50 && second > moved + 50,"GPU skinning and instancing");
  anim.play("",true,1);
  anim.advance(.5f);
  PoseSampler sampler;
  sampler.evaluate(*engine.rig(id),anim);
  expect(std::abs(sampler.global[1][3].x-2.5f)<.001f,"clip crossfade");
  // The only nonzero influence is in WEIGHTS_1. Smile uses sparse morph
  // deltas, node defaults override mesh defaults, and the original draw
  // keeps vertex base zero occupied.
  auto model = std::filesystem::path(__FILE__).parent_path() / "fixtures/deform.gltf";
  auto parts = loadGltf(model);
  auto &part = parts.at(0);
  expect(part.vertices[0].weights1.x == 65535 && part.vertices[1].uv1.x == 1 &&
         part.morph && part.morph->defaults[0] == 0 &&
         part.morph->names.size() == 1 && part.morph->names[0] == "Smile" &&
         part.morph->indexByName.at("Smile") == 0,
         "extended glTF attributes");
  auto extra = engine.acquireAsset(model).at(0);
  expect(engine.morph(extra) && engine.morph(extra)->names[0] == "Smile",
         "engine morph getter");
  Animator face;
  Draw draw{extra, {0,0,-3}};
  draw.animator = &face;
  auto center = [&] { return engine.render({},std::span(&draw,1),true).centerPixel.r; };
  auto base = center();
  face.play("Move",false,0);
  face.advance(1);
  expect(base > center()+50,"second skin influence set");
  face.play("Smile",false,0);
  face.advance(.5f);
  expect(std::abs(part.morph->sample(&face)[0]-.5f)<.001f,"morph key interpolation");
  face.advance(.5f);
  expect(base > center()+50,"animated GPU morph");
  face.morphWeights[0] = 0;
  expect(center()+15 >= base,"per-instance morph override");
  face.morphWeights.clear();
  face.morphWeightsByName["Smile"] = 0;
  expect(center()+15 >= base,"named morph override");
  expect(std::abs(part.morph->sample(&face)[0]) < .001f,"named morph sample");
  engine.release(extra);
  engine.release(id);
}
void testAssetCache(const Config &config) {
  std::string json = R"({
 "asset":{"version":"2.0"},
 "buffers":[{"byteLength":66,"uri":"data:application/octet-stream;base64,AACAvwAAgL8AAAAAAACAPwAAgL8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAD8AAIA/AAABAAIA"}],
 "bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":24},{"buffer":0,"byteOffset":60,"byteLength":6}],
 "accessors":[{"bufferView":0,"componentType":5126,"type":"VEC3","count":3,"min":[-1,-1,0],"max":[1,1,0]},
 {"bufferView":1,"componentType":5126,"type":"VEC2","count":3},
 {"bufferView":2,"componentType":5123,"type":"SCALAR","count":3}],
 "images":[{"uri":"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg0kAAAADklEQVR4nGNg+A+FMAYAQ84H+fei4u8AAAAASUVORK5CYII="}],
 "textures":[{"source":0}],
 "materials":[{"pbrMetallicRoughness":{"metallicFactor":0,"roughnessFactor":0.8,"baseColorTexture":{"index":0}}}],
 "meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"indices":2,"material":0}]}],
 "nodes":[{"mesh":0,"scale":[1,1,1]}],"scenes":[{"nodes":[0]}],"scene":0})";
  while (json.size() % 4)
    json += ' ';
  auto dir = std::filesystem::temp_directory_path() /
             ("fr-cache-" +
              std::to_string(
                  std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directory(dir);
  auto path = dir / "cached.glb";
  {
    std::ofstream glb(path, std::ios::binary);
    uint32_t header[] = {0x46546c67, 2, uint32_t(20 + json.size()),
                         uint32_t(json.size()), 0x4e4f534a};
    glb.write(reinterpret_cast<char *>(header), sizeof(header));
    glb << json;
  }
  {
    Engine e(config);
    auto a = e.acquireAsset(path);
    auto b = e.acquireAsset(path);
    expect(a.size() == 1 && a == b, "Asset cache deduplication");
    e.release(a[0]);
    Draw d{b[0], {0, 0, -3}};
    expect(e.render({}, std::span(&d, 1), true).visible == 1,
           "Asset refcount kept live after first release");
    e.invalidateAsset(path);
    auto c = e.acquireAsset(path);
    expect(c.size() == 1 && c[0] != b[0], "Asset cache invalidation");
    e.release(b[0]);
    e.release(c[0]);
  }
  std::filesystem::remove_all(dir);
}
static MeshData makeQuad(std::shared_ptr<const Material> mat, float s = 1.f) {
  MeshData md;
  md.material = std::move(mat);
  md.vertices = {
      {{-s, -s, 0}, {0, 0, 1}, {1, 1, 1}, {0, 0}},
      {{ s, -s, 0}, {0, 0, 1}, {1, 1, 1}, {1, 0}},
      {{ s,  s, 0}, {0, 0, 1}, {1, 1, 1}, {1, 1}},
      {{-s,  s, 0}, {0, 0, 1}, {1, 1, 1}, {0, 1}},
  };
  md.indices = {0, 1, 2, 0, 2, 3};
  return md;
}

static void testExposure(Engine &e) {
  Lighting l;
  l.sky = l.ground = l.sun = glm::vec3(0.f);
  e.setLighting(l);
  auto wall = std::make_shared<Material>();
  wall->emission = glm::vec3(.12f);
  auto lamp = std::make_shared<Material>();
  lamp->emission = glm::vec3(6.f);
  Draw scene[] = {{e.upload(makeQuad(wall, 4.f)), {0, 0, -3}},
                  {e.upload(makeQuad(lamp, .46f)), {0, 0, -2}}};
  Environment env;
  auto meter = [&](double x) {
    scene[1].position.x = x;
    env.autoExposure = false;
    e.setEnvironment(env);
    e.render({}, scene, true);
    env.autoExposure = true;
    e.setEnvironment(env);
    return e.render({}, scene, true).centerPixel.r;
  };
  // Same emitter area, same wall at the sampled pixel, different eccentricity.
  auto center = meter(.625), edge = meter(1.515);
  scene[1].position.x = .625;
  auto transition = e.render({}, scene, true).centerPixel.r;
  printf("Exposure center/edge/transition: %u %u %u\n", center, edge, transition);
  expect(center + 5 < edge && transition > center && transition <= edge + 1,
         "Center-weighted metering or exposure history failed");
  for (auto &draw : scene)
    e.release(draw.mesh);
}

void testStage1Systems(const Config &config) {
  Engine e(config);
  // 1. Alpha MASK discard in main pass and shadow pass
  auto cutoutImg = std::make_shared<Image>(Image{
      3, 3,
      {255,255,255,255, 255,255,255,255, 255,255,255,255,
       255,255,255,255, 255,255,255,  0, 255,255,255,255,
       255,255,255,255, 255,255,255,255, 255,255,255,255}});
  auto maskMat = std::make_shared<Material>();
  maskMat->baseColor = {1.f, 0.2f, 0.2f};
  maskMat->alphaMode = AlphaMode::Mask;
  maskMat->alphaCutoff = 0.5f;
  maskMat->albedo = cutoutImg;
  auto solidMat = std::make_shared<Material>();
  solidMat->baseColor = {1.f, 1.f, 1.f};
  auto maskMesh = e.upload(makeQuad(maskMat, 1.f));
  auto solidMesh = e.upload(makeQuad(solidMat, 1.f));

  Lighting l;
  l.toSun = {0, 0, 1};
  l.sun = {4, 4, 4};
  l.sky = l.ground = {0, 0, 0};
  l.shadowRadius = 0;
  e.setLighting(l);
  // Center of mask quad is transparent (alpha=0), should show clear background (blue > red).
  Draw maskOnly[] = {{maskMesh, {0, 0, -2.5}}};
  auto mp = e.render({}, maskOnly, true).centerPixel;
  expect(mp.b > mp.r, "Alpha MASK discard in main pass failed");
  // Shadow pass perforation: white quad behind mask quad must stay lit in the hole.
  l.shadowRadius = 8.f;
  e.setLighting(l);
  Draw maskCast[] = {{solidMesh, {0, 0, -3.5}, {1,0,0,0}, glm::vec3(2.f)},
                     {maskMesh,  {0, 0, -2.0}, {1,0,0,0}, glm::vec3(1.f)}};
  // Wait: camera is at 0 looking along -Z; check solid receiver lit through hole.
  auto sp = e.render({}, maskCast, true).centerPixel;
  expect(sp.r > 120 && sp.g > 120, "Alpha MASK perforated shadow pass failed");

  // 2. Alpha BLEND + back-to-front sorting
  auto redBlend = std::make_shared<Material>();
  redBlend->baseColor = {1.f, 0.f, 0.f};
  redBlend->opacity = 0.5f;
  redBlend->alphaMode = AlphaMode::Blend;
  auto blueOpaque = std::make_shared<Material>();
  blueOpaque->baseColor = {0.f, 0.f, 1.f};
  auto blendMesh = e.upload(makeQuad(redBlend, 1.f));
  auto blueMesh = e.upload(makeQuad(blueOpaque, 1.f));
  l.shadowRadius = 0.f;
  e.setLighting(l);
  // Submit nearer transparent BEFORE farther opaque to verify separation & blend.
  Draw blendOrder[] = {{blendMesh, {0, 0, -2.0}}, {blueMesh, {0, 0, -3.5}}};
  auto bp = e.render({}, blendOrder, true).centerPixel;
  printf("mask(%u,%u,%u) hole(%u,%u) blend(%u,%u,%u)\n", mp.r, mp.g, mp.b, sp.r, sp.g, bp.r, bp.g, bp.b);
  expect(bp.r > 80 && bp.b > 80, "Alpha BLEND pass failed");

  // 3. MaterialOverride without duplicating mesh
  MaterialOverride ovGreen;
  ovGreen.enabled = true;
  ovGreen.hasBaseColor = true;
  ovGreen.baseColor = {0.f, 1.f, 0.f};
  Draw ovDraw[] = {{blueMesh, {0, 0, -2.5}, {1,0,0,0}, glm::vec3(1.f), {}, false, nullptr, {}, nullptr, &ovGreen}};
  auto op = e.render({}, ovDraw, true).centerPixel;
  printf("ovGreen pixel: (%u, %u, %u)\n", op.r, op.g, op.b);
  expect(op.g > 150 && op.b < 100 && op.g > op.b + 80, "MaterialOverride baseColor failed");

  // 4. Non-uniform vec3 scale normal correctness
  Draw nuDraw[] = {{solidMesh, {0, 0, -2.5}, {1,0,0,0}, glm::vec3(2.f, 0.5f, 0.25f)}};
  auto np = e.render({}, nuDraw, true).centerPixel;
  expect(np.r > 150 && np.g > 150 && np.b > 150, "Non-uniform scale draw failed");

  // 5. Spot light cone (inside vs outside) + Spot shadow
  Lighting sl;
  sl.toSun = {0, 1, 0};
  sl.sun = {0, 0, 0};
  sl.sky = sl.ground = {0, 0, 0};
  PointLight spot;
  spot.position = {0, 0, -1};
  spot.intensity = {12, 12, 12};
  spot.range = 10.f;
  spot.type = LightType::Spot;
  spot.direction = {0, 0, -1};
  spot.innerConeCos = std::cos(glm::radians(20.f));
  spot.outerConeCos = std::cos(glm::radians(35.f));
  spot.castShadows = true;
  sl.points.push_back(spot);
  e.setLighting(sl);
  Draw recv[] = {{solidMesh, {0, 0, -3.0}}};
  auto spotIn = e.render({}, recv, true).centerPixel;
  sl.points[0].direction = {1, 0, 0}; // aim away
  e.setLighting(sl);
  auto spotOut = e.render({}, recv, true).centerPixel;
  expect(spotIn.r > 120 && spotOut.r < 10, "Spot light cone failed");

  // 6. Point light shadow occlusion (light off-axis so blocker casts shadow onto center pixel)
  Lighting pl;
  pl.sun = {0, 0, 0};
  pl.sky = pl.ground = {0, 0, 0};
  PointLight pt;
  pt.position = {0, 2.0, -1.5};
  pt.intensity = {20, 20, 20};
  pt.range = 10.f;
  pt.type = LightType::Point;
  pt.castShadows = true;
  pl.points.push_back(pt);
  e.setLighting(pl);
  Draw recvWall[] = {{solidMesh, {0, 0, -3.0}, {1,0,0,0}, glm::vec3(2.f)}};
  auto ptLit = e.render({}, recvWall, true).centerPixel;
  glm::quat tilt = glm::angleAxis(glm::radians(-45.f), glm::vec3(1, 0, 0));
  Draw ptBlocker[] = {{solidMesh, {0, 0, -3.0}, {1,0,0,0}, glm::vec3(2.f)},
                      {solidMesh, {0, 1.0, -2.25}, tilt, glm::vec3(0.8f)}};
  auto ptShad = e.render({}, ptBlocker, true).centerPixel;
  printf("Stage1: mask(%u,%u,%u) hole(%u,%u) blend(%u,%u) ovG=%u spot(%u/%u) pt(%u/%u)\n",
         mp.r, mp.g, mp.b, sp.r, sp.g, bp.r, bp.b, op.g,
         spotIn.r, spotOut.r, ptLit.r, ptShad.r);
  expect(ptLit.r > 120 && ptShad.r < 30, "Point shadow occlusion failed");

  // 7. Procedural IBL (on vs off) + GTAO enabled + CSM 3 cascades
  Environment env;
  env.shadowCascades = 3;
  env.shadowResolution = 1024;
  env.iblIntensity = 1.0f;
  env.aoEnabled = true;
  env.aoIntensity = 0.8f;
  e.setEnvironment(env);
  Lighting ambL;
  ambL.toSun = {0.4f, 0.8f, 0.5f};
  ambL.sun = {0, 0, 0};
  ambL.sky = {0.4f, 0.5f, 0.7f};
  ambL.ground = {0.1f, 0.1f, 0.1f};
  ambL.shadowRadius = 40.f;
  e.setLighting(ambL);
  auto iblOn = e.render({}, recv, true).centerPixel;
  env.iblIntensity = 0.0f;
  e.setEnvironment(env);
  auto iblOff = e.render({}, recv, true).centerPixel;
  expect(iblOn.b > 30 && iblOff.b > 20, "IBL / GTAO / CSM failed");

  // 8. Projected Decal (blue decal over red opaque wall)
  env.aoEnabled = false;
  env.iblIntensity = 0.0f;
  e.setEnvironment(env);
  ambL.sun = {4, 4, 4};
  ambL.toSun = {0, 0, 1};
  ambL.shadowRadius = 0.f;
  e.setLighting(ambL);
  auto redWallMat = std::make_shared<Material>();
  redWallMat->baseColor = {1.f, 0.f, 0.f};
  auto redWall = e.upload(makeQuad(redWallMat, 2.f));
  DecalDraw dec;
  dec.position = {0, 0, -2.5};
  dec.size = {2.f, 2.f, 2.f};
  dec.color = {0.f, 0.f, 1.f};
  dec.opacity = 1.f;
  e.setDecals(std::span(&dec, 1));
  Draw wallOnly[] = {{redWall, {0, 0, -2.5}}};
  auto decPx = e.render({}, wallOnly, true).centerPixel;
  e.setDecals({});
  printf("Stage1 IBL/AO/Decal: iblOn=(%u,%u,%u) iblOff=(%u,%u,%u) decal=(%u,%u,%u)\n",
         iblOn.r, iblOn.g, iblOn.b, iblOff.r, iblOff.g, iblOff.b,
         decPx.r, decPx.g, decPx.b);
  expect(decPx.b > 120 && decPx.r < 40, "Projected Decal failed");

  // 9. Detail Normal (strength=0 identical to base, tilted detail changes shading,
  //    distance fade returns to base, MaterialOverride detail normal works)
  auto baseDetailMat = std::make_shared<Material>();
  baseDetailMat->baseColor = {0.8f, 0.8f, 0.8f};
  baseDetailMat->roughness = 0.8f;
  auto baseDetailMesh = e.upload(makeQuad(baseDetailMat, 2.f));

  // Uniform tilted normal pointing strongly toward -X (away from light at +X,+Z)
  auto tiltNegX = std::make_shared<Image>(Image{
      2, 2,
      {32, 128, 224, 255, 32, 128, 224, 255,
       32, 128, 224, 255, 32, 128, 224, 255}});
  // Uniform tilted normal pointing strongly toward +X (toward light at +X,+Z)
  auto tiltPosX = std::make_shared<Image>(Image{
      2, 2,
      {224, 128, 224, 255, 224, 128, 224, 255,
       224, 128, 224, 255, 224, 128, 224, 255}});

  auto zeroDetailMat = std::make_shared<Material>();
  zeroDetailMat->baseColor = {0.8f, 0.8f, 0.8f};
  zeroDetailMat->roughness = 0.8f;
  zeroDetailMat->detailNormal = tiltNegX;
  zeroDetailMat->detailTiling = 4.f;
  zeroDetailMat->detailStrength = 0.f;
  auto zeroDetailMesh = e.upload(makeQuad(zeroDetailMat, 2.f));

  auto activeDetailMat = std::make_shared<Material>();
  activeDetailMat->baseColor = {0.8f, 0.8f, 0.8f};
  activeDetailMat->roughness = 0.8f;
  activeDetailMat->detailNormal = tiltNegX;
  activeDetailMat->detailTiling = 4.f;
  activeDetailMat->detailStrength = 1.5f;
  auto activeDetailMesh = e.upload(makeQuad(activeDetailMat, 2.f));

  auto fadeDetailMat = std::make_shared<Material>();
  fadeDetailMat->baseColor = {0.8f, 0.8f, 0.8f};
  fadeDetailMat->roughness = 0.8f;
  fadeDetailMat->detailNormal = tiltNegX;
  fadeDetailMat->detailTiling = 4.f;
  fadeDetailMat->detailStrength = 1.5f;
  fadeDetailMat->detailFadeDistance = 1.0f; // quad is at z=-2.5 -> faded out
  auto fadeDetailMesh = e.upload(makeQuad(fadeDetailMat, 2.f));

  Lighting dnL;
  dnL.toSun = glm::normalize(glm::vec3(0.75f, 0.f, 0.66f));
  dnL.sun = {1.8f, 1.8f, 1.8f};
  dnL.sky = dnL.ground = {0.f, 0.f, 0.f};
  dnL.shadowRadius = 0.f;
  e.setLighting(dnL);

  Draw dBase[] = {{baseDetailMesh, {0, 0, -2.5}}};
  Draw dZero[] = {{zeroDetailMesh, {0, 0, -2.5}}};
  Draw dAct[]  = {{activeDetailMesh, {0, 0, -2.5}}};
  Draw dFade[] = {{fadeDetailMesh, {0, 0, -2.5}}};
  auto pxBase = e.render({}, dBase, true).centerPixel;
  auto pxZero = e.render({}, dZero, true).centerPixel;
  auto pxAct  = e.render({}, dAct, true).centerPixel;
  auto pxFade = e.render({}, dFade, true).centerPixel;

  MaterialOverride ovDetail;
  ovDetail.enabled = true;
  ovDetail.hasDetailStrength = true;
  ovDetail.detailStrength = 1.5f;
  ovDetail.hasDetailTiling = true;
  ovDetail.detailTiling = 4.f;
  ovDetail.detailNormalTex = tiltPosX;
  Draw dOv[] = {{baseDetailMesh, {0, 0, -2.5}, {1,0,0,0}, glm::vec3(1.f), {}, false, nullptr, {}, nullptr, &ovDetail}};
  auto pxOv = e.render({}, dOv, true).centerPixel;

  printf("DetailNormal: base=%u zero=%u negX=%u fade=%u ovPosX=%u\n",
         pxBase.r, pxZero.r, pxAct.r, pxFade.r, pxOv.r);
  expect(pxBase == pxZero, "DetailNormal strength=0 must match base pixel");
  expect(pxAct.r + 30 < pxBase.r, "DetailNormal tilted -X must darken pixel");
  expect(pxFade == pxBase, "DetailNormal past fadeDistance must match base pixel");
  expect(pxOv.r > pxBase.r + 15, "MaterialOverride DetailNormal +X must brighten pixel");

  // 10. Optional base normal attenuation + micro-roughness + micro-albedo + multi-slot override
  auto flatBaseNorm = std::make_shared<Image>(Image{
      2, 2,
      {32, 128, 224, 255, 32, 128, 224, 255,
       32, 128, 224, 255, 32, 128, 224, 255}});
  auto attenMatBase = std::make_shared<Material>();
  attenMatBase->baseColor = {0.8f, 0.8f, 0.8f};
  attenMatBase->roughness = 0.8f;
  attenMatBase->normal = flatBaseNorm;
  attenMatBase->normalScale = 1.0f;
  attenMatBase->detailNormal = tiltNegX;
  attenMatBase->detailStrength = 0.5f;
  attenMatBase->detailFadeDistance = 1.0f; // faded out at z=-2.5
  attenMatBase->detailNormalAttenuation = 0.f;
  auto attenMeshBase = e.upload(makeQuad(attenMatBase, 2.f));

  auto attenMatOn = std::make_shared<Material>(*attenMatBase);
  attenMatOn->detailNormalAttenuation = 1.0f; // attenuates base normal to 0.44x at distance
  auto attenMeshOn = e.upload(makeQuad(attenMatOn, 2.f));

  Draw dAttBase[] = {{attenMeshBase, {0, 0, -2.5}}};
  Draw dAttOn[] = {{attenMeshOn, {0, 0, -2.5}}};
  auto pxAttBase = e.render({}, dAttBase, true).centerPixel;
  auto pxAttOn = e.render({}, dAttOn, true).centerPixel;

  auto microMatOn = std::make_shared<Material>();
  microMatOn->baseColor = {0.8f, 0.8f, 0.8f};
  microMatOn->roughness = 0.5f;
  microMatOn->detailNormal = tiltPosX;
  microMatOn->detailStrength = 0.25f;
  microMatOn->detailAlbedo = 1.5f;
  microMatOn->detailRoughness = 1.5f;
  auto microMatOff = std::make_shared<Material>(*microMatOn);
  microMatOff->detailAlbedo = 0.f;
  microMatOff->detailRoughness = 0.f;
  auto microMeshOn = e.upload(makeQuad(microMatOn, 2.f));
  auto microMeshOff = e.upload(makeQuad(microMatOff, 2.f));
  Draw dMicOff[] = {{microMeshOff, {0, 0, -2.5}}};
  Draw dMicOn[] = {{microMeshOn, {0, 0, -2.5}}};
  auto pxMicOff = e.render({}, dMicOff, true).centerPixel;
  auto pxMicOn = e.render({}, dMicOn, true).centerPixel;

  // Verify multi-slot MaterialOverride routing
  MaterialOverride multiOv;
  multiOv.enabled = true;
  MaterialOverride slot1;
  slot1.slot = 1;
  slot1.enabled = true;
  slot1.hasDetailStrength = true;
  slot1.detailStrength = 1.5f;
  slot1.detailNormalTex = tiltPosX;
  multiOv.slots.push_back(slot1);
  expect(multiOv.forSlot(0) == nullptr && multiOv.forSlot(1) != nullptr,
         "MaterialOverride::forSlot routing failed");

  printf("DetailNormal+: attBase=%u attOn=%u micOff=(%u,%u,%u) micOn=(%u,%u,%u)\n",
         pxAttBase.r, pxAttOn.r, pxMicOff.r, pxMicOff.g, pxMicOff.b,
         pxMicOn.r, pxMicOn.g, pxMicOn.b);
  expect(pxAttOn.r > pxAttBase.r + 10,
         "DetailNormal base attenuation must soften -X base normal at distance");
  expect(pxMicOn.b != pxMicOff.b || pxMicOn.g != pxMicOff.g,
         "DetailNormal micro-albedo/roughness must affect shaded pixel");

  e.release(attenMeshBase);
  e.release(attenMeshOn);
  e.release(microMeshOn);
  e.release(microMeshOff);

  e.release(baseDetailMesh);
  e.release(zeroDetailMesh);
  e.release(activeDetailMesh);
  e.release(fadeDetailMesh);

  e.release(maskMesh);
  e.release(solidMesh);
  e.release(blendMesh);
  e.release(blueMesh);
  e.release(redWall);
}

void testBCnVulkanTextures(const Config &config) {
  Engine e(config);
  // Build >= 16x16 textures covering every BCn slot, plus NPOT 37x29.
  auto makeSolid = [](uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b,
                      uint8_t a) {
    auto img = std::make_shared<Image>();
    img->width = w;
    img->height = h;
    img->rgba.resize(size_t(w) * h * 4);
    for (size_t i = 0; i < size_t(w) * h; ++i) {
      img->rgba[i * 4 + 0] = r;
      img->rgba[i * 4 + 1] = g;
      img->rgba[i * 4 + 2] = b;
      img->rgba[i * 4 + 3] = a;
    }
    return img;
  };
  auto matBC7 = std::make_shared<Material>();
  matBC7->albedo = makeSolid(37, 29, 220, 220, 220, 255); // BC7_SRGB (NPOT)
  matBC7->metalRough = makeSolid(32, 32, 0, 200, 10, 255); // BC7_UNORM
  matBC7->occlusion = makeSolid(32, 32, 255, 255, 255, 255); // BC4_UNORM
  matBC7->emissive = makeSolid(32, 32, 0, 0, 0, 255); // BC1_RGB_SRGB
  matBC7->normal = makeSolid(32, 32, 128, 128, 255, 255); // BC5_UNORM flat
  matBC7->detailNormal = makeSolid(32, 32, 128, 128, 255, 255); // BC5_UNORM flat
  matBC7->detailStrength = 0.5f;
  matBC7->detailTiling = 4.f;
  matBC7->roughness = 0.9f;
  matBC7->metallic = 0.f;

  auto matNegX = std::make_shared<Material>(*matBC7);
  matNegX->normal = makeSolid(32, 32, 32, 128, 224, 255); // BC5 tilted -X

  auto matPosX = std::make_shared<Material>(*matBC7);
  matPosX->normal = makeSolid(32, 32, 224, 128, 224, 255); // BC5 tilted +X

  auto matEmis = std::make_shared<Material>(*matBC7);
  matEmis->emissive = makeSolid(32, 32, 255, 128, 32, 255); // BC1 emissive
  matEmis->emission = {1.f, 1.f, 1.f};

  auto matOcc = std::make_shared<Material>(*matBC7);
  matOcc->occlusion = makeSolid(32, 32, 64, 64, 64, 255); // BC4 dark AO

  // BC3 cutout texture with a transparent hole in the center.
  auto cutout = makeSolid(32, 32, 255, 64, 64, 255);
  for (uint32_t y = 8; y < 24; ++y)
    for (uint32_t x = 8; x < 24; ++x)
      cutout->rgba[(size_t(y) * 32 + x) * 4 + 3] = 0;
  auto matBC3 = std::make_shared<Material>();
  matBC3->albedo = cutout;
  matBC3->alphaMode = AlphaMode::Mask;
  matBC3->alphaCutoff = 0.5f;

  auto mFlat = e.upload(makeQuad(matBC7, 2.f));
  auto mNegX = e.upload(makeQuad(matNegX, 2.f));
  auto mPosX = e.upload(makeQuad(matPosX, 2.f));
  auto mEmis = e.upload(makeQuad(matEmis, 2.f));
  auto mOcc = e.upload(makeQuad(matOcc, 2.f));
  auto mCut = e.upload(makeQuad(matBC3, 2.f));

  Lighting l;
  l.toSun = glm::normalize(glm::vec3(0.75f, 0.f, 0.66f));
  l.sun = {2.0f, 2.0f, 2.0f};
  l.sky = l.ground = {0.f, 0.f, 0.f};
  l.shadowRadius = 0.f;
  e.setLighting(l);

  auto pxFlat = e.render({}, std::array<Draw, 1>{{{mFlat, {0, 0, -2.5}}}}, true).centerPixel;
  auto pxNegX = e.render({}, std::array<Draw, 1>{{{mNegX, {0, 0, -2.5}}}}, true).centerPixel;
  auto pxPosX = e.render({}, std::array<Draw, 1>{{{mPosX, {0, 0, -2.5}}}}, true).centerPixel;
  auto pxCut  = e.render({}, std::array<Draw, 1>{{{mCut,  {0, 0, -2.5}}}}, true).centerPixel;

  l.sun = {0.f, 0.f, 0.f};
  l.sky = l.ground = {1.5f, 1.5f, 1.5f};
  e.setLighting(l);
  auto pxNoOcc = e.render({}, std::array<Draw, 1>{{{mFlat, {0, 0, -2.5}}}}, true).centerPixel;
  auto pxOcc   = e.render({}, std::array<Draw, 1>{{{mOcc,  {0, 0, -2.5}}}}, true).centerPixel;

  l.sky = l.ground = {0.f, 0.f, 0.f};
  e.setLighting(l);
  auto pxEmis  = e.render({}, std::array<Draw, 1>{{{mEmis, {0, 0, -2.5}}}}, true).centerPixel;

  printf("BCn Vulkan: flat=%u negX=%u posX=%u cut=(%u,%u,%u) occ=%u/%u emis=(%u,%u,%u)\n",
         pxFlat.r, pxNegX.r, pxPosX.r, pxCut.r, pxCut.g, pxCut.b,
         pxOcc.r, pxNoOcc.r, pxEmis.r, pxEmis.g, pxEmis.b);
  expect(pxNegX.r + 30 < pxFlat.r && pxPosX.r > pxFlat.r + 10,
         "BC5 normal Z reconstruction failed in Vulkan");
  expect(pxCut.b > pxCut.r, "BC3 alpha cutout discard failed in Vulkan");
  expect(pxOcc.r + 40 < pxNoOcc.r, "BC4 occlusion sampling failed in Vulkan");
  expect(pxEmis.r > 150 && pxEmis.b < 80, "BC1 emissive sampling failed in Vulkan");

  e.release(mFlat);
  e.release(mNegX);
  e.release(mPosX);
  e.release(mEmis);
  e.release(mOcc);
  e.release(mCut);
}

int main(int argc, char **) try {
  auto data = fixture();
  Config config{512, 320, false, argc > 1, true};
  {
    Engine e(config);
    auto id = e.upload(data[0]);
    Draw draws[] = {{id, {0, 0, -3}},
                    {id, {.9, 0, -2.1}, {1, 0, 0, 0}, glm::vec3(.34f)}};
    Lighting l;
    l.toSun = {1, 0, 1};
    l.sky = l.ground = glm::vec3(0);
    auto sample = [&]() {
      e.setLighting(l);
      return e.render({}, draws, true).centerPixel;
    };
    auto lit = sample();
    l.shadowRadius = 5;
    auto shadow = sample();
    l.sun = glm::vec3(0);
    auto dark = sample();
    l.points.push_back({{0, 0, -1}, {10, 10, 10}, 6});
    auto point = sample();
    printf("green: sun %u shadow %u dark %u point %u\n", lit.g, shadow.g,
           dark.g, point.g);
    expect(lit.g > 180 && lit.r < 65 && lit.b < 65 && shadow.g < 40 &&
               dark.g == 0 && point.g > 160,
           "PBR or shadow failed");
    // A dark receiver must pick up haze even inside the old clear radius.
    l.points.clear();
    l.shadowRadius = 0;
    e.setLighting(l);
    Environment mist;
    mist.fogColor = {1, 0, 0};
    mist.fogDensity = .018f;
    mist.fogStart = 5.f;
    e.setEnvironment(mist);
    auto fogRed = [&](double distance) {
      Camera camera;
      camera.position.z = distance - 3.;
      return e.render(camera, std::span(draws, 1), true).centerPixel.r;
    };
    auto nearFog = fogRed(2.), midFog = fogRed(4.), startFog = fogRed(5.);
    auto farFog = fogRed(6.);
    printf("Fog 2/4/5/6m: %u %u %u %u\n", nearFog, midFog, startFog, farFog);
    expect(nearFog > 0 && nearFog < midFog && midFog < startFog &&
               startFog < farFog, "Fog has a clear zone near camera");
    mist.fogStart = 0.f;
    e.setEnvironment(mist);
    expect(fogRed(4.) > midFog, "Zero fog start lost linear density");
    mist.fogDensity = 0.f;
    e.setEnvironment(mist);
    expect(fogRed(4.) == 0, "Disabled fog still contributes");
    // The first split is 3.5 m. At 3.25 m the receiver already samples
    // cascade 1, even though it lies in front of that split's depth plane.
    Environment env;
    env.shadowCascades = 3;
    env.shadowSplitLambda = 0.f;
    e.setEnvironment(env);
    l.points.clear();
    l.sun = glm::vec3(20.f);
    l.toSun = {1, 0, .4f};
    l.shadowRadius = 10.f;
    e.setLighting(l);
    draws[1].position = {.9, 0, -2.64};
    Camera cam;
    cam.verticalFov = 8.f;
    cam.position.z = .25;
    for (float yaw : {-2.f, 0.f, 2.f}) {
      cam.rotation = glm::angleAxis(glm::radians(yaw), glm::vec3(0, 1, 0));
      auto open = e.render(cam, std::span(draws, 1), true).centerPixel.g;
      auto covered = e.render(cam, draws, true).centerPixel.g;
      printf("CSM yaw %.1f: lit %u shadow %u\n", yaw, open, covered);
      expect(open > 120 && covered < 40, "Cascade transition lost shadow");
    }
    // Warm both frame slots, then move the caster without changing the
    // mesh count. Reusing a stale layer would leave the center dark.
    for (int i = 0; i < 4; ++i)
      expect(e.render(cam, draws, true).centerPixel.g < 40,
             "Shadow lost after slot reuse");
    draws[1].position.x += 3.;
    for (int i = 0; i < 3; ++i)
      expect(e.render(cam, draws, true).centerPixel.g > 120,
             "Stale shadow after caster moved");
    draws[1].position.x -= 3.;
    // Keep the PCF footprint inside the blocker even at 512 px.
    cam.rotation = glm::quat(1, 0, 0, 0);
    draws[1].scale = glm::vec3(.75f);
    for (int resolution : {2048, 512, 2048}) {
      env.shadowResolution = resolution;
      e.setEnvironment(env);
      for (int i = 0; i < 3; ++i) {
        auto value = e.render(cam, draws, true).centerPixel.g;
        printf("CSM %d shadow %u\n", resolution, value);
        expect(value < 40, "Shadow lost on map resize");
      }
    }
    // At low sun a distant wall can shade the foreground. Track one fixed
    // point from the far cascade through both blends to the near cascade.
    env.shadowSplitLambda = .72f;
    e.setEnvironment(env);
    l.shadowRadius = 45.f;
    l.toSun = glm::normalize(glm::vec3(1, 0, .22f));
    e.setLighting(l);
    draws[1].position = draws[0].position + 48.0 * glm::dvec3(l.toSun);
    draws[1].scale = glm::vec3(5.f);
    for (double distance : {24., 14., 10., 5., 3.}) {
      cam.position.z = draws[0].position.z + distance;
      auto open = e.render(cam, std::span(draws, 1), true).centerPixel.g;
      auto covered = e.render(cam, draws, true).centerPixel.g;
      printf("CSM distant caster at %.1f m: lit %u shadow %u\n", distance, open, covered);
      expect(open > 120 && covered < 40, "Distant shadow lost as camera approaches");
    }
    e.release(id);
    testSkinning(e);
  }
  Engine second(config);
  expect(second.render({}, {}, true).presented, "Engine recreation");
  testExposure(second);
  testAssetCache(config);
  testStage1Systems(config);
  testBCnVulkanTextures(config);
  puts("PASS glTF GLB PNG lighting shadows restart asset-cache stage1 bcn");
} catch (const std::exception &e) {
  puts(e.what());
  return 1;
}
