#include "editor.hpp"
#include "ui/Widgets.hpp"
#include <fstream>
#include <windows.h>

namespace fr {
namespace ui = ImGui;

void Editor::remember() {
  assets.root = current.parent_path() / "Assets";
  fs::create_directories(assets.root);
  refresh();
  std::erase(recent, current);
  recent.insert(recent.begin(), current);
  if (recent.size() > 12)
    recent.resize(12);
  std::ofstream out(homeDir / "Projects" / "recent.txt");
  for (auto &file : recent)
    out << utf(file) << "\n";
  updateWindowTitle();
  int interval = prefs.autosaveInterval > 0 ? prefs.autosaveInterval : doc.autosave;
  nextSave = glfwGetTime() + interval;
}

void Editor::createProject(fs::path folder) {
  if (folder.empty() || folder.filename().empty() || fs::exists(folder))
    throw std::runtime_error("Choose a new project folder");
  ensureProjectLayout(folder);
  Project p;
  p.title = utf(folder.filename());
  p.pitch = -8;
  p.azimuth = -177;
  p.elevation = 14;
  p.camera.position = {4.32, 4, 6.92};
  auto file = folder / folder.filename();
  file += ".frproj";
  writeProject(file, p);
  openProject(file, true, false);
}

void Editor::persist(fs::path path, bool backup) {
  if (backup) {
    auto original = path;
    path = projectAutosavePath(original);
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    writeProject(path, doc);
    if (fs::exists(original, ec) &&
        fs::file_size(original, ec) == fs::file_size(path, ec)) {
      std::ifstream a(original, std::ios::binary), b(path, std::ios::binary);
      if (std::equal(std::istreambuf_iterator<char>(a), {},
                     std::istreambuf_iterator<char>(b)))
        fs::last_write_time(path, fs::last_write_time(original, ec), ec);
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
  for (auto &o : doc.objects) {
    local(o.source);
    local(o.script);
  }
  writeProject(path, doc);
  std::error_code ec;
  fs::remove(projectAutosavePath(path), ec);
  ec.clear();
  fs::remove(legacyProjectAutosavePath(path), ec);
  current = fs::absolute(path);
  dirty = false;
  remember();
}

void Editor::autosave() {
  int interval = prefs.autosaveInterval;
  if (current.empty() || playState.active || isBusyLoading() ||
      interval <= 0 || !dirty || glfwGetTime() < nextSave)
    return;
  nextSave = glfwGetTime() + interval;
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
  ui::SetNextWindowSize({600, 540}, ImGuiCond_Appearing);
  bool opened = true;
  if (!ui::BeginPopupModal("FarReach Hub", &opened,
                           ImGuiWindowFlags_NoCollapse))
    return;
  ui::BeginDisabled(playState.active || isBusyLoading());
  sectionHeader("Проекты", palette, fonts);
  ui::Spacing();
  static char name[100]{};
  ui::SetNextItemWidth(300);
  ui::InputTextWithHint("##project", "Имя новой игры", name, sizeof(name));
  ui::SameLine();
  try {
    if (ui::Button("Создать")) {
      auto folder = fs::u8path(name);
      if (!name[0] || folder.has_parent_path() || folder == "." ||
          folder == "..")
        throw std::runtime_error("Введите имя папки проекта");
      if (!dirty ||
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
    ui::Spacing();
    ui::TextColored(palette.textMuted, "Недавние проекты");
    ui::BeginChild("history", {0, 130}, ImGuiChildFlags_Borders);
    fs::path chosen;
    for (auto &file : recent) {
      if (ui::Selectable(utf(file).c_str(), file == current))
        chosen = file;
    }
    ui::EndChild();
    if (!chosen.empty()) {
      openProject(chosen);
      ui::CloseCurrentPopup();
    }
    ui::Spacing();
    ui::Separator();
    ui::Spacing();
    sectionHeader("Настройки игры", palette, fonts);
    ui::Spacing();
    char text[160]{};
    snprintf(text, sizeof(text), "%s", doc.title.c_str());
    if (ui::InputText("Заголовок", text, sizeof(text))) {
      doc.title = text;
      markDirty();
    }
    int size[] = {doc.width, doc.height};
    if (ui::InputInt2("Окно", size)) {
      doc.width = std::clamp(size[0], 640, 7680);
      doc.height = std::clamp(size[1], 360, 4320);
      markDirty();
    }
    if (ui::Checkbox("Вертикальная синхронизация в игре", &doc.vsync))
      markDirty();
    if (ui::SliderInt("Автокопия проекта, сек.", &doc.autosave, 0, 600)) {
      nextSave = glfwGetTime() + doc.autosave;
      markDirty();
    }
    ui::Spacing();
    if (ui::Button("Сохранить проект"))
      save();
    ui::SameLine();
    if (bridge.empty()) {
      if (ui::Button("Подключить MCP"))
        connectBridge();
    } else
      ui::TextColored(palette.accent, "MCP подключён  /  PID %lu",
                      GetCurrentProcessId());
    ui::Separator();
    ui::TextWrapped("%s", status.c_str());
  } catch (const std::exception &e) {
    message(e.what());
  }
  ui::EndDisabled();
  if (playState.active)
    ui::TextDisabled("Для изменения проекта остановите Play.");
  ui::EndPopup();
}

} // namespace fr
