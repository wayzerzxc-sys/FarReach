#pragma once
#include <AssetLoader.hpp>
#include <GLFW/glfw3.h>
#include <Game.hpp>
#include <Runtime.hpp>
#include "ui_render.hpp"
#include "ui/Theme.hpp"
#include "ui/Dockspace.hpp"
#include "tools/EditorPrefs.hpp"
#include "tools/Selection.hpp"
#include "tools/UndoHistory.hpp"
#include "tools/Gizmos.hpp"
#include "panels/ConsolePanel.hpp"
#include "panels/AssetBrowserPanel.hpp"
#include "panels/HierarchyPanel.hpp"
#include "panels/InspectorPanel.hpp"
#include "panels/ViewportPanel.hpp"
#include "panels/QuickOverlays.hpp"
#include <deque>
#include <filesystem>
#include <imgui.h>

namespace fr {
namespace mcp {
class EditorMcpHost;
}
class Editor {
  friend class mcp::EditorMcpHost;
  // Project state — single source of truth for everything persisted in .frproj.
  Project doc;
  bool dirty = false;
  fs::path homeDir, current, bridge, shotRequest;
  std::vector<fs::path> recent;
  std::string status;
  double nextSave = 0, nextBridge = 0;
  bool openHub = false;

  // Editor preferences & layout (stored separately from .frproj)
  EditorPrefs prefs;
  ThemePalette palette{};
  EditorFonts fonts{};
  DockLayout dock;
  std::string layoutIniPath;
  bool pendingFontReload = false;
  bool smokeMode = false;

  // Engine / window / runtime state.
  // Declared before `jobs` so worker threads join before `pickCache` is destroyed.
  PickModelCache pickCache;
  Engine engine;
  Jobs jobs{2};
  GLFWwindow *win{};
  Lighting lighting;
  bool look = false;

  // Play mode session.
  struct PlaySession {
    bool active = false, paused = false, singleFrame = false;
    bool sceneSwitched = false;
    bool editVsync = false;
    int editFpsLimit = 60;
    Input input;
    std::unique_ptr<Game> game;
    fs::path projectDir, storage;
    Environment sceneEnv{};
    float sceneAzimuth = 36, sceneElevation = 45, sceneStrength = 4.5f,
          sceneExposure = 1.f;
    bool sceneShadows = false, sceneRuntimeGrid = false;
    std::vector<Mesh> sceneMeshes;
    UIRenderer uiRenderer;
  } playState;

  // Background project load state.
  enum class ProjectLoadStage { Idle, ReadingProject, LoadingAssets };
  struct ProjectLoadState {
    ProjectLoadStage stage = ProjectLoadStage::Idle;
    fs::path targetPath;
    fs::path sourceFile;
    bool replace = false;
    std::shared_ptr<std::atomic<bool>> cancelToken;
    std::future<Project> parsedProject;
    Project pendingProject;
    AssetLoader loader;
    std::string statusLabel;
    explicit ProjectLoadState(Jobs &pool) : loader(pool) {}
    bool active() const { return stage != ProjectLoadStage::Idle; }
  } projectLoad{jobs};

  // Async model import queue.
  struct ImportedAsset {
    PreparedAsset prepared;
    std::shared_ptr<const PickModel> pickModel;
  };
  struct Task {
    std::future<ImportedAsset> data;
    fs::path path;
    std::optional<glm::dvec3> dropPos;
    std::shared_ptr<std::atomic<bool>> cancelToken;
  };
  struct AssetImportQueue {
    fs::path root;
    std::vector<fs::path> files;
    std::deque<Task> queue;
  } assets;
  bool isBusyLoading() const {
    return !assets.queue.empty() || projectLoad.active();
  }

  // Modular editor tools & panel states.
  SelectionState selection;
  UndoHistory undo;
  GizmoState gizmo;
  ConsoleState console;
  AssetBrowserPanelState assetBrowser;
  HierarchyState hierarchy;
  InspectorState inspectorState;
  ViewportState viewport;
  QuickOverlaysState overlays;

  // Telemetry state.
  Frame stats;
  std::string gpu, ram = "...";
  double mouseX = 0, mouseY = 0;
  double restoreMouseX = 0, restoreMouseY = 0;
  float gpuMs = 0;
  std::vector<Draw> draws;
  std::vector<Object> visibleObjs;
  std::deque<std::string> log, commands;

  // Unified editing operations shared across UI, console commands, and MCP.
  int createObject(Object o, bool recordUndo = true);
  bool deleteObject(int id, bool recordUndo = true);
  void selectObject(int id);
  void createEntityByKind(const std::string &kind);
  void duplicateSelected();
  void focusObject(int idx);
  void markDirty() { dirty = true; }
  void performUndo();
  void performRedo();
  void updateWindowTitle();

  // Project / hub / MCP.
  void hub();
  void remember();
  void createProject(fs::path);
  void persist(fs::path, bool autosave = false);
  void autosave();
  void connectBridge();
  void serviceBridge();
  void finishCapture(const std::vector<uint8_t> &);
  void openProject(fs::path, bool replace = false, bool async = true);
  void updateProjectLoad();
  void cancelProjectLoad(bool notifyUser = false);
  void finalizeLoadedProject(Project &&p, const fs::path &targetPath);
  void build(fs::path path = {});

  // Presets & world.
  void applyPreset(const std::string &name);
  void savePreset(const std::string &name);
  std::vector<fs::path> userPresets() const;
  void pickScript(Object &, bool create);
  bool showingGame() const { return playState.active && viewport.activeIsGame; }
  const Camera &viewCamera() const {
    return showingGame() ? playState.game->camera() : doc.camera;
  }
  bool gameFullscreen = false, restoreMaximized = false;
  void setGameFullscreen(bool enabled);
  void updateGame();

  // Assets & commands.
  void refresh();
  void import(fs::path, std::optional<glm::dvec3> dropPos = std::nullopt);
  void consume();
  void browse();
  void save();
  void saveAs();
  void script(fs::path);
  void message(std::string);
  void notify(const std::string &text, bool isError = false);
  void command(std::string);
  void remove();
  void play(bool);

  // Viewport & UI orchestration.
  void project();
  void home();
  void fly();
  void panels();
  void setupUI();
  void refreshTheme();
  void reloadFontsNow();
  void metrics();
  void world();
  void handleShortcuts();
  void drawGameHudOverlay();

public:
  explicit Editor(bool);
  ~Editor();
  int run(int, char **);
};
} // namespace fr
