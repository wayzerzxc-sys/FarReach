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
  std::shared_ptr<const Skin> skin;
};
using MeshTable = std::unordered_map<Mesh, Geometry>;
struct Batch {
  uint32_t page, first, count;
  std::shared_ptr<Surface> surface;
  std::array<glm::vec4, 4> factors{};
  AlphaMode alphaMode = AlphaMode::Opaque;
  bool doubleSided = false;
  bool hasOverride = false;
};
struct InstanceData {
  glm::mat4 model;
  uint32_t palette;
};
struct SkinFrame {
  struct Range { uint32_t offset; float radius; };
  PoseSampler sampler;
  std::vector<glm::mat4> matrices;
  std::vector<Range> ranges;
  void prepare(std::span<const Draw>, const MeshTable &);
};
class Visibility {
  struct Item {
    Mesh mesh;
    const Geometry *geo;
    std::shared_ptr<Surface> surface;
    std::array<glm::vec4, 4> factors{};
    AlphaMode alphaMode = AlphaMode::Opaque;
    bool doubleSided = false;
    bool hasOverride = false;
    glm::vec3 center;
    double dist2 = 0.0;
    glm::mat4 model;
    uint32_t palette;
  };
  std::vector<Item> items;
  std::vector<Item> transparentItems;
  static constexpr int width = 80, height = 45;
  std::array<float, width * height> depth;
  void raster(const Item &, const Camera &);
  bool hidden(glm::vec3, float, float) const;
  float tx, ty;

public:
  using OverrideSurfaceFn = std::function<std::shared_ptr<Surface>(
      const Geometry &, const MaterialOverride *, std::array<glm::vec4, 4> &,
      AlphaMode &, bool &)>;
  glm::mat4 vp;
  std::vector<InstanceData> instances;
  std::vector<VkDrawIndexedIndirectCommand> commands;
  std::vector<Batch> batches;
  std::vector<Batch> transparentBatches;
  void clear() {
    items.clear();
    transparentItems.clear();
    instances.clear();
    commands.clear();
    batches.clear();
    transparentBatches.clear();
  }
  void prepare(const Camera &, float aspect, std::span<const Draw>,
               const MeshTable &, const SkinFrame &, Frame &,
               float shadowRadius = 0,
               const OverrideSurfaceFn &resolveOverride = {});
};
} // namespace fr
