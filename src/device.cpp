#include "backend.hpp"
#include <cstdlib>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif
namespace fr {
void Engine::Impl::init(Config c) {
  if (const char *env = std::getenv("FARREACH_HEADLESS")) {
    if (env[0] == '0' || env[0] == 'f' || env[0] == 'F')
      c.hidden = false;
    else if (env[0] != '\0')
      c.hidden = true;
  }
  cfg = c;
  require(glfwInit(), "GLFW failed");
  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
  glfwWindowHint(GLFW_VISIBLE, c.hidden ? GLFW_FALSE : GLFW_TRUE);
  glfwWindowHint(GLFW_FOCUSED, c.hidden ? GLFW_FALSE : GLFW_TRUE);
  glfwWindowHint(GLFW_FOCUS_ON_SHOW, c.hidden ? GLFW_FALSE : GLFW_TRUE);
  window = glfwCreateWindow(c.width, c.height, "FarReach | Vulkan", nullptr,
                            nullptr);
  require(window, "Window failed");
#ifdef _WIN32
  if (HWND hwnd = glfwGetWin32Window(window)) {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (HANDLE bigIcon = LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                    GetSystemMetrics(SM_CXICON),
                                    GetSystemMetrics(SM_CYICON), LR_SHARED))
      SendMessageW(hwnd, WM_SETICON, ICON_BIG,
                   reinterpret_cast<LPARAM>(bigIcon));
    if (HANDLE smallIcon = LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                      GetSystemMetrics(SM_CXSMICON),
                                      GetSystemMetrics(SM_CYSMICON), LR_SHARED))
      SendMessageW(hwnd, WM_SETICON, ICON_SMALL,
                   reinterpret_cast<LPARAM>(smallIcon));
  }
#endif
  uint32_t n = 0;
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = "FarReach";
  app.apiVersion = VK_API_VERSION_1_3;
  VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  ci.pApplicationInfo = &app;
  const char *const *glfwExt = glfwGetRequiredInstanceExtensions(&n);
  std::vector<const char *> instExt(glfwExt, glfwExt + n);
#if defined(_WIN32) && defined(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME)
  uint32_t ieCount = 0;
  if (vkEnumerateInstanceExtensionProperties(nullptr, &ieCount, nullptr) ==
      VK_SUCCESS) {
    std::vector<VkExtensionProperties> availInst(ieCount);
    if (vkEnumerateInstanceExtensionProperties(nullptr, &ieCount,
                                               availInst.data()) ==
        VK_SUCCESS) {
      for (const auto &e : availInst) {
        if (!std::strcmp(e.extensionName,
                         VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME)) {
          instExt.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
          break;
        }
      }
    }
  }
#endif
  ci.ppEnabledExtensionNames = instExt.data();
  ci.enabledExtensionCount = uint32_t(instExt.size());
  const char *layer = "VK_LAYER_KHRONOS_validation";
  if (c.validation) {
    ci.enabledLayerCount = 1;
    ci.ppEnabledLayerNames = &layer;
  }
  check(vkCreateInstance(&ci, nullptr, &instance));
  check(glfwCreateWindowSurface(instance, window, nullptr, &surface));
  check(vkEnumeratePhysicalDevices(instance, &n, nullptr));
  std::vector<VkPhysicalDevice> devices(n);
  check(vkEnumeratePhysicalDevices(instance, &n, devices.data()));
  int best = -1;
  for (auto d : devices) {
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(d, &props);
    if (props.apiVersion < VK_API_VERSION_1_3)
      continue;
    VkPhysicalDeviceDynamicRenderingFeatures dyn{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES};
    VkPhysicalDeviceFeatures2 features{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &dyn};
    vkGetPhysicalDeviceFeatures2(d, &features);
    if (!dyn.dynamicRendering || !features.features.multiDrawIndirect ||
        !features.features.drawIndirectFirstInstance)
      continue;
    int score =
        props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : 1;
    vkGetPhysicalDeviceQueueFamilyProperties(d, &n, nullptr);
    std::vector<VkQueueFamilyProperties> families(n);
    vkGetPhysicalDeviceQueueFamilyProperties(d, &n, families.data());
    for (uint32_t i = 0; i < n; ++i) {
      VkBool32 present;
      check(vkGetPhysicalDeviceSurfaceSupportKHR(d, i, surface, &present));
      if (present && (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
          score > best) {
        best = score;
        family = i;
        maxCommands = props.limits.maxDrawIndirectCount;
        period = props.limits.timestampPeriod;
        timestampBits = families[i].timestampValidBits;
        supportsBC = features.features.textureCompressionBC == VK_TRUE;
        gpu = d;
      }
    }
  }
  require(gpu, "Vulkan 1.3 dynamic rendering required");
  VkPhysicalDeviceDepthStencilResolveProperties resolve{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_STENCIL_RESOLVE_PROPERTIES};
  VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &resolve};
  vkGetPhysicalDeviceProperties2(gpu, &props);
  auto supports4 = [&](VkFormat fmt, VkImageUsageFlags usage) {
    VkImageFormatProperties caps{};
    return vkGetPhysicalDeviceImageFormatProperties(
               gpu, fmt, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
               usage | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT, 0, &caps) == VK_SUCCESS &&
           (caps.sampleCounts & VK_SAMPLE_COUNT_4_BIT);
  };
  supportsMsaa4x = (resolve.supportedDepthResolveModes & VK_RESOLVE_MODE_MAX_BIT) &&
                   supports4(hdrFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) &&
                   supports4(VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
  float priority = 1;
  VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  q.queueFamilyIndex = family;
  q.queueCount = 1;
  q.pQueuePriorities = &priority;
  std::vector<const char *> devExt = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
  check(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n, nullptr));
  std::vector<VkExtensionProperties> extensions(n);
  check(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n,
                                             extensions.data()));
  for (auto &e : extensions) {
    if (!std::strcmp(e.extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME))
      budget = true;
#if defined(_WIN32) && defined(VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME)
    if (!std::strcmp(e.extensionName,
                     VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME))
      fullScreenExclusive = true;
#endif
  }
  if (budget)
    devExt.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
#if defined(_WIN32) && defined(VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME)
  if (fullScreenExclusive)
    devExt.push_back(VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME);
#endif
  VkPhysicalDeviceVulkan12Features vk12{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
  vk12.timelineSemaphore = VK_TRUE;
  VkPhysicalDeviceDynamicRenderingFeatures dyn{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES, &vk12,
      VK_TRUE};
  VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &dyn};
  VkPhysicalDeviceFeatures enabled{};
  enabled.multiDrawIndirect = enabled.drawIndirectFirstInstance = true;
  if (supportsBC)
    enabled.textureCompressionBC = VK_TRUE;
  dc.pEnabledFeatures = &enabled;
  dc.queueCreateInfoCount = 1;
  dc.pQueueCreateInfos = &q;
  dc.enabledExtensionCount = uint32_t(devExt.size());
  dc.ppEnabledExtensionNames = devExt.data();
  check(vkCreateDevice(gpu, &dc, nullptr, &device));
  vkGetDeviceQueue(device, family, 0, &queue);
  VmaAllocatorCreateInfo vmaInfo{};
  vmaInfo.vulkanApiVersion = VK_API_VERSION_1_3;
  vmaInfo.physicalDevice = gpu;
  vmaInfo.device = device;
  vmaInfo.instance = instance;
  // Limit VRAM stranded in partially used blocks on small discrete GPUs.
  if (props.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
    for (uint32_t i = 0; i < memory.memoryHeapCount; ++i) {
      const auto &heap = memory.memoryHeaps[i];
      if ((heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && heap.size <= (2ull << 30))
        vmaInfo.preferredLargeHeapBlockSize = 32ull << 20;
    }
  }
  if (budget)
    vmaInfo.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;
  check(vmaCreateAllocator(&vmaInfo, &allocator));
  VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pc.queueFamilyIndex = family;
  pc.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  check(vkCreateCommandPool(device, &pc, nullptr, &pool));
  {
    VkSemaphoreTypeCreateInfo tc{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
                                 nullptr, VK_SEMAPHORE_TYPE_TIMELINE, 0};
    VkSemaphoreCreateInfo sc{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &tc};
    check(vkCreateSemaphore(device, &sc, nullptr, &frameTimeline));
  }
  for (auto &s : slots) {
    s.cmd = command();
    VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr,
                         VK_FENCE_CREATE_SIGNALED_BIT};
    check(vkCreateFence(device, &fc, nullptr, &s.done));
    s.ready = semaphore();
    if (timestampBits) {
      VkQueryPoolCreateInfo qc{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
      qc.queryType = VK_QUERY_TYPE_TIMESTAMP;
      qc.queryCount = kFrameQueries;
      check(vkCreateQueryPool(device, &qc, nullptr, &s.timer));
    }
  }
  initMaterials();
  VkPushConstantRange ranges[] = {{VK_SHADER_STAGE_VERTEX_BIT, 0, 64},
                                  {VK_SHADER_STAGE_FRAGMENT_BIT, 64, 64}};
  VkPipelineLayoutCreateInfo lc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  lc.setLayoutCount = 2;
  lc.pSetLayouts = sets;
  lc.pushConstantRangeCount = 2;
  lc.pPushConstantRanges = ranges;
  check(vkCreatePipelineLayout(device, &lc, nullptr, &layout));
}
VkCommandBuffer Engine::Impl::command() {
  VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                1};
  VkCommandBuffer cmd;
  check(vkAllocateCommandBuffers(device, &a, &cmd));
  return cmd;
}
VkSemaphore Engine::Impl::semaphore() {
  VkSemaphoreCreateInfo c{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  VkSemaphore s;
  check(vkCreateSemaphore(device, &c, nullptr, &s));
  return s;
}

Engine::Impl::~Impl() {
  if (device) {
    vkDeviceWaitIdle(device);
    shuttingDown = true;
    clearRenderTargets();
    cleanupOffscreenPipelines();
    cleanupSplitResources();
    cleanupSwap();
    vkDestroyPipelineLayout(device, layout, nullptr);
    shutdownMaterials();
    for (auto &page : pages)
      freeBuffer(page.buffer);
    freeBuffer(pixel);
    freeBuffer(pixels);
    for (auto &s : slots) {
      destroy(s.draw);
      destroy(s.staging);
      destroy(s.lights);
      destroy(s.envBuf);
      destroy(s.bones);
      destroy(s.shadowDraw);
      vkDestroyQueryPool(device, s.timer, nullptr);
      vkDestroyFence(device, s.done, nullptr);
      vkDestroySemaphore(device, s.ready, nullptr);
    }
    flushAllRetired();
    if (rtPool)
      vkDestroyDescriptorPool(device, rtPool, nullptr);
    if (frameTimeline)
      vkDestroySemaphore(device, frameTimeline, nullptr);
    if (allocator)
      vmaDestroyAllocator(allocator);
    vkDestroyCommandPool(device, pool, nullptr);
    vkDestroyDevice(device, nullptr);
  }
  if (surface)
    vkDestroySurfaceKHR(instance, surface, nullptr);
  if (instance)
    vkDestroyInstance(instance, nullptr);
  if (window)
    glfwDestroyWindow(window);
  glfwTerminate();
}
} // namespace fr
