#pragma once
#include "../tools/EditorPrefs.hpp"
#include "../ui/Theme.hpp"
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace fr {

enum class LogCategory { Info, Warning, Error, Lua, Vulkan };

struct LogEntry {
  LogCategory category = LogCategory::Info;
  std::string text;
  std::string timestamp;
  int count = 1;
  // Optional parsed Lua error location for click-to-open
  std::string sourceFile;
  int sourceLine = 0;
};

struct ConsoleState {
  std::deque<LogEntry> entries;
  std::vector<std::string> cmdHistory;
  int historyCursor = -1;
  char cmdInput[1024]{};
  char search[128]{};
  bool showInfo = true;
  bool showWarning = true;
  bool showError = true;
  bool showLua = true;
  bool showVulkan = true;
  bool focusInput = false;
  bool scrollToBottom = false;

  void add(const std::string &text, const fs::path &projectDir = {});
  void clear();
  int countCategory(LogCategory cat) const;
};

struct ConsoleCallbacks {
  std::function<void(const std::string &cmd)> executeCommand;
  std::function<void(const fs::path &file, int line)> openFileAtLine;
};

void drawConsolePanel(ConsoleState &state, EditorPrefs &prefs,
                      const ThemePalette &pal, const EditorFonts &fonts,
                      const ConsoleCallbacks &cb, bool *open);

} // namespace fr
