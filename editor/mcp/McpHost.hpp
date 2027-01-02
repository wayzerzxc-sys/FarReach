#pragma once
#include "Protocol.hpp"
#include "../tools/EditorPrefs.hpp"
#include "../tools/PickModelCache.hpp"
#include "../tools/Selection.hpp"
#include "../tools/UndoHistory.hpp"
#include <Game.hpp>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace fr::mcp {

struct ViewportShotRequest {
  std::string mode = "editor"; // editor | scene | game | object
  std::string targetGuid;
  int width = 0;
  int height = 0;
  fs::path requestFile;
  bool pending = false;
};

struct RuntimeInputCommand {
  std::string kind; // key_down | key_up | key_tap | move | look | jump | sprint | fire | ui
  std::string key;
  glm::vec2 move{};
  glm::vec2 look{};
  bool value = false;
  int remainingTicks = 1;
  std::string widgetId;
  std::string uiAction;
  ReflectValue uiValue;
};

struct BuildStatus {
  bool running = false;
  bool succeeded = false;
  std::string outputPath;
  std::string message;
  double startTime = 0.0;
  double endTime = 0.0;
};

// Abstract host interface separating MCP 2.0 logic from Editor internals.
// Implemented by EditorBridge (production) and by headless fakes (tests/mcp.cpp).
struct McpHost {
  virtual ~McpHost() = default;

  // Project & document state.
  virtual Project &doc() = 0;
  virtual const Project &doc() const = 0;
  virtual UndoHistory &undo() = 0;
  virtual SelectionState &selection() = 0;
  virtual EditorPrefs &prefs() = 0;
  virtual fs::path projectFile() const = 0;
  virtual fs::path projectRoot() const = 0;
  virtual fs::path homeDir() const = 0;
  virtual bool isDirty() const = 0;
  virtual void markDirty() = 0;
  virtual void clearDirty() = 0;
  virtual double now() const = 0;

  // Play mode & runtime access.
  virtual bool isPlaying() const = 0;
  virtual bool isPaused() const = 0;
  virtual void setPaused(bool paused) = 0;
  virtual void requestStepFrame() = 0;
  virtual Game *liveGame() = 0;
  virtual const Game *liveGame() const = 0;
  virtual void startPlay() = 0;
  virtual void stopPlay() = 0;
  virtual void tickPlayFixed(int ticks, const Actions &a) = 0;

  // Editor operations (shared with UI / UndoHistory).
  virtual int createObject(Object o, bool recordUndo = true) = 0;
  virtual bool deleteObject(int id, bool recordUndo = true) = 0;
  virtual void selectObject(int id) = 0;
  virtual void focusObject(int id) = 0;
  virtual void performUndo() = 0;
  virtual void performRedo() = 0;
  virtual std::vector<Mesh> acquireAsset(const fs::path &path) = 0;
  virtual void releaseMesh(Mesh mesh) = 0;
  virtual void invalidateAsset(const fs::path &path) = 0;
  virtual PickModelCache *pickCache() { return nullptr; }
  virtual const PickModelCache *pickCache() const { return nullptr; }
  virtual const Rig *rig(Mesh mesh) const = 0;
  virtual size_t pendingImports() const = 0;
  virtual void queueImport(const fs::path &path) = 0;
  virtual void refreshAssets() = 0;

  // Project lifecycle.
  virtual void newProject(const fs::path &folder) = 0;
  virtual void openProject(const fs::path &file, bool replace) = 0;
  virtual void saveProject(const fs::path &file, bool autosave = false) = 0;
  virtual std::vector<fs::path> recentProjects() const = 0;
  virtual void startBuild(const fs::path &outDir) = 0;
  virtual BuildStatus buildStatus() const = 0;

  // Environment presets.
  virtual void applyPreset(const std::string &name) = 0;
  virtual void savePreset(const std::string &name) = 0;
  virtual std::vector<std::string> listPresets() const = 0;

  // Viewport / capture / engine info.
  virtual std::string gpuName() const = 0;
  virtual std::string presentMode() const = 0;
  virtual bool vsync() const = 0;
  virtual void setVsync(bool v) = 0;
  virtual std::pair<uint32_t, uint32_t> extent() const = 0;
  virtual Engine::MemoryStats memoryStats() const = 0;
  virtual Frame lastFrame() const = 0;
  virtual float framerate() const = 0;
  virtual std::array<float, 4> viewportRect() const = 0; // x, y, w, h
  virtual void requestScreenshot(ViewportShotRequest req) = 0;
  virtual void enqueueRuntimeInput(RuntimeInputCommand cmd) = 0;
  virtual void clearRuntimeInput() = 0;
  virtual bool hasPendingRuntimeInput() const = 0;

  // Logs & events.
  virtual const std::deque<std::string> &logs() const = 0;
  virtual void logMessage(const std::string &msg) = 0;
  virtual EventLog &events() = 0;
  virtual uint64_t nextRevision() const = 0;
  virtual std::string status() const = 0;
  virtual bool hasEngine() const = 0;
  virtual Engine *enginePtr() = 0;
};

} // namespace fr::mcp
