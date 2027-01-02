#include "Dispatcher.hpp"
#include "AssetTools.hpp"
#include "ComponentRegistry.hpp"
#include "DiagnosticsTools.hpp"
#include "EntityTools.hpp"
#include "ProjectTools.hpp"
#include "RuntimeTools.hpp"
#include "ScriptTools.hpp"
#include "SubsystemTools.hpp"
#include "Transactions.hpp"
#include "ViewportTools.hpp"

namespace fr::mcp {

Dispatcher::Dispatcher() { registerBuiltinMetadata(); }

Json Dispatcher::handleEngineInfo(McpHost &host) const {
  auto [ew, eh] = host.extent();
  return {{"engine", "FarReach"},
          {"version", "0.6.0"},
          {"protocolVersion", kProtocolVersion},
          {"schemaHash", std::to_string(ReflectionRegistry::instance().schemaVersionHash())},
          {"gpu", host.gpuName()},
          {"presentMode", host.presentMode()},
          {"extent", {ew, eh}},
          {"project", utf(host.projectFile())},
          {"playing", host.isPlaying()},
          {"paused", host.isPaused()},
          {"dirty", host.isDirty()},
          {"revision", host.undo().revision()}};
}

Json Dispatcher::handleCapabilities(McpHost &) const {
  auto &reg = ReflectionRegistry::instance();
  Json compNames = Json::array();
  for (const auto *c : reg.components()) compNames.push_back(c->name);
  Json sysNames = Json::array();
  Json unsupported = Json::object();
  for (const auto *s : reg.systems()) {
    sysNames.push_back(s->name);
    if (!s->unsupported.empty())
      unsupported[s->name] = s->unsupported;
  }
  return {{"protocolVersion", kProtocolVersion},
          {"schemaHash", std::to_string(reg.schemaVersionHash())},
          {"components", std::move(compNames)},
          {"systems", std::move(sysNames)},
          {"features",
           {{"autoComponentDiscovery", true},
            {"batchTransactions", true},
            {"dryRun", true},
            {"undoRedo", true},
            {"checkpoints", true},
            {"luaSyntaxValidation", true},
            {"luaHotReload", true},
            {"playModeInputSimulation", true},
            {"uiWidgetInteraction", true},
            {"viewportQueries", true},
            {"projectPathConfinement", true},
            {"osCommandExecution", false},
            {"arbitraryMemoryWrite", false}}},
          {"unsupported", std::move(unsupported)}};
}

Json Dispatcher::handleSchemaList(const Json &req) const {
  auto &reg = ReflectionRegistry::instance();
  bool detailed = req.value("detailed", false);
  std::string kind = toLowerAscii(req.value("kind", std::string{"all"}));
  Json out = Json::object();
  if (kind == "all" || kind == "components") {
    Json arr = Json::array();
    for (const auto *c : reg.components())
      arr.push_back(componentDescToJson(*c, detailed));
    out["components"] = std::move(arr);
  }
  if (kind == "all" || kind == "systems") {
    Json arr = Json::array();
    for (const auto *s : reg.systems())
      arr.push_back(systemDescToJson(*s, detailed));
    out["systems"] = std::move(arr);
  }
  out["schemaHash"] = std::to_string(reg.schemaVersionHash());
  return out;
}

Json Dispatcher::handleSchemaGet(const Json &req) const {
  auto &reg = ReflectionRegistry::instance();
  std::string type = req.at("type").get<std::string>();
  if (const auto *c = reg.findComponent(type))
    return {{"kind", "component"}, {"schema", componentDescToJson(*c, true)}};
  if (const auto *s = reg.findSystem(type))
    return {{"kind", "system"}, {"schema", systemDescToJson(*s, true)}};
  throw McpError("not_found", "Schema not found: " + type, "type");
}

Json Dispatcher::handleSchemaSearch(const Json &req) const {
  auto &reg = ReflectionRegistry::instance();
  std::string q = req.value("query", std::string{});
  Json hits = Json::array();
  for (const auto *c : reg.components()) {
    bool match = containsCaseInsensitive(c->name, q) ||
                 containsCaseInsensitive(c->description, q) ||
                 containsCaseInsensitive(c->category, q);
    Json matchedFields = Json::array();
    for (const auto &f : c->fields) {
      if (containsCaseInsensitive(f.name, q) ||
          containsCaseInsensitive(f.description, q)) {
        match = true;
        matchedFields.push_back(f.name);
      }
    }
    if (match)
      hits.push_back({{"kind", "component"},
                      {"name", c->name},
                      {"category", c->category},
                      {"description", c->description},
                      {"matchedFields", std::move(matchedFields)}});
  }
  for (const auto *s : reg.systems()) {
    bool match = containsCaseInsensitive(s->name, q) ||
                 containsCaseInsensitive(s->description, q);
    Json matchedActions = Json::array();
    for (const auto &a : s->actions) {
      if (containsCaseInsensitive(a.name, q) ||
          containsCaseInsensitive(a.description, q)) {
        match = true;
        matchedActions.push_back(a.name);
      }
    }
    if (match)
      hits.push_back({{"kind", "system"},
                      {"name", s->name},
                      {"category", s->category},
                      {"description", s->description},
                      {"matchedActions", std::move(matchedActions)}});
  }
  return paginateArray(hits, req);
}

Json Dispatcher::handleEvents(McpHost &host, const Json &req) const {
  uint64_t cursor = req.value("cursor", uint64_t(0));
  size_t limit = size_t(std::clamp(req.value("limit", 100), 1, 500));
  return host.events().since(cursor, limit);
}

Json Dispatcher::handleLegacyState(McpHost &host) const {
  auto list = (host.isPlaying() && host.liveGame())
                  ? exportScene(host.liveGame()->scene())
                  : host.doc().objects;
  Json objs = Json::array();
  for (size_t i = 0; i < list.size(); ++i) {
    const auto &o = list[i];
    objs.push_back({{"id", i},
                    {"guid", o.guid},
                    {"parent", o.parentGuid},
                    {"name", o.name},
                    {"tag", o.tag},
                    {"position", xyz(o.pos)},
                    {"rotation", xyz(o.angles)},
                    {"scale", xyz(o.scale)},
                    {"body", int(o.body)},
                    {"collider", int(o.collider)},
                    {"trigger", o.trigger},
                    {"size", xyz(o.size)},
                    {"enabled", o.enabled},
                    {"script", utf(o.script)},
                    {"model", utf(o.source)},
                    {"params", o.parameters},
                    {"light", o.light},
                    {"power", o.power},
                    {"color", xyz(o.color)},
                    {"follow", o.follow}});
  }
  return {{"project", utf(host.projectFile())},
          {"dirty", host.isDirty()},
          {"revision", host.undo().revision()},
          {"playing", host.isPlaying()},
          {"paused", host.isPaused()},
          {"loading", host.pendingImports()},
          {"fps", host.framerate()},
          {"presentMode", host.presentMode()},
          {"selected", host.selection().primary},
          {"objects", std::move(objs)},
          {"camera", xyz(host.doc().camera.position)}};
}

Json Dispatcher::dispatch(McpHost &host, const Json &req) const {
  if (!req.is_object() || !req.contains("op") || !req.at("op").is_string())
    throw McpError("invalid_request", "Missing string 'op' field");
  return dispatchOp(host, req.at("op").get<std::string>(), req);
}

Json Dispatcher::dispatchOp(McpHost &host, const std::string &op,
                            const Json &req) const {
  // Discovery & Schema
  if (op == "engine.info") return handleEngineInfo(host);
  if (op == "capabilities") return handleCapabilities(host);
  if (op == "schema.list") return handleSchemaList(req);
  if (op == "schema.get") return handleSchemaGet(req);
  if (op == "schema.search") return handleSchemaSearch(req);
  if (op == "events") return handleEvents(host, req);

  // Entities & World
  if (op == "entity.create") return handleEntityCreate(host, req);
  if (op == "entity.get") return handleEntityGet(host, req);
  if (op == "entity.update") return handleEntityUpdate(host, req);
  if (op == "entity.delete") return handleEntityDelete(host, req);
  if (op == "entity.duplicate") return handleEntityDuplicate(host, req);
  if (op == "entity.find") return handleEntityFind(host, req);
  if (op == "entity.query") return handleEntityQuery(host, req);
  if (op == "spatial.query") return handleSpatialQuery(host, req);
  if (op == "selection") return handleSelection(host, req);

  // Universal Components (auto-discovers any registered C++ component!)
  if (op == "component.list" || op == "components.list") return handleComponentsList(host, req);
  if (op == "component.schema") return handleSchemaGet(req);
  if (op == "component.add") return handleComponentAdd(host, req);
  if (op == "component.get") return handleComponentGet(host, req);
  if (op == "component.set") return handleComponentSet(host, req);
  if (op == "component.remove") return handleComponentRemove(host, req);
  if (op == "component.reset") return handleComponentReset(host, req);
  if (op == "component.copy") return handleComponentCopy(host, req);
  if (op == "component.invoke") return handleComponentInvoke(host, req);

  // Subsystems
  if (op == "system.list") return handleSystemList(host, req);
  if (op == "system.get") return handleSystemGet(host, req);
  if (op == "system.set") return handleSystemSet(host, req);
  if (op == "system.invoke") return handleSystemInvoke(host, req);

  // Batch / Transactions / History / Checkpoints
  if (op == "batch") {
    return handleBatch(host, req, [this](McpHost &h, const std::string &subOp, const Json &subReq) {
      return dispatchOp(h, subOp, subReq);
    });
  }
  if (op == "transaction.begin") return handleTransactionBegin(host, req);
  if (op == "transaction.commit") return handleTransactionCommit(host, req);
  if (op == "transaction.rollback") return handleTransactionRollback(host, req);
  if (op == "undo") return handleUndo(host, req);
  if (op == "redo") return handleRedo(host, req);
  if (op == "history") return handleHistory(host, req);
  if (op == "checkpoint.create") return handleCheckpointCreate(host, req);
  if (op == "checkpoint.restore") return handleCheckpointRestore(host, req);
  if (op == "checkpoint.list") return handleCheckpointList(host, req);

  // Projects
  if (op == "project") return handleProjectAction(host, req);
  if (op == "open" || op == "new" || op == "save" || op == "build") {
    Json p = req;
    p["action"] = op;
    return handleProjectAction(host, p);
  }

  // Assets
  if (op == "asset.list") return handleAssetList(host, req);
  if (op == "asset.import" || op == "import") return handleAssetImport(host, req);
  if (op == "asset.mkdir") return handleAssetMkdir(host, req);
  if (op == "asset.move" || op == "asset.rename") return handleAssetMove(host, req);
  if (op == "asset.search") return handleAssetSearch(host, req);
  if (op == "asset.info") return handleAssetInfo(host, req);
  if (op == "asset.dependencies") return handleAssetDependencies(host, req);
  if (op == "asset.used_by") return handleAssetUsedBy(host, req);
  if (op == "asset.reimport") return handleAssetReimport(host, req);
  if (op == "asset.check") return handleAssetCheck(host, req);

  // Scripts
  if (op == "script.list") return handleScriptList(host, req);
  if (op == "script.create") return handleScriptCreate(host, req);
  if (op == "script.read") return handleScriptRead(host, req);
  if (op == "script.write") return handleScriptWrite(host, req);
  if (op == "script.patch") return handleScriptPatch(host, req);
  if (op == "script.attach") return handleScriptAttach(host, req);
  if (op == "script.detach") return handleScriptDetach(host, req);
  if (op == "script.validate") return handleScriptValidate(host, req);
  if (op == "script.reload") return handleScriptReload(host, req);
  if (op == "script.errors") return handleScriptErrors(host, req);
  if (op == "script.api") return handleScriptApi(host, req);

  // Runtime & Play Mode
  if (op == "playback" || op == "control") return handlePlayback(host, req);
  if (op == "runtime.input") return handleRuntimeInput(host, req);
  if (op == "runtime.state") return handleRuntimeState(host, req);
  if (op == "runtime.wait") return handleRuntimeWait(host, req);
  if (op == "runtime.diff") return handleRuntimeDiff(host, req);

  // Viewport & Camera
  if (op == "camera") return handleCamera(host, req);
  if (op == "viewport.query") return handleViewportQuery(host, req);
  if (op == "debug.overlays") return handleDebugOverlays(host, req);

  // Diagnostics & Docs
  if (op == "diagnostics") return handleDiagnostics(host, req);
  if (op == "logs.filtered") return handleLogsFiltered(host, req);
  if (op == "logs") return host.logs();
  if (op == "docs.export") return handleDocsExport(host, req);

  // Legacy MCP 1.0 compatibility
  if (op == "state") return handleLegacyState(host);
  if (op == "object") return handleLegacyObjectEdit(host, req);

  throw McpError("unknown_op", "Unknown MCP operation: " + op, "op");
}

} // namespace fr::mcp
