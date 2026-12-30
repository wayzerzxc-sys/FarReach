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
void value(const char *label, float &v, float lo, float hi) {
  ui::SetNextItemWidth(86);
  ui::DragFloat(label, &v, .025f, lo, hi, "%.2f", ImGuiSliderFlags_AlwaysClamp);
}
} // namespace
Project Editor::snapshot() const {
  Project p = settings;
  p.objects = objects;
  p.camera = camera;
  p.yaw = yaw;
  p.pitch = pitch;
  p.azimuth = azimuth;
  p.elevation = elevation;
  p.strength = strength;
  p.exposure = lighting.exposure;
  p.shadows = shadows;
  p.runtimeGrid = runtimeGrid;
  p.preset = presetName;
  p.env = env;
  return p;
}
void Editor::save() {
  auto path = !current.empty()
                  ? current
                  : choose(win, L"Сохранить проект",
                           L"FarReach Project\0*.frproj\0\0", L"frproj", true);
  if (path.empty())
    return;
  try {
    persist(path);
    message("Сохранено: " + utf(path));
  } catch (const std::exception &e) {
    message(e.what());
  }
  assetsTab = false;
}
void Editor::openProject(fs::path path, bool replace) {
  path = fs::absolute(path);
  if (playing)
    return;
  if (!queue.empty()) {
    message("Дождитесь загрузки.");
    return;
  }
  if (!replace && !objects.empty() &&
      MessageBoxW(
          glfwGetWin32Window(win),
          L"Заменить текущие объекты? Несохранённые изменения пропадут.",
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
        for (auto &part : loadGltf(o.source))
          o.meshes.push_back(engine.upload(part));
  } catch (const std::exception &e) {
    for (auto &o : p.objects)
      for (auto mesh : o.meshes)
        engine.release(mesh);
    if (replace)
      throw;
    message(e.what());
    assetsTab = false;
    return;
  }
  for (auto &o : objects)
    for (auto mesh : o.meshes)
      engine.release(mesh);
  objects = std::move(p.objects);
  selected = -1;
  settings = p;
  settings.objects.clear();
  current = path;
  remember();
  yaw = p.yaw;
  pitch = p.pitch;
  camera = p.camera;
  azimuth = p.azimuth;
  elevation = p.elevation;
  strength = p.strength;
  lighting.exposure = p.exposure;
  shadows = p.shadows;
  runtimeGrid = p.runtimeGrid;
  presetName = p.preset;
  env = p.env;
  message("Открыт проект: " + utf(path));
}
void Editor::build(fs::path path) {
  if (path.empty())
    path = choose(win, L"Build Windows x64 — укажите имя новой папки",
                  L"Папка сборки\0*.*\0\0", nullptr, true);
  if (path.empty())
    return;
  assetsTab = false;
  try {
    auto exe = homeDir / "bin" / "FarReachPlayer.exe";
    exportGame(exe, fs::absolute(path), snapshot());
    message("Build OK: " + utf(fs::absolute(path) / "Game.exe"));
  } catch (const std::exception &e) {
    message(std::string("Build: ") + e.what());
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
      message("Выберите новое имя скрипта.");
      assetsTab = false;
      return;
    }
    std::ofstream out(path);
    out << "function start()\n    entity.log('Start')\nend\n\nfunction "
           "update(dt)\nend\n\nfunction fixed_update(dt)\nend\n\nfunction "
           "on_reload()\nend\n";
    out.close();
    if (!out) {
      message("Cannot create script");
      return;
    }
  }
  o.script = path;
}
void Editor::components(Object &o) {
  ui::PushID(selected);
  editMetadata(o);
  if (ui::Button("+ Добавить компонент", {-1, 29}))
    ui::OpenPopup("add");
  if (ui::BeginPopup("add")) {
    if (ui::MenuItem("Box Collider"))
      o.body = Body::Static;
    if (ui::MenuItem("Rigidbody + Box"))
      o.body = Body::Dynamic;
    if (ui::MenuItem("Character Controller"))
      o.body = Body::Character;
    if (ui::MenuItem("Point Light"))
      o.light = true;
    if (ui::MenuItem("Lua Script..."))
      pickScript(o, false);
    if (ui::MenuItem("Новый Lua Script..."))
      pickScript(o, true);
    ui::EndPopup();
  }
  if (o.body != Body::None) {
    int kind = int(o.body);
    ui::SetNextItemWidth(-1);
    if (ui::Combo("##body", &kind,
                  "Без физики\0Box Collider\0Rigidbody + Box\0Character "
                  "Controller\0"))
      o.body = Body(kind);
    if (o.body == Body::Character) {
      value("Радиус", o.width, .05f, 5);
      o.height = std::max(o.height, 2 * o.width + .01f);
      value("Высота", o.height, 2 * o.width + .01f, 20);
      value("Скорость", o.speed, 0, 50);
      value("Прыжок", o.jump, 0, 30);
      bool fps = o.follow == 0;
      if (ui::Checkbox("От первого лица", &fps))
        o.follow = fps ? 0.f : 4.f;
      if (!fps)
        value("Камера", o.follow, .1f, 20);
    } else if (o.body != Body::None) {
      ui::TextDisabled("Размер XYZ");
      ui::SetNextItemWidth(-1);
      ui::DragFloat3("##size", &o.size.x, .025f, .01f, 10000, "%.2f",
                     ImGuiSliderFlags_AlwaysClamp);
      ui::TextDisabled("Центр XYZ");
      ui::SetNextItemWidth(-1);
      ui::DragFloat3("##offset", &o.offset.x, .025f, 0, 0, "%.2f");
      if (o.body == Body::Dynamic)
        value("Масса, кг", o.mass, .01f, 100000);
    }
  }
  if (!o.script.empty()) {
    title("Lua   /   Hot Reload");
    ui::TextWrapped("%s", utf(o.script.filename()).c_str());
    if (ui::Button("Заменить"))
      pickScript(o, false);
    ui::SameLine();
    if (ui::Button("Снять"))
      o.script.clear();
  }
  ui::PopID();
}
void Editor::updateGame() {
  auto &io = ui::GetIO();
  bool over = io.MousePos.x >= left &&
              io.MousePos.x < io.DisplaySize.x - right &&
              io.MousePos.y >= top && io.MousePos.y < io.DisplaySize.y - bottom;
  bool active =
      !io.WantTextInput &&
      (over || glfwGetInputMode(win, GLFW_CURSOR) == GLFW_CURSOR_DISABLED);
  auto a = inputSystem.poll(engine, io.DeltaTime, active && !paused,
                            game->firstPerson());
  if (!paused || singleFrame) {
    try {
      game->tick(paused ? 1.f / 60 : io.DeltaTime, a);
      camera = game->camera();
    } catch (const std::exception &e) {
      message(e.what());
      assetsTab = false;
      play(false);
    }
    singleFrame = false;
  }
}
} // namespace fr
