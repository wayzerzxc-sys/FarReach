#include <FarReach.hpp>
#include <glm/gtc/type_ptr.hpp>
#define TINYGLTF_IMPLEMENTATION
#define STB_IMAGE_IMPLEMENTATION
#define TINYGLTF_NO_STB_IMAGE_WRITE
#include <fstream>
#include <future>
#include <mutex>
#include <set>
#include <tiny_gltf.h>
#include <unordered_map>
namespace fr {
namespace {
namespace tg = tinygltf;
void valid(bool ok, const char *why) {
  if (!ok)
    throw std::runtime_error(why);
}
struct Access {
  const tg::Accessor &a;
  const unsigned char *start;
  size_t stride, components, componentSize;
  Access(const tg::Model &m, int id) : a(m.accessors.at(id)) {
    valid(!a.sparse.isSparse && a.count && a.count <= UINT32_MAX,
          "Unsupported sparse or empty accessor");
    auto &view = m.bufferViews.at(a.bufferView);
    auto &bytes = m.buffers.at(view.buffer).data;
    int s = a.ByteStride(view), n = tg::GetNumComponentsInType(a.type),
        c = tg::GetComponentSizeInBytes(a.componentType);
    valid(s > 0 && n > 0 && n <= 4 && c > 0 && s >= n * c,
          "Invalid glTF stride");
    stride = s;
    components = n;
    componentSize = c;
    valid(view.byteOffset <= bytes.size() &&
              view.byteLength <= bytes.size() - view.byteOffset &&
              a.byteOffset <= view.byteLength,
          "Invalid glTF view");
    size_t remaining = view.byteLength - a.byteOffset;
    valid(remaining >= n * c && a.count - 1 <= (remaining - n * c) / stride,
          "Truncated accessor");
    start = bytes.data() + view.byteOffset + a.byteOffset;
  }
  template <class T> static T read(const unsigned char *p) {
    T value;
    std::memcpy(&value, p, sizeof value);
    return value;
  }
  uint32_t index(size_t i) const {
    auto p = start + i * stride;
    switch (a.componentType) {
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
      return *p;
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT:
      return read<uint16_t>(p);
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT:
      return read<uint32_t>(p);
    default:
      throw std::runtime_error("Invalid index format");
    }
  }
  glm::vec4 value(size_t i) const {
    glm::vec4 v(0, 0, 0, 1);
    for (size_t j = 0; j < components; ++j) {
      auto p = start + i * stride + j * componentSize;
      switch (a.componentType) {
      case TINYGLTF_COMPONENT_TYPE_FLOAT:
        v[j] = read<float>(p);
        break;
      case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
        v[j] = *p / (a.normalized ? 255.f : 1.f);
        break;
      case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT:
        v[j] = read<uint16_t>(p) / (a.normalized ? 65535.f : 1.f);
        break;
      default:
        throw std::runtime_error("Invalid vertex format");
      }
    }
    return v;
  }
};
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
  std::vector<MeshData> parts;
  std::map<int, Texture> images;
  std::map<int, std::shared_ptr<Material>> materials;
  std::set<int> active;
  Texture map(int id, int uv) {
    if (id < 0)
      return {};
    valid(uv == 0, "Only TEXCOORD_0 supported");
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
    valid(mat.alphaMode == "OPAQUE", "Only opaque glTF primitives supported");
    auto &p = mat.pbrMetallicRoughness;
    out.baseColor = glm::vec3(glm::make_vec4(p.baseColorFactor.data()));
    out.metallic = float(p.metallicFactor);
    out.roughness = float(p.roughnessFactor);
    if (mat.emissiveFactor.size() == 3)
      out.emission = glm::vec3(glm::make_vec3(mat.emissiveFactor.data()));
    out.normalScale = float(mat.normalTexture.scale);
    out.occlusionStrength = float(mat.occlusionTexture.strength);
    auto get = [&](auto &t) { return map(t.index, t.texCoord); };
    out.albedo = get(p.baseColorTexture);
    out.metalRough = get(p.metallicRoughnessTexture);
    out.normal = get(mat.normalTexture);
    out.occlusion = get(mat.occlusionTexture);
    out.emissive = get(mat.emissiveTexture);
    return ptr;
  }
  void primitive(const tg::Primitive &p, glm::mat4 world) {
    valid(p.mode == TINYGLTF_MODE_TRIANGLES && p.targets.empty(),
          "Static triangle primitives required");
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
    bool normals = attribute("NORMAL", 3, [&](Vertex &x, glm::vec4 a) {
      x.normal = glm::normalize(normalMatrix * glm::vec3(a));
    });
    attribute("TANGENT", 4, [&](Vertex &x, glm::vec4 a) {
      x.tangent = {glm::normalize(glm::mat3(world) * glm::vec3(a)),
                   a.w * orientation};
    });
    attribute("TEXCOORD_0", 2, [](Vertex &x, glm::vec4 a) { x.uv = a; });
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
    if (p.material >= 0 && m.materials.at(p.material).doubleSided) {
      uint32_t count = uint32_t(v.size());
      for (unsigned i = 0; i < count; ++i) {
        auto x = v[i];
        x.normal = -x.normal;
        x.tangent.w *= -1;
        v.push_back(x);
      }
      for (size_t i = idx.size(); i > 0; --i)
        idx.push_back(count + idx[i - 1]);
    }
  }
  void node(int id, glm::mat4 parent) {
    valid(active.size() < 256 && active.insert(id).second,
          "Invalid node hierarchy");
    auto &n = m.nodes.at(id);
    valid(n.skin < 0, "Skinned meshes unsupported");
    auto world = parent * transform(n);
    if (n.mesh >= 0 && glm::determinant(glm::mat3(world)) != 0)
      for (auto &p : m.meshes.at(n.mesh).primitives)
        primitive(p, world);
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
  if (m.scenes.empty()) {
    for (auto &mesh : m.meshes)
      for (auto &p : mesh.primitives)
        asset.primitive(p, glm::mat4(1));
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
