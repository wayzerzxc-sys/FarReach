#include "audio.hpp"
#include "internal.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <json.hpp>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {
using Json = nlohmann::json;

ScriptContext &ctxOf(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}
float numArg(lua_State *L, int i) {
  float v = float(luaL_checknumber(L, i));
  if (!std::isfinite(v))
    luaL_error(L, "Expected finite number");
  return v;
}
float optNum(lua_State *L, int i, float def) {
  if (lua_isnoneornil(L, i))
    return def;
  return numArg(L, i);
}
double dnumArg(lua_State *L, int i) {
  double v = luaL_checknumber(L, i);
  if (!std::isfinite(v))
    luaL_error(L, "Expected finite number");
  return v;
}
void pushStoryValue(lua_State *L, const StoryValue &v) {
  if (auto *b = std::get_if<bool>(&v))
    lua_pushboolean(L, *b);
  else if (auto *d = std::get_if<double>(&v))
    lua_pushnumber(L, *d);
  else if (auto *s = std::get_if<std::string>(&v))
    lua_pushlstring(L, s->data(), s->size());
  else
    lua_pushnil(L);
}
bool writeStoryFile(const fs::path &storage, const StoryMap &story) {
  if (storage.empty())
    return false;
  try {
    fs::create_directories(storage);
    Json j = Json::object();
    for (auto &[k, v] : story) {
      if (auto *b = std::get_if<bool>(&v))
        j[k] = *b;
      else if (auto *d = std::get_if<double>(&v))
        j[k] = *d;
      else if (auto *s = std::get_if<std::string>(&v))
        j[k] = *s;
    }
    auto file = storage / "story.json";
    auto temp = file;
    temp += ".tmp-" + newGuid();
    auto text = j.dump(2);
    std::ofstream out(temp, std::ios::binary);
    out.write(text.data(), text.size());
    out.close();
    if (!out)
      return false;
    fs::rename(temp, file);
    return true;
  } catch (...) {
    return false;
  }
}
bool readStoryFile(const fs::path &storage, StoryMap &story,
                   const Logger &log) {
  if (storage.empty())
    return false;
  try {
    auto file = storage / "story.json";
    if (!fs::is_regular_file(file))
      return false;
    std::ifstream in(file);
    if (!in)
      return false;
    auto j = Json::parse(in);
    if (!j.is_object())
      return false;
    StoryMap loaded;
    for (auto &[k, v] : j.items()) {
      if (v.is_boolean())
        loaded[k] = v.get<bool>();
      else if (v.is_number())
        loaded[k] = v.get<double>();
      else if (v.is_string())
        loaded[k] = v.get<std::string>();
    }
    story = std::move(loaded);
    return true;
  } catch (const std::exception &e) {
    if (log)
      log(std::string("story.load: ") + e.what());
    return false;
  }
}

// ---- story.* ----
int storySet(lua_State *L) {
  auto &s = ctxOf(L).shared.story;
  const char *key = luaL_checkstring(L, 1);
  if (lua_isnoneornil(L, 2)) {
    s.erase(key);
    return 0;
  }
  switch (lua_type(L, 2)) {
  case LUA_TBOOLEAN:
    s[key] = bool(lua_toboolean(L, 2));
    break;
  case LUA_TNUMBER: {
    double v = lua_tonumber(L, 2);
    if (!std::isfinite(v))
      return luaL_error(L, "story.set: number must be finite");
    s[key] = v;
    break;
  }
  case LUA_TSTRING: {
    size_t n = 0;
    const char *str = lua_tolstring(L, 2, &n);
    s[key] = std::string(str, n);
    break;
  }
  default:
    return luaL_error(L, "story.set: expected bool, number, string, or nil");
  }
  return 0;
}
int storyGet(lua_State *L) {
  auto &s = ctxOf(L).shared.story;
  const char *key = luaL_checkstring(L, 1);
  auto it = s.find(key);
  if (it != s.end()) {
    pushStoryValue(L, it->second);
    return 1;
  }
  if (lua_gettop(L) >= 2) {
    lua_pushvalue(L, 2);
    return 1;
  }
  lua_pushnil(L);
  return 1;
}
int storyHas(lua_State *L) {
  auto &s = ctxOf(L).shared.story;
  lua_pushboolean(L, s.contains(luaL_checkstring(L, 1)));
  return 1;
}
int storyClear(lua_State *L) {
  ctxOf(L).shared.story.clear();
  return 0;
}
int storySave(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  lua_pushboolean(L, writeStoryFile(sh.storage, sh.story));
  return 1;
}
int storyLoad(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  lua_pushboolean(L, readStoryFile(sh.storage, sh.story, sh.log));
  return 1;
}
int storyAll(lua_State *L) {
  auto &s = ctxOf(L).shared.story;
  lua_newtable(L);
  for (auto &[k, v] : s) {
    pushStoryValue(L, v);
    lua_setfield(L, -2, k.c_str());
  }
  return 1;
}

// ---- camera.* ----
int camPos(lua_State *L) {
  auto p = ctxOf(L).shared.camera.viewPosition;
  lua_pushnumber(L, p.x);
  lua_pushnumber(L, p.y);
  lua_pushnumber(L, p.z);
  return 3;
}
int camRot(lua_State *L) {
  auto &c = ctxOf(L).shared.camera;
  // Returns pitch, yaw, roll in degrees.
  lua_pushnumber(L, c.viewPitch);
  lua_pushnumber(L, c.viewYaw);
  lua_pushnumber(L, c.viewRoll);
  return 3;
}
int camForward(lua_State *L) {
  auto f = ctxOf(L).shared.camera.viewRotation * glm::vec3(0.f, 0.f, -1.f);
  float len = glm::length(f);
  if (len > 1e-6f)
    f /= len;
  lua_pushnumber(L, f.x);
  lua_pushnumber(L, f.y);
  lua_pushnumber(L, f.z);
  return 3;
}
int camOffset(lua_State *L) {
  ctxOf(L).shared.camera.offset = {numArg(L, 1), numArg(L, 2), numArg(L, 3)};
  return 0;
}
int camRoll(lua_State *L) {
  auto &c = ctxOf(L).shared.camera;
  c.roll = std::clamp(numArg(L, 1), -89.f, 89.f);
  if (!c.overrideActive)
    c.viewRoll = c.roll;
  c.syncRotation();
  return 0;
}
int camFov(lua_State *L) {
  auto &c = ctxOf(L).shared.camera;
  float v = numArg(L, 1);
  c.fov = (v <= 0.f) ? 0.f : std::clamp(v, 20.f, 130.f);
  return 0;
}
int camNear(lua_State *L) {
  auto &c = ctxOf(L).shared.camera;
  if (lua_isnoneornil(L, 1)) {
    lua_pushnumber(L, c.nearPlane > 0.f ? c.nearPlane : c.baseNearPlane);
    return 1;
  }
  float v = numArg(L, 1);
  c.nearPlane = (v <= 0.f) ? 0.f : std::clamp(v, 0.005f, 5.f);
  return 0;
}
int camShake(lua_State *L) {
  auto &c = ctxOf(L).shared.camera;
  float intensity = std::max(0.f, numArg(L, 1));
  float duration = std::max(0.01f, optNum(L, 2, 0.35f));
  c.shakeIntensity = intensity;
  c.shakeDuration = duration;
  c.shakeTime = duration;
  return 0;
}
int camSet(lua_State *L) {
  auto &c = ctxOf(L).shared.camera;
  c.overrideActive = true;
  c.overridePos = {dnumArg(L, 1), dnumArg(L, 2), dnumArg(L, 3)};
  if (!lua_isnoneornil(L, 4))
    c.overrideYaw = std::remainder(numArg(L, 4), 360.f);
  else
    c.overrideYaw = c.viewYaw;
  if (!lua_isnoneornil(L, 5))
    c.overridePitch = std::clamp(numArg(L, 5), -89.f, 89.f);
  else
    c.overridePitch = c.viewPitch;
  if (!lua_isnoneornil(L, 6))
    c.overrideRoll = std::clamp(numArg(L, 6), -89.f, 89.f);
  else
    c.overrideRoll = c.viewRoll;
  c.viewPosition = c.overridePos;
  c.viewYaw = c.overrideYaw;
  c.viewPitch = c.overridePitch;
  c.viewRoll = c.overrideRoll;
  c.syncRotation();
  return 0;
}
int camRelease(lua_State *L) {
  auto &c = ctxOf(L).shared.camera;
  c.overrideActive = false;
  c.viewRoll = c.roll;
  c.syncRotation();
  return 0;
}
int camLookAt(lua_State *L) {
  auto &c = ctxOf(L).shared.camera;
  glm::dvec3 target{dnumArg(L, 1), dnumArg(L, 2), dnumArg(L, 3)};
  glm::dvec3 delta = target - c.viewPosition;
  double len = glm::length(delta);
  if (len > 1e-6) {
    glm::vec3 d = glm::vec3(delta / len);
    float ny = std::remainder(glm::degrees(std::atan2(-d.x, -d.z)), 360.f);
    float np = std::clamp(glm::degrees(std::asin(std::clamp(d.y, -1.f, 1.f))),
                          -89.f, 89.f);
    c.viewYaw = ny;
    c.viewPitch = np;
    if (c.overrideActive) {
      c.overrideYaw = ny;
      c.overridePitch = np;
    }
    c.syncRotation();
  }
  return 0;
}

// ---- ui.* ----
int uiCrosshair(lua_State *L) {
  auto &ch = ctxOf(L).shared.hud.crosshair;
  ch.enabled = lua_toboolean(L, 1) != 0;
  ch.size = std::clamp(optNum(L, 2, ch.size), 1.f, 64.f);
  ch.gap = std::clamp(optNum(L, 3, ch.gap), 0.f, 48.f);
  ch.color.r = std::clamp(optNum(L, 4, ch.color.r), 0.f, 1.f);
  ch.color.g = std::clamp(optNum(L, 5, ch.color.g), 0.f, 1.f);
  ch.color.b = std::clamp(optNum(L, 6, ch.color.b), 0.f, 1.f);
  ch.color.a = std::clamp(optNum(L, 7, ch.color.a), 0.f, 1.f);
  return 0;
}
int uiSubtitle(lua_State *L) {
  auto &sub = ctxOf(L).shared.hud.subtitle;
  if (lua_isnoneornil(L, 1)) {
    sub = {};
    return 0;
  }
  std::string text = luaL_checkstring(L, 1);
  if (text.empty()) {
    sub = {};
    return 0;
  }
  sub.text = std::move(text);
  sub.speaker = lua_isnoneornil(L, 2) ? "" : luaL_checkstring(L, 2);
  float dur = optNum(L, 3, 4.f);
  sub.duration = dur > 0.f ? dur : 0.f;
  sub.remaining = sub.duration;
  return 0;
}
int uiPrompt(lua_State *L) {
  auto &pr = ctxOf(L).shared.hud.prompt;
  if (lua_isnoneornil(L, 1))
    pr.clear();
  else
    pr = luaL_checkstring(L, 1);
  return 0;
}
int uiText(lua_State *L) {
  if (lua_istable(L, 1))
    return uiCreateTextFromTable(L, ctxOf(L));
  auto &texts = ctxOf(L).shared.hud.texts;
  std::string id = luaL_checkstring(L, 1);
  float x = std::clamp(optNum(L, 2, 0.f), 0.f, 1.f);
  float y = std::clamp(optNum(L, 3, 0.f), 0.f, 1.f);
  if (lua_isnoneornil(L, 4)) {
    texts.erase(id);
    return 0;
  }
  std::string text = luaL_checkstring(L, 4);
  if (text.empty()) {
    texts.erase(id);
    return 0;
  }
  HudText t;
  t.id = id;
  t.x = x;
  t.y = y;
  t.text = std::move(text);
  t.size = std::clamp(optNum(L, 5, 18.f), 8.f, 96.f);
  t.color.r = std::clamp(optNum(L, 6, 1.f), 0.f, 1.f);
  t.color.g = std::clamp(optNum(L, 7, 1.f), 0.f, 1.f);
  t.color.b = std::clamp(optNum(L, 8, 1.f), 0.f, 1.f);
  t.color.a = std::clamp(optNum(L, 9, 1.f), 0.f, 1.f);
  texts[id] = std::move(t);
  return 0;
}
int uiBar(lua_State *L) {
  auto &bars = ctxOf(L).shared.hud.bars;
  std::string id = luaL_checkstring(L, 1);
  float x = std::clamp(optNum(L, 2, 0.f), 0.f, 1.f);
  float y = std::clamp(optNum(L, 3, 0.f), 0.f, 1.f);
  float w = optNum(L, 4, 0.f);
  float h = optNum(L, 5, 0.f);
  if (w <= 0.f || h <= 0.f || lua_isnoneornil(L, 6)) {
    bars.erase(id);
    return 0;
  }
  HudBar b;
  b.id = id;
  b.x = x;
  b.y = y;
  b.w = std::clamp(w, 0.f, 1.f);
  b.h = std::clamp(h, 0.f, 1.f);
  b.value = std::clamp(numArg(L, 6), 0.f, 1.f);
  b.color.r = std::clamp(optNum(L, 7, 0.32f), 0.f, 1.f);
  b.color.g = std::clamp(optNum(L, 8, 0.89f), 0.f, 1.f);
  b.color.b = std::clamp(optNum(L, 9, 0.75f), 0.f, 1.f);
  b.color.a = std::clamp(optNum(L, 10, 1.f), 0.f, 1.f);
  bars[id] = std::move(b);
  return 0;
}
int uiChoice(lua_State *L) {
  auto &c = ctxOf(L);
  auto &choice = c.shared.hud.choice;
  if (lua_isnoneornil(L, 1) && lua_isnoneornil(L, 2)) {
    choice = {};
    c.shared.choiceOwner = entt::null;
    return 0;
  }
  std::string title = lua_isnoneornil(L, 1) ? "" : luaL_checkstring(L, 1);
  if (!lua_istable(L, 2)) {
    choice = {};
    c.shared.choiceOwner = entt::null;
    return 0;
  }
  std::vector<std::string> opts;
  lua_Integer n = luaL_len(L, 2);
  for (lua_Integer i = 1; i <= n && opts.size() < 9; ++i) {
    lua_rawgeti(L, 2, i);
    if (lua_isstring(L, -1))
      opts.emplace_back(lua_tostring(L, -1));
    lua_pop(L, 1);
  }
  if (opts.empty()) {
    choice = {};
    c.shared.choiceOwner = entt::null;
    return 0;
  }
  choice.active = true;
  choice.title = std::move(title);
  choice.options = std::move(opts);
  choice.highlighted = 0;
  c.shared.choiceOwner = c.id;
  return 0;
}
int uiClear(lua_State *L) {
  auto &c = ctxOf(L);
  auto &sh = c.shared;
  if (lua_isstring(L, 1) && std::string_view(lua_tostring(L, 1)) == "mine") {
    sh.ui.clearByOwner(c.id);
    return 0;
  }
  sh.hud.clear();
  sh.ui.clearAll();
  sh.choiceOwner = entt::null;
  return 0;
}

// ---- audio.* ----
fs::path scriptDirOf(ScriptContext &c) {
  if (auto *sc = c.scene.entities.try_get<Script>(c.id);
      sc && !sc->path.empty())
    return sc->path.parent_path();
  return c.shared.projectRoot;
}
int audioPlay(lua_State *L) {
  auto &c = ctxOf(L);
  auto *audio = c.shared.audio;
  if (!audio) {
    lua_pushinteger(L, 0);
    return 1;
  }
  std::string_view raw = luaL_checkstring(L, 1);
  float vol = optNum(L, 2, 1.f);
  bool loop = lua_toboolean(L, 3) != 0;
  auto resolved = resolveProjectPath(c.shared.projectRoot, scriptDirOf(c), raw);
  if (resolved.empty()) {
    if (c.shared.log)
      c.shared.log("Audio: file not found or outside project: " +
                   std::string(raw));
    lua_pushinteger(L, 0);
    return 1;
  }
  lua_pushinteger(L, lua_Integer(audio->play(resolved, vol, loop)));
  return 1;
}
int audioPlay3D(lua_State *L) {
  auto &c = ctxOf(L);
  auto *audio = c.shared.audio;
  if (!audio) {
    lua_pushinteger(L, 0);
    return 1;
  }
  std::string_view raw = luaL_checkstring(L, 1);
  glm::dvec3 pos{dnumArg(L, 2), dnumArg(L, 3), dnumArg(L, 4)};
  float vol = optNum(L, 5, 1.f);
  float maxDist = optNum(L, 6, 25.f);
  bool loop = lua_toboolean(L, 7) != 0;
  auto resolved = resolveProjectPath(c.shared.projectRoot, scriptDirOf(c), raw);
  if (resolved.empty()) {
    if (c.shared.log)
      c.shared.log("Audio: file not found or outside project: " +
                   std::string(raw));
    lua_pushinteger(L, 0);
    return 1;
  }
  lua_pushinteger(L,
                  lua_Integer(audio->play3D(resolved, pos, vol, maxDist, loop)));
  return 1;
}
int audioStop(lua_State *L) {
  if (auto *audio = ctxOf(L).shared.audio) {
    auto h = luaL_checkinteger(L, 1);
    if (h > 0)
      audio->stop(uint32_t(h));
  }
  return 0;
}
int audioStopAll(lua_State *L) {
  if (auto *audio = ctxOf(L).shared.audio)
    audio->stopAll();
  return 0;
}
int audioVolume(lua_State *L) {
  if (auto *audio = ctxOf(L).shared.audio) {
    if (!lua_isnoneornil(L, 1))
      audio->setMasterVolume(numArg(L, 1));
    lua_pushnumber(L, audio->masterVolume());
    return 1;
  }
  lua_pushnumber(L, 1.0);
  return 1;
}

void setLib(lua_State *L, const char *name, luaL_Reg *funcs,
            ScriptContext &ctx) {
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, funcs, 1);
  lua_setglobal(L, name);
}
} // namespace

void bindStoryApis(lua_State *L, ScriptContext &ctx) {
  luaL_Reg storyApi[] = {{"set", storySet},     {"get", storyGet},
                         {"has", storyHas},     {"clear", storyClear},
                         {"save", storySave},   {"load", storyLoad},
                         {"all", storyAll},     {nullptr, nullptr}};
  setLib(L, "story", storyApi, ctx);

  luaL_Reg cameraApi[] = {{"position", camPos},   {"rotation", camRot},
                          {"forward", camForward}, {"offset", camOffset},
                          {"roll", camRoll},      {"fov", camFov},
                          {"near", camNear},
                          {"shake", camShake},    {"set", camSet},
                          {"release", camRelease}, {"look_at", camLookAt},
                          {nullptr, nullptr}};
  setLib(L, "camera", cameraApi, ctx);

  luaL_Reg uiApi[] = {{"crosshair", uiCrosshair}, {"subtitle", uiSubtitle},
                      {"prompt", uiPrompt},       {"text", uiText},
                      {"bar", uiBar},             {"choice", uiChoice},
                      {"clear", uiClear},         {nullptr, nullptr}};
  setLib(L, "ui", uiApi, ctx);

  luaL_Reg audioApi[] = {{"play", audioPlay},
                         {"play_3d", audioPlay3D},
                         {"stop", audioStop},
                         {"stop_all", audioStopAll},
                         {"volume", audioVolume},
                         {nullptr, nullptr}};
  setLib(L, "audio", audioApi, ctx);
}
} // namespace fr
