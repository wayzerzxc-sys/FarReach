#pragma once
#include "backend.hpp"
#include <Game.hpp>
#include <Runtime.hpp>
#include <deque>
#include <filesystem>
#include <imgui.h>
namespace fr {
class Editor {
  fs::path homeDir, current, bridge, shotRequest;
  Project settings;
  std::vector<fs::path> recent;
  std::string status;
  double nextSave = 0, nextBridge = 0;
  bool openHub = false;
  void hub();
  void remember();
  void createProject(fs::path);
  void persist(fs::path, bool autosave = false);
  void autosave();
  void editMetadata(Object &);
  void connectBridge();
  void serviceBridge();
  void finishCapture(const std::vector<uint8_t> &);
  Engine engine;
  Engine::Impl &vk;
  Jobs jobs{2};
  GLFWwindow *win;
  Camera camera;
  Lighting lighting;
  Environment env;
  std::string presetName = "Чистый день";
  void applyPreset(const std::string &name);
  void savePreset(const std::string &name);
  std::vector<fs::path> userPresets() const;
  float yaw = -32, pitch = -8, speed = 6, azimuth = -177, elevation = 14,
        strength = 4.5;
  bool runtimeGrid = false, grid = true, shadows = false, playing = false,
       look = false, focusInput = false, assetsTab = true;
  std::unique_ptr<Game> game;
  Input inputSystem;
  Camera editCamera;
  bool paused = false, singleFrame = false;
  Project snapshot() const;
  void openProject(fs::path, bool replace = false);
  void build(fs::path path = {});
  void components(Object &);
  void pickScript(Object &, bool create);
  void updateGame();

  Frame stats;
  std::string gpu, ram = "...";
  int fpsLimit = 180;
  double mouseX = 0, mouseY = 0;
  float gpuMs = 0, left = 226, right = 277, top = 54, bottom = 202;
  std::vector<Object> objects;
  std::vector<Draw> draws;
  std::vector<fs::path> files;
  fs::path root;
  std::deque<std::string> log, commands;
  char input[1024]{}, filter[128]{};
  int selected = -1;
  ImFont *bold{}, *normal{}, *small{};
  struct Task {
    std::future<std::vector<MeshData>> data;
    fs::path path;
  };
  std::deque<Task> queue;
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
