#include "backend.hpp"
namespace fr {
VkDeviceMemory Engine::Impl::alloc(VkMemoryRequirements req,
                                   VkMemoryPropertyFlags flags) {
  VkPhysicalDeviceMemoryProperties m;
  vkGetPhysicalDeviceMemoryProperties(gpu, &m);
  for (unsigned i = 0; i < m.memoryTypeCount; ++i)
    if ((req.memoryTypeBits & (1u << i)) &&
        (m.memoryTypes[i].propertyFlags & flags) == flags) {
      VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr,
                             req.size, i};
      VkDeviceMemory mem;
      check(vkAllocateMemory(device, &a, nullptr, &mem));
      return mem;
    }
  throw std::runtime_error("No compatible memory type");
}
void Engine::Impl::freeBuffer(Buffer b) {
  vkDestroyBuffer(device, b.b, nullptr);
  vkFreeMemory(device, b.mem, nullptr);
}
Buffer Engine::Impl::buffer(VkDeviceSize size, VkBufferUsageFlags usage,
                            bool host) {
  Buffer b;
  VkBufferCreateInfo c{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  c.size = size;
  c.usage = usage;
  check(vkCreateBuffer(device, &c, nullptr, &b.b));
  try {
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, b.b, &req);
    b.mem = alloc(req, host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                            : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    check(vkBindBufferMemory(device, b.b, b.mem, 0));
    return b;
  } catch (...) {
    freeBuffer(b);
    throw;
  }
}
void Engine::Impl::destroy(HostBuffer &h) {
  if (h.mapped)
    vkUnmapMemory(device, h.data.mem);
  freeBuffer(h.data);
  h = {};
}
void Engine::Impl::reserve(HostBuffer &h, size_t size,
                           VkBufferUsageFlags usage) {
  if (size <= h.capacity)
    return;
  destroy(h);
  auto capacity = std::max<size_t>(65536, size + size / 2);
  h.data = buffer(capacity, usage, true);
  check(vkMapMemory(device, h.data.mem, 0, capacity, 0, &h.mapped));
  h.capacity = capacity;
}
void Engine::Impl::transfer(VkCommandBuffer cmd, Slot &s) {
  if (bytes.empty())
    return;
  reserve(s.staging, bytes.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
  std::memcpy(s.staging.mapped, bytes.data(), bytes.size());
  uploadImages(cmd, s);
  for (auto &copy : copies)
    vkCmdCopyBuffer(cmd, s.staging.data.b, pages[copy.page].buffer.b, 1,
                    &copy.region);
  VkMemoryBarrier barrier{
      VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
      VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, 1, &barrier, 0,
                       nullptr, 0, nullptr);
  copies.clear();
  bytes.clear();
}
Region Engine::Impl::allocate(uint32_t size) {
  for (unsigned i = 0; i < pages.size(); ++i) {
    auto &holes = pages[i].holes;
    for (auto [off, n] : holes)
      if (n >= size) {
        if (n > size)
          holes.emplace(off + size, n - size);
        holes.erase(off);
        return {i, off, size};
      }
  }
  auto capacity = std::max(16u * 1024 * 1024, size);
  auto &p = pages.emplace_back();
  p.buffer = buffer(capacity,
                    VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                        VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                    false);
  if (capacity > size)
    p.holes.emplace(size, capacity - size);
  geometryBytes += capacity;
  return {uint32_t(pages.size() - 1), 0, size};
}
Mesh Engine::Impl::upload(std::span<const Vertex> v,
                          std::span<const uint32_t> idx, bool retain,
                          std::shared_ptr<const Material> mat) {
  require(!v.empty() && !idx.empty() && idx.size() % 3 == 0,
          "Invalid triangle list");
  auto n = v.size_bytes() + idx.size_bytes();
  auto aligned = (n + sizeof(Vertex) - 1) / sizeof(Vertex) * sizeof(Vertex);
  require(aligned <= INT32_MAX, "Mesh too large");
  Geometry g{};
  for (auto &pt : v)
    g.radius = std::max(g.radius, glm::length(pt.position));
  if (retain)
    g.triangles.reserve(idx.size());
  for (auto i : idx) {
    require(i < v.size(), "Index out of range");
    if (retain)
      g.triangles.push_back(v[i].position);
  }
  g.surface = mat ? surfaceFor(mat) : fallback;
  size_t src = bytes.size();
  bytes.resize(src + n);
  std::memcpy(bytes.data() + src, v.data(), v.size_bytes());
  std::memcpy(bytes.data() + src + v.size_bytes(), idx.data(),
              idx.size_bytes());
  g.region = allocate(uint32_t(aligned));
  g.firstIndex = uint32_t((g.region.offset + v.size_bytes()) / 4);
  g.count = uint32_t(idx.size());
  copies.push_back({g.region.page, {src, g.region.offset, n}});
  meshes.emplace(next, std::move(g));
  return next++;
}

} // namespace fr
