#include "Transactions.hpp"
#include <map>

namespace fr::mcp {
namespace {

Json substituteRefs(const Json &val, const std::map<std::string, Json> &refs) {
  if (val.is_string()) {
    const std::string &s = val.get_ref<const std::string &>();
    if (s.size() > 1 && s[0] == '$') {
      std::string key = s.substr(1);
      std::string field;
      if (auto dot = key.find('.'); dot != std::string::npos) {
        field = key.substr(dot + 1);
        key = key.substr(0, dot);
      }
      auto it = refs.find(key);
      if (it == refs.end())
        throw McpError("unresolved_ref", "Unresolved batch reference: " + s);
      if (!field.empty()) {
        if (it->second.is_object() && it->second.contains(field))
          return it->second.at(field);
        throw McpError("unresolved_ref", "Reference field not found: " + s);
      }
      // Convenience: referencing a created entity object resolves to its guid/handle.
      if (it->second.is_object()) {
        if (it->second.contains("guid")) return it->second.at("guid");
        if (it->second.contains("handle")) return it->second.at("handle");
      }
      return it->second;
    }
    return val;
  }
  if (val.is_array()) {
    Json arr = Json::array();
    for (const auto &item : val)
      arr.push_back(substituteRefs(item, refs));
    return arr;
  }
  if (val.is_object()) {
    Json obj = Json::object();
    for (auto &[k, v] : val.items())
      obj[k] = substituteRefs(v, refs);
    return obj;
  }
  return val;
}

} // namespace

Json handleBatch(McpHost &host, const Json &req, const OpExecutor &exec) {
  if (!req.contains("commands") || !req.at("commands").is_array())
    throw McpError("invalid_argument", "Expected 'commands' array", "commands");
  const auto &cmds = req.at("commands");
  bool atomic = req.value("atomic", true);
  bool dryRun = req.value("dryRun", req.value("dry_run", false));
  bool stopOnError = req.value("stopOnError", atomic);
  std::string label = req.value("label", std::string{"MCP Batch"});

  // Pre-validate command structure and atomic safety.
  for (size_t i = 0; i < cmds.size(); ++i) {
    const auto &c = cmds[i];
    if (!c.is_object() || !c.contains("op") || !c.at("op").is_string())
      throw McpError("invalid_argument",
                     "Command at index " + std::to_string(i) + " missing string 'op'",
                     "commands[" + std::to_string(i) + "].op");
    auto op = c.at("op").get<std::string>();
    if (op == "batch")
      throw McpError("invalid_argument", "Nested batch is not supported",
                     "commands[" + std::to_string(i) + "].op");
    if (atomic && isIrreversibleOp(op))
      throw McpError("atomic_rejected",
                     "Operation '" + op + "' is irreversible and cannot run inside an atomic batch",
                     "commands[" + std::to_string(i) + "].op");
  }

  // Dry run executes on a temporary snapshot and always rolls back.
  bool wrapTx = (atomic || dryRun) && !host.isPlaying() && !host.undo().inTransaction();
  std::vector<Object> savedObjects;
  if (wrapTx) {
    savedObjects.reserve(host.doc().objects.size());
    for (const auto &o : host.doc().objects) {
      Object copy = o;
      copy.meshes.clear();
      savedObjects.push_back(std::move(copy));
    }
    host.undo().beginTransaction(label, host.doc());
  }

  auto restoreBaseline = [&]() {
    if (wrapTx) {
      if (host.hasEngine() && host.enginePtr()) {
        host.undo().rollbackTransaction(host.doc(), *host.enginePtr());
      } else {
        // Headless test mode: restore stripped snapshot directly.
        host.doc().objects = savedObjects;
        // Clear pending tx cleanly by rolling back with dummy or restoring state
        // Note: commitTransaction only pops flag if empty; we reset directly.
        host.undo().clear();
      }
    }
  };

  Json results = Json::array();
  std::map<std::string, Json> refs;
  int succeeded = 0;
  int failedIndex = -1;
  Json failureError;

  for (size_t i = 0; i < cmds.size(); ++i) {
    const auto &rawCmd = cmds[i];
    std::string op = rawCmd.at("op").get<std::string>();
    try {
      Json resolved = substituteRefs(rawCmd, refs);
      Json out = exec(host, op, resolved);
      if (rawCmd.contains("ref") && rawCmd.at("ref").is_string())
        refs[rawCmd.at("ref").get<std::string>()] = out;
      results.push_back({{"index", i}, {"op", op}, {"ok", true}, {"result", out}});
      ++succeeded;
    } catch (const McpError &e) {
      failedIndex = int(i);
      failureError = e.toJson();
      results.push_back({{"index", i}, {"op", op}, {"ok", false}, {"error", failureError}});
      if (atomic || dryRun || stopOnError)
        break;
    } catch (const std::exception &e) {
      failedIndex = int(i);
      failureError = {{"code", "error"}, {"message", e.what()}, {"op", op}};
      results.push_back({{"index", i}, {"op", op}, {"ok", false}, {"error", failureError}});
      if (atomic || dryRun || stopOnError)
        break;
    }
  }

  if (dryRun) {
    restoreBaseline();
    return {{"ok", failedIndex < 0},
            {"dryRun", true},
            {"atomic", atomic},
            {"total", cmds.size()},
            {"succeeded", succeeded},
            {"failedIndex", failedIndex},
            {"error", failureError},
            {"results", std::move(results)}};
  }

  if (failedIndex >= 0 && atomic) {
    restoreBaseline();
    return {{"ok", false},
            {"rolledBack", true},
            {"atomic", true},
            {"total", cmds.size()},
            {"succeeded", 0},
            {"failedIndex", failedIndex},
            {"error", failureError},
            {"results", std::move(results)}};
  }

  if (wrapTx)
    host.undo().commitTransaction(host.now());

  return {{"ok", failedIndex < 0},
          {"atomic", atomic},
          {"total", cmds.size()},
          {"succeeded", succeeded},
          {"failedIndex", failedIndex},
          {"revision", host.undo().revision()},
          {"results", std::move(results)}};
}

Json handleTransactionBegin(McpHost &host, const Json &req) {
  if (host.isPlaying())
    throw McpError("wrong_mode", "Transactions require Edit Mode");
  if (host.undo().inTransaction())
    throw McpError("already_active", "A transaction is already active");
  std::string label = req.value("label", std::string{"MCP Transaction"});
  host.undo().beginTransaction(label, host.doc());
  return {{"active", true}, {"label", label}, {"revision", host.undo().revision()}};
}

Json handleTransactionCommit(McpHost &host, const Json &) {
  if (!host.undo().inTransaction())
    throw McpError("no_transaction", "No active transaction to commit");
  bool recorded = host.undo().commitTransaction(host.now());
  return {{"committed", true}, {"recordedUndo", recorded}, {"revision", host.undo().revision()}};
}

Json handleTransactionRollback(McpHost &host, const Json &) {
  if (!host.undo().inTransaction())
    throw McpError("no_transaction", "No active transaction to rollback");
  if (host.hasEngine() && host.enginePtr()) {
    host.undo().rollbackTransaction(host.doc(), *host.enginePtr());
  } else {
    host.doc().objects = host.undo().transactionBaseline();
    host.undo().clear();
  }
  host.selection().syncIndices(host.doc().objects);
  return {{"rolledBack", true}, {"revision", host.undo().revision()}};
}

Json handleUndo(McpHost &host, const Json &) {
  if (host.isPlaying())
    throw McpError("wrong_mode", "Stop Play Mode before Undo");
  std::string lbl = host.undo().undoLabel();
  bool ok = host.undo().canUndo();
  if (ok) host.performUndo();
  return {{"ok", ok}, {"label", lbl}, {"revision", host.undo().revision()}};
}

Json handleRedo(McpHost &host, const Json &) {
  if (host.isPlaying())
    throw McpError("wrong_mode", "Stop Play Mode before Redo");
  std::string lbl = host.undo().redoLabel();
  bool ok = host.undo().canRedo();
  if (ok) host.performRedo();
  return {{"ok", ok}, {"label", lbl}, {"revision", host.undo().revision()}};
}

Json handleHistory(McpHost &host, const Json &req) {
  size_t limit = size_t(std::clamp(req.value("limit", 50), 1, 200));
  Json items = Json::array();
  for (const auto &h : host.undo().history(limit))
    items.push_back({{"index", h.index}, {"label", h.label},
                     {"entries", h.entryCount}, {"isUndo", h.isUndo}});
  return {{"revision", host.undo().revision()},
          {"canUndo", host.undo().canUndo()},
          {"canRedo", host.undo().canRedo()},
          {"inTransaction", host.undo().inTransaction()},
          {"items", std::move(items)}};
}

Json handleCheckpointCreate(McpHost &host, const Json &req) {
  std::string label = req.value("label", std::string{"Checkpoint"});
  uint64_t id = host.undo().createCheckpoint(label, host.doc(), host.now());
  return {{"id", id}, {"label", label}, {"revision", host.undo().revision()}};
}

Json handleCheckpointRestore(McpHost &host, const Json &req) {
  if (host.isPlaying())
    throw McpError("wrong_mode", "Stop Play Mode before restoring checkpoint");
  uint64_t id = req.at("id").get<uint64_t>();
  if (!host.hasEngine() || !host.enginePtr())
    throw McpError("unsupported", "Checkpoint restore requires engine context");
  bool ok = host.undo().restoreCheckpoint(id, host.doc(), *host.enginePtr());
  if (!ok)
    throw McpError("not_found", "Checkpoint not found: " + std::to_string(id), "id");
  host.selection().syncIndices(host.doc().objects);
  host.markDirty();
  return {{"restored", id}, {"revision", host.undo().revision()}};
}

Json handleCheckpointList(McpHost &host, const Json &) {
  Json arr = Json::array();
  for (const auto &cp : host.undo().listCheckpoints())
    arr.push_back({{"id", cp.id}, {"label", cp.label}, {"revision", cp.revision},
                   {"objectCount", cp.objectCount}, {"timestamp", cp.timestamp}});
  return {{"checkpoints", std::move(arr)}};
}

} // namespace fr::mcp
