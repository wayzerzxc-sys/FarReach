#include "editor.hpp"
#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <fstream>

namespace fr {
namespace ui = ImGui;
namespace {
fs::path choose(GLFWwindow *w, const wchar_t *caption, const wchar_t *filter,
                const wchar_t *ext, bool save, const fs::path &initialDir = {}) {
  wchar_t path[32768]{};
  OPENFILENAMEW dialog{};
  dialog.lStructSize = sizeof(dialog);
  dialog.hwndOwner = glfwGetWin32Window(w);
  dialog.lpstrFile = path;
  dialog.nMaxFile = 32768;
  dialog.lpstrFilter = filter;
  dialog.lpstrTitle = caption;
  dialog.lpstrDefExt = ext;
  std::wstring initDirStr;
  if (!initialDir.empty()) {
    initDirStr = initialDir.wstring();
    dialog.lpstrInitialDir = initDirStr.c_str();
  }
  dialog.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                 (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
  if (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))
    return path;
  return {};
}
} // namespace

void Editor::save() {
  if (projectLoad.active()) {
    notify("Дождитесь загрузки проекта.", true);
    return;
  }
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
  if (projectLoad.active()) {
    notify("Дождитесь загрузки проекта.", true);
    return;
  }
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

void Editor::finalizeLoadedProject(Project &&p, const fs::path &targetPath) {
  for (auto &o : doc.objects)
    for (auto mesh : o.meshes)
      engine.release(mesh);
  doc = std::move(p);
  undo.clear();
  selection.clearTransient();
  dirty = false;
  current = targetPath;
  prefs.lastProject = utf(targetPath);
  saveEditorPrefs(prefs);
  assetBrowser.clearThumbnails(engine);
  remember();
  notify("Открыт проект: " + utf(targetPath.stem()));
}

void Editor::cancelProjectLoad(bool notifyUser) {
  const bool wasActive = projectLoad.active();
  if (projectLoad.cancelToken)
    projectLoad.cancelToken->store(true, std::memory_order_release);
  projectLoad.cancelToken.reset();
  projectLoad.parsedProject = {};
  projectLoad.loader.cancel(&engine);
  projectLoad.pendingProject = {};
  projectLoad.targetPath.clear();
  projectLoad.sourceFile.clear();
  projectLoad.statusLabel.clear();
  projectLoad.replace = false;
  projectLoad.stage = ProjectLoadStage::Idle;
  if (notifyUser && wasActive)
    notify("Загрузка проекта отменена.");
}

void Editor::updateProjectLoad() {
  if (projectLoad.stage == ProjectLoadStage::Idle)
    return;

  if (projectLoad.stage == ProjectLoadStage::ReadingProject) {
    if (!projectLoad.parsedProject.valid() ||
        projectLoad.parsedProject.wait_for(std::chrono::seconds(0)) !=
            std::future_status::ready)
      return;
    try {
      projectLoad.pendingProject = projectLoad.parsedProject.get();
    } catch (const std::exception &e) {
      std::string err = e.what();
      cancelProjectLoad();
      notify("Ошибка открытия проекта: " + err, true);
      prefs.showConsole = true;
      return;
    }
    if (projectLoad.cancelToken &&
        projectLoad.cancelToken->load(std::memory_order_acquire)) {
      cancelProjectLoad();
      return;
    }
    std::vector<fs::path> modelPaths;
    modelPaths.reserve(projectLoad.pendingProject.objects.size());
    for (const auto &o : projectLoad.pendingProject.objects)
      if (!o.source.empty())
        modelPaths.push_back(o.source);
    projectLoad.stage = ProjectLoadStage::LoadingAssets;
    projectLoad.statusLabel = "Подготовка ресурсов...";
    PickModelCache *cachePtr = &pickCache;
    projectLoad.loader.start(modelPaths, [cachePtr](const fs::path &p) {
      auto parts = loadGltf(p);
      if (!parts.empty()) {
        cachePtr->put(p, std::make_shared<PickModel>(PickModel::build(parts)));
      }
      return parts;
    });
  }

  if (projectLoad.stage == ProjectLoadStage::LoadingAssets) {
    const bool done = projectLoad.loader.pump(
        engine, kDefaultAssetUploadsPerFrame, kDefaultAssetUploadBudgetMs);
    projectLoad.statusLabel = projectLoad.loader.currentLabel();
    if (!done)
      return;

    AssetBatchResult batch = projectLoad.loader.takeResults();
    if (!batch.errors.empty()) {
      for (const auto &err : batch.errors) {
        notify("Ошибка загрузки модели " + utf(err.path.filename()) + ": " +
                   err.message,
               true);
      }
      prefs.showConsole = true;
    }

    for (auto &o : projectLoad.pendingProject.objects) {
      if (!o.source.empty()) {
        o.meshes = batch.claimOrAcquire(engine, o.source);
        if (!o.meshes.empty() && !pickCache.contains(o.source))
          pickCache.requestAsync(o.source, jobs);
      }
    }
    batch.releaseAll(engine);

    Project ready = std::move(projectLoad.pendingProject);
    fs::path target = std::move(projectLoad.targetPath);
    cancelProjectLoad();
    finalizeLoadedProject(std::move(ready), target);
  }
}

void Editor::openProject(fs::path path, bool replace, bool async) {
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

  fs::path recovery = findProjectAutosave(path);
  bool recover = false;
  std::error_code ec;
  if (!replace && !recovery.empty() && fs::exists(path, ec) &&
      fs::last_write_time(recovery, ec) > fs::last_write_time(path, ec)) {
    recover = MessageBoxW(glfwGetWin32Window(win),
                          L"Открыть более свежую автокопию?", L"FarReach",
                          MB_YESNO) == IDYES;
  }
  fs::path sourceFile = recover ? recovery : path;

  // Cancel any previous in-flight background load cleanly before starting a new one.
  if (projectLoad.active())
    cancelProjectLoad();

  if (async) {
    auto token = std::make_shared<std::atomic<bool>>(false);
    projectLoad.stage = ProjectLoadStage::ReadingProject;
    projectLoad.targetPath = path;
    projectLoad.sourceFile = sourceFile;
    projectLoad.replace = replace;
    projectLoad.cancelToken = token;
    projectLoad.pendingProject = {};
    projectLoad.statusLabel = "Чтение проекта...";
    projectLoad.parsedProject = jobs.submit([sourceFile, token] {
      Project parsed = readProject(sourceFile);
      if (token->load(std::memory_order_acquire))
        return Project{};
      return parsed;
    });
    message("Загрузка проекта: " + utf(path.stem()));
    return;
  }

  Project p;
  try {
    p = readProject(sourceFile);
    for (auto &o : p.objects)
      if (!o.source.empty()) {
        o.meshes = engine.acquireAsset(o.source);
        if (!o.meshes.empty())
          pickCache.ensureLoaded(o.source);
      }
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
  finalizeLoadedProject(std::move(p), path);
}

void Editor::build(fs::path path) {
  if (projectLoad.active()) {
    notify("Дождитесь загрузки проекта.", true);
    return;
  }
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
  fs::path initialDir = assets.root;
  if (!current.empty()) {
    fs::path scriptsDir = current.parent_path() / "Assets" / "Scripts";
    std::error_code ec;
    if (fs::is_directory(scriptsDir, ec))
      initialDir = scriptsDir;
  }
  auto path =
      choose(win, create ? L"Новый Lua-скрипт" : L"Подключить Lua-скрипт",
             L"Lua\0*.lua\0\0", L"lua", create, initialDir);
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
  } else if (!current.empty()) {
    try {
      fs::path target = localAsset(current.parent_path(), path);
      if (target != fs::absolute(path))
        assetBrowser.refresh();
      path = target;
    } catch (const std::exception &e) {
      notify(std::string("Ошибка импорта скрипта: ") + e.what(), true);
      return;
    }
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
