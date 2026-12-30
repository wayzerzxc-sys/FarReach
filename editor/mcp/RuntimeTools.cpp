#include "RuntimeTools.hpp"
#include "EntityTools.hpp"
#include "SubsystemTools.hpp"
#include "ui_context.hpp"
#include <algorithm>

namespace fr::mcp {
namespace {

Json snapshotCompact(McpHost &host) {
  Json out = Json::object();
  if (!host.isPlaying() || !host.liveGame())
    return out;
  auto *g = host.liveGame();
  out["step"] = g->fixedStepCount();
  out["paused"] = g->isPaused();
  out["camera"] = xyz(g->camera().position);
  Json flags = Json::object();
  for (const auto &[k, v] : g->story()) {
    if (auto *b = std::get_if<bool>(&v)) flags[k] = *b;
    else if (auto *d = std::get_if<double>(&v)) flags[k] = *d;
    else if (auto *s = std::get_if<std::string>(&v)) flags[k] = *s;
  }
  out["story"] = std::move(flags);
  out["choiceActive"] = g->hud().choice.active;
  out["subtitle"] = g->hud().subtitle.text;
  Json entities = Json::object();
  auto &r = g->registry();
  for (auto e : r.view<Identity, Transform>()) {
    if (r.all_of<PendingDestroy>(e)) continue;
    const auto &id = r.get<Identity>(e);
    const auto &tr = r.get<Transform>(e);
    entities[id.guid] = {{"name", id.name}, {"pos", xyz(tr.position)}, {"enabled", id.enabled}};
  }
  out["entities"] = std::move(entities);
  return out;
}

bool evaluateCondition(McpHost &host, const Json &cond) {
  if (!host.isPlaying() || !host.liveGame())
    return false;
  auto *g = host.liveGame();
  std::string kind = cond.value("type", std::string{});
  if (kind == "choice_active")
    return g->hud().choice.active == cond.value("value", true);
  if (kind == "subtitle_contains")
    return containsCaseInsensitive(g->hud().subtitle.text, cond.value("text", std::string{}));
  if (kind == "story_flag") {
    auto key = cond.at("key").get<std::string>();
    auto it = g->story().find(key);
    if (it == g->story().end()) return false;
    if (!cond.contains("equals")) return true;
    const auto &eq = cond.at("equals");
    if (auto *b = std::get_if<bool>(&it->second)) return eq.is_boolean() && eq.get<bool>() == *b;
    if (auto *d = std::get_if<double>(&it->second)) return eq.is_number() && std::abs(eq.get<double>() - *d) < 1e-6;
    if (auto *s = std::get_if<std::string>(&it->second)) return eq.is_string() && eq.get<std::string>() == *s;
    return false;
  }
  if (kind == "ui_visible") {
    auto *w = g->ui().find(cond.at("id").get<std::string>());
    return w && w->visible;
  }
  if (kind == "grounded") {
    auto re = resolveEntity(host, cond.at("entity"));
    return g->grounded(re.runtime) == cond.value("value", true);
  }
  return false;
}

} // namespace

Json handlePlayback(McpHost &host, const Json &req) {
  std::string action = req.at("action").get<std::string>();
  if (action == "play" && !host.isPlaying())
    host.startPlay();
  else if (action == "stop" && host.isPlaying())
    host.stopPlay();
  else if (action == "pause" && host.isPlaying())
    host.setPaused(true);
  else if (action == "resume" && host.isPlaying())
    host.setPaused(false);
  else if (action == "step" && host.isPlaying()) {
    int ticks = std::clamp(req.value("ticks", 1), 1, 600);
    if (ticks == 1 && !host.hasPendingRuntimeInput()) {
      host.setPaused(true);
      host.requestStepFrame();
    } else {
      Actions a{};
      if (req.contains("move")) {
        auto m = parseVec3({req.at("move").at(0), req.at("move").at(1), 0.f});
        a.move = {m.x, m.y};
      }
      if (req.contains("look")) {
        a.look = {req.at("look").at(0).get<float>(), req.at("look").at(1).get<float>()};
      }
      a.jump = req.value("jump", false);
      a.sprint = req.value("sprint", false);
      a.fire = req.value("fire", false);
      if (req.contains("keys") && req.at("keys").is_array()) {
        for (const auto &k : req.at("keys")) {
          int bit = keyBit(k.get<std::string>());
          if (bit >= 0) {
            a.keysDown |= (uint64_t(1) << bit);
            a.keysPressed |= (uint64_t(1) << bit);
          }
        }
      }
      host.setPaused(true);
      host.tickPlayFixed(ticks, a);
    }
  } else if (action == "set_time_scale" && host.isPlaying() && host.liveGame()) {
    host.liveGame()->setTimeScale(req.at("scale").get<float>());
  }
  if (action == "play" && !host.isPlaying())
    throw McpError("play_failed", host.status());
  Json res = {{"playing", host.isPlaying()}, {"paused", host.isPaused()}};
  if (host.liveGame()) {
    res["sessionId"] = host.liveGame()->sessionId();
    res["fixedSteps"] = host.liveGame()->fixedStepCount();
    res["timeScale"] = host.liveGame()->timeScale();
  }
  return res;
}

Json handleRuntimeInput(McpHost &host, const Json &req) {
  if (!host.isPlaying() || !host.liveGame())
    throw McpError("wrong_mode", "Simulated input requires Play Mode");
  auto *g = host.liveGame();
  int ticks = std::clamp(req.value("ticks", 1), 1, 600);
  bool executeNow = req.value("executeNow", true);

  Actions a{};
  if (req.contains("move") && req.at("move").is_array() && req.at("move").size() >= 2)
    a.move = {req.at("move").at(0).get<float>(), req.at("move").at(1).get<float>()};
  if (req.contains("look") && req.at("look").is_array() && req.at("look").size() >= 2)
    a.look = {req.at("look").at(0).get<float>(), req.at("look").at(1).get<float>()};
  a.jump = req.value("jump", false);
  a.sprint = req.value("sprint", false);
  a.fire = req.value("fire", false);

  std::vector<std::string> heldKeys;
  if (req.contains("holdKeys") && req.at("holdKeys").is_array()) {
    for (const auto &k : req.at("holdKeys"))
      heldKeys.push_back(k.get<std::string>());
  }
  if (req.contains("key") && req.at("key").is_string()) {
    heldKeys.push_back(req.at("key").get<std::string>());
  }
  // Automatically translate WASD key holds into move vector for CharacterVirtual.
  uint64_t mask = 0;
  for (const auto &kn : heldKeys) {
    int bit = keyBit(kn);
    if (bit >= 0) mask |= (uint64_t(1) << bit);
    auto low = toLowerAscii(kn);
    if (low == "w") a.move.y = 1.f;
    else if (low == "s") a.move.y = -1.f;
    else if (low == "d") a.move.x = 1.f;
    else if (low == "a") a.move.x = -1.f;
    else if (low == "space") a.jump = true;
    else if (low == "shift") a.sprint = true;
  }
  a.keysDown = mask;

  // Optional direct UI interaction in the same call.
  if (req.contains("ui") && req.at("ui").is_object()) {
    const auto &ui = req.at("ui");
    std::string err;
    ReflectValue rv = ui.contains("value") ? jsonToReflect(ui.at("value")) : ReflectValue{};
    if (!g->injectUiEvent(ui.at("id").get<std::string>(),
                          ui.value("action", std::string{"click"}), rv, err))
      throw McpError("ui_error", err);
  }

  if (executeNow) {
    for (int i = 0; i < ticks; ++i) {
      Actions stepAct = a;
      stepAct.keysPressed = (i == 0) ? mask : 0;
      stepAct.jump = (i == 0) ? a.jump : false;
      if (i == 0 && !heldKeys.empty())
        stepAct.lastKeyPressed = heldKeys.front();
      g->tickFixed(1.f / 60.f, stepAct);
    }
    return {{"executedTicks", ticks},
            {"fixedSteps", g->fixedStepCount()},
            {"camera", xyz(g->camera().position)}};
  }

  RuntimeInputCommand cmd;
  cmd.kind = "step";
  cmd.move = a.move;
  cmd.look = a.look;
  cmd.value = a.jump;
  cmd.remainingTicks = ticks;
  if (!heldKeys.empty()) cmd.key = heldKeys.front();
  host.enqueueRuntimeInput(std::move(cmd));
  return {{"queuedTicks", ticks}};
}

Json handleRuntimeState(McpHost &host, const Json &req) {
  if (!host.isPlaying() || !host.liveGame())
    throw McpError("wrong_mode", "Runtime state requires Play Mode");
  auto *g = host.liveGame();
  Json res = {{"sessionId", g->sessionId()},
              {"paused", host.isPaused()},
              {"fixedSteps", g->fixedStepCount()},
              {"timeScale", g->timeScale()},
              {"camera", {{"position", xyz(g->camera().position)},
                          {"fov", g->camera().verticalFov}}},
              {"physics", [&]() {
                 auto ps = g->physicsStats();
                 return Json{{"staticBodies", ps.staticBodies},
                             {"dynamicBodies", ps.dynamicBodies},
                             {"characters", ps.characters},
                             {"activeContacts", ps.activeContacts},
                             {"steps", ps.steps}};
               }()},
              {"errorsCount", g->runtimeErrors().size()}};
  if (g->playerEntity() != entt::null)
    res["playerHandle"] = makeRuntimeHandle(*g, g->playerEntity());
  if (req.value("includeEntities", false))
    res["entities"] = handleEntityQuery(host, req);
  if (req.value("includeSnapshot", false))
    res["snapshot"] = snapshotCompact(host);
  return res;
}

Json handleRuntimeWait(McpHost &host, const Json &req) {
  if (!host.isPlaying() || !host.liveGame())
    throw McpError("wrong_mode", "wait requires Play Mode");
  auto *g = host.liveGame();
  Json cond = req.at("condition");
  int maxTicks = std::clamp(req.value("maxTicks", 180), 1, 1800);
  int elapsed = 0;
  while (elapsed < maxTicks) {
    if (evaluateCondition(host, cond))
      return {{"satisfied", true}, {"elapsedTicks", elapsed}, {"fixedSteps", g->fixedStepCount()}};
    Actions empty{};
    g->tickFixed(1.f / 60.f, empty);
    ++elapsed;
  }
  return {{"satisfied", false}, {"elapsedTicks", elapsed}, {"fixedSteps", g->fixedStepCount()}};
}

Json handleRuntimeDiff(McpHost &host, const Json &req) {
  Json before = req.value("before", Json::object());
  Json after = snapshotCompact(host);
  Json changes = Json::array();
  if (before.contains("story") && after.contains("story") && before["story"] != after["story"])
    changes.push_back({{"field", "story"}, {"before", before["story"]}, {"after", after["story"]}});
  if (before.contains("camera") && after.contains("camera") && before["camera"] != after["camera"])
    changes.push_back({{"field", "camera"}, {"before", before["camera"]}, {"after", after["camera"]}});
  if (before.contains("entities") && after.contains("entities")) {
    for (auto &[guid, aval] : after["entities"].items()) {
      if (!before["entities"].contains(guid))
        changes.push_back({{"entity", guid}, {"change", "added"}, {"after", aval}});
      else if (before["entities"][guid] != aval)
        changes.push_back({{"entity", guid}, {"change", "modified"},
                           {"before", before["entities"][guid]}, {"after", aval}});
    }
    for (auto &[guid, bval] : before["entities"].items()) {
      if (!after["entities"].contains(guid))
        changes.push_back({{"entity", guid}, {"change", "removed"}, {"before", bval}});
    }
  }
  return {{"changes", std::move(changes)}, {"snapshot", std::move(after)}};
}

} // namespace fr::mcp
