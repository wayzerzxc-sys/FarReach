#pragma once
#include <GLFW/glfw3.h>
#include <Game.hpp>
#include <Runtime.hpp>
#include "ui_render.hpp"
#include <deque>
#include <filesystem>
#include <imgui.h>
namespace fr {
class Editor {
  // Project state — single source of truth for everything persisted in .frproj.
  Project doc;
  fs::path homeDir, current, bridge, shotRequest;
  std::vector<fs::path> recent;
  std::string status;
  double nextSave = 0, nextBridge = 0;
  bool openHub = false;

  // Engine / window / runtime state.
  Engine engine;
  Jobs jobs{2};
  GLFWwindow *win{};
  Lighting lighting;
  bool grid = true, look = false, focusInput = false, assetsTab = true;
  float speed = 6;

  // Play mode session.
  struct PlaySession {
    bool active = false, paused = false, singleFrame = false;
    bool sceneSwitched = false;
    bool editVsync = false;
    int editFpsLimit = 180;
    Camera editCamera;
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

  // Asset browser & async import queue.
  struct Task {
    std::future<std::vector<MeshData>> data;
    fs::path path;
  };
  struct AssetBrowser {
    fs::path root;
    std::vector<fs::path> files;
    std::deque<Task> queue;
  } assets;

  // UI / telemetry state.
  Frame stats;
  std::string gpu, ram = "...";
  int fpsLimit = 180;
  double mouseX = 0, mouseY = 0;
  float gpuMs = 0, left = 226, right = 277, top = 54, bottom = 202;
  std::vector<Draw> draws;
  std::deque<std::string> log, commands;
  char input[1024]{}, filter[128]{};
  int selected = -1;
  ImFont *bold{}, *normal{}, *small{};

  // Unified editing operations shared across UI, console commands, and MCP.
  int createObject(Object o);
  bool deleteObject(int id);
  void selectObject(int id);

  // Project / hub / MCP.
  void hub();
  void remember();
  void createProject(fs::path);
  void persist(fs::path, bool autosave = false);
  void autosave();
  void editMetadata(Object &);
  void connectBridge();
  void serviceBridge();
  void finishCapture(const std::vector<uint8_t> &);
  void openProject(fs::path, bool replace = false);
  void build(fs::path path = {});

  // Presets & world.
  void applyPreset(const std::string &name);
  void savePreset(const std::string &name);
  std::vector<fs::path> userPresets() const;
  void components(Object &);
  void pickScript(Object &, bool create);
  void updateGame();

  // Assets & commands.
  void refresh();
  void import(fs::path);
  void consume();
  void browse();
  void save();
  void script(fs::path);
  void message(std::string);
  void command(std::string);
  void remove();
  void play(bool);

  // Viewport & UI.
  void project();
  void home();
  void fly();
  void panels();
  void setupUI();
  void metrics();
  void world();
  void inspector();
  void browser();
  void outliner();
  void hud();
  void header();
  void panel(const char *, float, float, float, float);
  void title(const char *);

public:
  explicit Editor(bool);
  ~Editor();
  int run(int, char **);
};
} // namespace fr
