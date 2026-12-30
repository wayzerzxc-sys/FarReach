#include "editor.hpp"

#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <fstream>
#include <iomanip>
#include <sstream>
namespace fr {
void Editor::message(std::string text) {
  status = text;
  log.push_back(std::move(text));
  if (log.size() > 120)
    log.pop_front();
  if (!log.empty())
    std::printf("%s\n", log.back().c_str());
}
void Editor::refresh() {
  if (assets.root.empty()) {
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr, path, 32768);
    assets.root = fs::path(path).parent_path().parent_path() / "assets";
  }
  assets.files.clear();
  std::error_code ec;
  for (auto &entry : fs::recursive_directory_iterator(
           assets.root, fs::directory_options::skip_permission_denied, ec)) {
    auto ext = utf(entry.path().extension());
    if (ext == ".gltf" || ext == ".glb" || ext == ".GLB" || ext == ".GLTF" ||
        ext == ".lua")
      assets.files.push_back(entry.path());
  }
  std::sort(assets.files.begin(), assets.files.end());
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
void Editor::import(fs::path path) {
  if (playState.active) {
    message("Остановите Play перед импортом.");
    return;
  }
  if (path.extension() == ".frproj") {
    openProject(path);
    return;
  }
  if (path.extension() == ".lua") {
    if (selected >= 0)
      doc.objects[selected].script = fs::absolute(path);
    else
      message("Сначала выберите объект.");
    return;
  }
  if (path.extension() == ".frcmd") {
    script(path);
    return;
  }
  if (path.is_relative())
    path = assets.root / path;
  if (auto cached = engine.tryAcquireAsset(path); !cached.empty()) {
    Object o;
    o.source = fs::absolute(path);
    o.name = utf(path.stem());
    o.meshes = std::move(cached);
    createObject(std::move(o));
    if (std::find(assets.files.begin(), assets.files.end(), path) ==
        assets.files.end())
      assets.files.push_back(path);
    message("Кэш: " + doc.objects.back().name);
    return;
  }
  assets.queue.push_back({jobs.submit([path] { return loadGltf(path); }), path});
  message("Импорт: " + utf(path.filename()));
}
void Editor::consume() {
  while (!assets.queue.empty() && assets.queue.front().data.wait_for(std::chrono::seconds(
                               0)) == std::future_status::ready) {
    auto &task = assets.queue.front();
    Object o;
    try {
      auto parts = task.data.get();
      if (parts.empty())
        throw std::runtime_error("No meshes");
      o.source = fs::absolute(task.path);
      o.name = utf(task.path.stem());
      o.meshes = engine.uploadAsset(o.source, parts);
      createObject(std::move(o));
      if (std::find(assets.files.begin(), assets.files.end(), task.path) == assets.files.end())
        assets.files.push_back(task.path);
      message("Готово: " + doc.objects.back().name);
    } catch (const std::exception &e) {
      for (auto id : o.meshes)
        engine.release(id);
      message(std::string("Ошибка: ") + e.what());
      assetsTab = false;
    }
    assets.queue.pop_front();
  }
}
void Editor::script(fs::path path) {
  std::ifstream file(path);
  if (!file) {
    message("Cannot read script");
    assetsTab = false;
    return;
  }
  for (std::string line; std::getline(file, line);) {
    if (line.starts_with("\xEF\xBB\xBF"))
      line.erase(0, 3);
    commands.push_back(std::move(line));
  }
}
int Editor::createObject(Object o) {
  if (playState.active)
    throw std::runtime_error("Stop Play before creating objects");
  doc.objects.push_back(std::move(o));
  selected = int(doc.objects.size()) - 1;
  return selected;
}
bool Editor::deleteObject(int id) {
  if (playState.active || id < 0 || id >= int(doc.objects.size()))
    return false;
  for (auto mesh : doc.objects[id].meshes)
    engine.release(mesh);
  doc.objects.erase(doc.objects.begin() + id);
  if (selected == id)
    selected = -1;
  else if (selected > id)
    --selected;
  return true;
}
void Editor::selectObject(int id) {
  selected = (id >= 0 && id < int(doc.objects.size())) ? id : -1;
}
void Editor::remove() { deleteObject(selected); }
void Editor::play(bool active) {
  if (active && !assets.queue.empty()) {
    message("Дождитесь загрузки модели.");
    return;
  }
  if (active == playState.active)
    return;
  if (active) {
    doc.camera.rotation = orientation(doc.yaw, doc.pitch);
    playState.editCamera = doc.camera;
    playState.editVsync = engine.vsync();
    playState.editFpsLimit = fpsLimit;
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
          playState.storage, true, playState.projectDir);
      playState.game->setSettingsVideoModes(engine.videoModes());
      std::vector<std::string> pnames;
      for (const auto &pr : stylePresets())
        pnames.push_back(pr.name);
      playState.game->setGraphicsPresets(pnames);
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
      });
    } catch (const std::exception &e) {
      message(e.what());
      assetsTab = false;
      return;
    }
  } else {
    glfwSetInputMode(win, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    playState.uiRenderer.clear(engine);
    playState.game.reset();
    for (auto mesh : playState.sceneMeshes)
      engine.release(mesh);
    playState.sceneMeshes.clear();
    playState.sceneSwitched = false;
    engine.setVsync(playState.editVsync);
    fpsLimit = playState.editFpsLimit;
    doc.camera = playState.editCamera;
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
              "delete");
      message("move x y z | rotate x y z | scale n | spin °/с | camera x y z | "
              "home");
      message("name имя | enabled 0/1 | lamp r g b мощность радиус | view yaw "
              "pitch fov");
      message("grid 0/1 | shadows 0/1 | sun азимут высота сила | exposure n | "
              "play | stop");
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
      grid = number() != 0;
    else if (op == "view") {
      auto v = vec();
      doc.yaw = v.x;
      doc.pitch = std::clamp(v.y, -89.f, 89.f);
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
    else if (op == "shadows")
      doc.shadows = number() != 0;
    else if (op == "sun") {
      auto v = vec();
      doc.azimuth = v.x;
      doc.elevation = v.y;
      doc.strength = std::max(0.f, v.z);
    } else if (op == "exposure")
      doc.exposure = std::clamp(number(), .01f, 20.f);
    else if (op == "preset") {
      std::string name;
      if (!(in >> std::quoted(name, '"', '|'))) {
        std::getline(in >> std::ws, name);
      }
      if (findStylePreset(name)) {
        applyPreset(name);
        message("Пресет: " + name);
      } else {
        bool found = false;
        for (auto &f : userPresets())
          if (utf(f.stem()) == name) {
            applyPreset(name);
            message("Пресет: " + name);
            found = true;
            break;
          }
        if (!found) {
          std::string names;
          for (auto &pr : stylePresets())
            names += (names.empty() ? "" : ", ") + std::string(pr.name);
          throw std::runtime_error("Unknown preset. Available: " + names);
        }
      }
    } else if (op == "import") {
      std::string path;
      if (!(in >> std::quoted(path, '"', '|')))
        throw std::runtime_error("Expected a path");
      import(fs::u8path(path));
    } else if (op == "new" || op == "light") {
      Object o;
      std::getline(in >> std::ws, o.name);
      o.light = op == "light";
      if (o.name.empty())
        o.name = o.light ? "Свет" : "Объект";
      if (o.light)
        o.pos.y = 3;
      createObject(std::move(o));
    } else if (op == "delete")
      remove();
    else if (selected < 0)
      message("Выберите объект. Список команд: help");
    else {
      auto &o = doc.objects[selected];
      if (op == "body") {
        std::string kind;
        in >> kind;
        if (kind == "none")
          o.body = Body::None;
        else if (kind == "static")
          o.body = Body::Static;
        else if (kind == "dynamic")
          o.body = Body::Dynamic;
        else if (kind == "character")
          o.body = Body::Character;
        else
          throw std::runtime_error("Unknown body type");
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
      else if (op == "scale")
        o.scale = std::max(.001f, number());
      else if (op == "spin")
        o.spin = number();
      else
        message("Неизвестная команда. Введите help.");
    }
  } catch (const std::exception &e) {
    message(std::string("Ошибка: ") + e.what());
  }
}
} // namespace fr
