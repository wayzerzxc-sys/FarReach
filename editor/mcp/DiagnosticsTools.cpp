#include "DiagnosticsTools.hpp"
#include <sstream>

namespace fr::mcp {

Json handleDiagnostics(McpHost &host, const Json &) {
  auto f = host.lastFrame();
  auto ms = host.memoryStats();
  auto [ew, eh] = host.extent();

  size_t entityCount = host.doc().objects.size();
  Json compCounts = Json::object();
  if (host.isPlaying() && host.liveGame()) {
    auto &r = host.liveGame()->registry();
    entityCount = r.view<Identity>().size();
    for (const auto *desc : ReflectionRegistry::instance().components()) {
      size_t n = 0;
      for (auto e : r.view<Identity>()) {
        ComponentTarget t;
        t.constRegistry = &r;
        t.entity = e;
        if (desc->has && desc->has(t)) ++n;
      }
      if (n > 0) compCounts[desc->name] = n;
    }
  } else {
    for (const auto *desc : ReflectionRegistry::instance().components()) {
      size_t n = 0;
      for (const auto &o : host.doc().objects) {
        ComponentTarget t;
        t.constObject = &o;
        if (desc->has && desc->has(t)) ++n;
      }
      if (n > 0) compCounts[desc->name] = n;
    }
  }

  Json out = {
      {"fps", host.framerate()},
      {"extent", {ew, eh}},
      {"gpu", host.gpuName()},
      {"presentMode", host.presentMode()},
      {"frame",
       {{"cpuMs", f.cpuMs},
        {"cpuWaitMs", f.cpuWaitMs},
        {"gpuMs", f.gpuMs},
        {"visible", f.visible},
        {"occluded", f.occluded},
        {"batches", f.batches},
        {"indirectCalls", f.indirectCalls},
        {"lodSwitches", f.lodSwitches},
        {"geometryBytes", f.geometryBytes},
        {"presented", f.presented}}},
      {"vram",
       {{"usedBytes", ms.used},
        {"budgetBytes", ms.budget},
        {"allocatedBytes", ms.allocated}}},
      {"ecs",
       {{"entities", entityCount},
        {"componentCounts", std::move(compCounts)}}},
      {"pendingImports", host.pendingImports()},
      {"playing", host.isPlaying()},
      {"revision", host.undo().revision()},
      {"undoMemoryBytes", host.undo().memoryBytes()},
      {"unavailableMetrics",
       Json::array({"per_draw_triangle_count", "cpu_subsystem_breakdown",
                    "gpu_wait_idle_split"})},
  };
  if (host.liveGame()) {
    auto ps = host.liveGame()->physicsStats();
    out["physics"] = {{"staticBodies", ps.staticBodies},
                      {"dynamicBodies", ps.dynamicBodies},
                      {"characters", ps.characters},
                      {"activeContacts", ps.activeContacts},
                      {"steps", ps.steps}};
    out["runtimeErrors"] = host.liveGame()->runtimeErrors().size();
  }
  return out;
}

Json handleLogsFiltered(McpHost &host, const Json &req) {
  std::string level = toLowerAscii(req.value("level", std::string{}));
  std::string query = req.value("query", std::string{});
  Json arr = Json::array();
  for (const auto &line : host.logs()) {
    if (!query.empty() && !containsCaseInsensitive(line, query))
      continue;
    if (level == "error") {
      if (!containsCaseInsensitive(line, "error") &&
          !containsCaseInsensitive(line, "ошибка") &&
          !containsCaseInsensitive(line, "missing") &&
          !containsCaseInsensitive(line, "failed"))
        continue;
    } else if (level == "warning") {
      if (!containsCaseInsensitive(line, "warn") &&
          !containsCaseInsensitive(line, "предупрежд"))
        continue;
    } else if (level == "lua") {
      if (!containsCaseInsensitive(line, "lua"))
        continue;
    }
    arr.push_back(line);
  }
  return paginateArray(arr, req, 80);
}

Json handleDocsExport(McpHost &, const Json &req) {
  std::string fmt = req.value("format", std::string{"markdown"});
  auto &reg = ReflectionRegistry::instance();
  if (fmt == "json") {
    Json comps = Json::array();
    for (const auto *c : reg.components())
      comps.push_back(componentDescToJson(*c, true));
    Json syss = Json::array();
    for (const auto *s : reg.systems())
      syss.push_back(systemDescToJson(*s, true));
    return {{"protocolVersion", kProtocolVersion},
            {"schemaHash", std::to_string(reg.schemaVersionHash())},
            {"components", std::move(comps)},
            {"systems", std::move(syss)}};
  }
  std::ostringstream md;
  md << "# FarReach MCP 2.0 Schema Reference\n\n";
  md << "Generated automatically from `ReflectionRegistry`.\n\n";
  md << "## Components\n\n";
  for (const auto *c : reg.components()) {
    md << "### " << c->name << " (`" << c->category << "`)\n\n";
    md << c->description << "\n\n";
    md << "| Field | Type | Default | Edit | Play | ReadOnly | Description |\n";
    md << "|---|---|---|---|---|---|---|\n";
    for (const auto &f : c->fields) {
      md << "| `" << f.name << "` | `" << fieldTypeName(f.type) << "` | "
         << reflectToJson(f.defaultValue).dump() << " | "
         << (f.editMode ? "yes" : "no") << " | "
         << (f.playMode ? "yes" : "no") << " | "
         << (f.readOnly ? "yes" : "no") << " | " << f.description << " |\n";
    }
    if (!c->actions.empty()) {
      md << "\nActions: ";
      for (size_t i = 0; i < c->actions.size(); ++i) {
        if (i) md << ", ";
        md << "`" << c->actions[i].name << "`";
      }
      md << "\n";
    }
    md << "\n";
  }
  md << "## Subsystems\n\n";
  for (const auto *s : reg.systems()) {
    md << "### " << s->name << " (`" << s->category << "`)\n\n";
    md << s->description << "\n\n";
    if (!s->unsupported.empty()) {
      md << "Unsupported: ";
      for (size_t i = 0; i < s->unsupported.size(); ++i) {
        if (i) md << ", ";
        md << "`" << s->unsupported[i] << "`";
      }
      md << "\n\n";
    }
  }
  return {{"markdown", md.str()},
          {"schemaHash", std::to_string(reg.schemaVersionHash())}};
}

} // namespace fr::mcp
