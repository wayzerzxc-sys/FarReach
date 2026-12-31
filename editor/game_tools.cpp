#include "editor.hpp"
#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <fstream>

namespace fr {
namespace ui = ImGui;
namespace {
fs::path choose(GLFWwindow *w, const wchar_t *caption, const wchar_t *filter,
                const wchar_t *ext, bool save) {
  wchar_t path[32768]{};
  OPENFILENAMEW dialog{};
  dialog.lStructSize = sizeof(dialog);
  dialog.hwndOwner = glfwGetWin32Window(w);
  dialog.lpstrFile = path;
  dialog.nMaxFile = 32768;
  dialog.lpstrFilter = filter;
  dialog.lpstrTitle = caption;
  dialog.lpstrDefExt = ext;
  dialog.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                 (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
  if (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))
    return path;
  return {};
}
} // namespace

void Editor::save() {
  auto path = !current.empty()
                  ? current
                  : choose(win, L"Сохранить проект",
                           L"FarReach Project\0*.frproj\0\0", L"frproj", true);
  if (path.empty())
    return;
  try {
    persist(path);
    dirty = false;
    updateWindowTitle();
    notify("Сохранено: " + utf(path.filename()));
  } catch (const std::exception &e) {
    notify(e.what(), true);
  }
}

void Editor::saveAs() {
  auto path = choose(win, L"Сохранить проект как...",
                     L"FarReach Project\0*.frproj\0\0", L"frproj", true);
  if (path.empty())
    return;
  try {
    persist(path);
    dirty = false;
    updateWindowTitle();
    notify("Сохранено как: " + utf(path.filename()));
  } catch (const std::exception &e) {
    notify(e.what(), true);
  }
}

void Editor::openProject(fs::path path, bool replace) {
  path = fs::absolute(path);
  if (playState.active)
    return;
  if (!assets.queue.empty()) {
    notify("Дождитесь загрузки.", true);
    return;
  }
  if (!replace && dirty &&
      MessageBoxW(
          glfwGetWin32Window(win),
          L"Есть несохранённые изменения. Заменить текущий проект?",
          L"FarReach", MB_YESNO | MB_ICONQUESTION) != IDYES)
    return;
  Project p;
  try {
    fs::path recovery = path;
    recovery += ".autosave";
    bool recover =
        !replace && fs::exists(recovery) &&
        fs::last_write_time(recovery) > fs::last_write_time(path) &&
        MessageBoxW(glfwGetWin32Window(win), L"Открыть более свежую автокопию?",
                    L"FarReach", MB_YESNO) == IDYES;
    p = readProject(recover ? recovery : path);
    for (auto &o : p.objects)
      if (!o.source.empty())
        o.meshes = engine.acquireAsset(o.source);
  } catch (const std::exception &e) {
    for (auto &o : p.objects)
      for (auto mesh : o.meshes)
        engine.release(mesh);
    if (replace)
      throw;
    notify(e.what(), true);
    prefs.showConsole = true;
    return;
  }
  for (auto &o : doc.objects)
    for (auto mesh : o.meshes)
      engine.release(mesh);
  doc = std::move(p);
  undo.clear();
  selection.clearTransient();
  dirty = false;
  current = path;
  prefs.lastProject = utf(path);
  saveEditorPrefs(prefs);
  assetBrowser.clearThumbnails(engine);
  remember();
  notify("Открыт проект: " + utf(path.stem()));
}

void Editor::build(fs::path path) {
  if (path.empty())
    path = choose(win, L"Build Windows x64 — укажите имя новой папки",
                  L"Папка сборки\0*.*\0\0", nullptr, true);
  if (path.empty())
    return;
  prefs.showConsole = true;
  try {
    auto exe = homeDir / "bin" / "FarReachPlayer.exe";
    exportGame(exe, fs::absolute(path), doc,
               current.empty() ? fs::path{} : current.parent_path());
    notify("Build OK: " + utf(fs::absolute(path) / "Game.exe"));
  } catch (const std::exception &e) {
    notify(std::string("Build: ") + e.what(), true);
  }
}

void Editor::pickScript(Object &o, bool create) {
  auto path =
      choose(win, create ? L"Новый Lua-скрипт" : L"Подключить Lua-скрипт",
             L"Lua\0*.lua\0\0", L"lua", create);
  if (path.empty())
    return;
  if (create) {
    if (fs::exists(path)) {
      notify("Выберите новое имя скрипта.", true);
      return;
    }
    std::ofstream out(path);
    out << "function start()\n    entity.log('Start')\nend\n\nfunction "
           "update(dt)\nend\n\nfunction fixed_update(dt)\nend\n\nfunction "
           "on_reload()\nend\n";
    out.close();
    if (!out) {
      notify("Cannot create script", true);
      return;
    }
    assetBrowser.refresh();
  }
  o.script = path;
}

void Editor::updateGame() {
  auto &io = ui::GetIO();
  if (playState.game->consumeQuit()) {
    play(false);
    return;
  }
  if (playState.game->consumeRestart()) {
    play(false);
    play(true);
    return;
  }
  applyGameSettings(engine, *playState.game, false, &prefs.fpsLimit);
  bool over = viewport.gameHovered && viewport.rect.contains(io.MousePos);
  bool active =
      showingGame() && !io.WantTextInput &&
      (over || glfwGetInputMode(win, GLFW_CURSOR) == GLFW_CURSOR_DISABLED);
  bool uiWantsCursor = playState.game->ui().wantsCursorUnlock() ||
                       playState.game->ui().hasActiveModal() ||
                       playState.game->isPaused();
  bool freeLook = playState.game->firstPerson() &&
                  !playState.game->hud().choice.active && !uiWantsCursor &&
                  !playState.game->ui().blocksInput();
  auto curVis = playState.game->cursorVisibleOverride();
  auto curLock = playState.game->cursorLockedOverride();
  if (!curLock.has_value() && uiWantsCursor)
    curLock = false;
  if (!curVis.has_value() && uiWantsCursor)
    curVis = true;
  auto a = playState.input.poll(
      engine, io.DeltaTime, active && !playState.paused, freeLook,
      playState.game->mouseSensitivity(), &playState.game->keyBindings(),
      curVis, curLock);
  if (!playState.paused || playState.singleFrame) {
    try {
      playState.game->tick(playState.paused ? 1.f / 60 : io.DeltaTime, a);
      Project np;
      fs::path resolved;
      auto applyLoaded = [&]() {
        playState.sceneSwitched = true;
        playState.sceneEnv = np.env;
        playState.sceneAzimuth = np.azimuth;
        playState.sceneElevation = np.elevation;
        playState.sceneStrength = np.strength;
        playState.sceneExposure = np.exposure;
        playState.sceneShadows = np.shadows;
        playState.sceneRuntimeGrid = np.runtimeGrid;
        playState.game->setSettingsVideoModes(engine.videoModes());
        std::vector<std::string> pnames;
        for (const auto &pr : stylePresets())
          pnames.push_back(pr.name);
        playState.game->setGraphicsPresets(pnames);
        playState.game->setEnvState(playState.sceneEnv, playState.sceneAzimuth,
                                    playState.sceneElevation,
                                    playState.sceneStrength,
                                    playState.sceneExposure,
                                    playState.sceneShadows);
        playState.game->setEnvironmentCallback([this](const GameSettings &s) {
          applyEnvSettings(s, playState.sceneEnv, playState.sceneExposure,
                           playState.sceneShadows);
          playState.game->setEnvState(
              playState.sceneEnv, playState.sceneAzimuth,
              playState.sceneElevation, playState.sceneStrength,
              playState.sceneExposure, playState.sceneShadows);
        });
        playState.game->setFullEnvironmentCallback([this](const EnvState &st) {
          playState.sceneEnv = st.env;
          playState.sceneAzimuth = st.azimuth;
          playState.sceneElevation = st.elevation;
          playState.sceneStrength = st.strength;
          playState.sceneExposure = st.exposure;
          playState.sceneShadows = st.shadows;
        });
        playState.uiRenderer.clear(engine);
      };
      if (switchScene(engine, playState.game, playState.sceneMeshes,
                      playState.input, playState.projectDir, playState.storage,
                      true, [this](auto s) { message(s); }, np, resolved)) {
        applyLoaded();
      }
      if (pollAsyncSceneLoad(engine, playState.game, playState.sceneMeshes,
                             playState.input, playState.projectDir,
                             playState.storage, true,
                             [this](auto s) { message(s); }, np, resolved)) {
        applyLoaded();
      }
    } catch (const std::exception &e) {
      notify(e.what(), true);
      prefs.showConsole = true;
      play(false);
    }
    playState.singleFrame = false;
  }
}

} // namespace fr
