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
  std::vector<unsigned char> dense;
  Access(const Access &) = delete;
  Access(const tg::Model &m, int id) : a(m.accessors.at(id)) {
    int n = tg::GetNumComponentsInType(a.type),
        c = tg::GetComponentSizeInBytes(a.componentType);
    valid(a.count && a.count <= UINT32_MAX && n > 0 &&
              (n <= 4 || a.type == TINYGLTF_TYPE_MAT4) && c > 0,
          "Invalid glTF accessor");
    components = n;
    componentSize = c;
    size_t width = n * c;
    auto bytesAt = [&](int viewId, size_t offset, size_t length) {
      auto &view = m.bufferViews.at(viewId);
      auto &bytes = m.buffers.at(view.buffer).data;
      valid(view.byteOffset <= bytes.size() &&
                view.byteLength <= bytes.size() - view.byteOffset &&
                offset <= view.byteLength && length <= view.byteLength - offset,
            "Truncated accessor");
      return bytes.data() + view.byteOffset + offset;
    };
    start = nullptr;
    stride = width;
    if (a.bufferView >= 0) {
      int s = a.ByteStride(m.bufferViews.at(a.bufferView));
      valid(s >= n * c, "Invalid glTF stride");
      stride = s;
      start =
          bytesAt(a.bufferView, a.byteOffset, (a.count - 1) * stride + width);
    }
    if (!a.sparse.isSparse && start)
      return;
    valid(a.count * width <= 512u * 1024 * 1024, "Sparse accessor too large");
    dense.resize(a.count * width);
    if (start)
      for (size_t i = 0; i < a.count; ++i)
        std::memcpy(dense.data() + i * width, start + i * stride, width);
    start = dense.data();
    stride = width;
    auto &sp = a.sparse;
    if (!sp.isSparse)
      return;
    int type = sp.indices.componentType;
    valid(sp.count > 0 && size_t(sp.count) <= a.count &&
              (type == 5121 || type == 5123 || type == 5125),
          "Invalid sparse indices");
    size_t size = tg::GetComponentSizeInBytes(type);
    auto ids =
        bytesAt(sp.indices.bufferView, sp.indices.byteOffset, size * sp.count);
    auto values =
        bytesAt(sp.values.bufferView, sp.values.byteOffset, width * sp.count);
    uint32_t previous = 0;
    for (int i = 0; i < sp.count; ++i, ids += size) {
      auto index = size == 1   ? uint32_t(*ids)
                   : size == 2 ? read<uint16_t>(ids)
                               : read<uint32_t>(ids);
      valid(index < a.count && (!i || index > previous),
            "Invalid sparse index");
      std::memcpy(dense.data() + index * width, values + i * width, width);
      previous = index;
    }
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

std::shared_ptr<const MorphData> readMorph(const tg::Model &,
                                           const tg::Primitive &,
                                           const tg::Mesh &, int, glm::mat4,
                                           size_t);
std::vector<std::shared_ptr<const Skin>> readSkins(const tg::Model &);
} // namespace fr::gltf
