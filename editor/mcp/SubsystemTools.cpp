#include "SubsystemTools.hpp"
#include "ComponentRegistry.hpp"
#include "EntityTools.hpp"
#include "ui_context.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace fr::mcp {
namespace {

std::string canonicalSystemName(const std::string &name) {
  if (name == "navigation")
    return "nav";
  return name;
}

Game *requirePlay(McpHost &host, const std::string &what) {
  if (!host.isPlaying() || !host.liveGame())
    throw McpError("wrong_mode", what + " requires Play Mode");
  return host.liveGame();
}

ResolvedEntity requirePlayEntity(McpHost &host, Game &g, const Json &args,
                                 const char *field = "entity") {
  if (!args.is_object() || !args.contains(field))
    throw McpError("missing_field", std::string("Missing '") + field + "' argument", field);
  auto re = resolveEntity(host, args.at(field));
  if (re.runtime == entt::null || !g.registry().valid(re.runtime))
    throw McpError("not_found", std::string("Entity not found in Play Mode"), field);
  return re;
}

double requireFiniteDouble(const Json &args, const char *key) {
  if (!args.is_object() || !args.contains(key))
    throw McpError("missing_field", std::string("Missing '") + key + "' argument", key);
  const auto &v = args.at(key);
  if (!v.is_number())
    throw McpError("invalid_argument", std::string("Expected finite number for '") + key + "'", key);
  double d = v.get<double>();
  if (!std::isfinite(d))
    throw McpError("invalid_argument", std::string("Expected finite number for '") + key + "'", key);
  return d;
}

float requireFiniteFloat(const Json &args, const char *key) {
  return float(requireFiniteDouble(args, key));
}

double optFiniteDouble(const Json &args, const char *key, double def) {
  if (!args.is_object() || !args.contains(key) || args.at(key).is_null())
    return def;
  const auto &v = args.at(key);
  if (!v.is_number())
    throw McpError("invalid_argument", std::string("Expected finite number for '") + key + "'", key);
  double d = v.get<double>();
  if (!std::isfinite(d))
    throw McpError("invalid_argument", std::string("Expected finite number for '") + key + "'", key);
  return d;
}

float optFiniteFloat(const Json &args, const char *key, float def) {
  return float(optFiniteDouble(args, key, def));
}

bool requireBool(const Json &args, const char *key) {
  if (!args.is_object() || !args.contains(key))
    throw McpError("missing_field", std::string("Missing '") + key + "' argument", key);
  if (!args.at(key).is_boolean())
    throw McpError("invalid_argument", std::string("Expected boolean for '") + key + "'", key);
  return args.at(key).get<bool>();
}

bool optBool(const Json &args, const char *key, bool def) {
  if (!args.is_object() || !args.contains(key) || args.at(key).is_null())
    return def;
  if (!args.at(key).is_boolean())
    throw McpError("invalid_argument", std::string("Expected boolean for '") + key + "'", key);
  return args.at(key).get<bool>();
}

int requireInt(const Json &args, const char *key) {
  if (!args.is_object() || !args.contains(key))
    throw McpError("missing_field", std::string("Missing '") + key + "' argument", key);
  const auto &v = args.at(key);
  if (!v.is_number_integer())
    throw McpError("invalid_argument", std::string("Expected integer for '") + key + "'", key);
  return v.get<int>();
}

int optInt(const Json &args, const char *key, int def) {
  if (!args.is_object() || !args.contains(key) || args.at(key).is_null())
    return def;
  const auto &v = args.at(key);
  if (!v.is_number_integer())
    throw McpError("invalid_argument", std::string("Expected integer for '") + key + "'", key);
  return v.get<int>();
}

uint32_t requireUint32(const Json &args, const char *key) {
  if (!args.is_object() || !args.contains(key))
    throw McpError("missing_field", std::string("Missing '") + key + "' argument", key);
  const auto &v = args.at(key);
  if (!v.is_number_integer())
    throw McpError("invalid_argument", std::string("Expected non-negative integer for '") + key + "'", key);
  int64_t val = v.get<int64_t>();
  if (val < 0 || val > int64_t(std::numeric_limits<uint32_t>::max()))
    throw McpError("out_of_range", std::string("'") + key + "' out of uint32 range", key);
  return uint32_t(val);
}

std::string requireNonEmptyString(const Json &args, const char *key) {
  if (!args.is_object() || !args.contains(key))
    throw McpError("missing_field", std::string("Missing '") + key + "' argument", key);
  const auto &v = args.at(key);
  if (!v.is_string())
    throw McpError("invalid_argument", std::string("Expected string for '") + key + "'", key);
  std::string s = v.get<std::string>();
  if (s.empty())
    throw McpError("invalid_argument", std::string("'") + key + "' must not be empty", key);
  return s;
}

glm::vec3 parseFiniteVec3(const Json &j, const char *field) {
  if (!j.is_array() || j.size() != 3)
    throw McpError("invalid_argument", std::string("Expected [x, y, z] array for '") + field + "'", field);
  glm::vec3 out{};
  for (int i = 0; i < 3; ++i) {
    if (!j.at(i).is_number())
      throw McpError("invalid_argument", std::string("Expected finite number in '") + field + "'", field);
    double d = j.at(i).get<double>();
    if (!std::isfinite(d))
      throw McpError("invalid_argument", std::string("Expected finite number in '") + field + "'", field);
    out[i] = float(d);
  }
  return out;
}

glm::dvec3 parseFiniteDVec3(const Json &j, const char *field) {
  if (!j.is_array() || j.size() != 3)
    throw McpError("invalid_argument", std::string("Expected [x, y, z] array for '") + field + "'", field);
  glm::dvec3 out{};
  for (int i = 0; i < 3; ++i) {
    if (!j.at(i).is_number())
      throw McpError("invalid_argument", std::string("Expected finite number in '") + field + "'", field);
    double d = j.at(i).get<double>();
    if (!std::isfinite(d))
      throw McpError("invalid_argument", std::string("Expected finite number in '") + field + "'", field);
    out[i] = d;
  }
  return out;
}

glm::vec3 requireFiniteVec3(const Json &args, const char *key) {
  if (!args.is_object() || !args.contains(key))
    throw McpError("missing_field", std::string("Missing '") + key + "' argument", key);
  return parseFiniteVec3(args.at(key), key);
}

glm::dvec3 requireFiniteDVec3(const Json &args, const char *key) {
  if (!args.is_object() || !args.contains(key))
    throw McpError("missing_field", std::string("Missing '") + key + "' argument", key);
  return parseFiniteDVec3(args.at(key), key);
}

Json navStatsToJson(const NavStats &ns) {
  return {{"built", ns.built},
          {"tiles", ns.tiles},
          {"obstacles", ns.obstacles},
          {"agents", ns.agents},
          {"cellSize", ns.cellSize},
          {"tileSizeCells", ns.tileSizeCells},
          {"origin", xyz(ns.origin)}};
}

Json giStatsToJson(const ProbeVolumeStats &gs) {
  return {{"valid", gs.valid},
          {"dims", {gs.dims.x, gs.dims.y, gs.dims.z}},
          {"center", xyz(gs.center)},
          {"size", xyz(gs.size)},
          {"validProbes", gs.validProbes},
          {"bakeMs", gs.bakeMs}};
}

const char *chunkStatusName(ChunkStatus s) {
  switch (s) {
  case ChunkStatus::Unloaded: return "unloaded";
  case ChunkStatus::Loading: return "loading";
  case ChunkStatus::Loaded: return "loaded";
  case ChunkStatus::Failed: return "failed";
  }
  return "unloaded";
}

Json vehicleTelemetryToJson(const VehicleTelemetry &t) {
  Json wheels = Json::array();
  for (const auto &w : t.wheels) {
    wheels.push_back({{"grounded", w.grounded},
                      {"suspensionLength", w.suspensionLength},
                      {"compression", w.compression},
                      {"steerAngleDeg", w.steerAngleDeg},
                      {"rotationAngleDeg", w.rotationAngleDeg},
                      {"angularVelocity", w.angularVelocity},
                      {"longitudinalSlip", w.longitudinalSlip},
                      {"lateralSlip", w.lateralSlip},
                      {"worldPosition", xyz(w.worldPosition)},
                      {"contactPosition", xyz(w.contactPosition)},
                      {"contactNormal", xyz(w.contactNormal)}});
  }
  return {{"active", t.active},
          {"speed", t.speed},
          {"speedKmh", t.speedKmh},
          {"forwardSpeed", t.forwardSpeed},
          {"rpm", t.rpm},
          {"gear", t.gear},
          {"groundedWheels", t.groundedWheels},
          {"throttle", t.throttle},
          {"steer", t.steer},
          {"brake", t.brake},
          {"handBrake", t.handBrake},
          {"pitch", t.pitch},
          {"roll", t.roll},
          {"yaw", t.yaw},
          {"wheels", std::move(wheels)}};
}

Json boneOverrideToJson(const BoneOverride &ov) {
  return {{"bone", ov.boneName},
          {"position", xyz(ov.pos)},
          {"rotation", xyz(ov.rotDeg)},
          {"scale", xyz(ov.scale)},
          {"weight", ov.weight},
          {"space", ov.space == BoneOverride::Space::Model ? "model" : "local"},
          {"additive", ov.additive}};
}

Json deformToJson(const DeformState *ds) {
  if (!ds)
    return {{"present", false}, {"enabled", false}, {"active", false}};
  const auto &d = ds->deform;
  return {{"present", true},
          {"enabled", d.enabled},
          {"active", d.isActive()},
          {"weight", d.weight},
          {"squash", d.squash},
          {"bendAngle", d.bendAngle},
          {"bendDir", d.bendDir},
          {"twistAngle", d.twistAngle},
          {"taper", d.taper},
          {"waveAmp", d.waveAmp},
          {"waveFreq", d.waveFreq},
          {"waveSpeed", ds->waveSpeed},
          {"wavePhase", d.wavePhase},
          {"waveDir", xyz(d.waveDir)},
          {"jelly", xyz(d.jelly)},
          {"jellyVel", xyz(ds->jellyVel)},
          {"jellyWobble", d.jellyWobble},
          {"jellyFreq", d.jellyFreq},
          {"jellyPhase", d.jellyPhase},
          {"wobbleDecay", ds->wobbleDecay},
          {"stiffness", ds->stiffness},
          {"damping", ds->damping},
          {"minY", d.minY},
          {"maxY", d.maxY}};
}

void applyDeformJson(DeformState &ds, const Json &args) {
  constexpr float kTwoPi = 6.28318530717958647692f;
  auto &d = ds.deform;
  auto numVal = [](const Json &v, const std::string &k) -> float {
    if (!v.is_number())
      throw McpError("invalid_argument", "Expected finite number for '" + k + "'", k);
    double x = v.get<double>();
    if (!std::isfinite(x))
      throw McpError("invalid_argument", "Expected finite number for '" + k + "'", k);
    return float(x);
  };
  for (auto it = args.begin(); it != args.end(); ++it) {
    const std::string &k = it.key();
    const Json &v = it.value();
    if (k == "entity")
      continue;
    if (k == "enabled") {
      if (!v.is_boolean())
        throw McpError("invalid_argument", "Expected boolean for 'enabled'", k);
      d.enabled = v.get<bool>();
    } else if (k == "weight") {
      d.weight = std::clamp(numVal(v, k), 0.f, 1.f);
    } else if (k == "squash") {
      d.squash = std::clamp(numVal(v, k), -0.85f, 3.f);
    } else if (k == "bendAngle" || k == "bend") {
      d.bendAngle = std::clamp(numVal(v, k), -kTwoPi, kTwoPi);
    } else if (k == "bendDir" || k == "bend_dir") {
      d.bendDir = numVal(v, k);
    } else if (k == "twistAngle" || k == "twist") {
      d.twistAngle = std::clamp(numVal(v, k), -2.f * kTwoPi, 2.f * kTwoPi);
    } else if (k == "taper") {
      d.taper = std::clamp(numVal(v, k), -0.95f, 3.f);
    } else if (k == "waveAmp" || k == "wave_amp") {
      d.waveAmp = std::clamp(numVal(v, k), -10.f, 10.f);
    } else if (k == "waveFreq" || k == "wave_freq") {
      d.waveFreq = std::clamp(numVal(v, k), 0.f, 32.f);
    } else if (k == "waveSpeed" || k == "wave_speed") {
      ds.waveSpeed = std::clamp(numVal(v, k), -50.f, 50.f);
    } else if (k == "wavePhase" || k == "wave_phase") {
      d.wavePhase = numVal(v, k);
    } else if (k == "waveDir" || k == "wave_dir") {
      d.waveDir = parseFiniteVec3(v, k.c_str());
    } else if (k == "jelly") {
      d.jelly = parseFiniteVec3(v, k.c_str());
      ds.jellyPos = d.jelly;
    } else if (k == "jellyVel" || k == "jelly_vel") {
      ds.jellyVel = parseFiniteVec3(v, k.c_str());
    } else if (k == "jellyWobble" || k == "jelly_wobble") {
      d.jellyWobble = std::clamp(numVal(v, k), 0.f, 3.f);
    } else if (k == "jellyFreq" || k == "jelly_freq") {
      d.jellyFreq = std::clamp(numVal(v, k), 0.1f, 64.f);
    } else if (k == "jellyPhase" || k == "jelly_phase") {
      d.jellyPhase = numVal(v, k);
    } else if (k == "wobbleDecay" || k == "wobble_decay") {
      ds.wobbleDecay = std::clamp(numVal(v, k), 0.f, 50.f);
    } else if (k == "stiffness") {
      ds.stiffness = std::clamp(numVal(v, k), 1.f, 2000.f);
    } else if (k == "damping") {
      ds.damping = std::clamp(numVal(v, k), 0.1f, 200.f);
    } else if (k == "minY" || k == "min_y") {
      d.minY = numVal(v, k);
    } else if (k == "maxY" || k == "max_y") {
      d.maxY = numVal(v, k);
    } else {
      throw McpError("unknown_field", "Unknown ProceduralDeform field: " + k, k);
    }
  }
}

double activeCameraAspect(const McpHost &host) {
  auto vp = host.viewportRect();
  if (vp[2] > 1.f && vp[3] > 1.f)
    return double(vp[2]) / double(vp[3]);
  auto [ew, eh] = host.extent();
  if (ew > 0 && eh > 0)
    return double(ew) / double(eh);
  return 16.0 / 9.0;
}

Json widgetToJson(const UIWidget &w, bool detailed) {
  Json j = {{"id", w.id},
            {"type", fr::widgetTypeName(w.type)},
            {"parent", w.parentId},
            {"visible", w.visible},
            {"enabled", w.enabled},
            {"rect", {w.rect.x, w.rect.y, w.rect.w, w.rect.h}}};
  if (!w.text.empty()) j["text"] = w.text;
  if (w.type == UIWidgetType::Slider || w.type == UIWidgetType::Progress) {
    j["value"] = w.value;
    j["min"] = w.minValue;
    j["max"] = w.maxValue;
  }
  if (w.type == UIWidgetType::Checkbox || w.type == UIWidgetType::Toggle ||
      w.type == UIWidgetType::Radio)
    j["checked"] = w.checked;
  if (w.type == UIWidgetType::Dropdown || w.type == UIWidgetType::List) {
    j["selectedIndex"] = w.selectedIndex;
    j["items"] = w.items;
  }
  if (w.type == UIWidgetType::Tabs) {
    j["activeTab"] = w.selectedIndex;
    j["items"] = w.items;
  }
  if (detailed) {
    j["children"] = w.children;
    j["opacity"] = w.animOpacity;
    j["zOrder"] = w.zIndex;
    j["dropdownOpen"] = w.dropdownOpen;
    j["modal"] = (w.type == UIWidgetType::Modal);
  }
  return j;
}

Json storyValueToJson(const StoryValue &v) {
  if (auto *b = std::get_if<bool>(&v)) return *b;
  if (auto *d = std::get_if<double>(&v)) return *d;
  if (auto *s = std::get_if<std::string>(&v)) return *s;
  return nullptr;
}

} // namespace

Json handleSystemList(McpHost &, const Json &req) {
  bool detailed = req.value("detailed", false);
  Json arr = Json::array();
  for (const auto *s : ReflectionRegistry::instance().systems())
    arr.push_back(systemDescToJson(*s, detailed));
  return {{"systems", std::move(arr)}};
}

Json handleSystemGet(McpHost &host, const Json &req) {
  std::string rawName = req.at("name").get<std::string>();
  std::string name = canonicalSystemName(rawName);
  const auto *desc = ReflectionRegistry::instance().findSystem(name);
  if (!desc)
    throw McpError("unknown_system", "Unknown system: " + rawName, "name");
  Json out = systemDescToJson(*desc, req.value("schema", false));
  if (name == "environment") {
    out["properties"] = projectFields(serializeEnvironment(host.doc()),
                                      req.value("fields", Json()));
  } else if (name == "render") {
    auto [ew, eh] = host.extent();
    auto ms = host.memoryStats();
    out["properties"] = {{"vsync", host.vsync()},
                         {"fpsLimit", host.prefs().fpsLimit},
                         {"bgFpsLimit", host.prefs().bgFpsLimit},
                         {"presentMode", host.presentMode()},
                         {"gpu", host.gpuName()},
                         {"extent", {ew, eh}},
                         {"vramUsed", ms.used},
                         {"vramBudget", ms.budget},
                         {"vramAllocated", ms.allocated}};
  } else if (name == "audio" && host.liveGame()) {
    out["properties"] = {{"volume", host.liveGame()->audioVolume()}};
  } else if (name == "physics" && host.liveGame()) {
    auto ps = host.liveGame()->physicsStats();
    out["properties"] = {{"staticBodies", ps.staticBodies},
                         {"dynamicBodies", ps.dynamicBodies},
                         {"characters", ps.characters},
                         {"activeContacts", ps.activeContacts},
                         {"steps", ps.steps}};
  } else if (name == "nav" && host.liveGame()) {
    out["properties"] = navStatsToJson(host.liveGame()->navStats());
  } else if (name == "gi" && host.liveGame()) {
    out["properties"] = giStatsToJson(host.liveGame()->probeVolumeStats());
  } else if (name == "camera" && host.liveGame()) {
    auto *g = host.liveGame();
    const auto &cam = g->camera();
    auto [dofFocus, dofBlur] = g->cameraDof();
    auto af = g->cameraAutofocus();
    out["properties"] = {{"position", xyz(cam.position)},
                         {"fov", cam.verticalFov},
                         {"orthographic", cam.orthographic},
                         {"orthoSize", cam.orthoSize},
                         {"dofFocus", dofFocus},
                         {"dofBlur", dofBlur},
                         {"autofocus", {{"enabled", af.enabled},
                                        {"maxDist", af.maxDist},
                                        {"speed", af.speed},
                                        {"focus", af.focus}}}};
  } else if (name == "story" && host.liveGame()) {
    Json flags = Json::object();
    for (const auto &[k, v] : host.liveGame()->story())
      flags[k] = storyValueToJson(v);
    out["properties"] = {{"flags", std::move(flags)}};
  } else if (name == "ui" && host.liveGame()) {
    const auto &u = host.liveGame()->ui();
    out["properties"] = {{"theme", u.theme().name},
                         {"blocksInput", u.blocksInput()},
                         {"wantsCursorUnlock", u.wantsCursorUnlock()},
                         {"hasActiveModal", u.hasActiveModal()},
                         {"focusedId", u.focusedId()},
                         {"widgetCount", u.widgets().size()}};
  }
  return out;
}

Json handleSystemSet(McpHost &host, const Json &req) {
  std::string rawName = req.at("name").get<std::string>();
  std::string name = canonicalSystemName(rawName);
  Json props = req.value("properties", Json::object());
  if (name == "environment") {
    if (host.isPlaying())
      throw McpError("wrong_mode", "Stop Play Mode before editing environment");
    ReflectError err;
    if (!applyReflectToProjectEnv(host.doc(), jsonToReflectMap(props), err))
      throwReflectError(err, "system.set");
    host.markDirty();
    host.events().push("environment_changed", props, host.now());
    return {{"system", name}, {"updated", true}};
  }
  if (name == "render") {
    if (props.contains("vsync")) host.setVsync(props.at("vsync").get<bool>());
    if (props.contains("fpsLimit")) host.prefs().fpsLimit = std::max(0, props.at("fpsLimit").get<int>());
    if (props.contains("bgFpsLimit")) host.prefs().bgFpsLimit = std::max(0, props.at("bgFpsLimit").get<int>());
    return {{"system", name}, {"updated", true}};
  }
  if (name == "audio") {
    if (!host.liveGame())
      throw McpError("wrong_mode", "Audio system requires Play Mode");
    if (props.contains("volume"))
      host.liveGame()->setAudioVolume(props.at("volume").get<float>());
    return {{"system", name}, {"volume", host.liveGame()->audioVolume()}};
  }
  throw McpError("unsupported", "System properties are not writable: " + rawName, "name");
}

Json handleSystemInvoke(McpHost &host, const Json &req) {
  std::string rawName = req.at("name").get<std::string>();
  std::string name = canonicalSystemName(rawName);
  std::string action = req.at("action").get<std::string>();
  Json args = req.value("arguments", Json::object());
  if (!args.is_object())
    throw McpError("invalid_argument", "'arguments' must be an object", "arguments");

  if (name == "environment") {
    if (action == "list_presets") {
      return {{"presets", host.listPresets()}, {"active", host.doc().preset}};
    }
    if (action == "apply_preset") {
      if (host.isPlaying()) throw McpError("wrong_mode", "Stop Play Mode first");
      host.applyPreset(args.at("name").get<std::string>());
      host.markDirty();
      return {{"applied", host.doc().preset}};
    }
    if (action == "save_preset") {
      host.savePreset(args.at("name").get<std::string>());
      return {{"saved", args.at("name").get<std::string>()}};
    }
  } else if (name == "physics") {
    auto *g = requirePlay(host, "Physics actions");
    if (action == "stats") {
      auto ps = g->physicsStats();
      return {{"staticBodies", ps.staticBodies}, {"dynamicBodies", ps.dynamicBodies},
              {"characters", ps.characters}, {"activeContacts", ps.activeContacts},
              {"steps", ps.steps}};
    }
    if (action == "raycast") {
      glm::dvec3 orig = parseDVec3(args.at("origin"), "origin");
      glm::vec3 delta = parseVec3(args.at("delta"), "delta");
      entt::entity ignore = entt::null;
      if (args.contains("ignoreGuid") && !args.at("ignoreGuid").get<std::string>().empty())
        ignore = resolveEntity(host, args.at("ignoreGuid")).runtime;
      auto res = g->raycastFull(orig, delta, ignore);
      if (!res.hit) return {{"hit", false}};
      return {{"hit", true}, {"distance", res.distance},
              {"point", xyz(res.point)}, {"normal", xyz(res.normal)}};
    }
    if (action == "impulse") {
      auto re = resolveEntity(host, args.at("entity"));
      g->applyImpulse(re.runtime, parseVec3(args.at("vector"), "vector"));
      return true;
    }
    if (action == "set_velocity") {
      auto re = resolveEntity(host, args.at("entity"));
      g->setVelocity(re.runtime, parseVec3(args.at("velocity"), "velocity"));
      return true;
    }
    if (action == "move_character") {
      auto re = resolveEntity(host, args.at("entity"));
      g->moveCharacter(re.runtime, parseVec3(args.at("drive"), "drive"));
      return true;
    }
    if (action == "contacts") {
      auto re = resolveEntity(host, args.at("entity"));
      Json arr = Json::array();
      for (auto [other, sensor] : g->contacts(re.runtime)) {
        std::string gd;
        if (auto *id = g->registry().try_get<Identity>(other)) gd = id->guid;
        arr.push_back({{"guid", gd}, {"sensor", sensor}});
      }
      return arr;
    }
    if (action == "set_player") {
      if (!args.contains("entity") || args.at("entity").get<std::string>().empty())
        g->setPlayerEntity(entt::null);
      else
        g->setPlayerEntity(resolveEntity(host, args.at("entity")).runtime);
      return true;
    }
  } else if (name == "nav") {
    auto *g = requirePlay(host, "Navigation actions");
    if (action == "stats") {
      return navStatsToJson(g->navStats());
    }
    if (action == "build") {
      float radius = optFiniteFloat(args, "radius", 0.35f);
      float height = optFiniteFloat(args, "height", 1.8f);
      float climb = optFiniteFloat(args, "climb", 0.4f);
      float slope = optFiniteFloat(args, "slope", 45.f);
      float cell = optFiniteFloat(args, "cell", 0.2f);
      int tileSizeCells = optInt(args, "tileSizeCells", 48);
      if (radius <= 0.f || height <= 0.f || climb < 0.f || slope <= 0.f || slope >= 90.f ||
          cell <= 0.f || tileSizeCells < 8)
        throw McpError("invalid_argument", "Invalid NavMesh build parameters");
      bool ok = g->buildNavMesh(radius, height, climb, slope, cell, tileSizeCells);
      return {{"built", ok}, {"stats", navStatsToJson(g->navStats())}};
    }
    if (action == "clear") {
      g->clearNavMesh();
      return true;
    }
    if (action == "find_path") {
      glm::dvec3 start = requireFiniteDVec3(args, "start");
      glm::dvec3 goal = requireFiniteDVec3(args, "goal");
      auto pts = g->findPath(start, goal);
      Json arr = Json::array();
      for (const auto &p : pts)
        arr.push_back(xyz(p));
      return {{"points", std::move(arr)}, {"count", pts.size()}};
    }
    if (action == "add_obstacle_cylinder") {
      glm::dvec3 pos = requireFiniteDVec3(args, "position");
      float radius = requireFiniteFloat(args, "radius");
      float height = requireFiniteFloat(args, "height");
      if (radius <= 0.f || height <= 0.f)
        throw McpError("invalid_argument", "Obstacle radius and height must be > 0");
      uint32_t handle = g->addNavObstacleCylinder(pos, radius, height);
      return {{"handle", handle}};
    }
    if (action == "add_obstacle_box") {
      glm::dvec3 pos = requireFiniteDVec3(args, "position");
      glm::vec3 half = requireFiniteVec3(args, "halfExtents");
      float yaw = optFiniteFloat(args, "yaw", 0.f);
      if (half.x <= 0.f || half.y <= 0.f || half.z <= 0.f)
        throw McpError("invalid_argument", "Obstacle halfExtents components must be > 0", "halfExtents");
      uint32_t handle = g->addNavObstacleBox(pos, half, yaw);
      return {{"handle", handle}};
    }
    if (action == "remove_obstacle") {
      uint32_t handle = requireUint32(args, "handle");
      return {{"removed", g->removeNavObstacle(handle)}};
    }
    if (action == "clear_obstacles") {
      g->clearNavObstacles();
      return true;
    }
    if (action == "flush_obstacles") {
      g->flushNavObstacles();
      return true;
    }
    if (action == "add_agent") {
      entt::entity ent = entt::null;
      if (args.contains("entity") && !args.at("entity").is_null())
        ent = requirePlayEntity(host, *g, args, "entity").runtime;
      bool hasPos = args.contains("position") && !args.at("position").is_null();
      if (ent == entt::null && !hasPos)
        throw McpError("missing_field", "Provide 'position' or 'entity' for add_agent", "position");
      float maxSpeed = optFiniteFloat(args, "maxSpeed", 3.5f);
      float maxAccel = optFiniteFloat(args, "maxAccel", 8.f);
      float radius = optFiniteFloat(args, "radius", 0.35f);
      float height = optFiniteFloat(args, "height", 1.8f);
      int avoidanceQuality = optInt(args, "avoidanceQuality", 2);
      if (maxSpeed < 0.f || maxAccel <= 0.f || radius <= 0.f || height <= 0.f ||
          avoidanceQuality < 0 || avoidanceQuality > 3)
        throw McpError("invalid_argument", "Invalid crowd agent parameters");
      int id = hasPos
                   ? g->addNavAgentAt(parseFiniteDVec3(args.at("position"), "position"),
                                      ent, maxSpeed, maxAccel, radius, height, avoidanceQuality)
                   : g->addNavAgent(ent, maxSpeed, maxAccel, radius, height, avoidanceQuality);
      return {{"agentId", id}};
    }
    if (action == "remove_agent") {
      int id = requireInt(args, "agentId");
      return {{"removed", g->removeNavAgent(id)}};
    }
    if (action == "set_agent_target") {
      int id = requireInt(args, "agentId");
      glm::dvec3 target = requireFiniteDVec3(args, "target");
      return {{"ok", g->setNavAgentTarget(id, target)}};
    }
    if (action == "stop_agent") {
      int id = requireInt(args, "agentId");
      return {{"ok", g->stopNavAgent(id)}};
    }
    if (action == "agent_state") {
      int id = requireInt(args, "agentId");
      auto st = g->navAgentState(id);
      return {{"active", st.active},
              {"position", xyz(st.pos)},
              {"velocity", xyz(st.vel)},
              {"target", xyz(st.target)},
              {"hasTarget", st.hasTarget}};
    }
    if (action == "clear_agents") {
      g->clearNavAgents();
      return true;
    }
  } else if (name == "gi") {
    auto *g = requirePlay(host, "GI probe actions");
    if (action == "stats")
      return giStatsToJson(g->probeVolumeStats());
    if (action == "bake") {
      float cellSize = optFiniteFloat(args, "cellSize", 1.6f);
      int raysPerProbe = optInt(args, "raysPerProbe", 32);
      if (cellSize < 0.5f || cellSize > 8.f || raysPerProbe < 16 || raysPerProbe > 128)
        throw McpError("invalid_argument", "Invalid GI bake parameters (cellSize 0.5..8.0, raysPerProbe 16..128)");
      bool ok = g->bakeProbeVolume(cellSize, raysPerProbe);
      return {{"baked", ok}, {"stats", giStatsToJson(g->probeVolumeStats())}};
    }
    if (action == "clear") {
      g->clearProbeVolume();
      return true;
    }
  } else if (name == "world") {
    auto *g = requirePlay(host, "World actions");
    if (action == "save") {
      std::string slot = requireNonEmptyString(args, "slot");
      return {{"saved", g->saveWorld(slot)}, {"slot", slot}};
    }
    if (action == "load") {
      std::string slot = requireNonEmptyString(args, "slot");
      return {{"loaded", g->loadWorld(slot)}, {"slot", slot}};
    }
    if (action == "register_chunk") {
      WorldChunk chunk;
      chunk.path = requireNonEmptyString(args, "path");
      chunk.x = requireFiniteDouble(args, "x");
      chunk.z = requireFiniteDouble(args, "z");
      chunk.loadRadius = optFiniteDouble(args, "loadRadius", 100.0);
      chunk.unloadRadius = optFiniteDouble(args, "unloadRadius", 130.0);
      if (chunk.loadRadius <= 0.0 || chunk.unloadRadius < chunk.loadRadius)
        throw McpError("invalid_argument", "Require loadRadius > 0 and unloadRadius >= loadRadius");
      std::string p = chunk.path;
      return {{"registered", g->registerChunk(std::move(chunk))}, {"path", p}};
    }
    if (action == "unregister_chunk") {
      std::string path = requireNonEmptyString(args, "path");
      return {{"unregistered", g->unregisterChunk(path)}, {"path", path}};
    }
    if (action == "chunk_status") {
      std::string path = requireNonEmptyString(args, "path");
      return {{"path", path}, {"status", chunkStatusName(g->chunkStatus(path))}};
    }
    if (action == "set_stream_focus") {
      if (!args.contains("position"))
        throw McpError("missing_field", "Missing 'position' argument (use null to reset)", "position");
      if (args.at("position").is_null()) {
        g->setStreamingFocus(std::nullopt);
        return {{"position", nullptr}, {"cleared", true}};
      }
      glm::dvec3 pos = parseFiniteDVec3(args.at("position"), "position");
      g->setStreamingFocus(pos);
      return {{"position", xyz(pos)}, {"cleared", false}};
    }
  } else if (name == "vehicle") {
    auto *g = requirePlay(host, "Vehicle actions");
    if (action == "list") {
      Json arr = Json::array();
      for (auto e : g->vehicleEntities()) {
        auto tel = g->vehicleTelemetry(e);
        std::string gd, nm;
        if (auto *id = g->registry().try_get<Identity>(e)) {
          gd = id->guid;
          nm = id->name;
        }
        arr.push_back({{"guid", gd},
                       {"handle", makeRuntimeHandle(*g, e)},
                       {"name", nm},
                       {"active", tel.active},
                       {"speed", tel.speed},
                       {"speedKmh", tel.speedKmh},
                       {"rpm", tel.rpm},
                       {"gear", tel.gear},
                       {"groundedWheels", tel.groundedWheels}});
      }
      return {{"vehicles", std::move(arr)}};
    }
    auto re = requirePlayEntity(host, *g, args);
    if (!g->vehicleComponent(re.runtime))
      throw McpError("not_found", "Entity does not have a Vehicle component", "entity");
    if (action == "state") {
      Json out = vehicleTelemetryToJson(g->vehicleTelemetry(re.runtime));
      out["entity"] = re.guid;
      return out;
    }
    if (action == "set_input") {
      float throttle = optFiniteFloat(args, "throttle", 0.f);
      float steer = optFiniteFloat(args, "steer", 0.f);
      float brake = optFiniteFloat(args, "brake", 0.f);
      float handBrake = optFiniteFloat(args, "handBrake", 0.f);
      g->setVehicleInput(re.runtime, throttle, steer, brake, handBrake);
      return true;
    }
    if (action == "set_stunt") {
      bool enabled = requireBool(args, "enabled");
      float maxDeg = optFiniteFloat(args, "maxPitchRollDeg", 180.f);
      if (maxDeg < 0.f)
        throw McpError("invalid_argument", "maxPitchRollDeg must be >= 0", "maxPitchRollDeg");
      g->setVehicleStunt(re.runtime, enabled, maxDeg);
      return true;
    }
    if (action == "impulse") {
      g->applyVehicleImpulse(re.runtime, requireFiniteVec3(args, "vector"));
      return true;
    }
    if (action == "torque") {
      g->addVehicleTorque(re.runtime, requireFiniteVec3(args, "vector"));
      return true;
    }
    if (action == "flip") {
      g->flipVehicle(re.runtime);
      return true;
    }
  } else if (name == "ragdoll") {
    auto *g = requirePlay(host, "Ragdoll actions");
    auto re = requirePlayEntity(host, *g, args);
    if (action == "get") {
      return {{"entity", re.guid}, {"enabled", g->hasRagdoll(re.runtime)}};
    }
    if (action == "set") {
      bool enabled = requireBool(args, "enabled");
      bool ok = g->setRagdoll(re.runtime, enabled);
      return {{"entity", re.guid}, {"ok", ok}, {"enabled", g->hasRagdoll(re.runtime)}};
    }
  } else if (name == "camera") {
    auto *g = requirePlay(host, "Camera actions");
    if (action == "ortho") {
      bool enabled = requireBool(args, "enabled");
      float size = optFiniteFloat(args, "size", g->camera().orthoSize);
      if (size <= 0.f)
        throw McpError("invalid_argument", "Orthographic size must be > 0", "size");
      g->cameraOrtho(enabled, size);
      return {{"enabled", g->camera().orthographic}, {"size", g->camera().orthoSize}};
    }
    if (action == "dof") {
      std::optional<float> focus, blur;
      if (args.contains("focus") && !args.at("focus").is_null())
        focus = requireFiniteFloat(args, "focus");
      if (args.contains("blur") && !args.at("blur").is_null())
        blur = requireFiniteFloat(args, "blur");
      if (focus && *focus <= 0.f)
        throw McpError("invalid_argument", "DoF focus distance must be > 0", "focus");
      if (blur && *blur < 0.f)
        throw McpError("invalid_argument", "DoF blur must be >= 0", "blur");
      g->setCameraDof(focus, blur);
      auto [f, b] = g->cameraDof();
      return {{"focus", f}, {"blur", b}};
    }
    if (action == "autofocus") {
      std::optional<bool> enabled;
      std::optional<float> maxDist, speed;
      if (args.contains("enabled") && !args.at("enabled").is_null())
        enabled = requireBool(args, "enabled");
      if (args.contains("maxDist") && !args.at("maxDist").is_null())
        maxDist = requireFiniteFloat(args, "maxDist");
      if (args.contains("speed") && !args.at("speed").is_null())
        speed = requireFiniteFloat(args, "speed");
      if (maxDist && *maxDist <= 0.f)
        throw McpError("invalid_argument", "maxDist must be > 0", "maxDist");
      if (speed && *speed <= 0.f)
        throw McpError("invalid_argument", "speed must be > 0", "speed");
      g->setCameraAutofocus(enabled, maxDist, speed);
      auto af = g->cameraAutofocus();
      return {{"enabled", af.enabled},
              {"maxDist", af.maxDist},
              {"speed", af.speed},
              {"focus", af.focus}};
    }
    if (action == "world_to_screen") {
      const Camera &cam = g->camera();
      const double aspect = activeCameraAspect(host);
      const glm::dvec3 wp = requireFiniteDVec3(args, "position");
      const glm::dmat4 view = cameraViewMatrixD(cam);
      const glm::dmat4 proj = cameraProjectionD(cam, aspect);
      const glm::dvec4 vp = view * glm::dvec4(wp - cam.position, 1.0);
      const double depth = -vp.z;
      const glm::dvec4 clip = proj * vp;
      if (std::abs(clip.w) < 1e-12)
        return {{"x", 0.5}, {"y", 0.5}, {"visible", false}, {"depth", depth}};
      const glm::dvec3 ndc = glm::dvec3(clip) / clip.w;
      const double nx = ndc.x * 0.5 + 0.5;
      const double ny = ndc.y * 0.5 + 0.5;
      const bool inFront =
          cam.orthographic
              ? (depth >= double(cam.nearPlane) &&
                 depth <= double(cam.nearPlane) + double(std::max(cam.orthoDepth, 1.f)))
              : (depth > double(cam.nearPlane));
      const bool visible = inFront && nx >= 0.0 && nx <= 1.0 && ny >= 0.0 && ny <= 1.0;
      return {{"x", nx}, {"y", ny}, {"visible", visible}, {"depth", depth}};
    }
    if (action == "screen_to_world") {
      const Camera &cam = g->camera();
      const double aspect = activeCameraAspect(host);
      const double nx = requireFiniteDouble(args, "x");
      const double ny = requireFiniteDouble(args, "y");
      const bool hasDepth = args.contains("depth") && !args.at("depth").is_null();
      const double targetDepth = hasDepth ? requireFiniteDouble(args, "depth") : 0.0;
      const double ndcX = nx * 2.0 - 1.0;
      const double ndcY = ny * 2.0 - 1.0;
      const glm::dmat3 basis = glm::mat3_cast(glm::dquat(glm::normalize(cam.rotation)));
      const glm::dvec3 right = basis[0];
      const glm::dvec3 up = basis[1];
      const glm::dvec3 fwd = -basis[2];
      glm::dvec3 origin = cam.position;
      glm::dvec3 dir = fwd;
      if (cam.orthographic) {
        const double halfH = std::max(
            std::isfinite(cam.orthoSize) ? double(cam.orthoSize) : 10.0, 0.01);
        const double halfW = halfH * std::max(aspect, 1e-6);
        origin = cam.position + right * (ndcX * halfW) - up * (ndcY * halfH);
        if (hasDepth)
          origin += fwd * targetDepth;
        dir = fwd;
      } else {
        const double fov = std::clamp(
            std::isfinite(cam.verticalFov) ? double(cam.verticalFov) : 65.0, 1.0, 170.0);
        const double ty = std::tan(glm::radians(fov) * 0.5);
        const double tx = ty * std::max(aspect, 1e-6);
        const glm::dvec3 unnorm = fwd + right * (ndcX * tx) - up * (ndcY * ty);
        dir = glm::normalize(unnorm);
        if (hasDepth)
          origin = cam.position + unnorm * targetDepth;
      }
      return {{"origin", xyz(origin)}, {"direction", xyz(dir)}};
    }
    if (action == "reset_override") {
      g->releaseCameraOverride();
      return {{"released", true}};
    }
  } else if (name == "animation") {
    if (!args.contains("entity"))
      throw McpError("missing_field", "Missing 'entity' argument", "entity");
    auto re = resolveEntity(host, args.at("entity"));
    if (action == "skeleton") {
      const Rig *rig = nullptr;
      if (host.isPlaying() && host.liveGame()) {
        if (auto *rt = host.liveGame()->animationRuntime(re.runtime); rt && rt->skin)
          rig = rt->skin->rig.get();
      } else if (re.editIndex >= 0) {
        for (auto m : host.doc().objects[re.editIndex].meshes) {
          if (const Rig *r = host.rig(m)) { rig = r; break; }
        }
      }
      if (!rig) return {{"hasRig", false}, {"bones", Json::array()}, {"clips", Json::array()}};
      return {{"hasRig", true},
              {"bones", AnimationSystem::listBones(*rig)},
              {"clips", AnimationSystem::listClips(*rig)}};
    }
    if (action == "play") {
      std::string clip = args.at("clip").get<std::string>();
      bool loop = args.value("loop", true);
      float fade = args.value("fade", 0.15f);
      if (host.isPlaying() && host.liveGame())
        host.liveGame()->mutableRegistry().get_or_emplace<Animator>(re.runtime).play(clip, loop, fade);
      else {
        host.doc().objects[re.editIndex].animation.play(clip, loop, fade);
        host.markDirty();
      }
      return true;
    }
    if (action == "stop") {
      float fade = args.value("fade", 0.15f);
      if (host.isPlaying() && host.liveGame()) {
        if (auto *a = host.liveGame()->mutableRegistry().try_get<Animator>(re.runtime)) a->stop(fade);
      } else {
        host.doc().objects[re.editIndex].animation.stop(fade);
        host.markDirty();
      }
      return true;
    }
    if (action == "seek") {
      float t = args.at("time").get<float>();
      if (host.isPlaying() && host.liveGame()) {
        if (auto *a = host.liveGame()->mutableRegistry().try_get<Animator>(re.runtime)) a->seek(t);
      } else {
        host.doc().objects[re.editIndex].animation.seek(t);
      }
      return true;
    }
    if (action == "bone_transform") {
      auto *g = requirePlay(host, "bone_transform");
      auto *rt = g->animationRuntime(re.runtime);
      auto *tr = g->registry().try_get<Transform>(re.runtime);
      if (!rt || !tr) throw McpError("not_found", "Entity has no active animation runtime");
      glm::dvec3 bp{}; glm::quat br{1, 0, 0, 0};
      if (!AnimationSystem::getBoneWorldTransform(*rt, args.at("bone").get<std::string>(),
                                                  tr->position, glm::quat(glm::radians(tr->angles)),
                                                  tr->scale.y, bp, br))
        throw McpError("not_found", "Bone not found");
      return {{"position", xyz(bp)}, {"rotation", xyz(glm::degrees(glm::eulerAngles(br)))}};
    }
    if (action == "socket_transform") {
      auto *g = requirePlay(host, "socket_transform");
      auto *rt = g->animationRuntime(re.runtime);
      if (!rt) throw McpError("not_found", "No animation runtime");
      std::string sn = args.at("socket").get<std::string>();
      for (const auto &sp : rt->socketPoses) {
        if (sp.name == sn && sp.valid)
          return {{"position", xyz(sp.position)},
                  {"rotation", xyz(glm::degrees(glm::eulerAngles(sp.rotation)))}};
      }
      throw McpError("not_found", "Socket not found: " + sn);
    }
    if (action == "root_delta") {
      auto *g = requirePlay(host, "root_delta");
      auto d = g->rootMotionDelta(re.runtime);
      return {{"valid", d.valid}, {"translation", xyz(d.translation)}, {"yawDegrees", d.yawDegrees}};
    }
    if (action == "auto_map") {
      bool overwrite = args.value("overwrite", false);
      const Rig *rig = nullptr;
      BoneMapping *bm = nullptr;
      if (host.isPlaying() && host.liveGame()) {
        if (auto *rt = host.liveGame()->animationRuntime(re.runtime); rt && rt->skin)
          rig = rt->skin->rig.get();
        bm = &host.liveGame()->mutableRegistry().get_or_emplace<AnimationConfig>(re.runtime).boneMapping;
      } else {
        for (auto m : host.doc().objects[re.editIndex].meshes)
          if (const Rig *r = host.rig(m)) { rig = r; break; }
        bm = &host.doc().objects[re.editIndex].animConfig.boneMapping;
        host.markDirty();
      }
      if (!rig) throw McpError("not_found", "Entity has no skeleton rig");
      bm->autoMap(*rig, overwrite);
      Json out = Json::object();
      for (size_t i = 0; i < size_t(HumanoidBone::Count); ++i)
        if (!bm->names[i].empty())
          out[humanoidBoneKey(HumanoidBone(i))] = bm->names[i];
      return out;
    }
    if (action == "morph_list") {
      auto *g = requirePlay(host, "morph_list");
      Json byIdx = Json::object();
      Json byName = Json::object();
      if (const auto *a = g->registry().try_get<Animator>(re.runtime)) {
        for (const auto &[idx, w] : a->morphWeights)
          byIdx[std::to_string(idx)] = w;
        for (const auto &[mn, w] : a->morphWeightsByName)
          byName[mn] = w;
      }
      return {{"entity", re.guid},
              {"names", g->morphNames(re.runtime)},
              {"weightsByIndex", std::move(byIdx)},
              {"weightsByName", std::move(byName)}};
    }
    if (action == "set_morph") {
      auto *g = requirePlay(host, "set_morph");
      if (!args.contains("target"))
        throw McpError("missing_field", "Missing 'target' argument (morph index or name)", "target");
      if (!args.contains("weight"))
        throw McpError("missing_field", "Missing 'weight' argument (number or null)", "weight");
      auto &a = g->mutableRegistry().get_or_emplace<Animator>(re.runtime);
      const auto &wt = args.at("weight");
      bool clear = wt.is_null();
      float val = 0.f;
      if (!clear) {
        if (!wt.is_number() || !std::isfinite(wt.get<double>()))
          throw McpError("invalid_argument", "'weight' must be a finite number or null", "weight");
        val = float(wt.get<double>());
      }
      const auto &tgt = args.at("target");
      if (tgt.is_string()) {
        std::string mn = tgt.get<std::string>();
        if (mn.empty())
          throw McpError("invalid_argument", "Morph target name must not be empty", "target");
        if (clear) a.morphWeightsByName.erase(mn);
        else a.morphWeightsByName[mn] = val;
        return {{"entity", re.guid}, {"target", mn}, {"weight", clear ? Json(nullptr) : Json(val)}};
      }
      if (tgt.is_number_integer()) {
        int64_t idx = tgt.get<int64_t>();
        if (idx < 0 || idx >= 65536)
          throw McpError("out_of_range", "Morph target index must be in [0, 65535]", "target");
        if (clear) a.morphWeights.erase(unsigned(idx));
        else a.morphWeights[unsigned(idx)] = val;
        return {{"entity", re.guid}, {"target", idx}, {"weight", clear ? Json(nullptr) : Json(val)}};
      }
      throw McpError("invalid_argument", "'target' must be a 0-based integer index or string name", "target");
    }
    if (action == "clear_morphs") {
      auto *g = requirePlay(host, "clear_morphs");
      if (auto *a = g->mutableRegistry().try_get<Animator>(re.runtime)) {
        a->morphWeights.clear();
        a->morphWeightsByName.clear();
      }
      return true;
    }
    if (action == "bone_offset") {
      auto *g = requirePlay(host, "bone_offset");
      std::string bone = requireNonEmptyString(args, "bone");
      auto &rt = g->mutableRegistry().get_or_emplace<AnimationRuntime>(re.runtime);
      BoneOverride ov;
      ov.boneName = bone;
      for (const auto &ex : rt.boneOverrides) {
        if (ex.boneName == bone) {
          ov = ex;
          break;
        }
      }
      if (args.contains("position") && !args.at("position").is_null())
        ov.pos = parseFiniteVec3(args.at("position"), "position");
      if (args.contains("rotation") && !args.at("rotation").is_null())
        ov.rotDeg = parseFiniteVec3(args.at("rotation"), "rotation");
      if (args.contains("scale") && !args.at("scale").is_null())
        ov.scale = parseFiniteVec3(args.at("scale"), "scale");
      if (args.contains("weight") && !args.at("weight").is_null()) {
        float w = requireFiniteFloat(args, "weight");
        if (w < 0.f || w > 1.f)
          throw McpError("out_of_range", "weight must be in [0, 1]", "weight");
        ov.weight = w;
      }
      if (args.contains("space") && !args.at("space").is_null()) {
        std::string sp = toLowerAscii(requireNonEmptyString(args, "space"));
        if (sp == "model" || sp == "armature") ov.space = BoneOverride::Space::Model;
        else if (sp == "local") ov.space = BoneOverride::Space::Local;
        else throw McpError("invalid_argument", "space must be 'local' or 'model'", "space");
      }
      if (args.contains("additive") && !args.at("additive").is_null())
        ov.additive = optBool(args, "additive", ov.additive);
      rt.setBoneOverride(ov);
      return boneOverrideToJson(ov);
    }
    if (action == "clear_bone_offsets") {
      auto *g = requirePlay(host, "clear_bone_offsets");
      if (auto *rt = g->mutableRegistry().try_get<AnimationRuntime>(re.runtime)) {
        if (args.contains("bone") && !args.at("bone").is_null()) {
          std::string bone = requireNonEmptyString(args, "bone");
          rt->clearBoneOverride(bone);
        } else {
          rt->clearBoneOverrides();
        }
      }
      return true;
    }
    if (action == "deform_get") {
      auto *g = requirePlay(host, "deform_get");
      return deformToJson(g->registry().try_get<DeformState>(re.runtime));
    }
    if (action == "deform_set") {
      auto *g = requirePlay(host, "deform_set");
      auto &ds = g->mutableRegistry().get_or_emplace<DeformState>(re.runtime);
      if (!args.contains("enabled"))
        ds.deform.enabled = true;
      applyDeformJson(ds, args);
      return deformToJson(&ds);
    }
    if (action == "deform_clear") {
      auto *g = requirePlay(host, "deform_clear");
      (void)g->mutableRegistry().remove<DeformState>(re.runtime);
      return true;
    }
  } else if (name == "story") {
    auto *g = requirePlay(host, "Story actions");
    if (action == "all") {
      Json flags = Json::object();
      for (const auto &[k, v] : g->story()) flags[k] = storyValueToJson(v);
      return flags;
    }
    if (action == "get") {
      auto key = args.at("key").get<std::string>();
      auto it = g->story().find(key);
      if (it == g->story().end()) return nullptr;
      return storyValueToJson(it->second);
    }
    if (action == "set") {
      auto key = args.at("key").get<std::string>();
      const auto &val = args.at("value");
      if (val.is_boolean()) g->setStoryValue(key, val.get<bool>());
      else if (val.is_number()) g->setStoryValue(key, val.get<double>());
      else if (val.is_string()) g->setStoryValue(key, val.get<std::string>());
      else if (val.is_null()) g->eraseStoryValue(key);
      return true;
    }
    if (action == "delete") { g->eraseStoryValue(args.at("key").get<std::string>()); return true; }
    if (action == "clear") { g->clearStory(); return true; }
    if (action == "save") return g->saveStory();
    if (action == "load") return g->loadStory();
    if (action == "hud") {
      const auto &h = g->hud();
      Json texts = Json::object();
      for (const auto &[id, t] : h.texts)
        texts[id] = {{"text", t.text}, {"x", t.x}, {"y", t.y}};
      Json bars = Json::object();
      for (const auto &[id, b] : h.bars)
        bars[id] = {{"value", b.value}, {"x", b.x}, {"y", b.y}, {"w", b.w}, {"h", b.h}};
      return {{"prompt", h.prompt},
              {"subtitle", {{"speaker", h.subtitle.speaker}, {"text", h.subtitle.text}, {"remaining", h.subtitle.remaining}}},
              {"choice", {{"active", h.choice.active}, {"title", h.choice.title},
                          {"options", h.choice.options}, {"highlighted", h.choice.highlighted}}},
              {"texts", std::move(texts)},
              {"bars", std::move(bars)}};
    }
    if (action == "select_choice") {
      g->selectChoice(args.at("index").get<int>());
      return true;
    }
    if (action == "camera_set") {
      g->setCameraOverride(parseDVec3(args.at("position"), "position"),
                           args.at("yaw").get<float>(), args.at("pitch").get<float>(),
                           args.value("roll", 0.f));
      return true;
    }
    if (action == "camera_look_at") { g->cameraLookAt(parseDVec3(args.at("target"), "target")); return true; }
    if (action == "camera_shake") { g->cameraShake(args.at("intensity").get<float>(), args.value("duration", 0.3f)); return true; }
    if (action == "camera_release") { g->releaseCameraOverride(); return true; }
    if (action == "set_subtitle") {
      g->setSubtitle(args.at("text").get<std::string>(), args.value("speaker", std::string{}),
                     args.value("duration", 0.f));
      return true;
    }
    if (action == "set_prompt") { g->setPrompt(args.at("text").get<std::string>()); return true; }
  } else if (name == "ui") {
    auto *g = requirePlay(host, "UI actions");
    auto &u = g->ui();
    if (action == "state") {
      Json modals = Json::array();
      for (const auto &[id, w] : u.widgets())
        if (w.type == UIWidgetType::Modal && w.visible)
          modals.push_back(id);
      return {{"theme", u.theme().name},
              {"blocksInput", u.blocksInput()},
              {"hasActiveModal", u.hasActiveModal()},
              {"activeModals", std::move(modals)},
              {"focusedId", u.focusedId()},
              {"uiScale", u.uiScale()},
              {"virtualWidth", u.virtualWidth()},
              {"virtualHeight", u.virtualHeight()},
              {"widgetCount", u.widgets().size()}};
    }
    if (action == "tree") {
      Json arr = Json::array();
      bool detailed = args.value("detailed", false);
      for (const auto &id : u.drawOrder())
        if (auto *w = u.find(id))
          arr.push_back(widgetToJson(*w, detailed));
      return paginateArray(arr, args, 100);
    }
    if (action == "get") {
      auto id = args.at("id").get<std::string>();
      auto *w = u.find(id);
      if (!w) throw McpError("not_found", "Widget not found: " + id, "id");
      return widgetToJson(*w, true);
    }
    if (action == "stop_anim") {
      u.stopAnimations(args.at("id").get<std::string>());
      return true;
    }
    if (action == "switch_theme") {
      return u.switchTheme(args.at("name").get<std::string>());
    }
    std::string id = action == "blur" ? "" : args.at("id").get<std::string>();
    ReflectValue rv;
    if (args.contains("value"))
      rv = jsonToReflect(args.at("value"));
    std::string err;
    if (!g->injectUiEvent(id, action, rv, err))
      throw McpError("ui_error", err, "id");
    return true;
  } else if (name == "audio") {
    auto *g = requirePlay(host, "Audio actions");
    if (action == "play") {
      auto p = resolveInsideProject(host.projectRoot(), args.at("path").get<std::string>(), true, false);
      return g->audioPlay(p, args.value("volume", 1.f), args.value("loop", false));
    }
    if (action == "play_3d") {
      auto p = resolveInsideProject(host.projectRoot(), args.at("path").get<std::string>(), true, false);
      return g->audioPlay3D(p, parseDVec3(args.at("position"), "position"),
                            args.value("volume", 1.f), args.value("maxDist", 25.f),
                            args.value("loop", false));
    }
    if (action == "stop") { g->audioStop(args.at("handle").get<uint32_t>()); return true; }
    if (action == "stop_all") { g->audioStopAll(); return true; }
  }
  throw McpError("unknown_action", "Unknown action '" + action + "' on system '" + rawName + "'");
}

} // namespace fr::mcp
