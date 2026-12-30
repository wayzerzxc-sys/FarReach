#include <FarReach.hpp>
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
 "materials":[{"pbrMetallicRoughness":{"metallicFactor":0,"roughnessFactor":0.8,"baseColorTexture":{"index":0}}}],
 "meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"indices":2,"material":0}]}],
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
             ascii[0].material->albedo->width == 2,
         "glTF import");
  return binary;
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
int main(int argc, char **) try {
  auto data = fixture();
  Config config{512, 320, false, argc > 1};
  {
    Engine e(config);
    auto id = e.upload(data[0]);
    Draw draws[] = {{id, {0, 0, -3}}, {id, {.9, 0, -2.1}, {1, 0, 0, 0}, .34f}};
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
    e.release(id);
  }
  Engine second(config);
  expect(second.render({}, {}, true).presented, "Engine recreation");
  testAssetCache(config);
  puts("PASS glTF GLB PNG lighting shadows restart asset-cache");
} catch (const std::exception &e) {
  puts(e.what());
  return 1;
}
