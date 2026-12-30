#include "ProjectTools.hpp"
#include <fstream>
#include <set>

namespace fr::mcp {
namespace {

Json projectStructure(const fs::path &root, int maxDepth, int maxItems) {
  Json arr = Json::array();
  if (root.empty() || !fs::is_directory(root))
    return arr;
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(
           root, fs::directory_options::skip_permission_denied, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) { ec.clear(); continue; }
    if (it.depth() > maxDepth) {
      it.disable_recursion_pending();
      continue;
    }
    if (int(arr.size()) >= maxItems)
      break;
    auto rel = utf(fs::relative(it->path(), root, ec));
    arr.push_back({{"path", rel},
                   {"isDir", it->is_directory(ec)},
                   {"size", it->is_regular_file(ec) ? it->file_size(ec) : 0}});
  }
  return arr;
}

Json checkProjectMissing(const McpHost &host) {
  Json missing = Json::array();
  for (const auto &o : host.doc().objects) {
    if (!o.source.empty() && !fs::exists(o.source))
      missing.push_back({{"guid", o.guid},
                         {"name", o.name},
                         {"kind", "model"},
                         {"path", utf(o.source)}});
    if (!o.script.empty() && !fs::exists(o.script))
      missing.push_back({{"guid", o.guid},
                         {"name", o.name},
                         {"kind", "script"},
                         {"path", utf(o.script)}});
  }
  return missing;
}

Json sceneDependencies(const McpHost &host) {
  Json models = Json::array();
  Json scripts = Json::array();
  std::set<std::string> seenM, seenS;
  for (const auto &o : host.doc().objects) {
    if (!o.source.empty()) {
      auto s = utf(o.source);
      if (seenM.insert(s).second)
        models.push_back({{"path", s}, {"exists", fs::exists(o.source)}});
    }
    if (!o.script.empty()) {
      auto s = utf(o.script);
      if (seenS.insert(s).second)
        scripts.push_back({{"path", s}, {"exists", fs::exists(o.script)}});
    }
  }
  return {{"models", std::move(models)}, {"scripts", std::move(scripts)}};
}

} // namespace

Json handleProjectAction(McpHost &host, const Json &req) {
  std::string action = req.value("action", std::string{"info"});
  if (action == "info" || action == "settings_get") {
    const auto &d = host.doc();
    return {{"file", utf(host.projectFile())},
            {"root", utf(host.projectRoot())},
            {"guid", d.guid},
            {"title", d.title},
            {"width", d.width},
            {"height", d.height},
            {"vsync", d.vsync},
            {"autosave", d.autosave},
            {"dirty", host.isDirty()},
            {"revision", host.undo().revision()},
            {"objectCount", d.objects.size()},
            {"preset", d.preset}};
  }
  if (action == "list") {
    Json arr = Json::array();
    for (const auto &p : host.recentProjects())
      arr.push_back({{"path", utf(p)}, {"exists", fs::exists(p)}});
    return {{"recent", std::move(arr)}};
  }
  if (action == "structure") {
    return {{"root", utf(host.projectRoot())},
            {"entries", projectStructure(host.projectRoot(),
                                         req.value("depth", 4),
                                         req.value("limit", 200))}};
  }
  if (action == "dependencies")
    return sceneDependencies(host);
  if (action == "check_missing") {
    auto missing = checkProjectMissing(host);
    return {{"missing", missing}, {"count", missing.size()}};
  }
  if (action == "changes") {
    return {{"dirty", host.isDirty()},
            {"revision", host.undo().revision()},
            {"undoSteps", host.undo().stepCount()},
            {"history", [&]() {
               Json arr = Json::array();
               for (const auto &h : host.undo().history(20))
                 arr.push_back({{"label", h.label}, {"entries", h.entryCount}, {"isUndo", h.isUndo}});
               return arr;
             }()}};
  }
  if (action == "build_status") {
    auto bs = host.buildStatus();
    return {{"running", bs.running},
            {"succeeded", bs.succeeded},
            {"outputPath", bs.outputPath},
            {"message", bs.message}};
  }
  if (action == "scenes") {
    auto root = host.projectRoot();
    Json arr = Json::array();
    if (!root.empty() && fs::is_directory(root)) {
      std::error_code ec;
      for (auto it = fs::recursive_directory_iterator(
               root, fs::directory_options::skip_permission_denied, ec);
           it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (it->is_regular_file() && it->path().extension() == ".frproj")
          arr.push_back(utf(fs::relative(it->path(), root, ec)));
      }
    }
    return {{"current", utf(host.projectFile())}, {"scenes", std::move(arr)}};
  }

  if (action == "settings_set") {
    if (host.isPlaying())
      throw McpError("wrong_mode", "Stop Play Mode before changing project settings");
    auto &d = host.doc();
    if (req.contains("title")) d.title = req.at("title").get<std::string>();
    if (req.contains("width")) d.width = std::clamp(req.at("width").get<int>(), 640, 7680);
    if (req.contains("height")) d.height = std::clamp(req.at("height").get<int>(), 360, 4320);
    if (req.contains("vsync")) d.vsync = req.at("vsync").get<bool>();
    if (req.contains("autosave")) d.autosave = std::clamp(req.at("autosave").get<int>(), 0, 3600);
    host.markDirty();
    return {{"updated", true}, {"title", d.title}, {"width", d.width}, {"height", d.height},
            {"vsync", d.vsync}, {"autosave", d.autosave}};
  }
  if (action == "autosave") {
    if (host.projectFile().empty())
      throw McpError("no_project", "Save project once before autosaving");
    host.saveProject(host.projectFile(), true);
    return {{"autosaved", utf(host.projectFile()) + ".autosave"}};
  }
  if (action == "recover") {
    fs::path pf = host.projectFile();
    if (req.contains("path") && req.at("path").is_string() && !req.at("path").get<std::string>().empty())
      pf = fs::u8path(req.at("path").get<std::string>());
    fs::path rec = pf;
    rec += ".autosave";
    if (!fs::exists(rec))
      throw McpError("not_found", "No autosave recovery file found");
    host.openProject(rec, true);
    return {{"recovered", utf(rec)}};
  }
  if (action == "new") {
    if (host.isPlaying() || host.pendingImports() > 0)
      throw McpError("busy", "Stop Play and wait for pending assets");
    if (host.isDirty() && !req.value("replace", false))
      throw McpError("unsaved_changes", "Save before switching, or pass replace=true");
    auto path = fs::u8path(req.at("path").get<std::string>());
    if (!path.is_absolute())
      throw McpError("invalid_path", "Absolute path required", "path");
    host.newProject(path);
    return utf(host.projectFile());
  }
  if (action == "open" || action == "switch_scene") {
    if (host.isPlaying() || host.pendingImports() > 0)
      throw McpError("busy", "Stop Play and wait for pending assets");
    if (host.isDirty() && !req.value("replace", false))
      throw McpError("unsaved_changes", "Save before switching, or pass replace=true");
    auto raw = req.at("path").get<std::string>();
    auto path = fs::u8path(raw);
    if (!path.is_absolute())
      path = resolveInsideProject(host.projectRoot(), raw, true, false);
    if (path.extension() != ".frproj")
      throw McpError("invalid_path", "Expected .frproj file", "path");
    host.openProject(path, true);
    return utf(host.projectFile());
  }
  if (action == "save" || action == "save_as") {
    if (host.isPlaying() || host.pendingImports() > 0)
      throw McpError("busy", "Stop Play and wait for pending assets");
    fs::path path = req.contains("path") && req.at("path").is_string()
                        ? fs::u8path(req.at("path").get<std::string>())
                        : fs::path{};
    if (path.empty())
      path = host.projectFile();
    if (!path.is_absolute() || path.extension() != ".frproj")
      throw McpError("invalid_path", "Save requires an absolute .frproj path", "path");
    if (action == "save" && fs::exists(path) && path != host.projectFile())
      throw McpError("already_exists", "Use save_as to overwrite a different file", "path");
    host.saveProject(path, false);
    return utf(host.projectFile());
  }
  if (action == "build") {
    if (host.isPlaying() || host.pendingImports() > 0)
      throw McpError("busy", "Stop Play and wait for pending assets");
    auto path = fs::u8path(req.at("path").get<std::string>());
    if (!path.is_absolute() || fs::exists(path))
      throw McpError("invalid_path", "New unused absolute build folder required", "path");
    host.startBuild(path);
    auto bs = host.buildStatus();
    if (!bs.succeeded)
      throw McpError("build_failed", bs.message);
    return bs.message;
  }
  throw McpError("unknown_action", "Unknown project action: " + action);
}

} // namespace fr::mcp
