#pragma once
#include <FarReach.hpp>
#include <tiny_gltf.h>
namespace fr::gltf {
namespace tg = tinygltf;
inline void valid(bool ok, const char *why) {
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
    valid(s > 0 && n > 0 && (n <= 4 || a.type == TINYGLTF_TYPE_MAT4) && c > 0 &&
              s >= n * c,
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
    valid(components <= 4, "Expected vector");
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

std::vector<std::shared_ptr<const Skin>> readSkins(const tg::Model &);
} // namespace fr::gltf
