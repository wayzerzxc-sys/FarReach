#include "ScriptTools.hpp"
#include "EntityTools.hpp"
#include <fstream>
#include <sstream>

namespace fr::mcp {
namespace {

std::string readFileText(const fs::path &p) {
  std::ifstream in(p, std::ios::binary);
  if (!in)
    throw McpError("io_error", "Cannot read file: " + utf(p));
  return std::string((std::istreambuf_iterator<char>(in)), {});
}

void writeFileAtomic(const fs::path &p, const std::string &content) {
  fs::path temp = p;
  temp += ".tmp-" + newGuid();
  std::ofstream out(temp, std::ios::binary);
  if (!out)
    throw McpError("io_error", "Cannot write temp file: " + utf(temp));
  out.write(content.data(), std::streamsize(content.size()));
  out.close();
  if (!out) {
    std::error_code ec;
    fs::remove(temp, ec);
    throw McpError("io_error", "Failed writing script: " + utf(p));
  }
  std::error_code ec;
  fs::rename(temp, p, ec);
  if (ec) {
    fs::remove(temp, ec);
    throw McpError("io_error", "Atomic rename failed: " + ec.message());
  }
}

void requireLuaExt(const fs::path &p) {
  if (p.extension() != ".lua")
    throw McpError("invalid_path", "Expected a .lua file", "path");
}

void ensureSyntaxValid(const std::string &code, const std::string &name) {
  std::string err;
  int line = 0;
  if (!Game::validateLuaSyntax(code, name, err, line)) {
    Json detail = {{"line", line}, {"syntaxError", err}};
    throw McpError("lua_syntax_error",
                   "Lua syntax error at line " + std::to_string(line) + ": " + err,
                   "content");
  }
}

} // namespace

Json handleScriptList(McpHost &host, const Json &req) {
  auto root = host.projectRoot();
  if (root.empty())
    throw McpError("no_project", "No active project");
  std::string query = req.value("query", std::string{});
  Json arr = Json::array();
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(
           root, fs::directory_options::skip_permission_denied, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) { ec.clear(); continue; }
    if (!it->is_regular_file() || it->path().extension() != ".lua")
      continue;
    auto rel = utf(fs::relative(it->path(), root, ec));
    if (!query.empty() && !containsCaseInsensitive(rel, query))
      continue;
    // Count attached entities
    int attachedCount = 0;
    for (const auto &o : host.doc().objects) {
      std::error_code e2;
      if (!o.script.empty() && fs::equivalent(o.script, it->path(), e2))
        ++attachedCount;
    }
    arr.push_back({{"path", rel},
                   {"size", it->file_size(ec)},
                   {"attachedCount", attachedCount}});
  }
  return paginateArray(arr, req);
}

Json handleScriptCreate(McpHost &host, const Json &req) {
  auto root = host.projectRoot();
  auto relPath = req.at("path").get<std::string>();
  fs::path parsedRel = fs::u8path(relPath);
  if (!parsedRel.is_absolute() && !parsedRel.has_parent_path())
    relPath = "Assets/Scripts/" + relPath;
  auto full = resolveInsideProject(root, relPath, false, true);
  requireLuaExt(full);
  if (fs::exists(full) && !req.value("overwrite", false))
    throw McpError("already_exists", "Script already exists: " + relPath, "path");
  std::string content = req.value(
      "content",
      std::string("function start()\nend\n\nfunction update(dt)\nend\n\nfunction fixed_update(dt)\nend\n"));
  if (req.value("validate", true))
    ensureSyntaxValid(content, utf(full.filename()));
  writeFileAtomic(full, content);
  host.refreshAssets();
  host.events().push("script_created", {{"path", utf(fs::relative(full, root))}}, host.now());
  return {{"path", utf(fs::relative(full, root))}, {"size", content.size()}, {"valid", true}};
}

Json handleScriptRead(McpHost &host, const Json &req) {
  auto root = host.projectRoot();
  auto full = resolveInsideProject(root, req.at("path").get<std::string>(), true, false);
  requireLuaExt(full);
  std::string text = readFileText(full);
  int startLine = req.value("startLine", 1);
  int endLine = req.value("endLine", 0);
  if (startLine > 1 || endLine > 0) {
    std::istringstream iss(text);
    std::string line, out;
    int ln = 0;
    while (std::getline(iss, line)) {
      ++ln;
      if (ln < startLine) continue;
      if (endLine > 0 && ln > endLine) break;
      out += line + "\n";
    }
    return {{"path", utf(fs::relative(full, root))},
            {"content", out},
            {"startLine", startLine},
            {"endLine", endLine > 0 ? endLine : ln},
            {"totalLines", ln}};
  }
  return {{"path", utf(fs::relative(full, root))},
          {"content", text},
          {"size", text.size()}};
}

Json handleScriptWrite(McpHost &host, const Json &req) {
  auto root = host.projectRoot();
  auto full = resolveInsideProject(root, req.at("path").get<std::string>(), false, true);
  requireLuaExt(full);
  std::string content = req.at("content").get<std::string>();
  if (req.value("validate", true))
    ensureSyntaxValid(content, utf(full.filename()));
  writeFileAtomic(full, content);
  host.refreshAssets();
  if (req.value("reload", true) && host.isPlaying() && host.liveGame())
    host.liveGame()->reloadAllScripts();
  host.events().push("script_updated", {{"path", utf(fs::relative(full, root))}}, host.now());
  return {{"path", utf(fs::relative(full, root))}, {"size", content.size()}, {"valid", true}};
}

Json handleScriptPatch(McpHost &host, const Json &req) {
  auto root = host.projectRoot();
  auto full = resolveInsideProject(root, req.at("path").get<std::string>(), true, false);
  requireLuaExt(full);
  std::string text = readFileText(full);
  int replacements = 0;
  auto applyOne = [&](const std::string &target, const std::string &repl) {
    if (target.empty())
      throw McpError("invalid_argument", "Empty patch target", "target");
    size_t pos = text.find(target);
    if (pos == std::string::npos)
      throw McpError("patch_failed", "Patch target text not found in script", "target");
    text.replace(pos, target.size(), repl);
    ++replacements;
  };
  if (req.contains("edits") && req.at("edits").is_array()) {
    for (const auto &ed : req.at("edits"))
      applyOne(ed.at("target").get<std::string>(),
               ed.at("replacement").get<std::string>());
  } else {
    applyOne(req.at("target").get<std::string>(),
             req.at("replacement").get<std::string>());
  }
  if (req.value("validate", true))
    ensureSyntaxValid(text, utf(full.filename()));
  writeFileAtomic(full, text);
  if (req.value("reload", true) && host.isPlaying() && host.liveGame())
    host.liveGame()->reloadAllScripts();
  return {{"path", utf(fs::relative(full, root))},
          {"replacements", replacements},
          {"valid", true}};
}

Json handleScriptAttach(McpHost &host, const Json &req) {
  auto re = resolveEntity(host, req.at("entity"));
  auto root = host.projectRoot();
  auto full = resolveInsideProject(root, req.at("path").get<std::string>(), true, false);
  requireLuaExt(full);
  if (host.isPlaying() && host.liveGame()) {
    auto &r = host.liveGame()->mutableRegistry();
    auto &sc = r.get_or_emplace<Script>(re.runtime);
    sc.path = full;
    if (req.contains("params") && req.at("params").is_object())
      sc.parameters = req.at("params").get<std::map<std::string, double>>();
    host.liveGame()->reloadScriptForEntity(re.runtime);
    return {{"entity", re.guid}, {"path", utf(fs::relative(full, root))}};
  }
  Object before = host.doc().objects[re.editIndex];
  auto &o = host.doc().objects[re.editIndex];
  o.script = full;
  if (req.contains("params") && req.at("params").is_object())
    o.parameters = req.at("params").get<std::map<std::string, double>>();
  host.undo().recordModify(before, o, re.editIndex, "MCP: attach script", "",
                           host.now());
  host.markDirty();
  return {{"entity", re.guid}, {"path", utf(fs::relative(full, root))}};
}

Json handleScriptDetach(McpHost &host, const Json &req) {
  auto re = resolveEntity(host, req.at("entity"));
  if (host.isPlaying() && host.liveGame()) {
    auto &r = host.liveGame()->mutableRegistry();
    (void)r.remove<Script>(re.runtime);
    return {{"entity", re.guid}, {"detached", true}};
  }
  Object before = host.doc().objects[re.editIndex];
  host.doc().objects[re.editIndex].script.clear();
  host.undo().recordModify(before, host.doc().objects[re.editIndex],
                           re.editIndex, "MCP: detach script", "", host.now());
  host.markDirty();
  return {{"entity", re.guid}, {"detached", true}};
}

Json handleScriptValidate(McpHost &host, const Json &req) {
  std::string code;
  std::string name = "script.lua";
  if (req.contains("content") && req.at("content").is_string()) {
    code = req.at("content").get<std::string>();
    name = req.value("name", name);
  } else if (req.contains("path") && req.at("path").is_string()) {
    auto full = resolveInsideProject(host.projectRoot(),
                                     req.at("path").get<std::string>(), true, false);
    requireLuaExt(full);
    code = readFileText(full);
    name = utf(full.filename());
  } else {
    throw McpError("invalid_argument", "Provide 'content' or 'path'");
  }
  std::string err;
  int line = 0;
  bool valid = Game::validateLuaSyntax(code, name, err, line);
  return {{"valid", valid}, {"error", err}, {"line", line}, {"name", name}};
}

Json handleScriptReload(McpHost &host, const Json &req) {
  if (!host.isPlaying() || !host.liveGame())
    throw McpError("wrong_mode", "Hot reload requires Play Mode");
  if (req.contains("entity") && !req.at("entity").is_null()) {
    auto re = resolveEntity(host, req.at("entity"));
    host.liveGame()->reloadScriptForEntity(re.runtime);
    return {{"reloaded", re.guid}};
  }
  host.liveGame()->reloadAllScripts();
  return {{"reloaded", "all"},
          {"modules", host.liveGame()->loadedScriptModules()}};
}

Json handleScriptErrors(McpHost &host, const Json &req) {
  Json arr = Json::array();
  if (host.liveGame()) {
    for (const auto &e : host.liveGame()->runtimeErrors()) {
      if (e.category == "lua") {
        arr.push_back({{"source", e.source},
                       {"message", e.message},
                       {"line", e.line},
                       {"time", e.time}});
      }
    }
  }
  for (const auto &line : host.logs()) {
    if (line.find(".lua:") != std::string::npos ||
        line.find("Lua") != std::string::npos ||
        line.find("Missing Lua") != std::string::npos) {
      arr.push_back({{"source", "log"}, {"message", line}, {"line", 0}});
    }
  }
  if (req.value("clear", false) && host.liveGame())
    host.liveGame()->clearRuntimeErrors();
  return paginateArray(arr, req);
}

Json handleScriptApi(McpHost &host, const Json &req) {
  fs::path docPath = host.homeDir() / "docs" / "Lua.md";
  std::error_code ec;
  if (!fs::is_regular_file(docPath, ec))
    throw McpError("not_found", "docs/Lua.md not found");
  std::string query = req.value("query", std::string{});
  std::ifstream in(docPath);
  std::string line;
  Json matches = Json::array();
  int ln = 0;
  while (std::getline(in, line)) {
    ++ln;
    if (query.empty() || containsCaseInsensitive(line, query))
      matches.push_back({{"line", ln}, {"text", line}});
  }
  return paginateArray(matches, req, 40);
}

} // namespace fr::mcp
