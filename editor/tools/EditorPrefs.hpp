#pragma once
#include <filesystem>
#include <glm/glm.hpp>
#include <string>

namespace fr {
namespace fs = std::filesystem;

struct EditorPrefs {
  // Appearance
  glm::vec3 accentColor{0.31f, 0.86f, 0.72f}; // FarReach mint
  float uiScale = 1.0f;
  float fontSize = 15.0f;
  float monoFontSize = 13.5f;
  bool compactDensity = false;

  // Camera & Viewport
  float cameraSpeed = 6.0f;
  float cameraSensitivity = 0.16f;
  float gridSize = 1.0f;
  float gridOpacity = 0.45f;
  bool showBoundingBox = true;
  bool showColliders = true;
  bool showLightGizmos = true;
  bool showGrid = true;
  bool showOrientationCube = true;
  bool showSkeleton = false;
  bool showBoneNames = false;
  bool showIKTargets = true;
  bool showFootRays = true;
  bool showRootMotionPath = true;

  // Snapping
  bool snapEnabled = false;
  float snapMove = 0.5f;
  float snapRotate = 15.0f;
  float snapScale = 0.1f;

  // Performance & Saving
  int autosaveInterval = 60; // seconds, 0 = off
  int fpsLimit = 60;
  int bgFpsLimit = 20;
  bool vsync = false;
  bool restoreLastProject = false;
  bool allowUnsafeLua = false;
  std::string lastProject;

  // External tools
  std::string externalEditor; // empty = default Windows association (or VS Code if found)

  // Panel visibility (persisted)
  bool showHierarchy = true;
  bool showInspector = true;
  bool showEnvironment = true;
  bool showAssetBrowser = true;
  bool showConsole = true;
  bool showPreferences = false;
  bool showStatusBar = true;

  // Asset browser prefs
  bool assetsGridView = true;
  float assetThumbnailSize = 84.0f;

  // Console prefs
  bool consoleAutoScroll = true;
  bool consoleCollapse = true;
  bool consoleTimestamps = true;
};

fs::path editorConfigDir();
fs::path editorPrefsPath();
fs::path editorLayoutPath();
EditorPrefs loadEditorPrefs();
void saveEditorPrefs(const EditorPrefs &prefs);
std::string detectExternalEditor();
void openInExternalEditor(const fs::path &file, int line,
                          const EditorPrefs &prefs);

} // namespace fr
