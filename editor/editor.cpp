#define WIN32_LEAN_AND_MEAN
#include "editor.hpp"
#include <windows.h>
#include <thread>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace fr {
namespace {
class FrameLimiter {
  HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr,
      CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);
  double next = 0;

public:
  ~FrameLimiter() {
    if (timer)
      CloseHandle(timer);
  }
  void wait(int fps) {
    if (!fps) {
      next = 0;
      return;
    }
    const double interval = 1.0 / fps;
    double remaining = next - glfwGetTime();
    if (remaining > 0) {
      LARGE_INTEGER due{};
      due.QuadPart = -std::max<LONGLONG>(1, LONGLONG(remaining * 1e7));
      if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
        WaitForSingleObject(timer, INFINITE);
      else
        std::this_thread::sleep_for(std::chrono::duration<double>(remaining));
    }
    const double now = glfwGetTime();
    next = (now - next > interval * .5 ? now : next) + interval;
  }
};
} // namespace
Editor::Editor(bool test)
    : engine({1360, 768, false, test}), vk(*engine.p), win(vk.window) {
  glfwSetWindowTitle(win, "FarReach Editor 0.6   /   Vulkan 1.3");
  glfwSetWindowSizeLimits(win, 1024, 640, GLFW_DONT_CARE, GLFW_DONT_CARE);
  if (!test)
    glfwMaximizeWindow(win);
  glfwPollEvents();
  engine.render({}, {});
  gpu = engine.gpu();
  setupUI();
  glfwSetWindowUserPointer(win, this);
  glfwSetDropCallback(win, [](GLFWwindow *w, int n, const char **paths) {
    auto &e = *static_cast<Editor *>(glfwGetWindowUserPointer(w));
    for (int i = 0; i < n; ++i)
      e.import(fs::u8path(paths[i]));
  });
  home();
  applyPreset("Чистый день");
  refresh();
  homeDir = root.parent_path();
  fs::create_directories(homeDir / "Projects");
  std::ifstream history(homeDir / "Projects" / "recent.txt");
  for (std::string line; std::getline(history, line);)
    if (!line.empty() && fs::exists(fs::u8path(line)))
      recent.push_back(fs::u8path(line));
  if (fs::exists(homeDir / "FPS" / "FPS.frproj") &&
      std::find(recent.begin(), recent.end(), homeDir / "FPS" / "FPS.frproj") ==
          recent.end())
    recent.push_back(homeDir / "FPS" / "FPS.frproj");

  message("FarReach 0.6   /   " + gpu + "   /   Vulkan 1.3");
  message("Введите help для списка команд.");
}
Editor::~Editor() {
  std::error_code ec;
  if (!bridge.empty())
    fs::remove(bridge, ec);
  vkDeviceWaitIdle(vk.device);
  vk.overlay = {};
  ImGui_ImplVulkan_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  ImGui::DestroyContext();
}
void Editor::setupUI() {
  ImGui::CreateContext();
  auto &io = ImGui::GetIO();
  if (glfwRawMouseMotionSupported())
    glfwSetInputMode(win, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  auto font = [&](const char *path, float size) {
    auto *f = io.Fonts->AddFontFromFileTTF(path, size, nullptr,
                                           io.Fonts->GetGlyphRangesCyrillic());
    return f ? f : io.Fonts->AddFontDefault();
  };
  normal = font("C:/Windows/Fonts/segoeui.ttf", 17);
  bold = font("C:/Windows/Fonts/seguisb.ttf", 17);
  small = font("C:/Windows/Fonts/segoeui.ttf", 15);
  auto &s = ImGui::GetStyle();
  s.WindowPadding = {15, 13};
  s.ItemSpacing = {8, 8};
  s.FramePadding = {10, 6};
  s.WindowRounding = s.WindowBorderSize = 0;
  s.PopupRounding = s.FrameRounding = s.GrabRounding = 6;
  s.ScrollbarSize = 8;
  s.GrabMinSize = 9;
  auto &c = s.Colors;
  c[ImGuiCol_WindowBg] = {.088, .098, .12, 1};
  c[ImGuiCol_PopupBg] = {.112, .125, .153, 1};
  c[ImGuiCol_ChildBg] = {0, 0, 0, 0};
  c[ImGuiCol_Text] = {.9, .92, .95, 1};
  c[ImGuiCol_TextDisabled] = {.61, .66, .73, 1};
  c[ImGuiCol_Border] = c[ImGuiCol_Separator] = {.18, .2, .24, 1};
  c[ImGuiCol_FrameBg] = {.137, .153, .184, 1};
  c[ImGuiCol_FrameBgHovered] = {.187, .21, .25, 1};
  c[ImGuiCol_Button] = {.158, .177, .21, 1};
  c[ImGuiCol_ButtonHovered] = {.22, .25, .3, 1};
  c[ImGuiCol_ButtonActive] = c[ImGuiCol_HeaderActive] =
      c[ImGuiCol_FrameBgActive] = {.12, .33, .3, 1};
  c[ImGuiCol_Header] = c[ImGuiCol_HeaderHovered] = {.12, .24, .24, 1};
  c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrabActive] = {.35, .9, .76, 1};
  c[ImGuiCol_SliderGrab] = {.16, .51, .45, 1};
  c[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0};
  c[ImGuiCol_ScrollbarGrab] = {.26, .29, .34, 1};
  c[ImGuiCol_TitleBgActive] = {.12, .24, .24, 1};
  c[ImGuiCol_TextSelectedBg] = {.2, .7, .6, .35};
  ImGui_ImplGlfw_InitForVulkan(win, true);
  ImGui_ImplVulkan_InitInfo info{};
  info.ApiVersion = VK_API_VERSION_1_3;
  info.Instance = vk.instance;
  info.Device = vk.device;
  info.PhysicalDevice = vk.gpu;
  info.QueueFamily = vk.family;
  info.Queue = vk.queue;
  info.DescriptorPoolSize = 32;
  info.UseDynamicRendering = true;
  info.MinImageCount = 2;
  info.ImageCount = unsigned(vk.targets.size());
  auto &r = info.PipelineRenderingCreateInfo;
  r.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
  r.colorAttachmentCount = 1;
  r.pColorAttachmentFormats = &vk.format;
  r.depthAttachmentFormat = VK_FORMAT_UNDEFINED;
  require(ImGui_ImplVulkan_Init(&info), "Editor UI failed");
  vk.overlay = [](VkCommandBuffer cmd) {
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);
  };
}
void Editor::home() {
  yaw = 32;
  pitch = -8;
  camera.position = {4.32, 4.0, 6.92};
}
void Editor::fly() {
  auto &io = ImGui::GetIO();
  auto p = io.MousePos;
  bool hover = p.x >= left && p.x < io.DisplaySize.x - right && p.y >= top &&
               p.y < io.DisplaySize.y - bottom;
  bool active = (hover || look) && glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_RIGHT) &&
                glfwGetWindowAttrib(win, GLFW_FOCUSED);
  if (active != look) {
    look = active;
    glfwSetInputMode(win, GLFW_CURSOR,
                     look ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    glfwGetCursorPos(win, &mouseX, &mouseY);
  } else if (look) {
    double x, y;
    glfwGetCursorPos(win, &x, &y);
    yaw -= float(x - mouseX) * .16f;
    pitch = std::clamp(pitch - float(y - mouseY) * .16f, -89.f, 89.f);
    mouseX = x;
    mouseY = y;
  }
  camera.rotation = glm::angleAxis(glm::radians(yaw), glm::vec3(0, 1, 0)) *
                    glm::angleAxis(glm::radians(pitch), glm::vec3(1, 0, 0));
  if ((hover || look) && !io.WantTextInput) {
    auto key = [&](int k) {
      return glfwGetKey(win, k) == GLFW_PRESS ? 1.f : 0.f;
    };
    glm::vec3 step(key(GLFW_KEY_D) - key(GLFW_KEY_A), 0,
                   key(GLFW_KEY_S) - key(GLFW_KEY_W));
    step = camera.rotation * step;
    step.y += key(GLFW_KEY_E) - key(GLFW_KEY_Q);
    step *= std::min(.06f, io.DeltaTime) * speed * (io.KeyShift ? 3.f : 1.f);
    step += camera.rotation * glm::vec3(0, 0, -io.MouseWheel * speed * .15f);
    camera.position += glm::dvec3(step);
  }
}
void Editor::project() {
  auto &io = ImGui::GetIO();
  auto sz = io.DisplaySize;
  int w, h;
  glfwGetFramebufferSize(win, &w, &h);
  if (!w || !h)
    return;
  float sx = w / sz.x, sy = h / sz.y;
  vk.viewport = {{int(left * sx), int(top * sy)},
                 {unsigned((sz.x - left - right) * sx),
                  unsigned((sz.y - top - bottom) * sy)}};
  engine.setGrid(camera, playing ? runtimeGrid : grid);
}
void Editor::metrics() {
  if (!vk.budget) {
    ram = std::to_string(stats.geometryBytes >> 20) + " MiB (меши)";
    return;
  }
  VkPhysicalDeviceMemoryBudgetPropertiesEXT b{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
  VkPhysicalDeviceMemoryProperties2 m{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &b};
  vkGetPhysicalDeviceMemoryProperties2(vk.gpu, &m);
  uint64_t used = 0, limit = 0;
  for (unsigned i = 0; i < m.memoryProperties.memoryHeapCount; i++)
    if (m.memoryProperties.memoryHeaps[i].flags &
        VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
      used += b.heapUsage[i];
      limit += b.heapBudget[i];
    }
  ram =
      std::to_string(used >> 20) + " / " + std::to_string(limit >> 20) + " MiB";
}
std::vector<fs::path> Editor::userPresets() const {
  std::vector<fs::path> list;
  auto dir = homeDir / "Presets";
  std::error_code ec;
  if (fs::is_directory(dir, ec))
    for (auto &entry : fs::directory_iterator(dir, ec))
      if (entry.path().extension() == ".json")
        list.push_back(entry.path());
  std::sort(list.begin(), list.end());
  return list;
}
void Editor::savePreset(const std::string &name) {
  if (name.empty())
    return;
  auto dir = homeDir / "Presets";
  auto file = dir / (fs::u8path(name).filename());
  if (file.extension() != ".json")
    file += ".json";
  saveUserPreset(file, snapshot());
  presetName = utf(file.stem());
  message("Пресет сохранён: " + presetName);
}
void Editor::applyPreset(const std::string &name) {
  if (const auto *p = findStylePreset(name)) {
    presetName = p->name;
    env = p->env;
    azimuth = p->azimuth;
    elevation = p->elevation;
    strength = p->strength;
    lighting.exposure = p->exposure;
    shadows = p->shadows;
    return;
  }
  for (auto &file : userPresets())
    if (utf(file.stem()) == name) {
      auto p = snapshot();
      loadUserPreset(file, p);
      presetName = name;
      env = p.env;
      azimuth = p.azimuth;
      elevation = p.elevation;
      strength = p.strength;
      lighting.exposure = p.exposure;
      shadows = p.shadows;
      return;
    }
}
void Editor::world() {
  sunlight(lighting, azimuth, elevation, strength, shadows, env.sunColor);
  engine.setEnvironment(env);
  if (game)
    submitWorld(engine, game->scene(), lighting, draws);
  else
    submitWorld(engine, objects, lighting, draws);
}
// ImGui supplies sRGB vertex colors. The swapchain encodes linear RGB on write.
static void linearize(ImDrawData *data) {
  static auto lut = []() {
    std::array<unsigned, 256> table{};
    for (int i = 0; i < 256; i++) {
      float x = i / 255.f;
      table[i] =
          unsigned(255 * (x <= .04045f ? x / 12.92f
                                       : std::pow((x + .055f) / 1.055f, 2.4f)) +
                   .5f);
    }
    return table;
  }();
  for (auto list : data->CmdLists)
    for (auto &v : list->VtxBuffer) {
      auto c = v.col;
      v.col = (c & 0xff000000) | lut[c & 255] | lut[(c >> 8) & 255] << 8 |
              lut[(c >> 16) & 255] << 16;
    }
}
int Editor::run(int argc, char **argv) {
  bool test = false;
  std::string shot;
  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (arg == "--mcp")
      connectBridge();
    else if (arg == "--smoke") {
      test = true;
      if (i + 1 < argc)
        shot = argv[++i];
    } else if (arg == "--script" && i + 1 < argc) {
      script(fs::u8path(argv[++i]));
    } else
      import(fs::u8path(arg));
  }
  FrameLimiter limiter;
  for (int frame = 0; !glfwWindowShouldClose(win); ++frame) {
    // Pace before input so events collected during the wait reach this frame.
    limiter.wait(test || vk.cfg.vsync ? 0 : fpsLimit);
    glfwPollEvents();
    serviceBridge();
    if (glfwGetWindowAttrib(win, GLFW_ICONIFIED) && shotRequest.empty()) {
      glfwWaitEventsTimeout(.1);
      continue;
    }
    consume();
    while (queue.empty() && !commands.empty()) {
      auto line = std::move(commands.front());
      commands.pop_front();
      command(line);
    }
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    if (frame % 20 == 0)
      metrics();
    panels();
    hub();
    autosave();
    if (playing)
      updateGame();
    else
      fly();
    world();
    project();
    ImGui::Render();
    linearize(ImGui::GetDrawData());
    bool capture = test && frame >= 10 && queue.empty() && commands.empty();
    std::vector<uint8_t> pixels;
    if (capture || !shotRequest.empty())
      vk.capture = &pixels;
    stats = engine.render(camera, draws, capture || !shotRequest.empty());
    vk.capture = nullptr;
    if (stats.presented && !shotRequest.empty())
      finishCapture(pixels);
    gpuMs += float(stats.gpuMs - gpuMs) * .1f;
    if (capture && stats.presented) {
      if (!shot.empty())
        require(stbi_write_png(shot.c_str(), vk.extent.width, vk.extent.height,
                               4, pixels.data(), 0),
                "Screenshot failed");
      printf("Editor OK %u x %u, %zu objects\n", vk.extent.width,
             vk.extent.height, objects.size());
      break;
    }
  }
  return 0;
}
int runEditor(int argc, char **argv) {
  Editor editor(argc > 1 && std::string_view(argv[1]) == "--smoke");
  return editor.run(argc, argv);
}
} // namespace fr
