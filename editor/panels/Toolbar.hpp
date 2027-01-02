#pragma once
#include "../tools/EditorPrefs.hpp"
#include "../tools/Gizmos.hpp"
#include "../tools/UndoHistory.hpp"
#include "../ui/Dockspace.hpp"
#include "../ui/Theme.hpp"
#include <functional>
#include <string>

namespace fr {

struct ToolbarCallbacks {
  std::function<void()> openHub;
  std::function<void()> newProject;
  std::function<void()> openProjectDialog;
  std::function<void()> save;
  std::function<void()> saveAs;
  std::function<void()> browseImport;
  std::function<void()> build;
  std::function<void()> exitEditor;

  std::function<void()> undo;
  std::function<void()> redo;
  std::function<void()> duplicateSelected;
  std::function<void()> deleteSelected;
  std::function<void()> focusSelected;
  std::function<void()> resetCamera;

  std::function<void(const std::string &kind)> createEntity;
  std::function<void(const std::string &compKind)> addComponent;

  std::function<void(bool active)> setPlay;
  std::function<void()> togglePause;
  std::function<void()> stepFrame;

  std::function<void()> openAssetFinder;
  std::function<void()> openCommandPalette;
  std::function<void()> resetWorkspace;
  std::function<void()> toggleViewportMax;
  std::function<void()> connectMcp;
  std::function<void()> savePrefs;
  std::function<void()> applyTheme;
};

struct ToolbarContext {
  std::string projectName;
  bool dirty = false;
  bool playing = false;
  bool paused = false;
  bool busyImport = false;
  bool hasSelection = false;
  bool mcpConnected = false;
  int undoSteps = 0;
  std::string undoLabel;
  std::string redoLabel;
  bool canUndo = false;
  bool canRedo = false;
  std::string gpuName;
  std::string presentMode;
  std::string vramText;
  float fps = 0.f;
  float frameMs = 0.f;
  float gpuMs = 0.f;
  unsigned visibleDraws = 0;
  unsigned indirectCalls = 0;
  size_t importQueueCount = 0;
  std::string projectLoadText;
  glm::dvec3 camPos{};
};

void drawMainMenuBar(const ToolbarContext &ctx, EditorPrefs &prefs,
                     DockLayout &dock, const ThemePalette &pal,
                     const ToolbarCallbacks &cb);
void drawToolbar(const ToolbarContext &ctx, EditorPrefs &prefs,
                 GizmoState &gizmo, DockLayout &dock, const ThemePalette &pal,
                 const EditorFonts &fonts, const ToolbarCallbacks &cb);
void drawStatusBar(const ToolbarContext &ctx, const EditorPrefs &prefs,
                   const DockLayout &dock, const ThemePalette &pal,
                   const EditorFonts &fonts);

} // namespace fr
