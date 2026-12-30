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
  if (root.empty()) {
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr, path, 32768);
    root = fs::path(path).parent_path().parent_path() / "assets";
  }
  files.clear();
  std::error_code ec;
  for (auto &entry : fs::recursive_directory_iterator(
           root, fs::directory_options::skip_permission_denied, ec)) {
    auto ext = utf(entry.path().extension());
    if (ext == ".gltf" || ext == ".glb" || ext == ".GLB" || ext == ".GLTF" ||
        ext == ".lua")
      files.push_back(entry.path());
  }
  std::sort(files.begin(), files.end());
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
  dialog.lpstrInitialDir = root.c_str();
  dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
  if (GetOpenFileNameW(&dialog))
    import(path);
}
void Editor::import(fs::path path) {
  if (playing) {
    message("Остановите Play перед импортом.");
    return;
  }
  if (path.extension() == ".frproj") {
    openProject(path);
    return;
  }
  if (path.extension() == ".lua") {
    if (selected >= 0)
      objects[selected].script = fs::absolute(path);
    else
      message("Сначала выберите объект.");
    return;
  }
  if (path.extension() == ".frcmd") {
    script(path);
    return;
  }
  if (path.is_relative())
    path = root / path;
  if (auto cached = engine.tryAcquireAsset(path); !cached.empty()) {
    Object o;
    o.source = fs::absolute(path);
    o.name = utf(path.stem());
    o.meshes = std::move(cached);
    objects.push_back(std::move(o));
    selected = int(objects.size()) - 1;
    if (std::find(files.begin(), files.end(), path) == files.end())
      files.push_back(path);
    message("Кэш: " + objects.back().name);
    return;
  }
  queue.push_back({jobs.submit([path] { return loadGltf(path); }), path});
  message("Импорт: " + utf(path.filename()));
}
void Editor::consume() {
  while (!queue.empty() && queue.front().data.wait_for(std::chrono::seconds(
                               0)) == std::future_status::ready) {
    auto &task = queue.front();
    Object o;
    try {
      auto parts = task.data.get();
      require(!parts.empty(), "No meshes");
      o.source = fs::absolute(task.path);
      o.name = utf(task.path.stem());
      o.meshes = engine.uploadAsset(o.source, parts);
      objects.push_back(std::move(o));
      selected = int(objects.size()) - 1;
      if (std::find(files.begin(), files.end(), task.path) == files.end())
        files.push_back(task.path);
      message("Готово: " + objects.back().name);
    } catch (const std::exception &e) {
      for (auto id : o.meshes)
        engine.release(id);
      message(std::string("Ошибка: ") + e.what());
      assetsTab = false;
    }
    queue.pop_front();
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
void Editor::remove() {
  if (selected < 0 || playing)
    return;
  for (auto id : objects[selected].meshes)
    engine.release(id);
  objects.erase(objects.begin() + selected);
  selected = -1;
}
void Editor::play(bool active) {
  if (active && !queue.empty()) {
    message("Дождитесь загрузки модели.");
    return;
  }
  if (active == playing)
    return;
  if (active) {
    camera.rotation = orientation(yaw, pitch);
    editCamera = camera;
    if (look) {
      look = false;
      glfwSetInputMode(win, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    }
    try {
      game = std::make_unique<Game>(
          objects, camera, [this](auto s) { message(s); },
          (current.empty() ? homeDir : current.parent_path()) / "Saves" /
              settings.guid);
    } catch (const std::exception &e) {
      message(e.what());
      assetsTab = false;
      return;
    }
  } else {
    glfwSetInputMode(win, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    game.reset();
    camera = editCamera;
  }
  playing = active;
  paused = singleFrame = false;
  inputSystem = Input{};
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
    else if (op == "pause" && playing)
      paused = !paused;
    else if (op == "step" && playing) {
      paused = true;
      singleFrame = true;
    } else if (op == "build" && !playing) {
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
      yaw = v.x;
      pitch = std::clamp(v.y, -89.f, 89.f);
      camera.verticalFov = std::clamp(v.z, 30.f, 110.f);
    } else if (op == "camera")
      camera.position = vec();
    else if (op == "list") {
      for (size_t i = 0; i < objects.size(); i++)
        message(std::to_string(i) + "  " + objects[i].name);
    } else if (op == "select") {
      int i;
      if (!(in >> i) || i < 0 || i >= int(objects.size()))
        throw std::runtime_error("Invalid object ID");
      selected = i;
    } else if (playing)
      message("Сначала нажмите Stop.");
    else if (op == "shadows")
      shadows = number() != 0;
    else if (op == "sun") {
      auto v = vec();
      azimuth = v.x;
      elevation = v.y;
      strength = std::max(0.f, v.z);
    } else if (op == "exposure")
      lighting.exposure = std::clamp(number(), .01f, 20.f);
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
      objects.push_back(std::move(o));
      selected = int(objects.size()) - 1;
    } else if (op == "delete")
      remove();
    else if (selected < 0)
      message("Выберите объект. Список команд: help");
    else {
      auto &o = objects[selected];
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
            file == "none" ? fs::path{} : fs::absolute(root / fs::u8path(file));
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
        o.pos = vec();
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
