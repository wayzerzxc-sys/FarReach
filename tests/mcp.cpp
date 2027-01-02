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

  bool isPlaying() const override { return false; }
  bool isPaused() const override { return false; }
  void setPaused(bool) override {}
  void requestStepFrame() override {}
  Game *liveGame() override { return nullptr; }
  const Game *liveGame() const override { return nullptr; }
  void startPlay() override {}
  void stopPlay() override {}
  void tickPlayFixed(int, const Actions &) override {}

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
  void invalidateAsset(const fs::path &) override {}
  const Rig *rig(Mesh) const override { return nullptr; }
  size_t pendingImports() const override { return 0; }
  void queueImport(const fs::path &) override {}
  void refreshAssets() override {}
  void newProject(const fs::path &) override {}
  void openProject(const fs::path &, bool) override {}
  void saveProject(const fs::path &p, bool) override { writeProject(p, proj); }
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
  Frame lastFrame() const override { return {}; }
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
