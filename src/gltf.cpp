#include <FarReach.hpp>
#include <glm/gtc/type_ptr.hpp>
#define TINYGLTF_IMPLEMENTATION
#define STB_IMAGE_IMPLEMENTATION
#define TINYGLTF_NO_STB_IMAGE_WRITE
#include <fstream>
#include <future>
#include <mutex>
#include <set>
#include "gltf_access.hpp"
#include <unordered_map>
namespace fr {
namespace {
using namespace gltf;
glm::mat4 transform(const tg::Node &n) {
  if (!n.matrix.empty()) {
    valid(n.matrix.size() == 16, "Invalid matrix");
    return glm::mat4(glm::make_mat4(n.matrix.data()));
  }
  glm::mat4 m(1);
  if (n.translation.size() == 3)
    m = glm::translate(m, glm::vec3(glm::make_vec3(n.translation.data())));
  if (n.rotation.size() == 4)
    m *= glm::mat4_cast(
        glm::quat(n.rotation[3], n.rotation[0], n.rotation[1], n.rotation[2]));
  if (n.scale.size() == 3)
    m = glm::scale(m, glm::vec3(glm::make_vec3(n.scale.data())));
  return m;
}
struct Import {
  tg::Model m;
  std::vector<std::shared_ptr<const Skin>> skins;
  std::vector<MeshData> parts;
  std::map<int, Texture> images;
  std::map<int, std::shared_ptr<Material>> materials;
  std::set<int> active;
  Texture map(int id, int uv) {
    if (id < 0)
      return {};
    valid(uv == 0 || uv == 1, "Expected TEXCOORD_0 or TEXCOORD_1");
    auto source = m.textures.at(id).source;
    auto &result = images[source];
    if (!result) {
      auto &src = m.images.at(source);
      valid(src.bits == 8 && src.component == 4 && src.width > 0 &&
                src.height > 0,
            "Expected RGBA8 image");
      result = std::make_shared<Image>(Image{
          unsigned(src.width), unsigned(src.height), std::move(src.image)});
    }
    return result;
  }
  std::shared_ptr<Material> material(int id) {
    auto &ptr = materials[id];
    if (ptr)
      return ptr;
    ptr = std::make_shared<Material>();
    auto &out = *ptr;
    if (id < 0) {
      out.metallic = out.roughness = 1;
      return ptr;
    }
    auto &mat = m.materials.at(id);
    if (mat.alphaMode == "MASK")
      out.alphaMode = AlphaMode::Mask;
    else if (mat.alphaMode == "BLEND")
      out.alphaMode = AlphaMode::Blend;
    else if (mat.alphaMode == "OPAQUE" || mat.alphaMode.empty())
      out.alphaMode = AlphaMode::Opaque;
    else
      valid(false, "Unsupported glTF alphaMode");
    out.alphaCutoff = float(mat.alphaCutoff);
    out.doubleSided = mat.doubleSided;
    auto &p = mat.pbrMetallicRoughness;
    auto bcf = glm::make_vec4(p.baseColorFactor.data());
    out.baseColor = glm::vec3(bcf);
    out.opacity = float(bcf.a);
    out.metallic = float(p.metallicFactor);
    out.roughness = float(p.roughnessFactor);
    if (mat.emissiveFactor.size() == 3)
      out.emission = glm::vec3(glm::make_vec3(mat.emissiveFactor.data()));
    out.normalScale = float(mat.normalTexture.scale);
    out.occlusionStrength = float(mat.occlusionTexture.strength);
    unsigned slot = 0;
    auto get = [&](auto &t) {
      if (t.index >= 0 && t.texCoord == 1) out.uv1Mask |= 1u << slot;
      ++slot;
      return map(t.index, t.texCoord);
    };
    out.albedo = get(p.baseColorTexture);
    out.metalRough = get(p.metallicRoughnessTexture);
    out.normal = get(mat.normalTexture);
    out.occlusion = get(mat.occlusionTexture);
    out.emissive = get(mat.emissiveTexture);
    return ptr;
  }
  void primitive(const tg::Primitive &p, glm::mat4 world, int skinId = -1,
                 int nodeId = -1, const tg::Mesh *mesh = nullptr) {
    valid(p.mode == TINYGLTF_MODE_TRIANGLES, "Expected triangles");
    auto &out = parts.emplace_back();
    out.material = material(p.material);
    auto &v = out.vertices;
    auto &idx = out.indices;
    auto normalMatrix = glm::transpose(glm::inverse(glm::mat3(world)));
    float orientation = glm::determinant(glm::mat3(world)) < 0 ? -1.f : 1.f;
    Access positions(m, p.attributes.at("POSITION"));
    valid(positions.components == 3, "Invalid positions");
    v.resize(positions.a.count);
    for (size_t i = 0; i < v.size(); ++i)
      v[i].position = world * positions.value(i);
    auto attribute = [&](const char *name, int count, auto set) {
      auto it = p.attributes.find(name);
      if (it == p.attributes.end())
        return false;
      Access attr(m, it->second);
      valid(attr.a.count == v.size() &&
                (attr.components == count ||
                 (std::string_view(name) == "COLOR_0" && attr.components == 4)),
            "Invalid attribute");
      for (size_t i = 0; i < v.size(); ++i)
        set(v[i], attr.value(i));
      return true;
    };
    if (skinId >= 0) {
      out.skin = skins.at(skinId);
      valid(!p.attributes.contains("JOINTS_2") && !p.attributes.contains("WEIGHTS_2"),
            "At most eight skin influences per vertex");
      std::vector<glm::vec4> weights[2];
      for (int set=0;set<2;++set) {
        auto key=std::to_string(set);
        if (set && !p.attributes.contains("JOINTS_1") && !p.attributes.contains("WEIGHTS_1")) break;
        Access ids(m,p.attributes.at("JOINTS_"+key)), w(m,p.attributes.at("WEIGHTS_"+key));
        valid(ids.components==4 && w.components==4 && ids.a.count==v.size() && w.a.count==v.size() &&
              !ids.a.normalized && (ids.a.componentType==5121 || ids.a.componentType==5123),
              "Invalid glTF skin attributes");
        for (size_t i=0;i<v.size();++i) {
          auto j=ids.value(i);
          for (int k=0;k<4;++k) valid(j[k]<out.skin->joints.size(),"Invalid joint index");
          (set ? v[i].joints1 : v[i].joints)=glm::u16vec4(j);
          weights[set].push_back(w.value(i));
        }
      }
      for (size_t i=0;i<v.size();++i) {
        auto a=weights[0][i], b=weights[1].empty()?glm::vec4(0):weights[1][i];
        float sum=glm::dot(a+b,glm::vec4(1));
        valid(sum>0 && std::isfinite(sum) && glm::all(glm::greaterThanEqual(glm::min(a,b),glm::vec4(0))),
              "Invalid vertex weights");
        v[i].weights=glm::u16vec4(glm::round(a/sum*65535.f));
        v[i].weights1=glm::u16vec4(glm::round(b/sum*65535.f));
      }
    }
    bool normals = attribute("NORMAL", 3, [&](Vertex &x, glm::vec4 a) {
      x.normal = glm::normalize(normalMatrix * glm::vec3(a));
    });
    attribute("TANGENT", 4, [&](Vertex &x, glm::vec4 a) {
      x.tangent = {glm::normalize(glm::mat3(world) * glm::vec3(a)),
                   a.w * orientation};
    });
    attribute("TEXCOORD_0", 2, [](Vertex &x, glm::vec4 a) { x.uv = a; });
    bool uv1=attribute("TEXCOORD_1",2,[](Vertex &x,glm::vec4 a){ x.uv1=a; });
    valid(!out.material->uv1Mask || uv1,"Missing TEXCOORD_1");
    if (!p.targets.empty()) {
      out.morph=readMorph(m,p,*mesh,nodeId,world,v.size());
    }
    attribute("COLOR_0", 3, [](Vertex &x, glm::vec4 a) { x.color = a; });
    if (p.indices >= 0) {
      Access ids(m, p.indices);
      valid(ids.components == 1, "Invalid indices");
      for (size_t i = 0; i < ids.a.count; i++) {
        auto k = ids.index(i);
        valid(k < v.size(), "Index out of range");
        idx.push_back(k);
      }
    } else
      for (uint32_t i = 0; i < v.size(); i++)
        idx.push_back(i);
    valid(idx.size() % 3 == 0, "Incomplete triangle");
    if (!normals)
      for (auto &vertex : v)
        vertex.normal = {};
    for (size_t i = 0; i < idx.size(); i += 3) {
      if (orientation < 0)
        std::swap(idx[i + 1], idx[i + 2]);
      if (!normals) {
        auto &a = v[idx[i]], &b = v[idx[i + 1]], &c = v[idx[i + 2]];
        auto n = glm::cross(b.position - a.position, c.position - a.position);
        a.normal += n;
        b.normal += n;
        c.normal += n;
      }
    }
    if (!normals)
      for (auto &vertex : v)
        vertex.normal = glm::length(vertex.normal) > 0
                            ? glm::normalize(vertex.normal)
                            : glm::vec3(0, 1, 0);
    // Double-sided materials are rendered via VK_CULL_MODE_NONE pipelines
    // with gl_FrontFacing normal flip in world.frag (zero vertex duplication).
  }
  void node(int id, glm::mat4 parent) {
    valid(active.size() < 256 && active.insert(id).second,
          "Invalid node hierarchy");
    auto &n = m.nodes.at(id);
    auto world = parent * transform(n);
    if (n.mesh >= 0 && glm::determinant(glm::mat3(world)) != 0)
      for (auto &p : m.meshes.at(n.mesh).primitives)
        primitive(p, n.skin < 0 ? world : glm::mat4(1), n.skin, id, &m.meshes.at(n.mesh));
    for (int child : n.children)
      node(child, world);
    active.erase(id);
  }
};
} // namespace
namespace {
struct FileCacheKey {
  std::string path;
  std::filesystem::file_time_type mtime{};
  uintmax_t size = 0;
  bool operator==(const FileCacheKey &) const = default;
};
struct FileCacheKeyHash {
  size_t operator()(const FileCacheKey &k) const {
    size_t h = std::hash<std::string>{}(k.path);
    h ^= std::hash<uintmax_t>{}(k.size) + 0x9e3779b9 + (h << 6) + (h >> 2);
    h ^= std::hash<long long>{}(k.mtime.time_since_epoch().count()) +
         0x9e3779b9 + (h << 6) + (h >> 2);
    return h;
  }
};
FileCacheKey makeFileKey(const std::filesystem::path &path) {
  std::error_code ec;
  auto abs = std::filesystem::weakly_canonical(path, ec);
  auto u = (ec ? path.lexically_normal() : abs).u8string();
  FileCacheKey k;
  k.path.assign(u.begin(), u.end());
  k.mtime = std::filesystem::last_write_time(path, ec);
  k.size = std::filesystem::file_size(path, ec);
  return k;
}
template <class T> struct SingleFlightCache {
  std::mutex mutex;
  std::unordered_map<FileCacheKey, std::weak_ptr<const T>, FileCacheKeyHash>
      cached;
  std::unordered_map<FileCacheKey, std::shared_future<std::shared_ptr<const T>>,
                     FileCacheKeyHash>
      inFlight;
  template <class Loader>
  std::shared_ptr<const T> get(const std::filesystem::path &path,
                               Loader &&loader) {
    auto key = makeFileKey(path);
    std::shared_future<std::shared_ptr<const T>> waiter;
    std::promise<std::shared_ptr<const T>> promise;
    bool owner = false;
    {
      std::lock_guard lock(mutex);
      if (auto it = cached.find(key); it != cached.end()) {
        if (auto live = it->second.lock())
          return live;
        cached.erase(it);
      }
      if (auto it = inFlight.find(key); it != inFlight.end()) {
        waiter = it->second;
      } else {
        waiter = promise.get_future().share();
        inFlight.emplace(key, waiter);
        owner = true;
      }
    }
    if (!owner)
      return waiter.get();
    try {
      auto value = loader();
      {
        std::lock_guard lock(mutex);
        cached[key] = value;
        inFlight.erase(key);
      }
      promise.set_value(value);
      return value;
    } catch (...) {
      {
        std::lock_guard lock(mutex);
        inFlight.erase(key);
      }
      promise.set_exception(std::current_exception());
      throw;
    }
  }
};
SingleFlightCache<std::vector<MeshData>> &meshDataCache() {
  static SingleFlightCache<std::vector<MeshData>> cache;
  return cache;
}
SingleFlightCache<Image> &textureFileCache() {
  static SingleFlightCache<Image> cache;
  return cache;
}
std::vector<MeshData> loadGltfUncached(const std::filesystem::path &path) {
  tg::TinyGLTF reader;
  Import asset;
  std::string error, warn;
  auto utf = path.u8string();
  std::string file(utf.begin(), utf.end());
  bool binary = path.extension() == ".glb" || path.extension() == ".GLB";
  bool ok = binary ? reader.LoadBinaryFromFile(&asset.m, &error, &warn, file)
                   : reader.LoadASCIIFromFile(&asset.m, &error, &warn, file);
  if (!ok)
    throw std::runtime_error("glTF: " + error);
  auto &m = asset.m;
  valid(m.extensionsRequired.empty(), "Required glTF extension unsupported");
  asset.skins = gltf::readSkins(m);
  if (m.scenes.empty() && !asset.skins.empty()) {
    const auto &nodes = asset.skins.front()->rig->nodes;
    for (int i = 0; i < int(nodes.size()); ++i)
      if (nodes[i].parent < 0) asset.node(i, glm::mat4(1));
  } else if (m.scenes.empty()) {
    for (auto &mesh : m.meshes)
      for (auto &p : mesh.primitives)
        asset.primitive(p, glm::mat4(1), -1, -1, &mesh);
  } else
    for (auto id : m.scenes.at(std::max(0, m.defaultScene)).nodes)
      asset.node(id, glm::mat4(1));
  return std::move(asset.parts);
}
} // namespace
std::vector<MeshData> loadGltf(const std::filesystem::path &path) {
  auto shared = meshDataCache().get(path, [&] {
    return std::make_shared<std::vector<MeshData>>(loadGltfUncached(path));
  });
  return *shared;
}
Texture loadTexture(const std::filesystem::path &path) {
  return textureFileCache().get(path, [&]() -> std::shared_ptr<Image> {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    auto size = in.tellg();
    valid(size > 0 && size <= INT_MAX, "Cannot read texture");
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    in.seekg(0);
    valid(bool(in.read(reinterpret_cast<char *>(bytes.data()), size)),
          "Truncated texture");
    int w, h, n;
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> raw(
        stbi_load_from_memory(bytes.data(), int(size), &w, &h, &n, 4),
        stbi_image_free);
    valid(bool(raw), "Image decode failed");
    return std::make_shared<Image>(Image{
        unsigned(w), unsigned(h), {raw.get(), raw.get() + size_t(w) * h * 4}});
  });
}
} // namespace fr
