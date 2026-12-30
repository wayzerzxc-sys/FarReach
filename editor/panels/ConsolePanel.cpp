#include "ConsolePanel.hpp"
#include "../ui/Dockspace.hpp"
#include "../ui/Icons.hpp"
#include "../ui/Widgets.hpp"
#include <Game.hpp>
#include <algorithm>
#include <cctype>
#include <ctime>
#include <regex>

namespace fr {
namespace ui = ImGui;
namespace {

std::string toLowerAscii(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return char(std::tolower(c)); });
  return s;
}

std::string currentTimestamp() {
  std::time_t t = std::time(nullptr);
  std::tm tm{};
  localtime_s(&tm, &t);
  char buf[16]{};
  snprintf(buf, sizeof(buf), "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
  return buf;
}

LogCategory classifyMessage(const std::string &msg) {
  std::string low = toLowerAscii(msg);
  // Treat routine startup banners ("FarReach 0.6 / GPU / Vulkan 1.3") as Info
  if (low.find("vk_error") != std::string::npos ||
      low.find("validation") != std::string::npos ||
      (low.find("vulkan") != std::string::npos &&
       (low.find("error") != std::string::npos ||
        low.find("warn") != std::string::npos ||
        low.find("failed") != std::string::npos)) ||
      (low.find("vma") != std::string::npos &&
       low.find("error") != std::string::npos))
    return LogCategory::Vulkan;
  if (low.find(".lua") != std::string::npos ||
      low.find("lua") != std::string::npos ||
      low.find("script") != std::string::npos) {
    if (low.find("ошибка") != std::string::npos ||
        low.find("error") != std::string::npos ||
        low.find("traceback") != std::string::npos)
      return LogCategory::Lua;
    return LogCategory::Lua;
  }
  if (low.find("error") != std::string::npos ||
      msg.find("Ошибка") != std::string::npos ||
      low.find("failed") != std::string::npos ||
      low.find("cannot ") != std::string::npos ||
      low.find("invalid ") != std::string::npos ||
      low.find("unknown ") != std::string::npos)
    return LogCategory::Error;
  if (low.find("warn") != std::string::npos ||
      msg.find("Предупрежд") != std::string::npos ||
      msg.find("Остановите") != std::string::npos ||
      msg.find("Дождитесь") != std::string::npos ||
      msg.find("Сначала") != std::string::npos)
    return LogCategory::Warning;
  return LogCategory::Info;
}

void parseLuaLocation(const std::string &msg, const fs::path &projectDir,
                      std::string &outFile, int &outLine) {
  static const std::regex re(R"(([A-Za-z0-9_\\/\.\-:]+\.lua):(\d+))");
  std::smatch m;
  if (std::regex_search(msg, m, re)) {
    fs::path candidate = fs::u8path(m[1].str());
    std::error_code ec;
    if (!candidate.is_absolute() && !projectDir.empty()) {
      if (fs::is_regular_file(projectDir / candidate, ec))
        candidate = projectDir / candidate;
      else if (fs::is_regular_file(projectDir / "Assets" / candidate, ec))
        candidate = projectDir / "Assets" / candidate;
    }
    outFile = utf(candidate);
    outLine = std::max(1, std::atoi(m[2].str().c_str()));
  }
}

static constexpr const char *kCommands[] = {
    "help",   "play",   "stop",   "pause",  "step",   "build",   "home",
    "grid",   "view",   "camera", "list",   "select", "delete",  "new",
    "light",  "import", "move",   "rotate", "scale",  "spin",    "name",
    "enabled","lamp",   "body",   "box",    "lua",    "shadows", "sun",
    "exposure", "preset", "clear",
};

int commandEditCallback(ImGuiInputTextCallbackData *data) {
  auto *state = static_cast<ConsoleState *>(data->UserData);
  if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
    if (state->cmdHistory.empty())
      return 0;
    const int prev = state->historyCursor;
    if (data->EventKey == ImGuiKey_UpArrow) {
      if (state->historyCursor == -1)
        state->historyCursor = int(state->cmdHistory.size()) - 1;
      else if (state->historyCursor > 0)
        --state->historyCursor;
    } else if (data->EventKey == ImGuiKey_DownArrow) {
      if (state->historyCursor != -1) {
        if (++state->historyCursor >= int(state->cmdHistory.size()))
          state->historyCursor = -1;
      }
    }
    if (prev != state->historyCursor) {
      const char *text = state->historyCursor >= 0
                             ? state->cmdHistory[state->historyCursor].c_str()
                             : "";
      data->DeleteChars(0, data->BufTextLen);
      data->InsertChars(0, text);
    }
  } else if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
    std::string prefix(data->Buf, data->CursorPos);
    if (prefix.empty())
      return 0;
    std::vector<const char *> matches;
    for (const char *cmd : kCommands) {
      if (std::string(cmd).starts_with(prefix))
        matches.push_back(cmd);
    }
    if (matches.size() == 1) {
      data->DeleteChars(0, data->CursorPos);
      data->InsertChars(0, matches[0]);
      data->InsertChars(data->CursorPos, " ");
    } else if (matches.size() > 1) {
      std::string common = matches[0];
      for (size_t i = 1; i < matches.size(); ++i) {
        size_t j = 0;
        while (j < common.size() && matches[i][j] && common[j] == matches[i][j])
          ++j;
        common.resize(j);
      }
      if (common.size() > prefix.size()) {
        data->DeleteChars(0, data->CursorPos);
        data->InsertChars(0, common.c_str());
      }
    }
  }
  return 0;
}

bool filterChip(const char *id, Icon icon, int count, bool &enabled,
                const ImVec4 &color, const ThemePalette &pal,
                const EditorFonts &fonts, const char *tip) {
  ui::PushID(id);
  ui::PushStyleColor(ImGuiCol_Button,
                     enabled ? ImVec4{color.x, color.y, color.z, 0.16f}
                             : ImVec4{0, 0, 0, 0});
  ui::PushStyleColor(ImGuiCol_ButtonHovered, pal.bgHover);
  ui::PushStyleColor(ImGuiCol_Border,
                     enabled ? ImVec4{color.x, color.y, color.z, 0.50f}
                             : pal.border);
  char num[24];
  snprintf(num, sizeof(num), "     %d", count);
  if (fonts.monoSmall)
    ui::PushFont(fonts.monoSmall);
  bool clicked = ui::Button(num, {0, 22.f});
  if (fonts.monoSmall)
    ui::PopFont();
  ImVec2 a = ui::GetItemRectMin(), b = ui::GetItemRectMax();
  drawIcon(ui::GetWindowDrawList(), icon, {a.x + 12.f, (a.y + b.y) * 0.5f},
           13.f, toU32(enabled ? color : pal.textDim), 1.35f);
  ui::PopStyleColor(3);
  if (clicked)
    enabled = !enabled;
  showTooltip(tip);
  ui::PopID();
  return clicked;
}

} // namespace

void ConsoleState::add(const std::string &text, const fs::path &projectDir) {
  LogCategory cat = classifyMessage(text);
  if (!entries.empty() && entries.back().text == text &&
      entries.back().category == cat) {
    entries.back().count++;
    entries.back().timestamp = currentTimestamp();
    scrollToBottom = true;
    return;
  }
  LogEntry e;
  e.category = cat;
  e.text = text;
  e.timestamp = currentTimestamp();
  parseLuaLocation(text, projectDir, e.sourceFile, e.sourceLine);
  entries.push_back(std::move(e));
  if (entries.size() > 500)
    entries.pop_front();
  scrollToBottom = true;
}

void ConsoleState::clear() { entries.clear(); }

int ConsoleState::countCategory(LogCategory cat) const {
  int n = 0;
  for (const auto &e : entries)
    if (e.category == cat)
      n += e.count;
  return n;
}

void drawConsolePanel(ConsoleState &state, EditorPrefs &prefs,
                      const ThemePalette &pal, const EditorFonts &fonts,
                      const ConsoleCallbacks &cb, bool *open) {
  if (!open || !*open)
    return;
  ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6.f, 6.f});
  if (!ui::Begin(PanelIds::Console, open)) {
    ui::End();
    ui::PopStyleVar();
    return;
  }

  // Toolbar row
  if (iconButton("clr", Icon::Clear, 22.f, toU32(pal.textMuted), false,
                 "Очистить консоль"))
    state.clear();
  ui::SameLine(0, 4);
  if (iconButton("copyall", Icon::Copy, 22.f, toU32(pal.textMuted), false,
                 "Копировать все сообщения")) {
    std::string all;
    for (const auto &e : state.entries)
      all += "[" + e.timestamp + "] " + e.text + "\n";
    ui::SetClipboardText(all.c_str());
  }
  ui::SameLine(0, 6);
  ui::Checkbox("Автопрокрутка", &prefs.consoleAutoScroll);
  ui::SameLine(0, 6);
  ui::Checkbox("Группировать", &prefs.consoleCollapse);
  ui::SameLine(0, 10);

  // Filter chips with live counts
  filterChip("info", Icon::Info, state.countCategory(LogCategory::Info),
             state.showInfo, pal.info, pal, fonts, "Информационные сообщения");
  ui::SameLine(0, 4);
  filterChip("warn", Icon::Warning, state.countCategory(LogCategory::Warning),
             state.showWarning, pal.warning, pal, fonts, "Предупреждения");
  ui::SameLine(0, 4);
  filterChip("err", Icon::Error, state.countCategory(LogCategory::Error),
             state.showError, pal.danger, pal, fonts, "Ошибки");
  ui::SameLine(0, 4);
  filterChip("lua", Icon::Script, state.countCategory(LogCategory::Lua),
             state.showLua, {0.55f, 0.72f, 1.f, 1.f}, pal, fonts,
             "Сообщения и ошибки Lua");
  ui::SameLine(0, 4);
  filterChip("vk", Icon::Vulkan, state.countCategory(LogCategory::Vulkan),
             state.showVulkan, {0.86f, 0.42f, 0.46f, 1.f}, pal, fonts,
             "Сообщения Vulkan");
  ui::SameLine(0, 8);
  ui::SetNextItemWidth(std::max(100.f, ui::GetContentRegionAvail().x));
  searchBox("##csearch", state.search, sizeof(state.search), "Поиск в консоли...",
            pal);

  ui::Separator();

  // Log list
  std::string searchLow = toLowerAscii(state.search);
  float footerH = ui::GetFrameHeightWithSpacing() + 4.f;
  if (ui::BeginChild("##logscroll", {0, -footerH}, false,
                     ImGuiWindowFlags_HorizontalScrollbar)) {
    if (fonts.monoSmall)
      ui::PushFont(fonts.monoSmall);

    for (size_t i = 0; i < state.entries.size(); ++i) {
      const auto &e = state.entries[i];
      bool vis = (e.category == LogCategory::Info && state.showInfo) ||
                 (e.category == LogCategory::Warning && state.showWarning) ||
                 (e.category == LogCategory::Error && state.showError) ||
                 (e.category == LogCategory::Lua && state.showLua) ||
                 (e.category == LogCategory::Vulkan && state.showVulkan);
      if (!vis)
        continue;
      if (!searchLow.empty() &&
          toLowerAscii(e.text).find(searchLow) == std::string::npos)
        continue;

      ui::PushID(int(i));
      Icon ic = Icon::Info;
      ImVec4 col = pal.info;
      switch (e.category) {
      case LogCategory::Info:
        ic = Icon::Info;
        col = pal.info;
        break;
      case LogCategory::Warning:
        ic = Icon::Warning;
        col = pal.warning;
        break;
      case LogCategory::Error:
        ic = Icon::Error;
        col = pal.danger;
        break;
      case LogCategory::Lua:
        ic = Icon::Script;
        col = {0.55f, 0.72f, 1.f, 1.f};
        break;
      case LogCategory::Vulkan:
        ic = Icon::Vulkan;
        col = {0.86f, 0.42f, 0.46f, 1.f};
        break;
      }

      ImVec2 p = ui::GetCursorScreenPos();
      float rowH = ui::GetTextLineHeight() + 5.f;
      float rowW = std::max(ui::GetContentRegionAvail().x, 400.f);
      if (i % 2 == 1)
        ui::GetWindowDrawList()->AddRectFilled(p, {p.x + rowW, p.y + rowH},
                                               IM_COL32(255, 255, 255, 6));

      drawIcon(ui::GetWindowDrawList(), ic, {p.x + 9.f, p.y + rowH * 0.5f},
               12.f, toU32(col), 1.3f);
      ui::SetCursorPosX(ui::GetCursorPosX() + 20.f);

      if (prefs.consoleTimestamps) {
        ui::TextColored(pal.textDim, "[%s]", e.timestamp.c_str());
        ui::SameLine(0, 6);
      }

      bool isErrorText =
          (e.category == LogCategory::Error || e.category == LogCategory::Vulkan);
      ui::TextColored(isErrorText ? ImVec4{0.96f, 0.62f, 0.62f, 1.f}
                      : e.category == LogCategory::Warning
                          ? ImVec4{0.96f, 0.82f, 0.48f, 1.f}
                          : pal.text,
                      "%s", e.text.c_str());

      if (ui::BeginPopupContextItem("##lctx")) {
        if (ui::MenuItem("Копировать"))
          ui::SetClipboardText(e.text.c_str());
        if (!e.sourceFile.empty() && ui::MenuItem("Открыть в редакторе"))
          if (cb.openFileAtLine)
            cb.openFileAtLine(fs::u8path(e.sourceFile), e.sourceLine);
        ui::EndPopup();
      }
      if (!e.sourceFile.empty() &&
          ui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ui::SetTooltip("Клик — открыть %s:%d", e.sourceFile.c_str(),
                       e.sourceLine);
      }
      if (!e.sourceFile.empty() && ui::IsItemClicked(ImGuiMouseButton_Left)) {
        if (cb.openFileAtLine)
          cb.openFileAtLine(fs::u8path(e.sourceFile), e.sourceLine);
      }

      if (prefs.consoleCollapse && e.count > 1) {
        ui::SameLine(0, 8);
        char cnt[24];
        snprintf(cnt, sizeof(cnt), "x%d", e.count);
        badge(cnt, {col.x, col.y, col.z, 0.22f}, col, fonts);
      }
      ui::PopID();
    }

    if (fonts.monoSmall)
      ui::PopFont();

    if (prefs.consoleAutoScroll && state.scrollToBottom) {
      ui::SetScrollHereY(1.0f);
      state.scrollToBottom = false;
    }
  }
  ui::EndChild();

  // Command input bar
  ui::Separator();
  if (state.focusInput) {
    ui::SetKeyboardFocusHere();
    state.focusInput = false;
  }
  if (fonts.monoSmall)
    ui::PushFont(fonts.monoSmall);
  ui::SetNextItemWidth(-1.f);
  if (ui::InputTextWithHint(
          "##cmd", ">  Команда... (help, list, new, light, Tab автодополнение, Up/Down история)",
          state.cmdInput, sizeof(state.cmdInput),
          ImGuiInputTextFlags_EnterReturnsTrue |
              ImGuiInputTextFlags_CallbackHistory |
              ImGuiInputTextFlags_CallbackCompletion,
          commandEditCallback, &state)) {
    std::string cmd = state.cmdInput;
    state.cmdInput[0] = 0;
    state.historyCursor = -1;
    if (!cmd.empty()) {
      state.cmdHistory.push_back(cmd);
      if (state.cmdHistory.size() > 64)
        state.cmdHistory.erase(state.cmdHistory.begin());
      if (cmd == "clear")
        state.clear();
      else if (cb.executeCommand)
        cb.executeCommand(cmd);
    }
    state.focusInput = true;
  }
  if (fonts.monoSmall)
    ui::PopFont();

  ui::End();
  ui::PopStyleVar();
}

} // namespace fr
