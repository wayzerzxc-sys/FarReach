#include "editor.hpp"
#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace fr {

namespace {
constexpr unsigned kImportUploadsPerFrame = kDefaultAssetUploadsPerFrame;
constexpr double kImportBudgetMs = kDefaultAssetUploadBudgetMs;
} // namespace

void Editor::message(std::string text) {
  status = text;
  console.add(text, current.empty() ? fs::path{} : current.parent_path());
  log.push_back(text);
  if (log.size() > 160)
    log.pop_front();
  std::printf("%s\n", text.c_str());
}

void Editor::notify(const std::string &text, bool isError) {
  message(text);
  overlays.pushToast(text,
                     isError ? ToastMessage::Level::Error
                             : ToastMessage::Level::Success,
                     glfwGetTime());
}

void Editor::refresh() {
  if (assets.root.empty()) {
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr, path, 32768);
    assets.root = fs::path(path).parent_path().parent_path() / "assets";
  }
  assets.files.clear();
  std::error_code ec;
  if (fs::is_directory(assets.root, ec)) {
    for (auto &entry : fs::recursive_directory_iterator(
             assets.root, fs::directory_options::skip_permission_denied, ec)) {
      auto ext = utf(entry.path().extension());
      if (ext == ".gltf" || ext == ".glb" || ext == ".GLB" || ext == ".GLTF" ||
          ext == ".lua")
        assets.files.push_back(entry.path());
    }
  }
  std::sort(assets.files.begin(), assets.files.end());
  assetBrowser.setRoot(assets.root);
  assetBrowser.refresh();
}

void Editor::browse() {
  wchar_t path[32768]{};
  OPENFILENAMEW dialog{};
  dialog.lStructSize = sizeof(dialog);
  dialog.hwndOwner = glfwGetWin32Window(win);
  dialog.lpstrFile = path;
  dialog.nMaxFile = 32768;
  dialog.lpstrFilter =
      L"FarReach / glTF 2.0\0*.glb;*.gltf;*.frcmd;*.frproj\0\0";
  dialog.lpstrInitialDir = assets.root.c_str();
  dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
  if (GetOpenFileNameW(&dialog))
    import(path);
}

void Editor::import(fs::path path, std::optional<glm::dvec3> dropPos) {
  if (playState.active) {
    notify("Остановите Play перед импортом.", true);
    return;
  }
  if (path.extension() == ".frproj") {
    openProject(path);
    return;
  }
  if (projectLoad.active()) {
    notify("Дождитесь загрузки проекта.", true);
    return;
  }
  if (path.is_relative())
    path = assets.root / path;
  auto ext = utf(path.extension());
  std::transform(ext.begin(), ext.end(), ext.begin(),
                 [](unsigned char c) { return char(std::tolower(c)); });
  if (ext == ".lua") {
    if (selection.primary >= 0 &&
        selection.primary < int(doc.objects.size())) {
      fs::path target = path;
      if (!current.empty()) {
        try {
          target = localAsset(current.parent_path(), path);
          if (target != fs::absolute(path))
            assetBrowser.refresh();
        } catch (const std::exception &e) {
          notify(std::string("Ошибка импорта скрипта: ") + e.what(), true);
          return;
        }
      }
      Object before = doc.objects[selection.primary];
      doc.objects[selection.primary].script = fs::absolute(target);
      undo.recordModify(before, doc.objects[selection.primary],
                        selection.primary, "Назначение скрипта", "",
                        glfwGetTime());
      markDirty();
      notify("Скрипт назначен: " + utf(target.filename()));
    } else {
      notify("Сначала выберите объект.", true);
    }
    return;
  }
  if (ext == ".frcmd") {
    script(path);
    return;
  }
  if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" ||
      ext == ".bmp" || ext == ".webp" || ext == ".hdr" || ext == ".wav" ||
      ext == ".ogg" || ext == ".mp3" || ext == ".json") {
    if (current.empty()) {
      notify("Сначала откройте или создайте проект для импорта ресурса.", true);
      return;
    }
    try {
      fs::path target = localAsset(current.parent_path(), path);
      assetBrowser.refresh();
      notify("Импортировано: " + utf(fs::relative(target, current.parent_path())));
    } catch (const std::exception &e) {
      notify(std::string("Ошибка импорта: ") + e.what(), true);
    }
    return;
  }
  if (!current.empty() && (ext == ".glb" || ext == ".gltf")) {
    try {
      fs::path target = localAsset(current.parent_path(), path);
      if (target != fs::absolute(path))
        assetBrowser.refresh();
      path = target;
    } catch (const std::exception &e) {
      notify(std::string("Ошибка импорта модели: ") + e.what(), true);
      prefs.showConsole = true;
      return;
    }
  }
  if (auto cached = engine.tryAcquireAsset(path); !cached.empty()) {
    Object o;
    o.source = fs::absolute(path);
    o.name = utf(path.stem());
    o.meshes = std::move(cached);
    if (!pickCache.contains(o.source))
      pickCache.requestAsync(o.source, jobs);
    if (dropPos)
      o.pos = *dropPos;
    createObject(std::move(o));
    if (std::find(assets.files.begin(), assets.files.end(), path) ==
        assets.files.end())
      assets.files.push_back(path);
    notify("Добавлено (кэш): " + doc.objects.back().name);
    return;
  }
  auto token = std::make_shared<std::atomic<bool>>(false);
  const bool compressBC = engine.supportsTextureCompression();
  assets.queue.push_back(
      {jobs.submit([path, compressBC, token]() -> ImportedAsset {
         ImportedAsset out;
         out.prepared = loadPreparedAsset(path, compressBC, token.get());
         if (!out.prepared.parts.empty() &&
             !(token && token->load(std::memory_order_acquire))) {
           out.pickModel = std::make_shared<PickModel>(
               PickModel::build(out.prepared.parts));
         }
         return out;
       }),
       path, dropPos, token});
  message("Импорт: " + utf(path.filename()));
}

void Editor::consume() {
  const auto startClock = std::chrono::steady_clock::now();
  unsigned uploadedThisFrame = 0;
  for (auto it = assets.queue.begin(); it != assets.queue.end();) {
    if (uploadedThisFrame > 0) {
      if (uploadedThisFrame >= kImportUploadsPerFrame)
        break;
      const double elapsedMs =
          std::chrono::duration<double, std::milli>(
              std::chrono::steady_clock::now() - startClock)
              .count();
      if (elapsedMs >= kImportBudgetMs)
        break;
    }
    if (it->data.wait_for(std::chrono::seconds(0)) !=
        std::future_status::ready) {
      ++it;
      continue;
    }
    auto task = std::move(*it);
    it = assets.queue.erase(it);
    Object o;
    try {
      auto imported = task.data.get();
      if (imported.prepared.parts.empty())
        throw std::runtime_error("No meshes");
      o.source = fs::absolute(task.path);
      o.name = utf(task.path.stem());
      o.meshes = engine.uploadAsset(o.source, imported.prepared);
      if (imported.pickModel)
        pickCache.put(o.source, std::move(imported.pickModel));
      if (task.dropPos)
        o.pos = *task.dropPos;
      createObject(std::move(o));
      if (std::find(assets.files.begin(), assets.files.end(), task.path) ==
          assets.files.end())
        assets.files.push_back(task.path);
      notify("Импорт готов: " + doc.objects.back().name);
      ++uploadedThisFrame;
    } catch (const std::exception &e) {
      for (auto id : o.meshes)
        engine.release(id);
      notify(std::string("Ошибка импорта: ") + e.what(), true);
      prefs.showConsole = true;
    }
  }
}

void Editor::script(fs::path path) {
  std::ifstream file(path);
  if (!file) {
    notify("Cannot read script", true);
    prefs.showConsole = true;
    return;
  }
  for (std::string line; std::getline(file, line);) {
    if (line.starts_with("\xEF\xBB\xBF"))
      line.erase(0, 3);
    commands.push_back(std::move(line));
  }
}

int Editor::createObject(Object o, bool recordUndo) {
  if (playState.active)
    throw std::runtime_error("Stop Play before creating objects");
  doc.objects.push_back(std::move(o));
  int idx = int(doc.objects.size()) - 1;
  if (recordUndo)
    undo.recordCreate(doc.objects[idx], idx, "Создание: " + doc.objects[idx].name);
  selection.selectSingle(doc.objects, idx);
  markDirty();
  return idx;
}

bool Editor::deleteObject(int id, bool recordUndo) {
  if (playState.active || id < 0 || id >= int(doc.objects.size()))
    return false;
  if (recordUndo)
    undo.recordDelete(doc.objects[id], id, "Удаление: " + doc.objects[id].name);
  std::string removedGuid = doc.objects[id].guid;
  for (auto mesh : doc.objects[id].meshes)
    engine.release(mesh);
  doc.objects.erase(doc.objects.begin() + id);
  // Detach children safely to root
  for (auto &child : doc.objects)
    if (child.parentGuid == removedGuid)
      child.parentGuid.clear();
  selection.syncIndices(doc.objects);
  markDirty();
  return true;
}

void Editor::selectObject(int id) {
  selection.selectSingle(doc.objects, id);
}

void Editor::createEntityByKind(const std::string &kind) {
  if (playState.active)
    return;
  Object o;
  if (kind == "light") {
    o.name = "Точечный свет";
    o.light = true;
    o.pos = {0, 3, 0};
  } else if (kind == "collider") {
    o.name = "Box Collider";
    o.body = Body::Static;
  } else if (kind == "rigidbody") {
    o.name = "Rigidbody Box";
    o.body = Body::Dynamic;
    o.pos = {0, 2, 0};
  } else if (kind == "character") {
    o.name = "Character";
    o.body = Body::Character;
    o.pos = {0, 1, 0};
  } else {
    o.name = "Объект";
  }
  createObject(std::move(o));
}

void Editor::duplicateSelected() {
  if (playState.active)
    return;
  auto idxs = selection.sortedIndices(doc.objects);
  if (idxs.empty())
    return;
  std::vector<std::string> newGuids;
  for (int i : idxs) {
    Object copy = doc.objects[i];
    copy.guid = newGuid();
    copy.name += " (Копия)";
    copy.pos += glm::dvec3(0.5, 0.0, 0.5);
    if (!copy.source.empty()) {
      try {
        copy.meshes = engine.acquireAsset(copy.source);
        if (!pickCache.contains(copy.source))
          pickCache.requestAsync(copy.source, jobs);
      } catch (...) {
        copy.meshes.clear();
      }
    } else {
      copy.meshes.clear();
    }
    doc.objects.push_back(std::move(copy));
    int ni = int(doc.objects.size()) - 1;
    undo.recordCreate(doc.objects[ni], ni, "Дублирование: " + doc.objects[ni].name);
    newGuids.push_back(doc.objects[ni].guid);
  }
  selection.clear();
  for (size_t k = 0; k < newGuids.size(); ++k) {
    selection.selectedGuids.insert(newGuids[k]);
    for (int i = 0; i < int(doc.objects.size()); ++i)
      if (doc.objects[i].guid == newGuids[k])
        selection.primary = i;
  }
  markDirty();
}

void Editor::focusObject(int idx) {
  if (idx < 0 || idx >= int(doc.objects.size()))
    return;
  const auto &o = doc.objects[idx];
  const ObjectBounds b = objectBounds(o, &pickCache);
  const float dist = std::max(3.5f, glm::length(b.halfExtents) * 3.2f);
  viewport.startFocus(doc.camera, b.center, dist);
}

void Editor::performUndo() {
  if (playState.active)
    return;
  std::string lbl = undo.undoLabel();
  if (undo.undo(doc, engine)) {
    for (const auto &o : doc.objects)
      if (!o.source.empty() && !pickCache.contains(o.source))
        pickCache.requestAsync(o.source, jobs);
    selection.syncIndices(doc.objects);
    markDirty();
    overlays.pushToast("Отменено: " + lbl, ToastMessage::Level::Info,
                       glfwGetTime(), 2.0);
  }
}

void Editor::performRedo() {
  if (playState.active)
    return;
  std::string lbl = undo.redoLabel();
  if (undo.redo(doc, engine)) {
    for (const auto &o : doc.objects)
      if (!o.source.empty() && !pickCache.contains(o.source))
        pickCache.requestAsync(o.source, jobs);
    selection.syncIndices(doc.objects);
    markDirty();
    overlays.pushToast("Повторено: " + lbl, ToastMessage::Level::Info,
                       glfwGetTime(), 2.0);
  }
}

void Editor::remove() {
  if (playState.active)
    return;
  auto idxs = selection.sortedIndices(doc.objects);
  if (idxs.empty())
    return;
  std::sort(idxs.rbegin(), idxs.rend());
  for (int i : idxs)
    deleteObject(i);
}

void Editor::play(bool active) {
  if (active && isBusyLoading()) {
    notify("Дождитесь загрузки модели.", true);
    return;
  }
  if (active == playState.active)
    return;
  if (active) {
    doc.camera.rotation = orientation(doc.yaw, doc.pitch);
    inspectorState.previewOwner.clear();
    playState.editVsync = engine.vsync();
    playState.editFpsLimit = prefs.fpsLimit;
    if (look) {
      look = false;
      glfwSetInputMode(win, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    }
    try {
      playState.projectDir = current.empty() ? homeDir : current.parent_path();
      playState.storage = playState.projectDir / "Saves" / doc.guid;
      playState.sceneSwitched = false;
      playState.game = std::make_unique<Game>(
          doc.objects, doc.camera, [this](auto s) { message(s); },
          playState.storage, true, playState.projectDir, StoryMap{},
          prefs.allowUnsafeLua);
      playState.game->bindRenderEngine(engine);
      playState.game->setSettingsVideoModes(engine.videoModes());
      std::vector<std::string> pnames;
      for (const auto &pr : stylePresets())
        pnames.push_back(pr.name);
      playState.game->setGraphicsPresets(pnames);
      playState.game->setEnvState(doc.env, doc.azimuth, doc.elevation,
                                  doc.strength, doc.exposure, doc.shadows);
      playState.game->bakeProbeVolume();
      playState.game->setEnvironmentCallback([this](const GameSettings &s) {
        if (playState.sceneSwitched) {
          applyEnvSettings(s, playState.sceneEnv, playState.sceneExposure,
                           playState.sceneShadows);
        } else {
          playState.sceneEnv = doc.env;
          playState.sceneExposure = doc.exposure;
          playState.sceneShadows = doc.shadows;
          playState.sceneAzimuth = doc.azimuth;
          playState.sceneElevation = doc.elevation;
          playState.sceneStrength = doc.strength;
          playState.sceneRuntimeGrid = doc.runtimeGrid;
          applyEnvSettings(s, playState.sceneEnv, playState.sceneExposure,
                           playState.sceneShadows);
          playState.sceneSwitched = true;
        }
        playState.game->setEnvState(playState.sceneEnv, playState.sceneAzimuth,
                                    playState.sceneElevation,
                                    playState.sceneStrength,
                                    playState.sceneExposure,
                                    playState.sceneShadows);
      });
      playState.game->setFullEnvironmentCallback([this](const EnvState &st) {
        if (!playState.sceneSwitched) {
          playState.sceneRuntimeGrid = doc.runtimeGrid;
          playState.sceneSwitched = true;
        }
        playState.sceneEnv = st.env;
        playState.sceneAzimuth = st.azimuth;
        playState.sceneElevation = st.elevation;
        playState.sceneStrength = st.strength;
        playState.sceneExposure = st.exposure;
        playState.sceneShadows = st.shadows;
      });
    } catch (const std::exception &e) {
      notify(e.what(), true);
      prefs.showConsole = true;
      return;
    }
  } else {
    glfwSetInputMode(win, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    if (gameFullscreen) {
      setGameFullscreen(false);
      viewport.wasPlaying = true; // Select Scene when stopping from fullscreen.
    }
    playState.uiRenderer.clear(engine);
    playState.game.reset();
    engine.clearProbeVolume();
    for (auto mesh : playState.sceneMeshes)
      engine.release(mesh);
    playState.sceneMeshes.clear();
    playState.sceneSwitched = false;
    engine.setVsync(playState.editVsync);
    prefs.fpsLimit = playState.editFpsLimit;
  }
  playState.active = active;
  playState.paused = playState.singleFrame = false;
  playState.input = Input{};
  message(active ? "Play: Jolt + Lua" : "Stop: режим редактирования");
}

void Editor::command(std::string line) {
  std::istringstream in(line);
  std::string op;
  if (!(in >> op) || op.starts_with("#"))
    return;
  message("> " + line);
  auto vec = [&]() {
    glm::vec3 v;
    if (!(in >> v.x >> v.y >> v.z))
      throw std::runtime_error("Expected x y z");
    return v;
  };
  auto dvec = [&]() {
    glm::dvec3 v;
    if (!(in >> v.x >> v.y >> v.z))
      throw std::runtime_error("Expected x y z");
    return v;
  };
  auto number = [&]() {
    float v;
    if (!(in >> v))
      throw std::runtime_error("Expected a number");
    return v;
  };
  try {
    if (op == "help") {
      message("body none/static/dynamic/character | box x y z | lua путь | "
              "build путь | pause | step");
      message("new имя | light имя | import \"путь.glb\" | list | select N | "
              "delete | clear");
      message("move x y z | rotate x y z | scale n | spin °/с | camera x y z | "
              "home");
      message("name имя | enabled 0/1 | lamp r g b мощность радиус | view yaw "
              "pitch fov");
      message("grid 0/1 | shadows 0/1 | sun азимут высота сила | exposure n | "
              "play | stop | undo | redo");
    } else if (op == "play" || op == "stop")
      play(op == "play");
    else if (op == "pause" && playState.active)
      playState.paused = !playState.paused;
    else if (op == "step" && playState.active) {
      playState.paused = true;
      playState.singleFrame = true;
    } else if (op == "build" && !playState.active) {
      std::string file;
      if (!(in >> std::quoted(file, '"', '|')))
        throw std::runtime_error("Expected output directory");
      build(fs::u8path(file));
    } else if (op == "home")
      home();
    else if (op == "grid")
      prefs.showGrid = number() != 0;
    else if (op == "undo")
      performUndo();
    else if (op == "redo")
      performRedo();
    else if (op == "view") {
      auto v = vec();
      doc.yaw = v.x;
      doc.pitch = std::clamp(v.y, -89.f, 89.f);
      doc.camera.rotation = orientation(doc.yaw, doc.pitch);
      doc.camera.verticalFov = std::clamp(v.z, 30.f, 110.f);
    } else if (op == "camera")
      doc.camera.position = dvec();
    else if (op == "list") {
      for (size_t i = 0; i < doc.objects.size(); i++)
        message(std::to_string(i) + "  " + doc.objects[i].name);
    } else if (op == "select") {
      int i;
      if (!(in >> i) || i < 0 || i >= int(doc.objects.size()))
        throw std::runtime_error("Invalid object ID");
      selectObject(i);
    } else if (playState.active)
      message("Сначала нажмите Stop.");
    else if (op == "shadows") {
      doc.shadows = number() != 0;
      markDirty();
    } else if (op == "sun") {
      auto v = vec();
      doc.azimuth = v.x;
      doc.elevation = v.y;
      doc.strength = std::max(0.f, v.z);
      markDirty();
    } else if (op == "exposure") {
      doc.exposure = std::clamp(number(), .01f, 20.f);
      markDirty();
    } else if (op == "preset") {
      std::string name;
      if (!(in >> std::quoted(name, '"', '|')))
        std::getline(in >> std::ws, name);
      if (findStylePreset(name)) {
        applyPreset(name);
        markDirty();
        message("Пресет: " + name);
      } else {
        bool found = false;
        for (auto &f : userPresets())
          if (utf(f.stem()) == name) {
            applyPreset(name);
            markDirty();
            message("Пресет: " + name);
            found = true;
            break;
          }
        if (!found)
          throw std::runtime_error("Unknown preset: " + name);
      }
    } else if (op == "import") {
      std::string path;
      if (!(in >> std::quoted(path, '"', '|')))
        throw std::runtime_error("Expected a path");
      import(fs::u8path(path));
    } else if (op == "new" || op == "light") {
      Object o;
      std::getline(in >> std::ws, o.name);
      o.light = (op == "light");
      if (o.name.empty())
        o.name = o.light ? "Свет" : "Объект";
      if (o.light)
        o.pos.y = 3;
      createObject(std::move(o));
    } else if (op == "delete")
      remove();
    else if (selection.primary < 0)
      message("Выберите объект. Список команд: help");
    else {
      int idx = selection.primary;
      auto &o = doc.objects[idx];
      Object before = o;
      if (op == "body") {
        std::string kind;
        in >> kind;
        if (kind == "none") o.body = Body::None;
        else if (kind == "static") o.body = Body::Static;
        else if (kind == "dynamic") o.body = Body::Dynamic;
        else if (kind == "character") o.body = Body::Character;
        else throw std::runtime_error("Unknown body type");
      } else if (op == "box")
        o.size = glm::max(vec(), glm::vec3(.01f));
      else if (op == "lua") {
        std::string file;
        if (!(in >> std::quoted(file, '"', '|')))
          throw std::runtime_error("Expected .lua file");
        o.script =
            file == "none" ? fs::path{} : fs::absolute(assets.root / fs::u8path(file));
      } else if (op == "name") {
        std::getline(in >> std::ws, o.name);
      } else if (op == "enabled")
        o.enabled = number() != 0;
      else if (op == "lamp") {
        auto c = vec();
        float p = number(), r = number();
        o.color = c;
        o.power = std::max(0.f, p);
        o.radius = std::max(.01f, r);
        o.light = true;
      } else if (op == "move")
        o.pos = dvec();
      else if (op == "rotate")
        o.angles = vec();
      else if (op == "scale") {
        float x = number();
        float y = x, z = x;
        if (in >> y) {
          if (!(in >> z))
            z = y;
        }
        o.scale = glm::max(glm::vec3(x, y, z), glm::vec3(.001f));
      }
      else if (op == "spin")
        o.spin = number();
      else {
        message("Неизвестная команда. Введите help.");
        return;
      }
      undo.recordModify(before, o, idx, "CLI: " + op, "", glfwGetTime());
      markDirty();
    }
  } catch (const std::exception &e) {
    message(std::string("Ошибка: ") + e.what());
  }
}

} // namespace fr
