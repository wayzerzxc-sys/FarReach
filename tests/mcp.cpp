#include "mcp/Dispatcher.hpp"
#include "mcp/Protocol.hpp"
#include <Game.hpp>
#include <Reflection.hpp>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#define CHECK(expr)                                                            \
  do {                                                                         \
    if (!(expr)) {                                                             \
      std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr);             \
      return 1;                                                                \
    }                                                                          \
  } while (0)

using namespace fr;
using namespace fr::mcp;

namespace {

// Minimal headless McpHost exercising the exact same Dispatcher / Registry /
// Transactions / ScriptTools pipeline as the live editor without needing Vulkan.
struct HeadlessHost final : McpHost {
  Project proj;
  UndoHistory undoHist;
  SelectionState sel;
  EditorPrefs edPrefs;
  fs::path root;
  bool dirtyFlag = false;
  std::deque<std::string> logLines;
  EventLog evLog;
  BuildStatus bStatus;
  double clock = 0.0;
  bool playingFlag = false;
  std::unique_ptr<Game> game;
  Frame mockFrame{};
  PickModelCache pickModelCache;

  explicit HeadlessHost(fs::path r) : root(std::move(r)) {
    fs::create_directories(root);
  }
  Project &doc() override { return proj; }
  const Project &doc() const override { return proj; }
  UndoHistory &undo() override { return undoHist; }
  SelectionState &selection() override { return sel; }
  EditorPrefs &prefs() override { return edPrefs; }
  fs::path projectFile() const override { return root / "Test.frproj"; }
  fs::path projectRoot() const override { return root; }
  fs::path homeDir() const override { return root; }
  bool isDirty() const override { return dirtyFlag; }
  void markDirty() override { dirtyFlag = true; }
  void clearDirty() override { dirtyFlag = false; }
  double now() const override { return clock; }

  bool isPlaying() const override { return playingFlag && game != nullptr; }
  bool isPaused() const override { return false; }
  void setPaused(bool) override {}
  void requestStepFrame() override {}
  Game *liveGame() override { return game.get(); }
  const Game *liveGame() const override { return game.get(); }
  void startPlay() override {
    Camera cam;
    cam.position = {0.0, 2.0, 8.0};
    cam.rotation = orientation(0.f, -10.f);
    game = std::make_unique<Game>(proj.objects, cam,
                                  [this](std::string m) { logLines.push_back(std::move(m)); },
                                  root / "saves", false, root);
    playingFlag = true;
  }
  void stopPlay() override {
    playingFlag = false;
    game.reset();
  }
  void tickPlayFixed(int ticks, const Actions &a) override {
    if (!game) return;
    for (int i = 0; i < ticks; ++i)
      game->tickFixed(1.f / 60.f, a);
  }

  int createObject(Object o, bool recordUndo) override {
    proj.objects.push_back(std::move(o));
    int idx = int(proj.objects.size()) - 1;
    if (recordUndo)
      undoHist.recordCreate(proj.objects[idx], idx, "Create");
    sel.selectSingle(proj.objects, idx);
    dirtyFlag = true;
    return idx;
  }
  bool deleteObject(int id, bool recordUndo) override {
    if (id < 0 || id >= int(proj.objects.size()))
      return false;
    if (recordUndo)
      undoHist.recordDelete(proj.objects[id], id, "Delete");
    proj.objects.erase(proj.objects.begin() + id);
    sel.syncIndices(proj.objects);
    dirtyFlag = true;
    return true;
  }
  void selectObject(int id) override { sel.selectSingle(proj.objects, id); }
  void focusObject(int) override {}
  void performUndo() override {}
  void performRedo() override {}
  std::vector<Mesh> acquireAsset(const fs::path &) override { return {}; }
  void releaseMesh(Mesh) override {}
  void invalidateAsset(const fs::path &p) override { pickModelCache.invalidate(p); }
  PickModelCache *pickCache() override { return &pickModelCache; }
  const PickModelCache *pickCache() const override { return &pickModelCache; }
  const Rig *rig(Mesh) const override { return nullptr; }
  size_t pendingImports() const override { return 0; }
  void queueImport(const fs::path &) override {}
  void refreshAssets() override {}
  void newProject(const fs::path &dir) override { ensureProjectLayout(dir); }
  void openProject(const fs::path &file, bool) override { proj = readProject(file); }
  void saveProject(const fs::path &p, bool backup) override {
    if (backup) {
      auto dest = projectAutosavePath(p);
      std::error_code ec;
      fs::create_directories(dest.parent_path(), ec);
      writeProject(dest, proj);
      return;
    }
    writeProject(p, proj);
    std::error_code ec;
    fs::remove(projectAutosavePath(p), ec);
    ec.clear();
    fs::remove(legacyProjectAutosavePath(p), ec);
  }
  std::vector<fs::path> recentProjects() const override { return {}; }
  void startBuild(const fs::path &) override {}
  BuildStatus buildStatus() const override { return bStatus; }
  void applyPreset(const std::string &) override {}
  void savePreset(const std::string &) override {}
  std::vector<std::string> listPresets() const override { return {}; }
  std::string gpuName() const override { return "Headless"; }
  std::string presentMode() const override { return "None"; }
  bool vsync() const override { return false; }
  void setVsync(bool) override {}
  std::pair<uint32_t, uint32_t> extent() const override { return {1280, 720}; }
  Engine::MemoryStats memoryStats() const override { return {}; }
  Frame lastFrame() const override { return mockFrame; }
  float framerate() const override { return 60.f; }
  std::array<float, 4> viewportRect() const override { return {0, 0, 1280, 720}; }
  void requestScreenshot(ViewportShotRequest) override {}
  void enqueueRuntimeInput(RuntimeInputCommand) override {}
  void clearRuntimeInput() override {}
  bool hasPendingRuntimeInput() const override { return false; }
  const std::deque<std::string> &logs() const override { return logLines; }
  void logMessage(const std::string &m) override { logLines.push_back(m); }
  EventLog &events() override { return evLog; }
  uint64_t nextRevision() const override { return undoHist.revision(); }
  std::string status() const override { return "OK"; }
  bool hasEngine() const override { return false; }
  Engine *enginePtr() override { return nullptr; }
};

// Temporary test component covering EVERY supported Reflection type!
struct TestVehicleController {
  bool turbo = false;
  int gears = 6;
  float maxSpeed = 42.0f;
  double odometer = 100.5;
  std::string label = "Sedan";
  int driveMode = 1; // 0=FWD, 1=RWD, 2=AWD
  glm::vec2 wheelSize{0.35f, 0.25f};
  glm::vec3 centerOfMass{0.f, -0.3f, 0.f};
  glm::dvec3 homePos{10.0, 0.0, -5.0};
  glm::vec4 trim{1.f, 0.5f, 0.25f, 1.f};
  glm::quat mountRot{1.f, 0.f, 0.f, 0.f};
  glm::vec3 paintColor{0.8f, 0.1f, 0.1f};
  std::string meshAsset = "Models/Car.glb";
  std::string driverGuid = "";
  std::string serial = "TEST-001";
  std::vector<double> ratios = {3.2, 2.1, 1.4};
  std::map<std::string, double> tuning = {{"grip", 0.9}};
  double boostPower = 50.0;
};

void registerTestVehicle() {
  ComponentDesc d;
  d.name = "TestVehicleController";
  d.category = "Test";
  d.description = "Temporary extensibility test component covering all reflection types.";
  d.schemaVersion = 2;
  d.dependencies = {"PhysicsBody"};
  d.notifySubsystems = {"physics"};

  FieldDesc speedF{"maxSpeed", "Max Speed", "Top forward speed.", FieldType::Float, "m/s", 42.0f};
  speedF.hasMin = true; speedF.min = 1.0;
  speedF.hasMax = true; speedF.max = 200.0;

  FieldDesc driveF{"driveMode", "Drive Mode", "Drivetrain layout.", FieldType::Enum, "", ReflectValue::makeEnum(int64_t(1))};
  driveF.enumValues = {{0, "FWD", "Front"}, {1, "RWD", "Rear"}, {2, "AWD", "All"}};

  FieldDesc serialF{"serial", "Serial", "Read-only VIN.", FieldType::String, "", std::string("TEST-001")};
  serialF.readOnly = true;

  FieldDesc ratiosF{"ratios", "Ratios", "Gear ratios.", FieldType::Array};
  ratiosF.elementType = FieldType::Double;

  FieldDesc tuningF{"tuning", "Tuning", "Numeric tuning map.", FieldType::Map};
  tuningF.mapValueType = FieldType::Double;

  FieldDesc engineF{"engine", "Engine", "Nested struct.", FieldType::Struct};
  engineF.fields = {
      {"boostPower", "Boost", "Boost power.", FieldType::Double, "kW", 50.0},
  };

  d.fields = {
      {"turbo", "Turbo", "Enable turbo.", FieldType::Bool, "", false},
      {"gears", "Gears", "Gear count.", FieldType::Int, "", int64_t(6)},
      speedF,
      {"odometer", "Odometer", "Distance.", FieldType::Double, "km", 100.5},
      {"label", "Label", "Vehicle label.", FieldType::String, "", std::string("Sedan")},
      driveF,
      {"wheelSize", "Wheel Size", "Radius/width.", FieldType::Vec2, "m", glm::vec2{0.35f, 0.25f}},
      {"centerOfMass", "CoM", "Center of mass.", FieldType::Vec3, "m", glm::vec3{0.f, -0.3f, 0.f}},
      {"homePos", "Home", "Home world pos.", FieldType::DVec3, "m", glm::dvec3{10.0, 0.0, -5.0}},
      {"trim", "Trim", "Trim vector.", FieldType::Vec4, "", glm::vec4{1.f, 0.5f, 0.25f, 1.f}},
      {"mountRot", "Mount Rot", "Quaternion.", FieldType::Quat, "", glm::quat{1, 0, 0, 0}},
      {"paintColor", "Paint", "RGB color.", FieldType::Color, "", ReflectValue::makeColor(glm::vec3{0.8f, 0.1f, 0.1f})},
      {"meshAsset", "Mesh", "Model asset.", FieldType::Asset, "", ReflectValue::makeAsset("Models/Car.glb")},
      {"driverGuid", "Driver", "Driver entity.", FieldType::Entity, "", ReflectValue::makeEntity("")},
      serialF,
      ratiosF,
      tuningF,
      engineF,
  };

  auto toMap = [](const TestVehicleController &v) -> ReflectMap {
    ReflectArray ratios;
    for (double r : v.ratios) ratios.push_back(r);
    ReflectMap tuning;
    for (const auto &[k, val] : v.tuning) tuning[k] = val;
    return {
        {"turbo", v.turbo},
        {"gears", int64_t(v.gears)},
        {"maxSpeed", double(v.maxSpeed)},
        {"odometer", v.odometer},
        {"label", v.label},
        {"driveMode", ReflectValue::makeEnum(int64_t(v.driveMode))},
        {"wheelSize", v.wheelSize},
        {"centerOfMass", v.centerOfMass},
        {"homePos", v.homePos},
        {"trim", v.trim},
        {"mountRot", v.mountRot},
        {"paintColor", ReflectValue::makeColor(v.paintColor)},
        {"meshAsset", ReflectValue::makeAsset(v.meshAsset)},
        {"driverGuid", ReflectValue::makeEntity(v.driverGuid)},
        {"serial", v.serial},
        {"ratios", ReflectValue(std::move(ratios))},
        {"tuning", ReflectValue(std::move(tuning), FieldType::Map)},
        {"engine", ReflectValue::makeStruct({{"boostPower", v.boostPower}})},
    };
  };

  auto fromMap = [](TestVehicleController &v, const ReflectMap &m, ReflectError &) -> bool {
    if (auto it = m.find("turbo"); it != m.end()) v.turbo = it->second.asBool();
    if (auto it = m.find("gears"); it != m.end()) v.gears = int(it->second.asInt());
    if (auto it = m.find("maxSpeed"); it != m.end()) v.maxSpeed = float(it->second.asDouble());
    if (auto it = m.find("odometer"); it != m.end()) v.odometer = it->second.asDouble();
    if (auto it = m.find("label"); it != m.end()) v.label = it->second.asString();
    if (auto it = m.find("driveMode"); it != m.end()) v.driveMode = int(it->second.asInt());
    if (auto it = m.find("wheelSize"); it != m.end() && it->second.isArray()) {
      auto &a = std::get<ReflectArray>(it->second.data);
      if (a.size() >= 2) v.wheelSize = {float(a[0].asDouble()), float(a[1].asDouble())};
    } else if (auto it2 = m.find("wheelSize"); it2 != m.end()) {
      if (auto *p = std::get_if<glm::vec2>(&it2->second.data)) v.wheelSize = *p;
    }
    if (auto it = m.find("centerOfMass"); it != m.end()) {
      if (auto *p = std::get_if<glm::vec3>(&it->second.data)) v.centerOfMass = *p;
      else if (auto *a = std::get_if<ReflectArray>(&it->second.data); a && a->size() >= 3)
        v.centerOfMass = {float((*a)[0].asDouble()), float((*a)[1].asDouble()), float((*a)[2].asDouble())};
    }
    if (auto it = m.find("homePos"); it != m.end()) {
      if (auto *p = std::get_if<glm::dvec3>(&it->second.data)) v.homePos = *p;
      else if (auto *a = std::get_if<ReflectArray>(&it->second.data); a && a->size() >= 3)
        v.homePos = {(*a)[0].asDouble(), (*a)[1].asDouble(), (*a)[2].asDouble()};
    }
    if (auto it = m.find("paintColor"); it != m.end()) {
      if (auto *p = std::get_if<glm::vec3>(&it->second.data)) v.paintColor = *p;
      else if (auto *a = std::get_if<ReflectArray>(&it->second.data); a && a->size() >= 3)
        v.paintColor = {float((*a)[0].asDouble()), float((*a)[1].asDouble()), float((*a)[2].asDouble())};
    }
    if (auto it = m.find("meshAsset"); it != m.end()) v.meshAsset = it->second.asString();
    if (auto it = m.find("driverGuid"); it != m.end()) v.driverGuid = it->second.asString();
    if (auto it = m.find("ratios"); it != m.end() && it->second.isArray()) {
      v.ratios.clear();
      for (const auto &r : std::get<ReflectArray>(it->second.data))
        v.ratios.push_back(r.asDouble());
    }
    if (auto it = m.find("tuning"); it != m.end() && it->second.isMap()) {
      v.tuning.clear();
      for (const auto &[k, val] : std::get<ReflectMap>(it->second.data))
        v.tuning[k] = val.asDouble();
    }
    if (auto it = m.find("engine"); it != m.end() && it->second.isMap()) {
      auto &em = std::get<ReflectMap>(it->second.data);
      if (auto b = em.find("boostPower"); b != em.end())
        v.boostPower = b->second.asDouble();
    }
    return true;
  };

  ReflectionRegistry::bindCustomStorage<TestVehicleController>(d, toMap, fromMap);

  d.actions.push_back({
      "boost", "Double maxSpeed temporarily.", true, true, true,
      {{"factor", "Factor", "Speed multiplier.", FieldType::Double, "x", 1.5}},
      "double",
      [](ActionContext &ctx, const ReflectMap &args, ReflectValue &out, ReflectError &err) {
        double factor = args.contains("factor") ? args.at("factor").asDouble(1.5) : 1.5;
        if (!ctx.target.object) {
          err = {"invalid_target", "Expected edit object", ""};
          return false;
        }
        ReflectMap m;
        if (!readExtensionMap(*ctx.target.object, "TestVehicleController", m)) {
          err = {"not_found", "Component missing", ""};
          return false;
        }
        double next = m["maxSpeed"].asDouble(42.0) * factor;
        m["maxSpeed"] = next;
        writeExtensionMap(*ctx.target.object, "TestVehicleController", m);
        out = next;
        ctx.notify("physics");
        return true;
      }});

  ReflectionRegistry::instance().registerComponent(std::move(d));
}

void expectThrow(std::function<void()> fn, const char *code, const char *what) {
  try {
    fn();
  } catch (const McpError &e) {
    if (e.code == code)
      return;
    std::fprintf(stderr, "FAIL %s: expected code '%s', got '%s' (%s)\n",
                 what, code, e.code.c_str(), e.what());
    std::abort();
  }
  std::fprintf(stderr, "FAIL %s: expected McpError('%s'), but succeeded\n", what, code);
  std::abort();
}

} // namespace

int main() try {
  fs::path tempRoot = fs::temp_directory_path() / ("farreach_mcp_test_" + newGuid());
  HeadlessHost host(tempRoot);
  Dispatcher dispatcher;

  // Confirm TestVehicleController is NOT present in production metadata by default!
  CHECK(ReflectionRegistry::instance().findComponent("TestVehicleController") == nullptr);

  // Register temporary component WITHOUT modifying Dispatcher or Python MCP server.
  registerTestVehicle();

  // 1. Auto-discovery via capabilities / schema.list / schema.search / schema.get
  Json caps = dispatcher.dispatch(host, {{"op", "capabilities"}});
  bool foundInCaps = false;
  for (const auto &c : caps["components"])
    if (c == "TestVehicleController") foundInCaps = true;
  CHECK(foundInCaps);

  Json search = dispatcher.dispatch(host, {{"op", "schema.search"}, {"query", "TestVehicle"}});
  CHECK(search["total"].get<int>() == 1);
  Json realVehSearch = dispatcher.dispatch(host, {{"op", "schema.search"}, {"query", "Vehicle"}});
  CHECK(realVehSearch["total"].get<int>() >= 2);

  Json schema = dispatcher.dispatch(host, {{"op", "schema.get"}, {"type", "TestVehicleController"}});
  CHECK(schema["schema"]["fields"].size() == 18);
  CHECK(schema["schema"]["actions"].size() == 1);
  CHECK(schema["schema"]["schemaVersion"].get<int>() == 2);

  // 2. Create entities & component CRUD
  Json car = dispatcher.dispatch(host, {{"op", "entity.create"}, {"name", "CarA"}});
  std::string carGuid = car["guid"].get<std::string>();

  dispatcher.dispatch(host, {
      {"op", "component.add"},
      {"entity", carGuid},
      {"type", "TestVehicleController"},
      {"properties", {{"turbo", true}, {"maxSpeed", 88.5}, {"driveMode", 2},
                      {"label", "Coupe"}, {"engine", {{"boostPower", 120.0}}}}}});

  // Validation rejects out-of-range, read-only, invalid enum, unknown field!
  expectThrow([&] {
    dispatcher.dispatch(host, {{"op", "component.set"}, {"entity", carGuid},
                               {"type", "TestVehicleController"},
                               {"properties", {{"maxSpeed", 9999.0}}}});
  }, "out_of_range", "out_of_range check");

  expectThrow([&] {
    dispatcher.dispatch(host, {{"op", "component.set"}, {"entity", carGuid},
                               {"type", "TestVehicleController"},
                               {"properties", {{"serial", "HACKED"}}}});
  }, "read_only_field", "read_only check");

  expectThrow([&] {
    dispatcher.dispatch(host, {{"op", "component.set"}, {"entity", carGuid},
                               {"type", "TestVehicleController"},
                               {"properties", {{"driveMode", 99}}}});
  }, "invalid_enum", "invalid_enum check");

  expectThrow([&] {
    dispatcher.dispatch(host, {{"op", "component.set"}, {"entity", carGuid},
                               {"type", "TestVehicleController"},
                               {"properties", {{"noSuchField", 123}}}});
  }, "unknown_field", "unknown_field check");

  // Get & invoke action
  Json got = dispatcher.dispatch(host, {{"op", "component.get"}, {"entity", carGuid},
                                        {"type", "TestVehicleController"}});
  CHECK(got["properties"]["turbo"].get<bool>() == true);
  CHECK(got["properties"]["label"].get<std::string>() == "Coupe");
  CHECK(got["properties"]["engine"]["boostPower"].get<double>() == 120.0);

  Json boosted = dispatcher.dispatch(host, {{"op", "component.invoke"}, {"entity", carGuid},
                                            {"type", "TestVehicleController"},
                                            {"action", "boost"}, {"arguments", {{"factor", 2.0}}}});
  CHECK(boosted["result"].get<double>() == 177.0);

  // Copy, Reset, Remove
  Json car2 = dispatcher.dispatch(host, {{"op", "entity.create"}, {"name", "CarB"}});
  std::string car2Guid = car2["guid"].get<std::string>();
  dispatcher.dispatch(host, {{"op", "component.copy"}, {"source", carGuid},
                             {"target", car2Guid}, {"type", "TestVehicleController"}});
  Json got2 = dispatcher.dispatch(host, {{"op", "component.get"}, {"entity", car2Guid},
                                         {"type", "TestVehicleController"}});
  CHECK(got2["properties"]["label"].get<std::string>() == "Coupe");

  dispatcher.dispatch(host, {{"op", "component.reset"}, {"entity", car2Guid},
                             {"type", "TestVehicleController"}});
  Json reset2 = dispatcher.dispatch(host, {{"op", "component.get"}, {"entity", car2Guid},
                                           {"type", "TestVehicleController"}});
  CHECK(reset2["properties"]["label"].get<std::string>() == "Sedan");

  // 3. Round-trip DTO <-> EnTT Registry via spawnObject / exportObject!
  entt::registry reg;
  entt::entity ent = spawnObject(reg, host.proj.objects[0]);
  CHECK(reg.all_of<TestVehicleController>(ent));
  CHECK(reg.get<TestVehicleController>(ent).turbo == true);
  Object exported = exportObject(reg, ent);
  CHECK(hasExtensionMap(exported, "TestVehicleController"));

  // 4. Round-trip .frproj serialization
  fs::path projFile = tempRoot / "RoundTrip.frproj";
  writeProject(projFile, host.proj);
  Project reloaded = readProject(projFile);
  CHECK(reloaded.objects.size() == 2);
  CHECK(hasExtensionMap(reloaded.objects[0], "TestVehicleController"));

  dispatcher.dispatch(host, {{"op", "component.remove"}, {"entity", car2Guid},
                             {"type", "TestVehicleController"}});
  expectThrow([&] {
    dispatcher.dispatch(host, {{"op", "component.get"}, {"entity", car2Guid},
                               {"type", "TestVehicleController"}});
  }, "not_found", "removed check");

  // 5. Batch with $ref, dry_run, atomic rollback, and rejection of irreversible ops
  size_t countBefore = host.proj.objects.size();
  Json dry = dispatcher.dispatch(host, {
      {"op", "batch"}, {"dry_run", true}, {"atomic", true},
      {"commands", {
          {{"op", "entity.create"}, {"ref", "tmp"}, {"name", "DryCar"}},
          {{"op", "component.add"}, {"entity", "$tmp"}, {"type", "TestVehicleController"},
           {"properties", {{"maxSpeed", 55.0}}}}
      }}});
  CHECK(dry["ok"].get<bool>() == true);
  CHECK(dry["dryRun"].get<bool>() == true);
  CHECK(host.proj.objects.size() == countBefore);

  Json rolled = dispatcher.dispatch(host, {
      {"op", "batch"}, {"atomic", true},
      {"commands", {
          {{"op", "entity.create"}, {"ref", "bad"}, {"name", "ShouldRollback"}},
          {{"op", "component.add"}, {"entity", "$bad"}, {"type", "TestVehicleController"},
           {"properties", {{"maxSpeed", 99999.0}}}}
      }}});
  CHECK(rolled["ok"].get<bool>() == false);
  CHECK(rolled["rolledBack"].get<bool>() == true);
  CHECK(rolled["failedIndex"].get<int>() == 1);
  CHECK(host.proj.objects.size() == countBefore);

  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "batch"}, {"atomic", true},
        {"commands", {{{"op", "project.save"}}}}});
  }, "atomic_rejected", "irreversible op in atomic batch");

  size_t undoBefore = host.undoHist.stepCount();
  Json okBatch = dispatcher.dispatch(host, {
      {"op", "batch"}, {"atomic", true},
      {"commands", {
          {{"op", "entity.create"}, {"ref", "fleet1"}, {"name", "Fleet1"}},
          {{"op", "component.add"}, {"entity", "$fleet1"}, {"type", "TestVehicleController"},
           {"properties", {{"label", "Truck"}}}},
          {{"op", "component.add"}, {"entity", "$fleet1"}, {"type", "Light"},
           {"properties", {{"power", 25.0}}}}
      }}});
  CHECK(okBatch["ok"].get<bool>() == true);
  CHECK(host.proj.objects.size() == countBefore + 1);
  CHECK(host.undoHist.stepCount() == undoBefore + 1); // ONE Undo entry for entire batch!

  // 6. Lua syntax validation & project confinement
  Json goodLua = dispatcher.dispatch(host, {
      {"op", "script.validate"}, {"content", "function start()\n  return 1 + 2\nend"}});
  CHECK(goodLua["valid"].get<bool>() == true);

  Json badLua = dispatcher.dispatch(host, {
      {"op", "script.validate"}, {"content", "function start()\n  local x =\nend"}});
  CHECK(badLua["valid"].get<bool>() == false);
  CHECK(badLua["line"].get<int>() > 0);

  expectThrow([&] {
    dispatcher.dispatch(host, {{"op", "script.create"}, {"path", "../escape.lua"},
                               {"content", "return 1"}});
  }, "access_denied", "script path escape");

  Json createdScript = dispatcher.dispatch(host, {
      {"op", "script.create"}, {"path", "Scripts/Hello.lua"},
      {"content", "function start()\n  return 42\nend\n"}});
  CHECK(createdScript["valid"].get<bool>() == true);

  // 7. Strict PhysicsBody collider & compoundShapes validation
  Json physEnt = dispatcher.dispatch(host, {{"op", "entity.create"}, {"name", "PhysVal"}});
  std::string physGuid = physEnt["guid"].get<std::string>();
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "component.add"}, {"entity", physGuid}, {"type", "PhysicsBody"},
        {"properties", {{"type", "Static"}, {"collider", "spher"}}}});
  }, "invalid_enum", "typo collider string rejected");
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "component.add"}, {"entity", physGuid}, {"type", "PhysicsBody"},
        {"properties", {{"type", "Static"}, {"collider", 99}}}});
  }, "invalid_enum", "out-of-range collider int rejected");
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "component.add"}, {"entity", physGuid}, {"type", "PhysicsBody"},
        {"properties", {{"type", "Dynamic"}, {"collider", "Mesh"}}}});
  }, "invalid_argument", "dynamic mesh collider rejected");
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "component.add"}, {"entity", physGuid}, {"type", "PhysicsBody"},
        {"properties", {{"type", "Dynamic"}, {"collider", "Compound"},
                        {"compoundShapes", Json::array({{{"shape", "compound"}}})}}}});
  }, "invalid_argument", "recursive compound child rejected");
  expectThrow([&] {
    dispatcher.dispatch(host, {{"op", "component.get"}, {"entity", physGuid},
                               {"type", "PhysicsBody"}});
  }, "not_found", "failed add must not partially attach PhysicsBody");

  dispatcher.dispatch(host, {
      {"op", "component.add"}, {"entity", physGuid}, {"type", "PhysicsBody"},
      {"properties", {{"type", "Dynamic"}, {"collider", "Compound"},
                      {"compoundShapes", Json::array({{{"shape", "sphere"}, {"size", {1.0, 1.0, 1.0}}}})}}}});
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "component.set"}, {"entity", physGuid}, {"type", "PhysicsBody"},
        {"properties", {{"collider", "bogus"}}}});
  }, "invalid_enum", "invalid collider on set rejected");
  Json pbAfter = dispatcher.dispatch(host, {
      {"op", "component.get"}, {"entity", physGuid}, {"type", "PhysicsBody"}});
  CHECK(pbAfter["properties"]["collider"].get<int64_t>() == int64_t(Collider::Compound));

  // 8. Diagnostics cpuWaitMs
  host.mockFrame.cpuMs = 4.25;
  host.mockFrame.cpuWaitMs = 1.75;
  host.mockFrame.gpuMs = 3.5;
  Json diag = dispatcher.dispatch(host, {{"op", "diagnostics"}});
  CHECK(std::abs(diag["frame"]["cpuMs"].get<double>() - 4.25) < 1e-6);
  CHECK(std::abs(diag["frame"]["cpuWaitMs"].get<double>() - 1.75) < 1e-6);
  CHECK(std::abs(diag["frame"]["gpuMs"].get<double>() - 3.5) < 1e-6);

  // 9. New subsystems registered & rejected outside Play Mode
  Json sysList = dispatcher.dispatch(host, {{"op", "system.list"}, {"detailed", true}});
  auto hasSys = [&](const char *n) {
    for (const auto &s : sysList["systems"])
      if (s["name"] == n) return true;
    return false;
  };
  CHECK(hasSys("nav"));
  CHECK(hasSys("world"));
  CHECK(hasSys("vehicle"));
  CHECK(hasSys("ragdoll"));
  CHECK(hasSys("camera"));
  CHECK(hasSys("animation"));

  for (const auto &pair : std::vector<std::pair<const char *, const char *>>{
           {"nav", "stats"},
           {"navigation", "build"},
           {"world", "save"},
           {"vehicle", "list"},
           {"ragdoll", "get"},
           {"camera", "ortho"},
           {"animation", "morph_list"},
           {"animation", "set_morph"},
           {"animation", "clear_morphs"},
           {"animation", "bone_offset"},
           {"animation", "clear_bone_offsets"},
           {"animation", "deform_get"},
           {"animation", "deform_set"},
           {"animation", "deform_clear"}}) {
    expectThrow([&] {
      dispatcher.dispatch(host, {{"op", "system.invoke"},
                                 {"name", pair.first},
                                 {"action", pair.second},
                                 {"arguments", {{"entity", physGuid}}}});
    }, "wrong_mode", pair.second);
  }

  // 10. Real Play Mode checks for nav, world, vehicle, ragdoll, animation, camera
  host.proj.objects.clear();
  {
    Object floor;
    floor.name = "Floor";
    floor.body = Body::Static;
    floor.collider = Collider::Box;
    floor.pos = {0.0, -0.5, 0.0};
    floor.size = {40.f, 1.f, 40.f};
    host.createObject(floor, false);
  }
  Object actor;
  actor.name = "Actor";
  actor.pos = {0.0, 0.0, 0.0};
  int actorIdx = host.createObject(actor, false);
  std::string actorGuid = host.proj.objects[actorIdx].guid;

  Object carObj;
  carObj.name = "DriveCar";
  carObj.pos = {6.0, 1.0, 0.0};
  Vehicle v;
  v.enabled = true;
  writeVehicle(carObj, v);
  int carIdx = host.createObject(carObj, false);
  std::string driveCarGuid = host.proj.objects[carIdx].guid;

  host.startPlay();
  host.tickPlayFixed(4, {});

  // Navigation
  Json navBuild = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "navigation"}, {"action", "build"},
      {"arguments", {{"cell", 0.25}, {"tileSizeCells", 32}}}});
  CHECK(navBuild["built"].get<bool>() == true);
  Json navGet = dispatcher.dispatch(host, {{"op", "system.get"}, {"name", "nav"}});
  CHECK(navGet["properties"]["built"].get<bool>() == true);
  Json navStats = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "nav"}, {"action", "stats"}});
  CHECK(navStats["tiles"].get<int>() > 0);
  Json pathRes = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "nav"}, {"action", "find_path"},
      {"arguments", {{"start", {0, 0, 0}}, {"goal", {5, 0, 5}}}}});
  CHECK(pathRes["count"].get<size_t>() >= 2);

  Json cyl = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "nav"}, {"action", "add_obstacle_cylinder"},
      {"arguments", {{"position", {2, 0, 2}}, {"radius", 0.5}, {"height", 2.0}}}});
  uint32_t cylH = cyl["handle"].get<uint32_t>();
  Json box = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "nav"}, {"action", "add_obstacle_box"},
      {"arguments", {{"position", {-3, 0, 2}}, {"halfExtents", {0.5, 1.0, 0.5}}, {"yaw", 30.0}}}});
  uint32_t boxH = box["handle"].get<uint32_t>();
  dispatcher.dispatch(host, {{"op", "system.invoke"}, {"name", "nav"}, {"action", "flush_obstacles"}});
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "nav"}, {"action", "remove_obstacle"},
      {"arguments", {{"handle", cylH}}}})["removed"].get<bool>() == true);
  CHECK(boxH != 0);
  dispatcher.dispatch(host, {{"op", "system.invoke"}, {"name", "nav"}, {"action", "clear_obstacles"}});

  Json ag1 = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "nav"}, {"action", "add_agent"},
      {"arguments", {{"position", {0, 0, 0}}, {"maxSpeed", 4.0}, {"avoidanceQuality", 2}}}});
  int ag1Id = ag1["agentId"].get<int>();
  CHECK(ag1Id >= 0);
  Json ag2 = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "nav"}, {"action", "add_agent"},
      {"arguments", {{"entity", actorGuid}}}});
  CHECK(ag2["agentId"].get<int>() >= 0);
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "nav"}, {"action", "set_agent_target"},
      {"arguments", {{"agentId", ag1Id}, {"target", {4, 0, 0}}}}})["ok"].get<bool>() == true);
  Json agState = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "nav"}, {"action", "agent_state"},
      {"arguments", {{"agentId", ag1Id}}}});
  CHECK(agState["active"].get<bool>() == true);
  CHECK(agState["hasTarget"].get<bool>() == true);
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "nav"}, {"action", "stop_agent"},
      {"arguments", {{"agentId", ag1Id}}}})["ok"].get<bool>() == true);
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "nav"}, {"action", "remove_agent"},
      {"arguments", {{"agentId", ag1Id}}}})["removed"].get<bool>() == true);
  dispatcher.dispatch(host, {{"op", "system.invoke"}, {"name", "nav"}, {"action", "clear_agents"}});
  dispatcher.dispatch(host, {{"op", "system.invoke"}, {"name", "nav"}, {"action", "clear"}});

  // Nav validation errors
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "system.invoke"}, {"name", "nav"}, {"action", "add_obstacle_cylinder"},
        {"arguments", {{"position", {0, 0, 0}}, {"radius", -1.0}, {"height", 2.0}}}});
  }, "invalid_argument", "negative obstacle radius");
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "system.invoke"}, {"name", "nav"}, {"action", "add_agent"},
        {"arguments", Json::object()}});
  }, "missing_field", "add_agent requires position or entity");
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "system.invoke"}, {"name", "nav"}, {"action", "add_obstacle_box"},
        {"arguments", {{"position", {0, 0, 0}}, {"halfExtents", {0, 1, 1}}}}});
  }, "invalid_argument", "zero halfExtent rejected");

  // World persistence & streaming
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "world"}, {"action", "register_chunk"},
      {"arguments", {{"path", "chunks/a.frproj"}, {"x", 10.0}, {"z", -5.0},
                     {"loadRadius", 50.0}, {"unloadRadius", 80.0}}}})["registered"].get<bool>() == true);
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "world"}, {"action", "chunk_status"},
      {"arguments", {{"path", "chunks/a.frproj"}}}})["status"].get<std::string>() == "unloaded");
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "world"}, {"action", "set_stream_focus"},
      {"arguments", {{"position", {10, 0, -5}}}}})["cleared"].get<bool>() == false);
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "world"}, {"action", "set_stream_focus"},
      {"arguments", {{"position", nullptr}}}})["cleared"].get<bool>() == true);
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "world"}, {"action", "unregister_chunk"},
      {"arguments", {{"path", "chunks/a.frproj"}}}})["unregistered"].get<bool>() == true);
  Json saveRes = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "world"}, {"action", "save"},
      {"arguments", {{"slot", "mcp_slot"}}}});
  CHECK(saveRes.contains("saved"));
  Json loadRes = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "world"}, {"action", "load"},
      {"arguments", {{"slot", "mcp_slot"}}}});
  CHECK(loadRes.contains("loaded"));
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "system.invoke"}, {"name", "world"}, {"action", "register_chunk"},
        {"arguments", {{"path", "chunks/bad.frproj"}, {"x", 0}, {"z", 0},
                       {"loadRadius", 80.0}, {"unloadRadius", 50.0}}}});
  }, "invalid_argument", "unloadRadius < loadRadius rejected");
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "system.invoke"}, {"name", "world"}, {"action", "save"},
        {"arguments", {{"slot", ""}}}});
  }, "invalid_argument", "empty world slot rejected");

  // Vehicle
  Json vList = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "vehicle"}, {"action", "list"}});
  CHECK(vList["vehicles"].size() == 1);
  Json vState = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "vehicle"}, {"action", "state"},
      {"arguments", {{"entity", driveCarGuid}}}});
  CHECK(vState["active"].get<bool>() == true);
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "vehicle"}, {"action", "set_input"},
      {"arguments", {{"entity", driveCarGuid}, {"throttle", 0.5}, {"steer", -0.2}, {"brake", 0.0}, {"handBrake", 0.0}}}}).get<bool>() == true);
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "vehicle"}, {"action", "set_stunt"},
      {"arguments", {{"entity", driveCarGuid}, {"enabled", true}, {"maxPitchRollDeg", 180.0}}}}).get<bool>() == true);
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "vehicle"}, {"action", "impulse"},
      {"arguments", {{"entity", driveCarGuid}, {"vector", {0, 2, 0}}}}}).get<bool>() == true);
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "vehicle"}, {"action", "torque"},
      {"arguments", {{"entity", driveCarGuid}, {"vector", {0, 100, 0}}}}}).get<bool>() == true);
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "vehicle"}, {"action", "flip"},
      {"arguments", {{"entity", driveCarGuid}}}}).get<bool>() == true);
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "system.invoke"}, {"name", "vehicle"}, {"action", "state"},
        {"arguments", {{"entity", actorGuid}}}});
  }, "not_found", "non-vehicle entity rejected");

  // Ragdoll
  Json rdGet = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "ragdoll"}, {"action", "get"},
      {"arguments", {{"entity", actorGuid}}}});
  CHECK(rdGet["enabled"].get<bool>() == false);
  Json rdSet = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "ragdoll"}, {"action", "set"},
      {"arguments", {{"entity", actorGuid}, {"enabled", true}}}});
  CHECK(rdSet["ok"].get<bool>() == false); // no skeleton rig on Actor
  CHECK(rdSet["enabled"].get<bool>() == false);
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "system.invoke"}, {"name", "ragdoll"}, {"action", "set"},
        {"arguments", {{"entity", actorGuid}, {"enabled", "yes"}}}});
  }, "invalid_argument", "non-bool ragdoll enabled rejected");

  // Animation: Morphs, Bone Offsets, Procedural Deform
  dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "set_morph"},
      {"arguments", {{"entity", actorGuid}, {"target", 0}, {"weight", 0.65}}}});
  dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "set_morph"},
      {"arguments", {{"entity", actorGuid}, {"target", "Smile"}, {"weight", 0.8}}}});
  Json mList = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "morph_list"},
      {"arguments", {{"entity", actorGuid}}}});
  CHECK(std::abs(mList["weightsByIndex"]["0"].get<double>() - 0.65) < 1e-4);
  CHECK(std::abs(mList["weightsByName"]["Smile"].get<double>() - 0.8) < 1e-4);
  dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "set_morph"},
      {"arguments", {{"entity", actorGuid}, {"target", "Smile"}, {"weight", nullptr}}}});
  Json mList2 = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "morph_list"},
      {"arguments", {{"entity", actorGuid}}}});
  CHECK(!mList2["weightsByName"].contains("Smile"));
  dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "clear_morphs"},
      {"arguments", {{"entity", actorGuid}}}});
  Json mList3 = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "morph_list"},
      {"arguments", {{"entity", actorGuid}}}});
  CHECK(mList3["weightsByIndex"].empty());
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "system.invoke"}, {"name", "animation"}, {"action", "set_morph"},
        {"arguments", {{"entity", actorGuid}, {"target", -1}, {"weight", 0.5}}}});
  }, "out_of_range", "negative morph index rejected");

  Json bo = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "bone_offset"},
      {"arguments", {{"entity", actorGuid}, {"bone", "Head"},
                     {"position", {0, 0.1, 0}}, {"rotation", {0, 25, 0}},
                     {"scale", {1, 1, 1}}, {"additive", true}, {"weight", 0.75}, {"space", "model"}}}});
  CHECK(bo["bone"].get<std::string>() == "Head");
  CHECK(bo["space"].get<std::string>() == "model");
  CHECK(std::abs(bo["weight"].get<double>() - 0.75) < 1e-4);
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "system.invoke"}, {"name", "animation"}, {"action", "bone_offset"},
        {"arguments", {{"entity", actorGuid}, {"bone", "Head"}, {"space", "invalid"}}}});
  }, "invalid_argument", "invalid bone_offset space rejected");
  dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "clear_bone_offsets"},
      {"arguments", {{"entity", actorGuid}, {"bone", "Head"}}}});
  dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "clear_bone_offsets"},
      {"arguments", {{"entity", actorGuid}}}});

  Json df0 = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "deform_get"},
      {"arguments", {{"entity", actorGuid}}}});
  CHECK(df0["present"].get<bool>() == false);
  Json df1 = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "deform_set"},
      {"arguments", {{"entity", actorGuid}, {"squash", 0.4}, {"waveAmp", 0.25}, {"stiffness", 120.0}}}});
  CHECK(df1["present"].get<bool>() == true);
  CHECK(df1["active"].get<bool>() == true);
  CHECK(std::abs(df1["squash"].get<double>() - 0.4) < 1e-4);
  CHECK(std::abs(df1["stiffness"].get<double>() - 120.0) < 1e-4);
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "system.invoke"}, {"name", "animation"}, {"action", "deform_set"},
        {"arguments", {{"entity", actorGuid}, {"noSuchDeformField", 1.0}}}});
  }, "unknown_field", "unknown deform field rejected");
  dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "deform_clear"},
      {"arguments", {{"entity", actorGuid}}}});
  Json df2 = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "animation"}, {"action", "deform_get"},
      {"arguments", {{"entity", actorGuid}}}});
  CHECK(df2["present"].get<bool>() == false);

  // Camera extras
  Json camOrtho = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "camera"}, {"action", "ortho"},
      {"arguments", {{"enabled", true}, {"size", 12.0}}}});
  CHECK(camOrtho["enabled"].get<bool>() == true);
  CHECK(std::abs(camOrtho["size"].get<double>() - 12.0) < 1e-4);
  Json camDof = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "camera"}, {"action", "dof"},
      {"arguments", {{"focus", 9.5}, {"blur", 1.25}}}});
  CHECK(std::abs(camDof["focus"].get<double>() - 9.5) < 1e-4);
  CHECK(std::abs(camDof["blur"].get<double>() - 1.25) < 1e-4);
  Json camAf = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "camera"}, {"action", "autofocus"},
      {"arguments", {{"enabled", true}, {"maxDist", 80.0}, {"speed", 10.0}}}});
  CHECK(camAf["enabled"].get<bool>() == true);
  CHECK(std::abs(camAf["maxDist"].get<double>() - 80.0) < 1e-4);
  Json w2s = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "camera"}, {"action", "world_to_screen"},
      {"arguments", {{"position", {0, 2, 0}}}}});
  CHECK(w2s.contains("x") && w2s.contains("y") && w2s.contains("visible") && w2s.contains("depth"));
  Json s2w = dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "camera"}, {"action", "screen_to_world"},
      {"arguments", {{"x", 0.5}, {"y", 0.5}, {"depth", 5.0}}}});
  CHECK(s2w["origin"].size() == 3 && s2w["direction"].size() == 3);
  Json camGet = dispatcher.dispatch(host, {{"op", "system.get"}, {"name", "camera"}});
  CHECK(camGet["properties"]["orthographic"].get<bool>() == true);
  CHECK(dispatcher.dispatch(host, {
      {"op", "system.invoke"}, {"name", "camera"}, {"action", "reset_override"}})["released"].get<bool>() == true);
  expectThrow([&] {
    dispatcher.dispatch(host, {
        {"op", "system.invoke"}, {"name", "camera"}, {"action", "ortho"},
        {"arguments", {{"enabled", true}, {"size", 0.0}}}});
  }, "invalid_argument", "zero ortho size rejected");

  host.stopPlay();

  // 9. New project layout, autosave in .farreach/ + legacy fallback + cleanup,
  //    default script.create path, and categorized asset.import.
  {
    fs::path layoutDir = tempRoot / "LayoutCheck";
    dispatcher.dispatch(host, {{"op", "project"}, {"action", "new"}, {"path", utf(layoutDir)}, {"replace", true}});
    for (const char *rel : {"Assets/Models", "Assets/Textures", "Assets/Audio",
                            "Assets/Scripts", "Assets/Configs", "Assets/Presets",
                            "Scenes", "Builds", ".farreach"}) {
      CHECK(fs::is_directory(layoutDir / fs::u8path(rel)));
    }

    // Autosave writes to .farreach/ and save cleans both new & legacy files
    Json autoRes = dispatcher.dispatch(host, {{"op", "project"}, {"action", "autosave"}});
    fs::path newAuto = projectAutosavePath(host.projectFile());
    fs::path oldAuto = legacyProjectAutosavePath(host.projectFile());
    CHECK(fs::is_regular_file(newAuto));
    CHECK(autoRes["autosaved"].get<std::string>() == utf(newAuto));
    Json recRes = dispatcher.dispatch(host, {{"op", "project"}, {"action", "recover"}});
    CHECK(recRes["recovered"].get<std::string>() == utf(newAuto));
    std::error_code remEc;
    fs::remove(newAuto, remEc);
    writeProject(oldAuto, host.proj);
    Json legacyRec = dispatcher.dispatch(host, {{"op", "project"}, {"action", "recover"}});
    CHECK(legacyRec["recovered"].get<std::string>() == utf(oldAuto));
    writeProject(newAuto, host.proj);
    dispatcher.dispatch(host, {{"op", "project"}, {"action", "save"}});
    CHECK(!fs::exists(newAuto) && !fs::exists(oldAuto));

    // Bare script filename defaults to Assets/Scripts/
    Json bareScript = dispatcher.dispatch(host, {
        {"op", "script.create"}, {"path", "AutoPlaced.lua"},
        {"content", "function start()\nend\n"}});
    CHECK(fs::is_regular_file(host.projectRoot() / "Assets" / "Scripts" / "AutoPlaced.lua"));
    CHECK(fs::u8path(bareScript["path"].get<std::string>()).generic_string() ==
          "Assets/Scripts/AutoPlaced.lua");

    // Categorized asset.import without moving already-in-project files
    fs::path extDir = fs::temp_directory_path() / ("fr-mcp-ext-" + newGuid());
    fs::create_directories(extDir);
    std::ofstream(extDir / "tex.png", std::ios::binary) << "png";
    std::ofstream(extDir / "snd.wav", std::ios::binary) << "wav";
    std::ofstream(extDir / "cfg.json") << "{}";
    std::ofstream(extDir / "mod.lua") << "return 1\n";
    Json impTex = dispatcher.dispatch(host, {{"op", "asset.import"}, {"path", utf(extDir / "tex.png")}});
    Json impSnd = dispatcher.dispatch(host, {{"op", "asset.import"}, {"path", utf(extDir / "snd.wav")}});
    Json impCfg = dispatcher.dispatch(host, {{"op", "asset.import"}, {"path", utf(extDir / "cfg.json")}});
    Json impLua = dispatcher.dispatch(host, {{"op", "asset.import"}, {"path", utf(extDir / "mod.lua")}});
    CHECK(fs::u8path(impTex["path"].get<std::string>()).generic_string() == "Assets/Textures/tex.png");
    CHECK(fs::u8path(impSnd["path"].get<std::string>()).generic_string() == "Assets/Audio/snd.wav");
    CHECK(fs::u8path(impCfg["path"].get<std::string>()).generic_string() == "Assets/Configs/cfg.json");
    CHECK(fs::u8path(impLua["path"].get<std::string>()).generic_string() == "Assets/Scripts/mod.lua");
    std::error_code extEc;
    fs::remove_all(extDir, extEc);

    fs::path inProjFile = host.projectRoot() / "legacy_cfg.json";
    std::ofstream(inProjFile) << "{}";
    Json impInProj = dispatcher.dispatch(host, {{"op", "asset.import"}, {"path", utf(inProjFile)}});
    CHECK(fs::u8path(impInProj["path"].get<std::string>()).generic_string() == "legacy_cfg.json");
    CHECK(fs::exists(inProjFile));
  }

  // 11. MCP real model bounds & two-phase ray-mesh picking (spatial.query + viewport.query)
  {
    host.proj.objects.clear();
    host.sel.clear();
    MeshData roomMd;
    auto pushQuad = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d) {
      uint32_t base = uint32_t(roomMd.vertices.size());
      for (glm::vec3 p : {a, b, c, d}) {
        Vertex v{};
        v.position = p;
        v.normal = {0.f, 0.f, 1.f};
        roomMd.vertices.push_back(v);
      }
      roomMd.indices.insert(roomMd.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    };
    // 5.8 x 3.5 x 7.0 room with front doorway at x in [-1, 1], y in [0, 2.2]
    pushQuad({-2.9f, 0.f, 3.5f}, {-1.f, 0.f, 3.5f}, {-1.f, 3.5f, 3.5f}, {-2.9f, 3.5f, 3.5f});
    pushQuad({1.f, 0.f, 3.5f}, {2.9f, 0.f, 3.5f}, {2.9f, 3.5f, 3.5f}, {1.f, 3.5f, 3.5f});
    pushQuad({-2.9f, 0.f, -3.5f}, {2.9f, 0.f, -3.5f}, {2.9f, 3.5f, -3.5f}, {-2.9f, 3.5f, -3.5f});
    const fs::path roomPath = host.projectRoot() / "Assets" / "Models" / "Room.glb";
    host.pickModelCache.putMeshData(roomPath, std::span{&roomMd, 1});

    Object room;
    room.name = "RoomMesh";
    room.source = roomPath;
    room.pos = {0.0, 0.0, 0.0};
    room.body = Body::Static;
    room.collider = Collider::Mesh;
    int rIdx = host.createObject(room, false);
    std::string roomGuid = host.proj.objects[rIdx].guid;

    Object inside;
    inside.name = "InsideBox";
    inside.pos = {0.0, 1.0, 0.0};
    inside.body = Body::Static;
    inside.collider = Collider::Box;
    inside.size = {0.8f, 0.8f, 0.8f};
    int iIdx = host.createObject(inside, false);
    std::string insideGuid = host.proj.objects[iIdx].guid;

    Json rb = dispatcher.dispatch(host, {{"op", "spatial.query"}, {"action", "bounds"}, {"entity", roomGuid}});
    CHECK(std::abs(rb["halfExtents"][0].get<double>() - 2.9) < 1e-2);
    CHECK(std::abs(rb["halfExtents"][1].get<double>() - 1.75) < 1e-2);
    CHECK(std::abs(rb["halfExtents"][2].get<double>() - 3.5) < 1e-2);
    CHECK(std::abs(rb["center"][1].get<double>() - 1.75) < 1e-2);

    // Raycast through open doorway hits InsideBox, not RoomMesh's AABB!
    Json rayThrough = dispatcher.dispatch(host, {
        {"op", "spatial.query"}, {"action", "raycast"},
        {"origin", {0.0, 1.0, 10.0}}, {"direction", {0.0, 0.0, -1.0}}});
    CHECK(rayThrough["hit"].get<bool>() == true);
    CHECK(rayThrough["guid"].get<std::string>() == insideGuid);

    // Raycast on left solid wall hits RoomMesh!
    Json rayWall = dispatcher.dispatch(host, {
        {"op", "spatial.query"}, {"action", "raycast"},
        {"origin", {-2.0, 1.5, 10.0}}, {"direction", {0.0, 0.0, -1.0}}});
    CHECK(rayWall["hit"].get<bool>() == true);
    CHECK(rayWall["guid"].get<std::string>() == roomGuid);
    CHECK(std::abs(rayWall["distance"].get<double>() - 6.5) < 1e-2);

    // Viewport pick through doorway selects InsideBox!
    host.proj.camera.position = {0.0, 1.0, 10.0};
    host.proj.camera.rotation = orientation(0.f, 0.f, 0.f);
    host.proj.camera.verticalFov = 60.f;
    Json pickCenter = dispatcher.dispatch(host, {
        {"op", "viewport.query"}, {"action", "pick"}, {"x", 640.0}, {"y", 360.0}});
    CHECK(pickCenter["hit"].get<bool>() == true);
    CHECK(pickCenter["guid"].get<std::string>() == insideGuid);
  }

  // Clean up temporary test component & folder
  CHECK(ReflectionRegistry::instance().unregisterComponent("TestVehicleController"));
  CHECK(ReflectionRegistry::instance().findComponent("TestVehicleController") == nullptr);
  std::error_code ec;
  fs::remove_all(tempRoot, ec);

  std::printf("McpTest OK (auto-discovery, validation, actions, DTO<->ECS, .frproj, batch, Lua validate)\n");
  return 0;
} catch (const std::exception &e) {
  std::fprintf(stderr, "UNCAUGHT EXCEPTION: %s\n", e.what());
  return 1;
}
