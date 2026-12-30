#define WIN32_LEAN_AND_MEAN
#include "backend.hpp"
#include "editor.hpp"
#include "hud_draw.hpp"
#include <windows.h>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <thread>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace fr {
namespace {
class FrameLimiter {
  HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr,
                                        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                        TIMER_MODIFY_STATE | SYNCHRONIZE);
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
    : smokeMode(test),
      engine({test ? 1600 : 1440, test ? 900 : 860, false, test}),
      win(static_cast<GLFWwindow *>(engine.nativeWindow())) {
  prefs = loadEditorPrefs();
  engine.setVsync(prefs.vsync);
  glfwSetWindowTitle(win, "FarReach Editor 0.6   —   Vulkan 1.3");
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
  glfwSetWindowCloseCallback(win, [](GLFWwindow *w) {
    auto &e = *static_cast<Editor *>(glfwGetWindowUserPointer(w));
    if (!e.smokeMode && e.dirty && !e.playState.active) {
      int r = MessageBoxW(
          nullptr,
          L"В проекте есть несохранённые изменения. Закрыть редактор без сохранения?",
          L"FarReach Editor", MB_YESNO | MB_ICONWARNING);
      if (r != IDYES)
        glfwSetWindowShouldClose(w, GLFW_FALSE);
    }
  });
  home();
  applyPreset("Чистый день");
  refresh();
  homeDir = assets.root.parent_path();
  fs::create_directories(homeDir / "Projects");
  std::ifstream history(homeDir / "Projects" / "recent.txt");
  for (std::string line; std::getline(history, line);)
    if (!line.empty() && fs::exists(fs::u8path(line)))
      recent.push_back(fs::u8path(line));
  if (fs::exists(homeDir / "FPS" / "FPS.frproj") &&
      std::find(recent.begin(), recent.end(), homeDir / "FPS" / "FPS.frproj") ==
          recent.end())
    recent.push_back(homeDir / "FPS" / "FPS.frproj");

  message("FarReach 0.6  /  " + gpu + "  /  Vulkan 1.3");
  message("Введите help для списка команд.");
}

Editor::~Editor() {
  saveEditorPrefs(prefs);
  std::error_code ec;
  if (!bridge.empty())
    fs::remove(bridge, ec);
  engine.waitIdle();
  assetBrowser.clearThumbnails(engine, true);
  playState.uiRenderer.clear(engine);
  engine.p->overlay = {};
  ImGui_ImplVulkan_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  ImGui::DestroyContext();
}

void Editor::refreshTheme() {
  palette = buildPalette(prefs);
  applyTheme(prefs, palette);
}

void Editor::reloadFontsNow() {
  engine.waitIdle();
  ImGuiIO &io = ImGui::GetIO();
  loadEditorFonts(io, prefs, fonts);
  ImGui_ImplVulkan_DestroyFontsTexture();
  ImGui_ImplVulkan_CreateFontsTexture();
}

void Editor::setupUI() {
  ImGui::CreateContext();
  auto &io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  io.ConfigWindowsMoveFromTitleBarOnly = true;
  if (glfwRawMouseMotionSupported())
    glfwSetInputMode(win, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
  layoutIniPath = utf(editorLayoutPath());
  io.IniFilename = smokeMode ? nullptr : layoutIniPath.c_str();
  io.LogFilename = nullptr;

  loadEditorFonts(io, prefs, fonts);
  refreshTheme();

  ImGui_ImplGlfw_InitForVulkan(win, true);
  ImGui_ImplVulkan_InitInfo info{};
  info.ApiVersion = VK_API_VERSION_1_3;
  auto &vk = *engine.p;
  info.Instance = vk.instance;
  info.Device = vk.device;
  info.PhysicalDevice = vk.gpu;
  info.QueueFamily = vk.family;
  info.Queue = vk.queue;
  info.DescriptorPoolSize = 512;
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

void Editor::updateWindowTitle() {
  std::string title = "FarReach 0.6  —  ";
  title += current.empty() ? "Новый проект" : utf(current.stem());
  if (dirty)
    title += " *";
  glfwSetWindowTitle(win, title.c_str());
}

void Editor::home() {
  doc.yaw = 32;
  doc.pitch = -8;
  doc.camera.position = {4.32, 4.0, 6.92};
  doc.camera.rotation = orientation(doc.yaw, doc.pitch);
  viewport.focusing = false;
  if (viewport.orthographic) {
    viewport.orthographic = false;
    doc.camera.verticalFov = viewport.savedFov;
  }
}

void Editor::fly() {
  auto &io = ImGui::GetIO();
  viewport.updateFocus(doc.camera, std::min(0.05f, io.DeltaTime));

  bool hover = (viewport.sceneHovered || look) &&
               viewport.rect.contains(io.MousePos);
  bool active = (hover || look) && !viewport.gizmoInteracting &&
                glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_RIGHT) &&
                glfwGetWindowAttrib(win, GLFW_FOCUSED);
  if (active != look) {
    look = active;
    viewport.focusing = false;
    if (look) {
      glfwGetCursorPos(win, &restoreMouseX, &restoreMouseY);
      glfwSetInputMode(win, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
      glfwGetCursorPos(win, &mouseX, &mouseY);
      io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
      io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    } else {
      glfwSetInputMode(win, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
      glfwSetCursorPos(win, restoreMouseX, restoreMouseY);
      io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    }
  } else if (look) {
    double x, y;
    glfwGetCursorPos(win, &x, &y);
    float sens = prefs.cameraSensitivity;
    doc.yaw -= float(x - mouseX) * sens;
    doc.pitch = std::clamp(doc.pitch - float(y - mouseY) * sens, -89.f, 89.f);
    mouseX = x;
    mouseY = y;
  }
  doc.camera.rotation = orientation(doc.yaw, doc.pitch);

  // WASD + QE fly ONLY while holding RMB so W/E/R never conflict with gizmos!
  if (look && !io.WantTextInput) {
    auto key = [&](int k) {
      return glfwGetKey(win, k) == GLFW_PRESS ? 1.f : 0.f;
    };
    glm::vec3 step(key(GLFW_KEY_D) - key(GLFW_KEY_A), 0,
                   key(GLFW_KEY_S) - key(GLFW_KEY_W));
    step = doc.camera.rotation * step;
    step.y += key(GLFW_KEY_E) - key(GLFW_KEY_Q);
    step *= std::min(.06f, io.DeltaTime) * prefs.cameraSpeed *
            (io.KeyShift ? 3.f : 1.f);
    doc.camera.position += glm::dvec3(step);
  }

  // Smooth mouse wheel dolly when hovering viewport
  if (viewport.sceneHovered && !io.WantTextInput &&
      std::abs(io.MouseWheel) > 0.001f) {
    viewport.focusing = false;
    doc.camera.position += glm::dvec3(
        doc.camera.rotation *
        glm::vec3(0, 0, -io.MouseWheel * prefs.cameraSpeed * 0.25f));
  }
}

void Editor::project() {
  auto &io = ImGui::GetIO();
  auto sz = io.DisplaySize;
  int w, h;
  glfwGetFramebufferSize(win, &w, &h);
  if (!w || !h || sz.x < 1.f || sz.y < 1.f)
    return;
  float sx = w / sz.x, sy = h / sz.y;
  int vx = std::clamp(int(viewport.rect.x * sx), 0, std::max(0, w - 4));
  int vy = std::clamp(int(viewport.rect.y * sy), 0, std::max(0, h - 4));
  unsigned vw = std::clamp(unsigned(viewport.rect.w * sx), 4u, unsigned(w - vx));
  unsigned vh = std::clamp(unsigned(viewport.rect.h * sy), 4u, unsigned(h - vy));
  engine.setViewport(vx, vy, vw, vh);
  bool showGrid =
      showingGame() ? (playState.sceneSwitched ? playState.sceneRuntimeGrid
                                               : doc.runtimeGrid)
                    : prefs.showGrid;
  engine.setGrid(viewCamera(), showGrid);
}

void Editor::metrics() {
  auto ms = engine.memoryStats();
  if (ms.budget > 0)
    ram = std::to_string(ms.used >> 20) + " / " +
          std::to_string(ms.budget >> 20) + " MiB";
  else
    ram = std::to_string(ms.allocated >> 20) + " MiB (VMA)";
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
  saveUserPreset(file, doc);
  doc.preset = utf(file.stem());
  notify("Пресет сохранён: " + doc.preset);
}

void Editor::applyPreset(const std::string &name) {
  if (const auto *p = findStylePreset(name)) {
    doc.preset = p->name;
    doc.env = p->env;
    doc.azimuth = p->azimuth;
    doc.elevation = p->elevation;
    doc.strength = p->strength;
    doc.exposure = p->exposure;
    doc.shadows = p->shadows;
    return;
  }
  for (auto &file : userPresets())
    if (utf(file.stem()) == name) {
      auto p = doc;
      loadUserPreset(file, p);
      doc.preset = name;
      doc.env = p.env;
      doc.azimuth = p.azimuth;
      doc.elevation = p.elevation;
      doc.strength = p.strength;
      doc.exposure = p.exposure;
      doc.shadows = p.shadows;
      return;
    }
}

void Editor::world() {
  if (showingGame() && playState.sceneSwitched) {
    lighting.exposure = playState.sceneExposure;
    sunlight(lighting, playState.sceneAzimuth, playState.sceneElevation,
             playState.sceneStrength, playState.sceneShadows,
             playState.sceneEnv.sunColor);
    engine.setEnvironment(playState.sceneEnv);
  } else {
    lighting.exposure = doc.exposure;
    sunlight(lighting, doc.azimuth, doc.elevation, doc.strength, doc.shadows,
             doc.env.sunColor);
    engine.setEnvironment(doc.env);
  }
  if (showingGame()) {
    submitWorld(engine, playState.game->scene(), lighting, draws);
  } else if (selection.hiddenGuids.empty()) {
    submitWorld(engine, doc.objects, lighting, draws);
  } else {
    // Filter out editor-only hidden objects without mutating doc.objects
    visibleObjs.clear();
    visibleObjs.reserve(doc.objects.size());
    for (const auto &o : doc.objects)
      if (!selection.isHidden(o.guid))
        visibleObjs.push_back(o);
    submitWorld(engine, visibleObjs, lighting, draws);
  }

  // Preview time and pause belong to the inspector, never to the project.
  auto &owner = inspectorState.previewOwner;
  auto &preview = inspectorState.preview;
  if (playState.active || owner.empty())
    return;
  const int idx = selection.primary;
  if (idx < 0 || idx >= int(doc.objects.size()) || doc.objects[idx].guid != owner ||
      doc.objects[idx].animation.current.clip != preview.current.clip) {
    owner.clear();
    return;
  }
  if (preview.current.clip.empty())
    return;
  preview.advance(ImGui::GetIO().DeltaTime);
  const auto &objects = selection.hiddenGuids.empty() ? doc.objects : visibleObjs;
  for (const auto &o : objects)
    if (o.guid == owner) {
      for (auto &draw : draws)
        if (draw.animator == &o.animation)
          draw.animator = &preview;
      break;
    }
}

static void linearize(ImDrawData *data) { linearizeDrawData(data); }

int Editor::run(int argc, char **argv) {
  bool test = false;
  std::string shot;
  bool autoOpened = false;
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
    } else {
      import(fs::u8path(arg));
      autoOpened = true;
    }
  }
  if (!test && bridge.empty())
    connectBridge();
  if (!test && !autoOpened && prefs.restoreLastProject &&
      !prefs.lastProject.empty() && fs::exists(fs::u8path(prefs.lastProject))) {
    try {
      openProject(fs::u8path(prefs.lastProject), true);
    } catch (...) {
    }
  }

  FrameLimiter limiter;
  bool prevDirty = false;
  for (int frame = 0; !glfwWindowShouldClose(win); ++frame) {
    bool focused = glfwGetWindowAttrib(win, GLFW_FOCUSED) != 0;
    int targetFps = (test || engine.vsync())
                        ? 0
                        : (focused ? prefs.fpsLimit : prefs.bgFpsLimit);
    limiter.wait(targetFps);
    glfwPollEvents();
    serviceBridge();
    if (glfwGetWindowAttrib(win, GLFW_ICONIFIED) && shotRequest.empty()) {
      glfwWaitEventsTimeout(.1);
      continue;
    }
    consume();
    while (assets.queue.empty() && !commands.empty()) {
      auto line = std::move(commands.front());
      commands.pop_front();
      command(line);
    }
    if (pendingFontReload) {
      pendingFontReload = false;
      reloadFontsNow();
    }
    if (dirty != prevDirty) {
      prevDirty = dirty;
      updateWindowTitle();
    }

    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    {
      bool cursorLocked =
          look || glfwGetInputMode(win, GLFW_CURSOR) == GLFW_CURSOR_DISABLED;
      auto &io = ImGui::GetIO();
      if (cursorLocked) {
        io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
      } else {
        io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
      }
    }
    ImGui::NewFrame();

    if (frame % 20 == 0)
      metrics();
    panels();
    if (!gameFullscreen)
      hub();
    autosave();
    if (playState.active)
      updateGame();
    if (!viewport.activeIsGame || look)
      fly();
    world();
    project();
    ImGui::Render();
    linearize(ImGui::GetDrawData());

    bool capture =
        test && frame >= 12 && assets.queue.empty() && commands.empty();
    std::vector<uint8_t> pixels;
    if (capture || !shotRequest.empty())
      engine.setCapture(&pixels);
    stats = engine.render(viewCamera(), draws, capture || !shotRequest.empty());
    engine.setCapture(nullptr);
    if (stats.presented && !shotRequest.empty())
      finishCapture(pixels);
    gpuMs += float(stats.gpuMs - gpuMs) * .1f;
    if (capture && stats.presented) {
      auto [ew, eh] = engine.extent();
      if (!shot.empty())
        require(stbi_write_png(shot.c_str(), ew, eh, 4, pixels.data(), 0),
                "Screenshot failed");
      printf("Editor OK %u x %u, %zu objects\n", ew, eh, doc.objects.size());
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
