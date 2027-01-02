#define VMA_IMPLEMENTATION
#include "backend.hpp"
namespace fr {
void Engine::Impl::freeBuffer(Buffer b) {
  if (b.b)
    vmaDestroyBuffer(allocator, b.b, b.alloc);
}
void Engine::Impl::flushRetired(Slot &s) {
  for (auto &rb : s.retiredBuffers)
    if (rb.buffer)
      vmaDestroyBuffer(allocator, rb.buffer, rb.alloc);
  s.retiredBuffers.clear();
  for (auto &ri : s.retiredImages) {
    if (ri.view)
      vkDestroyImageView(device, ri.view, nullptr);
    if (ri.image)
      vmaDestroyImage(allocator, ri.image, ri.alloc);
  }
  s.retiredImages.clear();
  for (auto &rt : s.retiredTargets) {
    if (rt.cmd)
      vkFreeCommandBuffers(device, pool, 1, &rt.cmd);
    if (rt.done)
      vkDestroyFence(device, rt.done, nullptr);
    if (rt.pool && rt.lightingSet)
      vkFreeDescriptorSets(device, rt.pool, 1, &rt.lightingSet);
    if (rt.pool && rt.postSet)
      vkFreeDescriptorSets(device, rt.pool, 1, &rt.postSet);
  }
  s.retiredTargets.clear();
}
void Engine::Impl::flushAllRetired() {
  for (auto &s : slots)
    flushRetired(s);
  for (auto &rb : pendingBuffers)
    if (rb.buffer)
      vmaDestroyBuffer(allocator, rb.buffer, rb.alloc);
  pendingBuffers.clear();
  for (auto &ri : pendingImages) {
    if (ri.view)
      vkDestroyImageView(device, ri.view, nullptr);
    if (ri.image)
      vmaDestroyImage(allocator, ri.image, ri.alloc);
  }
  pendingImages.clear();
  for (auto &rt : pendingTargets) {
    if (rt.cmd)
      vkFreeCommandBuffers(device, pool, 1, &rt.cmd);
    if (rt.done)
      vkDestroyFence(device, rt.done, nullptr);
    if (rt.pool && rt.lightingSet)
      vkFreeDescriptorSets(device, rt.pool, 1, &rt.lightingSet);
    if (rt.pool && rt.postSet)
      vkFreeDescriptorSets(device, rt.pool, 1, &rt.postSet);
  }
  pendingTargets.clear();
}
Buffer Engine::Impl::buffer(VkDeviceSize size, VkBufferUsageFlags usage,
                            bool host, bool readback) {
  Buffer b;
  VkBufferCreateInfo c{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  c.size = size;
  c.usage = usage;
  VmaAllocationCreateInfo ai{};
  ai.usage = VMA_MEMORY_USAGE_AUTO;
  if (host) {
    if (usage == VK_BUFFER_USAGE_TRANSFER_SRC_BIT)
      ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
    ai.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT |
               (readback ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                         : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  }
  check(vmaCreateBuffer(allocator, &c, &ai, &b.b, &b.alloc, &b.info));
  return b;
}
void Engine::Impl::destroy(HostBuffer &h) {
  freeBuffer(h.data);
  h = {};
}
void Engine::Impl::reserve(HostBuffer &h, size_t size,
                           VkBufferUsageFlags usage) {
  if (size <= h.capacity)
    return;
  destroy(h);
  // Large scene uploads are one-shot. Avoid reserving an extra half scene.
  const bool bulk = usage == VK_BUFFER_USAGE_TRANSFER_SRC_BIT && size > (16u << 20);
  auto capacity = bulk ? size : std::max<size_t>(65536, size + size / 2);
  h.data = buffer(capacity, usage, true);
  h.mapped = h.data.info.pMappedData;
  require(h.mapped != nullptr, "Failed to map host buffer");
  h.capacity = capacity;
}
void Engine::Impl::transfer(VkCommandBuffer cmd, Slot &s) {
  if (bytes.empty())
    return;
  reserve(s.staging, bytes.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
  std::memcpy(s.staging.mapped, bytes.data(), bytes.size());
  check(vmaFlushAllocation(allocator, s.staging.data.alloc, 0, bytes.size()));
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
  g.vertexCount = v.size();
  glm::vec3 low = v.front().position, high = low;
  for (auto &pt : v) {
    low = glm::min(low, pt.position);
    high = glm::max(high, pt.position);
    g.radius = std::max(g.radius, glm::dot(pt.position, pt.position));
  }
  g.radius = std::sqrt(g.radius);
  g.boundsCenter = (low + high) * .5f;
  g.boundsExtent = glm::max(high - g.boundsCenter, g.boundsCenter - low);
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
