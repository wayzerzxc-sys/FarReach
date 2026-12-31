#include "EditorPrefs.hpp"
#include <Game.hpp>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <json.hpp>
#include <windows.h>
#include <shellapi.h>

namespace fr {
namespace {
using Json = nlohmann::json;

fs::path localAppData() {
  if (const wchar_t *env = _wgetenv(L"LOCALAPPDATA"))
    return fs::path(env);
  return fs::current_path();
}

std::string quoteArg(const std::string &s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"')
      out += "\\\"";
    else
      out += c;
  }
  out += "\"";
  return out;
}
} // namespace

fs::path editorConfigDir() {
  fs::path dir = localAppData() / "FarReach";
  std::error_code ec;
  fs::create_directories(dir, ec);
  return dir;
}

fs::path editorPrefsPath() { return editorConfigDir() / "editor_prefs.json"; }

fs::path editorLayoutPath() { return editorConfigDir() / "layout.ini"; }

EditorPrefs loadEditorPrefs() {
  EditorPrefs p;
  std::ifstream in(editorPrefsPath());
  if (!in)
    return p;
  try {
    Json j = Json::parse(in);
    if (j.contains("accentColor") && j["accentColor"].is_array() &&
        j["accentColor"].size() == 3) {
      p.accentColor = {
          std::clamp(j["accentColor"][0].get<float>(), 0.05f, 1.f),
          std::clamp(j["accentColor"][1].get<float>(), 0.05f, 1.f),
          std::clamp(j["accentColor"][2].get<float>(), 0.05f, 1.f)};
    }
    p.uiScale = std::clamp(j.value("uiScale", p.uiScale), 0.75f, 1.75f);
    p.fontSize = std::clamp(j.value("fontSize", p.fontSize), 12.f, 22.f);
    p.monoFontSize =
        std::clamp(j.value("monoFontSize", p.monoFontSize), 11.f, 20.f);
    p.compactDensity = j.value("compactDensity", p.compactDensity);

    p.cameraSpeed =
        std::clamp(j.value("cameraSpeed", p.cameraSpeed), 0.5f, 80.f);
    p.cameraSensitivity =
        std::clamp(j.value("cameraSensitivity", p.cameraSensitivity), 0.02f, 1.f);
    p.gridSize = std::clamp(j.value("gridSize", p.gridSize), 0.1f, 10.f);
    p.gridOpacity =
        std::clamp(j.value("gridOpacity", p.gridOpacity), 0.f, 1.f);
    p.showBoundingBox = j.value("showBoundingBox", p.showBoundingBox);
    p.showColliders = j.value("showColliders", p.showColliders);
    p.showLightGizmos = j.value("showLightGizmos", p.showLightGizmos);
    p.showGrid = j.value("showGrid", p.showGrid);
    p.showOrientationCube =
        j.value("showOrientationCube", p.showOrientationCube);
    p.showSkeleton = j.value("showSkeleton", p.showSkeleton);
    p.showBoneNames = j.value("showBoneNames", p.showBoneNames);
    p.showIKTargets = j.value("showIKTargets", p.showIKTargets);
    p.showFootRays = j.value("showFootRays", p.showFootRays);
    p.showRootMotionPath = j.value("showRootMotionPath", p.showRootMotionPath);

    p.snapEnabled = j.value("snapEnabled", p.snapEnabled);
    p.snapMove = std::clamp(j.value("snapMove", p.snapMove), 0.01f, 50.f);
    p.snapRotate =
        std::clamp(j.value("snapRotate", p.snapRotate), 1.f, 90.f);
    p.snapScale = std::clamp(j.value("snapScale", p.snapScale), 0.01f, 5.f);

    p.autosaveInterval =
        std::clamp(j.value("autosaveInterval", p.autosaveInterval), 0, 1800);
    p.fpsLimit = std::clamp(j.value("fpsLimit", p.fpsLimit), 0, 500);
    p.bgFpsLimit = std::clamp(j.value("bgFpsLimit", p.bgFpsLimit), 5, 120);
    p.vsync = j.value("vsync", p.vsync);
    p.restoreLastProject =
        j.value("restoreLastProject", p.restoreLastProject);
    p.allowUnsafeLua = j.value("allowUnsafeLua", p.allowUnsafeLua);
    p.lastProject = j.value("lastProject", p.lastProject);
    p.externalEditor = j.value("externalEditor", p.externalEditor);

    p.showHierarchy = j.value("showHierarchy", p.showHierarchy);
    p.showInspector = j.value("showInspector", p.showInspector);
    p.showEnvironment = j.value("showEnvironment", p.showEnvironment);
    p.showAssetBrowser = j.value("showAssetBrowser", p.showAssetBrowser);
    p.showConsole = j.value("showConsole", p.showConsole);
    p.showStatusBar = j.value("showStatusBar", p.showStatusBar);

    p.assetsGridView = j.value("assetsGridView", p.assetsGridView);
    p.assetThumbnailSize = std::clamp(
        j.value("assetThumbnailSize", p.assetThumbnailSize), 48.f, 160.f);
    p.consoleAutoScroll = j.value("consoleAutoScroll", p.consoleAutoScroll);
    p.consoleCollapse = j.value("consoleCollapse", p.consoleCollapse);
    p.consoleTimestamps = j.value("consoleTimestamps", p.consoleTimestamps);
  } catch (...) {
  }
  return p;
}

void saveEditorPrefs(const EditorPrefs &p) {
  try {
    Json j = {
        {"accentColor", {p.accentColor.r, p.accentColor.g, p.accentColor.b}},
        {"uiScale", p.uiScale},
        {"fontSize", p.fontSize},
        {"monoFontSize", p.monoFontSize},
        {"compactDensity", p.compactDensity},
        {"cameraSpeed", p.cameraSpeed},
        {"cameraSensitivity", p.cameraSensitivity},
        {"gridSize", p.gridSize},
        {"gridOpacity", p.gridOpacity},
        {"showBoundingBox", p.showBoundingBox},
        {"showColliders", p.showColliders},
        {"showLightGizmos", p.showLightGizmos},
        {"showGrid", p.showGrid},
        {"showOrientationCube", p.showOrientationCube},
        {"showSkeleton", p.showSkeleton},
        {"showBoneNames", p.showBoneNames},
        {"showIKTargets", p.showIKTargets},
        {"showFootRays", p.showFootRays},
        {"showRootMotionPath", p.showRootMotionPath},
        {"snapEnabled", p.snapEnabled},
        {"snapMove", p.snapMove},
        {"snapRotate", p.snapRotate},
        {"snapScale", p.snapScale},
        {"autosaveInterval", p.autosaveInterval},
        {"fpsLimit", p.fpsLimit},
        {"bgFpsLimit", p.bgFpsLimit},
        {"vsync", p.vsync},
        {"restoreLastProject", p.restoreLastProject},
        {"allowUnsafeLua", p.allowUnsafeLua},
        {"lastProject", p.lastProject},
        {"externalEditor", p.externalEditor},
        {"showHierarchy", p.showHierarchy},
        {"showInspector", p.showInspector},
        {"showEnvironment", p.showEnvironment},
        {"showAssetBrowser", p.showAssetBrowser},
        {"showConsole", p.showConsole},
        {"showStatusBar", p.showStatusBar},
        {"assetsGridView", p.assetsGridView},
        {"assetThumbnailSize", p.assetThumbnailSize},
        {"consoleAutoScroll", p.consoleAutoScroll},
        {"consoleCollapse", p.consoleCollapse},
        {"consoleTimestamps", p.consoleTimestamps}};
    fs::path tmp = editorPrefsPath();
    tmp += ".tmp";
    std::ofstream out(tmp, std::ios::binary);
    out << j.dump(2);
    out.close();
    std::error_code ec;
    fs::rename(tmp, editorPrefsPath(), ec);
  } catch (...) {
  }
}

std::string detectExternalEditor() {
  std::error_code ec;
  if (const wchar_t *local = _wgetenv(L"LOCALAPPDATA")) {
    fs::path vscode = fs::path(local) / "Programs" / "Microsoft VS Code" / "Code.exe";
    if (fs::is_regular_file(vscode, ec))
      return utf(vscode);
  }
  fs::path pfCode = "C:/Program Files/Microsoft VS Code/Code.exe";
  if (fs::is_regular_file(pfCode, ec))
    return utf(pfCode);
  fs::path npp = "C:/Program Files/Notepad++/notepad++.exe";
  if (fs::is_regular_file(npp, ec))
    return utf(npp);
  return {};
}

void openInExternalEditor(const fs::path &file, int line,
                          const EditorPrefs &prefs) {
  if (file.empty() || !fs::exists(file))
    return;
  std::string editor =
      prefs.externalEditor.empty() ? detectExternalEditor() : prefs.externalEditor;
  if (!editor.empty() && fs::exists(fs::u8path(editor))) {
    std::string lower = editor;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    std::string args;
    if (lower.find("code") != std::string::npos ||
        lower.find("cursor") != std::string::npos) {
      args = "-g " + quoteArg(utf(file) + ":" + std::to_string(std::max(1, line)));
    } else if (lower.find("notepad++") != std::string::npos) {
      args = "-n" + std::to_string(std::max(1, line)) + " " + quoteArg(utf(file));
    } else if (lower.find("subl") != std::string::npos) {
      args = quoteArg(utf(file) + ":" + std::to_string(std::max(1, line)));
    } else {
      args = quoteArg(utf(file));
    }
    auto wEd = fs::u8path(editor).wstring();
    auto wArgs = fs::u8path(args).wstring();
    ShellExecuteW(nullptr, L"open", wEd.c_str(), wArgs.c_str(), nullptr,
                  SW_SHOWNORMAL);
    return;
  }
  ShellExecuteW(nullptr, L"open", file.c_str(), nullptr, nullptr,
                SW_SHOWNORMAL);
}

} // namespace fr
