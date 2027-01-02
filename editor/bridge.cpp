#include "editor.hpp"
#ifdef FARREACH_ENABLE_MCP
#include "mcp/Dispatcher.hpp"
#include "mcp/EntityTools.hpp"
#include "mcp/Protocol.hpp"
#include <algorithm>
#include <fstream>
#include <stb_image_write.h>
#include <windows.h>

namespace fr {
namespace mcp {
class EditorMcpHost;
} // namespace mcp
namespace {
using Json = nlohmann::json;

void writeReply(const fs::path &request, const Json &response) {
  auto temp = request;
  temp += ".tmp";
  std::ofstream out(temp, std::ios::binary);
  out << response.dump(-1, ' ', false, Json::error_handler_t::replace);
  out.close();
  auto path = request;
  path.replace_extension(".reply");
  std::error_code ec;
  fs::rename(temp, path, ec);
  fs::remove(request, ec);
}

// Crop RGBA buffer and optionally resize using simple nearest/box sampling.
std::vector<uint8_t> cropAndResizeRgba(const std::vector<uint8_t> &src, int sw,
                                       int sh, int cx, int cy, int cw, int ch,
                                       int targetW, int targetH, int &outW,
                                       int &outH) {
  cx = std::clamp(cx, 0, std::max(0, sw - 1));
  cy = std::clamp(cy, 0, std::max(0, sh - 1));
  cw = std::clamp(cw, 1, sw - cx);
  ch = std::clamp(ch, 1, sh - cy);
  outW = targetW > 0 ? std::clamp(targetW, 16, 4096) : cw;
  outH = targetH > 0 ? std::clamp(targetH, 16, 4096) : ch;
  std::vector<uint8_t> dst(size_t(outW) * size_t(outH) * 4u);
  for (int y = 0; y < outH; ++y) {
    int sy = cy + (int64_t(y) * ch) / outH;
    for (int x = 0; x < outW; ++x) {
      int sx = cx + (int64_t(x) * cw) / outW;
      size_t sIdx = (size_t(sy) * size_t(sw) + size_t(sx)) * 4u;
      size_t dIdx = (size_t(y) * size_t(outW) + size_t(x)) * 4u;
      dst[dIdx + 0] = src[sIdx + 0];
      dst[dIdx + 1] = src[sIdx + 1];
      dst[dIdx + 2] = src[sIdx + 2];
      dst[dIdx + 3] = src[sIdx + 3];
    }
  }
  return dst;
}

} // namespace

namespace mcp {

class EditorMcpHost final : public McpHost {
  Editor &e;
  mcp::EventLog &eventLog;
  mcp::BuildStatus &bStatus;
  std::deque<mcp::RuntimeInputCommand> &inputQueue;

public:
  EditorMcpHost(Editor &ed, mcp::EventLog &ev, mcp::BuildStatus &bs,
                std::deque<mcp::RuntimeInputCommand> &iq)
      : e(ed), eventLog(ev), bStatus(bs), inputQueue(iq) {}

  Project &doc() override { return e.doc; }
  const Project &doc() const override { return e.doc; }
  UndoHistory &undo() override { return e.undo; }
  SelectionState &selection() override { return e.selection; }
  EditorPrefs &prefs() override { return e.prefs; }
  fs::path projectFile() const override { return e.current; }
  fs::path projectRoot() const override {
    return e.current.empty() ? e.assets.root : e.current.parent_path();
  }
  fs::path homeDir() const override { return e.homeDir; }
  bool isDirty() const override { return e.dirty; }
  void markDirty() override { e.markDirty(); }
  void clearDirty() override { e.dirty = false; }
  double now() const override { return glfwGetTime(); }

  bool isPlaying() const override { return e.playState.active; }
  bool isPaused() const override { return e.playState.paused; }
  void setPaused(bool paused) override { e.playState.paused = paused; }
  void requestStepFrame() override { e.playState.singleFrame = true; }
  Game *liveGame() override { return e.playState.game.get(); }
  const Game *liveGame() const override { return e.playState.game.get(); }
  void startPlay() override { e.play(true); }
  void stopPlay() override { e.play(false); }
  void tickPlayFixed(int ticks, const Actions &a) override {
    if (!e.playState.game)
      return;
    for (int i = 0; i < ticks; ++i)
      e.playState.game->tickFixed(1.f / 60.f, a);
  }

  int createObject(Object o, bool recordUndo) override {
    return e.createObject(std::move(o), recordUndo);
  }
  bool deleteObject(int id, bool recordUndo) override {
    return e.deleteObject(id, recordUndo);
  }
  void selectObject(int id) override { e.selectObject(id); }
  void focusObject(int id) override { e.focusObject(id); }
  void performUndo() override { e.performUndo(); }
  void performRedo() override { e.performRedo(); }
  std::vector<Mesh> acquireAsset(const fs::path &path) override {
    auto ids = e.engine.acquireAsset(path);
    if (!ids.empty())
      e.pickCache.ensureLoaded(path);
    return ids;
  }
  void releaseMesh(Mesh mesh) override { e.engine.release(mesh); }
  void invalidateAsset(const fs::path &path) override {
    e.engine.invalidateAsset(path);
    e.pickCache.invalidate(path);
  }
  PickModelCache *pickCache() override { return &e.pickCache; }
  const PickModelCache *pickCache() const override { return &e.pickCache; }
  const Rig *rig(Mesh mesh) const override { return e.engine.rig(mesh); }
  size_t pendingImports() const override { return e.assets.queue.size(); }
  void queueImport(const fs::path &path) override { e.import(path); }
  void refreshAssets() override { e.refresh(); }

  void newProject(const fs::path &folder) override { e.createProject(folder); }
  void openProject(const fs::path &file, bool replace) override {
    e.openProject(file, replace, false);
  }
  void saveProject(const fs::path &file, bool autosave) override {
    e.persist(file, autosave);
  }
  std::vector<fs::path> recentProjects() const override { return e.recent; }
  void startBuild(const fs::path &outDir) override {
    bStatus.running = true;
    bStatus.succeeded = false;
    bStatus.outputPath = utf(outDir);
    bStatus.startTime = glfwGetTime();
    e.build(outDir);
    bStatus.running = false;
    bStatus.endTime = glfwGetTime();
    bStatus.message = e.status;
    bStatus.succeeded = fs::exists(outDir / "Game.exe");
  }
  mcp::BuildStatus buildStatus() const override { return bStatus; }

  void applyPreset(const std::string &name) override { e.applyPreset(name); }
  void savePreset(const std::string &name) override { e.savePreset(name); }
  std::vector<std::string> listPresets() const override {
    std::vector<std::string> out;
    for (const auto &p : stylePresets())
      out.push_back(p.name);
    for (const auto &f : e.userPresets())
      out.push_back(utf(f.stem()));
    return out;
  }

  std::string gpuName() const override { return e.gpu; }
  std::string presentMode() const override { return e.engine.presentMode(); }
  bool vsync() const override { return e.engine.vsync(); }
  void setVsync(bool v) override { e.engine.setVsync(v); }
  std::pair<uint32_t, uint32_t> extent() const override {
    return e.engine.extent();
  }
  Engine::MemoryStats memoryStats() const override {
    return e.engine.memoryStats();
  }
  Frame lastFrame() const override { return e.stats; }
  float framerate() const override { return ImGui::GetIO().Framerate; }
  std::array<float, 4> viewportRect() const override {
    return {e.viewport.rect.x, e.viewport.rect.y, e.viewport.rect.w,
            e.viewport.rect.h};
  }
  void requestScreenshot(mcp::ViewportShotRequest) override {}
  void enqueueRuntimeInput(mcp::RuntimeInputCommand cmd) override {
    inputQueue.push_back(std::move(cmd));
  }
  void clearRuntimeInput() override { inputQueue.clear(); }
  bool hasPendingRuntimeInput() const override { return !inputQueue.empty(); }

  const std::deque<std::string> &logs() const override { return e.log; }
  void logMessage(const std::string &msg) override { e.message(msg); }
  mcp::EventLog &events() override { return eventLog; }
  uint64_t nextRevision() const override { return e.undo.revision(); }
  std::string status() const override { return e.status; }
  bool hasEngine() const override { return true; }
  Engine *enginePtr() override { return &e.engine; }
};

} // namespace mcp

namespace {

struct BridgeRuntime {
  mcp::Dispatcher dispatcher;
  mcp::EventLog events;
  mcp::BuildStatus buildStatus;
  std::deque<mcp::RuntimeInputCommand> inputQueue;
  std::string shotMode = "editor";
  int shotWidth = 0;
  int shotHeight = 0;
};

BridgeRuntime &bridgeState() {
  static BridgeRuntime s;
  return s;
}

} // namespace

void Editor::connectBridge() {
  if (!bridge.empty())
    return;
  auto &br = bridgeState();
  (void)br;
  bridge =
      fs::path(_wgetenv(L"LOCALAPPDATA")) / "FarReach" / "Bridge" /
      ("FarReach-" + std::to_string(GetCurrentProcessId()) + "-" + newGuid());
  fs::create_directories(bridge);
  notify("MCP 2.0 подключён (PID " + std::to_string(GetCurrentProcessId()) + ")");
}

void Editor::serviceBridge() {
  if (bridge.empty() || !shotRequest.empty() || glfwGetTime() < nextBridge)
    return;
  nextBridge = glfwGetTime() + 0.035;
  std::error_code ec;
  auto &br = bridgeState();
  for (auto &entry : fs::directory_iterator(bridge, ec)) {
    auto file = entry.path();
    if (file.extension() != ".request")
      continue;
    try {
      std::ifstream in(file);
      auto req = Json::parse(in);
      in.close();
      auto op = req.at("op").get<std::string>();
      if (op == "shot" || op == "viewport.screenshot") {
        br.shotMode = req.value("mode", std::string{"editor"});
        br.shotWidth = req.value("width", 0);
        br.shotHeight = req.value("height", 0);
        if (br.shotMode == "object" && req.contains("entity")) {
          mcp::EditorMcpHost host(*this, br.events, br.buildStatus, br.inputQueue);
          auto re = mcp::resolveEntity(host, req.at("entity"));
          if (re.editIndex >= 0)
            focusObject(re.editIndex);
        }
        shotRequest = file;
        return;
      }
      mcp::EditorMcpHost host(*this, br.events, br.buildStatus, br.inputQueue);
      Json result = br.dispatcher.dispatch(host, req);
      writeReply(file, {{"result", std::move(result)},
                        {"protocol", mcp::kProtocolVersion}});
    } catch (const mcp::McpError &e) {
      writeReply(file, {{"error", e.what()},
                        {"errorDetail", e.toJson()},
                        {"protocol", mcp::kProtocolVersion}});
    } catch (const std::exception &e) {
      writeReply(file, {{"error", e.what()},
                        {"errorDetail", {{"code", "error"}, {"message", e.what()}}},
                        {"protocol", mcp::kProtocolVersion}});
    }
    break;
  }
}

void Editor::finishCapture(const std::vector<uint8_t> &pixels) {
  auto &br = bridgeState();
  auto name = shotRequest;
  name.replace_extension(".png");
  auto [ew, eh] = engine.extent();
  int outW = int(ew), outH = int(eh);
  std::vector<uint8_t> processed;
  const uint8_t *writePtr = pixels.data();

  if (!pixels.empty() &&
      (br.shotMode == "scene" || br.shotMode == "game" ||
       br.shotMode == "object" || br.shotWidth > 0 || br.shotHeight > 0)) {
    auto &io = ImGui::GetIO();
    float sx = io.DisplaySize.x > 1.f ? float(ew) / io.DisplaySize.x : 1.f;
    float sy = io.DisplaySize.y > 1.f ? float(eh) / io.DisplaySize.y : 1.f;
    int cx = 0, cy = 0, cw = int(ew), ch = int(eh);
    if (br.shotMode == "scene" || br.shotMode == "game" ||
        br.shotMode == "object") {
      cx = int(viewport.rect.x * sx);
      cy = int(viewport.rect.y * sy);
      cw = std::max(16, int(viewport.rect.w * sx));
      ch = std::max(16, int(viewport.rect.h * sy));
    }
    processed = cropAndResizeRgba(pixels, int(ew), int(eh), cx, cy, cw, ch,
                                  br.shotWidth, br.shotHeight, outW, outH);
    writePtr = processed.data();
  }

  std::ofstream stream(name, std::ios::binary);
  auto write = [](void *ctx, void *data, int count) {
    static_cast<std::ofstream *>(ctx)->write(static_cast<char *>(data), count);
  };
  bool ok = !pixels.empty() &&
            stbi_write_png_to_func(write, &stream, outW, outH, 4, writePtr, 0);
  stream.close();
  ok = ok && stream.good();
  writeReply(shotRequest,
             ok ? Json{{"result", {{"ok", true}, {"width", outW}, {"height", outH},
                                   {"mode", br.shotMode}}}}
                : Json{{"error", "Readback failed"}});
  shotRequest.clear();
  br.shotMode = "editor";
  br.shotWidth = br.shotHeight = 0;
}

} // namespace fr

#else

namespace fr {
void Editor::connectBridge() {
  notify("MCP отключён при сборке (FARREACH_ENABLE_MCP=OFF).", true);
}
void Editor::serviceBridge() {}
void Editor::finishCapture(const std::vector<uint8_t> &) {
  shotRequest.clear();
}
} // namespace fr

#endif
