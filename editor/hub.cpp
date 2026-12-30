#include "editor.hpp"
#include <fstream>
#include <windows.h>
namespace fr {
namespace ui = ImGui;
void Editor::remember() {
  root = current.parent_path() / "Assets";
  fs::create_directories(root);
  refresh();
  std::erase(recent, current);
  recent.insert(recent.begin(), current);
  if (recent.size() > 12)
    recent.resize(12);
  std::ofstream out(homeDir / "Projects" / "recent.txt");
  for (auto &file : recent)
    out << utf(file) << "\n";
  glfwSetWindowTitle(win,
                     ("FarReach 0.6   /   " + utf(current.stem())).c_str());
  nextSave = glfwGetTime() + settings.autosave;
}
void Editor::createProject(fs::path folder) {
  if (folder.empty() || folder.filename().empty() || fs::exists(folder))
    throw std::runtime_error("Choose a new project folder");
  fs::create_directories(folder / "Assets");
  fs::create_directories(folder / "Builds");
  Project p;
  p.title = utf(folder.filename());
  p.pitch = -8;
  p.azimuth = -177;
  p.elevation = 14;
  p.camera.position = {4.32, 4, 6.92};
  auto file = folder / folder.filename();
  file += ".frproj";
  writeProject(file, p);
  openProject(file, true);
}
void Editor::persist(fs::path path, bool backup) {
  auto p = snapshot();
  if (backup) {
    auto original = path;
    path += ".autosave";
    writeProject(path, p);
    if (fs::exists(original) &&
        fs::file_size(original) == fs::file_size(path)) {
      std::ifstream a(original, std::ios::binary), b(path, std::ios::binary);
      if (std::equal(std::istreambuf_iterator<char>(a), {},
                     std::istreambuf_iterator<char>(b)))
        fs::last_write_time(path, fs::last_write_time(original));
    }
    return;
  }
  auto folder = fs::absolute(path).parent_path();
  std::map<fs::path, fs::path> copies;
  auto local = [&](fs::path &asset) {
    if (asset.empty())
      return;
    auto &dest = copies[asset];
    if (dest.empty())
      dest = localAsset(folder, asset);
    asset = dest;
  };
  for (auto &o : p.objects) {
    local(o.source);
    local(o.script);
  }
  writeProject(path, p);
  auto recovery = path;
  recovery += ".autosave";
  if (fs::exists(recovery))
    fs::last_write_time(recovery, fs::last_write_time(path));
  objects = std::move(p.objects);
  current = fs::absolute(path);
  remember();
}
void Editor::autosave() {
  if (current.empty() || playing || !queue.empty() || settings.autosave <= 0 ||
      glfwGetTime() < nextSave)
    return;
  nextSave = glfwGetTime() + settings.autosave;
  try {
    persist(current, true);
  } catch (const std::exception &e) {
    message(e.what());
  }
}
void Editor::hub() {
  if (openHub) {
    ui::OpenPopup("FarReach Hub");
    openHub = false;
  }
  ui::SetNextWindowSize({580, 550}, ImGuiCond_Appearing);
  bool opened = true;
  if (!ui::BeginPopupModal("FarReach Hub", &opened,
                           ImGuiWindowFlags_NoCollapse))
    return;
  ui::BeginDisabled(playing || !queue.empty());
  title("Проекты");
  static char name[100]{};
  ui::SetNextItemWidth(290);
  ui::InputTextWithHint("##project", "Имя новой игры", name, sizeof(name));
  ui::SameLine();
  try {
    if (ui::Button("Создать")) {
      auto folder = fs::u8path(name);
      if (!name[0] || folder.has_parent_path() || folder == "." ||
          folder == "..")
        throw std::runtime_error("Введите имя папки проекта");
      if (objects.empty() ||
          MessageBoxW(nullptr, L"Сменить проект без сохранения?", L"FarReach",
                      MB_YESNO) == IDYES) {
        createProject(homeDir / "Projects" / folder);
        name[0] = 0;
        ui::CloseCurrentPopup();
      }
    }
    ui::SameLine();
    if (ui::Button("Открыть...")) {
      browse();
      ui::CloseCurrentPopup();
    }
    ui::TextDisabled("Недавние");
    ui::BeginChild("history", {0, 105}, ImGuiChildFlags_Borders);
    fs::path chosen;
    for (auto &file : recent)
      if (ui::Selectable(utf(file).c_str()))
        chosen = file;
    ui::EndChild();
    if (!chosen.empty()) {
      openProject(chosen);
      ui::CloseCurrentPopup();
    }
    ui::Separator();
    title("Настройки игры");
    char text[160]{};
    snprintf(text, sizeof(text), "%s", settings.title.c_str());
    if (ui::InputText("Заголовок", text, sizeof(text)))
      settings.title = text;
    int size[] = {settings.width, settings.height};
    if (ui::InputInt2("Окно", size)) {
      settings.width = std::clamp(size[0], 640, 7680);
      settings.height = std::clamp(size[1], 360, 4320);
    }
    ui::Checkbox("Вертикальная синхронизация в игре", &settings.vsync);
    if (ui::SliderInt("Автокопия, сек.", &settings.autosave, 0, 600))
      nextSave = glfwGetTime() + settings.autosave;
    if (ui::Button("Сохранить проект"))
      save();
    ui::SameLine();
    if (bridge.empty()) {
      if (ui::Button("Подключить MCP"))
        connectBridge();
    } else
      ui::TextColored({.32, .9, .76, 1}, "MCP  /  PID %lu",
                      GetCurrentProcessId());
    ui::Separator();
    ui::TextWrapped("%s", status.c_str());
  } catch (const std::exception &e) {
    message(e.what());
  }
  ui::EndDisabled();
  if (playing)
    ui::TextDisabled("Для изменения проекта остановите Play.");
  ui::EndPopup();
}
void Editor::editMetadata(Object &o) {
  char tag[100]{};
  snprintf(tag, sizeof(tag), "%s", o.tag.c_str());
  ui::SetNextItemWidth(-42);
  if (ui::InputText("Тег", tag, sizeof(tag)))
    o.tag = tag;
  if (o.body == Body::Static || o.body == Body::Dynamic)
    ui::Checkbox("Триггер", &o.trigger);
  if (o.script.empty())
    return;
  if (ui::TreeNode("Параметры Lua")) {
    for (auto it = o.parameters.begin(); it != o.parameters.end();) {
      ui::PushID(it->first.c_str());
      ui::TextUnformatted(it->first.c_str());
      ui::SetNextItemWidth(140);
      ui::InputDouble("##number", &it->second, 0, 0, "%.4f");
      ui::SameLine();
      bool erase = ui::SmallButton("X");
      ui::PopID();
      if (erase)
        it = o.parameters.erase(it);
      else
        ++it;
    }
    static char key[64]{};
    ui::SetNextItemWidth(150);
    ui::InputTextWithHint("##param", "Имя параметра", key, sizeof(key));
    ui::SameLine();
    if (ui::Button("+") && key[0]) {
      o.parameters.try_emplace(key, 0);
      key[0] = 0;
    }
    ui::TreePop();
  }
}
} // namespace fr
