#include "hud_draw.hpp"
#include <GLFW/glfw3.h>
#include <Game.hpp>
#include <chrono>
#include <cstdio>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <windows.h>

namespace {
struct PlayerHud {
  fr::Engine &engine;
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
    vk.DescriptorPoolSize = 16;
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
    engine.setOverlay({});
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
  }
  void renderFrame(fr::Game &game) {
    if (!ready)
      return;
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    auto sz = ImGui::GetIO().DisplaySize;
    fr::drawGameHud(game, ImGui::GetForegroundDrawList(), 0.f, 0.f, sz.x, sz.y,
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

  auto p = readProject(exeDir / "Data.frproj");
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

  auto game = std::make_unique<Game>(std::move(p.objects), p.camera, logger,
                                     savesDir, false, exeDir);
  Lighting lighting;
  auto applySceneVisuals = [&](const Project &proj) {
    lighting.exposure = proj.exposure;
    sunlight(lighting, proj.azimuth, proj.elevation, proj.strength,
             proj.shadows, proj.env.sunColor);
    engine.setEnvironment(proj.env);
    input.title(engine, proj.title.c_str());
  };
  applySceneVisuals(p);

  std::vector<Draw> draws;
  using Clock = std::chrono::steady_clock;
  auto last = Clock::now();
  bool smoke = argc > 1 && std::string_view(argv[1]) == "--smoke";
  for (int i = 0; engine.poll() && (!smoke || i < 12); ++i) {
    auto now = Clock::now();
    float dt = std::chrono::duration<float>(now - last).count();
    last = now;
    bool freeLook = game->firstPerson() && !game->hud().choice.active;
    game->tick(dt, input.poll(engine, dt, true, freeLook));

    // Process deferred world.load_scene(path) safely via shared helper.
    Project np;
    fs::path resolved;
    if (switchScene(engine, game, ownedMeshes, input, exeDir, savesDir, false,
                    logger, np, resolved)) {
      p.runtimeGrid = np.runtimeGrid;
      applySceneVisuals(np);
    }

    hud.renderFrame(*game);
    submitWorld(engine, game->scene(), lighting, draws);
    engine.setGrid(game->camera(), p.runtimeGrid);
    engine.render(game->camera(), draws);
  }
  game.reset();
  for (auto mesh : ownedMeshes)
    engine.release(mesh);
} catch (const std::exception &e) {
  fprintf(stderr, "%s\n", e.what());
  return 1;
}
