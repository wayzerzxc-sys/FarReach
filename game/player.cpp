#include "hud_draw.hpp"
#include "ui_render.hpp"
#include <GLFW/glfw3.h>
#include <Game.hpp>
#include <chrono>
#include <cstdio>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <thread>
#include <windows.h>

namespace {
class PlayerFrameLimiter {
  HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr,
      CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);
  double next = 0;

public:
  ~PlayerFrameLimiter() {
    if (timer)
      CloseHandle(timer);
  }
  void wait(int fps) {
    if (fps <= 0) {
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
struct PlayerHud {
  fr::Engine &engine;
  fr::UIRenderer uiRenderer;
  ImFont *font = nullptr, *bold = nullptr;
  bool ready = false;

  explicit PlayerHud(fr::Engine &e) : engine(e) {
    auto info = engine.overlayTarget();
    if (!info.instance || !info.device || info.imageCount == 0)
      return;
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    auto loadFont = [&](const char *path, float size) {
      auto *f = io.Fonts->AddFontFromFileTTF(path, size, nullptr,
                                             io.Fonts->GetGlyphRangesCyrillic());
      return f ? f : io.Fonts->AddFontDefault();
    };
    font = loadFont("C:/Windows/Fonts/segoeui.ttf", 19.f);
    bold = loadFont("C:/Windows/Fonts/seguisb.ttf", 19.f);
    auto *win = static_cast<GLFWwindow *>(engine.nativeWindow());
    ImGui_ImplGlfw_InitForVulkan(win, true);

    ImGui_ImplVulkan_InitInfo vk{};
    vk.ApiVersion = VK_API_VERSION_1_3;
    vk.Instance = static_cast<VkInstance>(info.instance);
    vk.PhysicalDevice = static_cast<VkPhysicalDevice>(info.physicalDevice);
    vk.Device = static_cast<VkDevice>(info.device);
    vk.QueueFamily = info.queueFamily;
    vk.Queue = static_cast<VkQueue>(info.queue);
    vk.DescriptorPoolSize = 256;
    vk.UseDynamicRendering = true;
    vk.MinImageCount = 2;
    vk.ImageCount = info.imageCount;
    auto colorFmt = static_cast<VkFormat>(info.colorFormat);
    vk.PipelineRenderingCreateInfo.sType =
        VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    vk.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    vk.PipelineRenderingCreateInfo.pColorAttachmentFormats = &colorFmt;
    vk.PipelineRenderingCreateInfo.depthAttachmentFormat = VK_FORMAT_UNDEFINED;
    ready = ImGui_ImplVulkan_Init(&vk);
    if (ready) {
      engine.setOverlay([](void *cmd) {
        ImGui_ImplVulkan_RenderDrawData(
            ImGui::GetDrawData(), static_cast<VkCommandBuffer>(cmd));
      });
    }
  }
  ~PlayerHud() {
    if (!ready)
      return;
    engine.waitIdle();
    uiRenderer.clear(engine);
    engine.setOverlay({});
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
  }
  void renderFrame(fr::Game &game, float unscaledDt) {
    if (!ready)
      return;
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    auto sz = ImGui::GetIO().DisplaySize;
    auto *dl = ImGui::GetForegroundDrawList();
    fr::drawGameHud(game, dl, 0.f, 0.f, sz.x, sz.y, font, bold, true);
    uiRenderer.tickAndRender(engine, game, dl, 0.f, 0.f, sz.x, sz.y, unscaledDt,
                             font, bold, true);
    ImGui::Render();
    fr::linearizeDrawData(ImGui::GetDrawData());
  }
};
} // namespace

int main(int argc, char **argv) try {
  using namespace fr;
  wchar_t exe[32768]{};
  GetModuleFileNameW(nullptr, exe, 32768);
  const fs::path exeDir = fs::path(exe).parent_path();
  auto logger = [](const std::string &text) { printf("%s\n", text.c_str()); };

  const fs::path initialScene = exeDir / "Data.frproj";
  fs::path currentScene = initialScene;
  auto p = readProject(currentScene);
  const fs::path savesDir = exeDir / "Saves" / p.guid;
  Engine engine({p.width, p.height, p.vsync, false});
  engine.render({}, {});
  PlayerHud hud(engine);
  Input input;
  input.title(engine, p.title.c_str());

  std::vector<Mesh> ownedMeshes;
  auto acquireMeshes = [&](Project &proj) {
    std::vector<Mesh> next;
    for (auto &o : proj.objects) {
      if (!o.source.empty()) {
        o.meshes = engine.acquireAsset(o.source);
        next.insert(next.end(), o.meshes.begin(), o.meshes.end());
      }
    }
    return next;
  };
  ownedMeshes = acquireMeshes(p);

  std::vector<std::string> presetNames;
  for (const auto &pr : stylePresets())
    presetNames.push_back(pr.name);

  Lighting lighting;
  auto applySceneVisuals = [&](const Project &proj) {
    lighting.exposure = proj.exposure;
    sunlight(lighting, proj.azimuth, proj.elevation, proj.strength,
             proj.shadows, proj.env.sunColor);
    engine.setEnvironment(proj.env);
    input.title(engine, proj.title.c_str());
  };
  auto setupGame = [&](Game &g) {
    g.setSettingsVideoModes(engine.videoModes());
    g.setGraphicsPresets(presetNames);
    g.setEnvState(p.env, p.azimuth, p.elevation, p.strength, p.exposure,
                  p.shadows);
    g.setEnvironmentCallback([&](const GameSettings &s) {
      applyEnvSettings(s, p.env, p.exposure, p.shadows);
      g.setEnvState(p.env, p.azimuth, p.elevation, p.strength, p.exposure,
                    p.shadows);
      applySceneVisuals(p);
    });
    g.setFullEnvironmentCallback([&](const EnvState &st) {
      p.env = st.env;
      p.azimuth = st.azimuth;
      p.elevation = st.elevation;
      p.strength = st.strength;
      p.exposure = st.exposure;
      p.shadows = st.shadows;
      applySceneVisuals(p);
    });
  };

  auto game = std::make_unique<Game>(std::move(p.objects), p.camera, logger,
                                     savesDir, false, exeDir);
  game->bindRenderEngine(engine);
  setupGame(*game);
  applySceneVisuals(p);
  game->bakeProbeVolume();

  std::vector<Draw> draws;
  using Clock = std::chrono::steady_clock;
  auto last = Clock::now();
  int fpsLimit = 0;
  PlayerFrameLimiter limiter;
  bool f11Held = false;
  bool smoke = argc > 1 && std::string_view(argv[1]) == "--smoke";
  for (int i = 0; engine.poll(false) && (!smoke || i < 12); ++i) {
    if (!smoke && !engine.vsync() && fpsLimit > 0)
      limiter.wait(fpsLimit);
    auto now = Clock::now();
    float dt = std::chrono::duration<float>(now - last).count();
    last = now;
    if (game->consumeQuit())
      break;
    if (game->consumeRestart()) {
      Project rp = readProject(currentScene);
      std::vector<Mesh> nextMeshes = acquireMeshes(rp);
      StoryMap savedStory = game->story();
      hud.uiRenderer.clear(engine);
      game = std::make_unique<Game>(std::move(rp.objects), rp.camera, logger,
                                    savesDir, false, exeDir,
                                    std::move(savedStory));
      game->bindRenderEngine(engine);
      for (auto m : ownedMeshes)
        engine.release(m);
      ownedMeshes = std::move(nextMeshes);
      p = std::move(rp);
      setupGame(*game);
      applySceneVisuals(p);
      game->bakeProbeVolume();
      input = Input{};
    }
    const bool f11 = glfwGetKey(static_cast<GLFWwindow *>(engine.nativeWindow()),
                                GLFW_KEY_F11) == GLFW_PRESS;
    if (!smoke && f11 && !f11Held)
      game->toggleFullscreen();
    f11Held = f11;
    applyGameSettings(engine, *game, !smoke, &fpsLimit);

    bool uiWantsCursor = game->ui().wantsCursorUnlock() ||
                         game->ui().hasActiveModal() || game->isPaused();
    bool freeLook = game->firstPerson() && !game->hud().choice.active &&
                    !uiWantsCursor && !game->ui().blocksInput();
    auto curVis = game->cursorVisibleOverride();
    auto curLock = game->cursorLockedOverride();
    if (!curLock.has_value() && uiWantsCursor)
      curLock = false;
    if (!curVis.has_value() && uiWantsCursor)
      curVis = true;
    game->tick(dt, input.poll(engine, dt, true, freeLook,
                              game->mouseSensitivity(), &game->keyBindings(),
                              curVis, curLock));

    // Process deferred world.load_scene(path) safely via shared helper.
    Project np;
    fs::path resolved;
    if (switchScene(engine, game, ownedMeshes, input, exeDir, savesDir, false,
                    logger, np, resolved)) {
      currentScene = resolved;
      p = std::move(np);
      setupGame(*game);
      applySceneVisuals(p);
      game->bakeProbeVolume();
      hud.uiRenderer.clear(engine);
    }
    if (pollAsyncSceneLoad(engine, game, ownedMeshes, input, exeDir, savesDir,
                           false, logger, np, resolved)) {
      currentScene = resolved;
      p = std::move(np);
      setupGame(*game);
      applySceneVisuals(p);
      game->bakeProbeVolume();
      hud.uiRenderer.clear(engine);
    }

    hud.renderFrame(*game, dt);
    submitWorld(engine, game->scene(), lighting, draws);
    game->flushRenderTargets(engine, draws);
    engine.setGrid(game->camera(), p.runtimeGrid);
    if (game->hasSplitScreen()) {
      auto [ew, eh] = engine.extent();
      engine.renderSplit(game->resolvedSplitViews(ew, eh), draws);
    } else {
      engine.render(game->camera(), draws);
    }
  }
  hud.uiRenderer.clear(engine);
  game.reset();
  for (auto mesh : ownedMeshes)
    engine.release(mesh);
} catch (const std::exception &e) {
  fprintf(stderr, "%s\n", e.what());
  return 1;
}
