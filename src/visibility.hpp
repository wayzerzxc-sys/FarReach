#pragma once
#include <FarReach.hpp>
#include <array>
#include <unordered_map>
#include <vulkan/vulkan.h>
namespace fr {
struct Region {
  uint32_t page, offset, size;
};
struct Surface;
struct Geometry {
  std::shared_ptr<Surface> surface;
  Region region;
  uint32_t firstIndex, count;
  float radius;
  std::vector<glm::vec3> triangles;
  uint32_t refs = 1;
  std::string assetKey;
};
using MeshTable = std::unordered_map<Mesh, Geometry>;
struct Batch {
  uint32_t page, first, count;
  std::shared_ptr<Surface> surface;
};
class Visibility {
  struct Item {
    Mesh mesh;
    const Geometry *geo;
    glm::vec3 center;
    glm::mat4 model;
  };
  std::vector<Item> items;
  static constexpr int width = 80, height = 45;
  std::array<float, width * height> depth;
  void raster(const Item &, const Camera &);
  bool hidden(glm::vec3, float, float) const;
  float tx, ty;

public:
  glm::mat4 vp;
  std::vector<glm::mat4> instances;
  std::vector<VkDrawIndexedIndirectCommand> commands;
  std::vector<Batch> batches;
  void prepare(const Camera &, float aspect, std::span<const Draw>,
               const MeshTable &, Frame &, float shadowRadius = 0);
};
} // namespace fr
