#include "audio.hpp"
#include "internal.hpp"
#include "save_store.hpp"
#include <algorithm>
#include <cmath>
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
bool writeStoryFile(const fs::path &storage, const StoryMap &story,
                    const Logger &log) {
  return saveStoryFile(storage, story, log);
}
bool readStoryFile(const fs::path &storage, StoryMap &story,
                   const Logger &log) {
  return loadStoryFile(storage, story, log);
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
  lua_pushboolean(L, writeStoryFile(sh.storage, sh.story, sh.log));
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

// ---- spline helpers ----
double catmullRom(double p0, double p1, double p2, double p3, double s) {
  const double s2 = s * s;
  const double s3 = s2 * s;
  return 0.5 * ((2.0 * p1) + (-p0 + p2) * s +
                (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * s2 +
                (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * s3);
}
double catmullRomAngleDeg(double a0, double a1, double a2, double a3,
                         double s) {
  const double u0 = a1 + std::remainder(a0 - a1, 360.0);
  const double u2 = a1 + std::remainder(a2 - a1, 360.0);
  const double u3 = u2 + std::remainder(a3 - u2, 360.0);
  return std::remainder(catmullRom(u0, a1, u2, u3, s), 360.0);
}
bool readVec3Table(lua_State *L, int idx, glm::dvec3 &out) {
  if (!lua_istable(L, idx))
    return false;
  idx = lua_absindex(L, idx);
  auto readComp = [&](int arrIdx, const char *name, double &dst) {
    lua_getfield(L, idx, name);
    if (lua_isnumber(L, -1)) {
      dst = lua_tonumber(L, -1);
      lua_pop(L, 1);
      return true;
    }
    lua_pop(L, 1);
    lua_rawgeti(L, idx, arrIdx);
    if (lua_isnumber(L, -1)) {
      dst = lua_tonumber(L, -1);
      lua_pop(L, 1);
      return true;
    }
    lua_pop(L, 1);
    return false;
  };
  return readComp(1, "x", out.x) && readComp(2, "y", out.y) &&
         readComp(3, "z", out.z);
}
std::vector<SplinePoint> readSplinePoints(lua_State *L, int idx) {
  luaL_checktype(L, idx, LUA_TTABLE);
  idx = lua_absindex(L, idx);
  const lua_Integer n = luaL_len(L, idx);
  std::vector<SplinePoint> pts;
  pts.reserve(size_t(std::max<lua_Integer>(0, n)));
  for (lua_Integer i = 1; i <= n; ++i) {
    lua_rawgeti(L, idx, i);
    if (!lua_istable(L, -1)) {
      lua_pop(L, 1);
      continue;
    }
    const int pi = lua_absindex(L, -1);
    SplinePoint sp{};
    lua_getfield(L, pi, "pos");
    if (!readVec3Table(L, -1, sp.pos)) {
      lua_pop(L, 1);
      readVec3Table(L, pi, sp.pos);
    } else {
      lua_pop(L, 1);
    }
    auto readOptF = [&](const char *name, bool &flag, float &dst) {
      lua_getfield(L, pi, name);
      if (lua_isnumber(L, -1)) {
        dst = float(lua_tonumber(L, -1));
        flag = std::isfinite(dst);
      }
      lua_pop(L, 1);
    };
    readOptF("yaw", sp.hasYaw, sp.yaw);
    readOptF("pitch", sp.hasPitch, sp.pitch);
    readOptF("roll", sp.hasRoll, sp.roll);
    readOptF("fov", sp.hasFov, sp.fov);
    lua_getfield(L, pi, "look_at");
    if (readVec3Table(L, -1, sp.lookAt))
      sp.hasLookAt = true;
    lua_pop(L, 1);
    pts.push_back(sp);
    lua_pop(L, 1);
  }
  return pts;
}
double activeAspect(const ScriptContext &ctx) {
  if (ctx.shared.engine) {
    auto [w, h] = ctx.shared.engine->extent();
    if (w > 0 && h > 0)
      return double(w) / double(h);
  }
  return ctx.shared.camera.aspect > 1e-4f ? double(ctx.shared.camera.aspect)
                                          : (16.0 / 9.0);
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
int camOrtho(lua_State *L) {
  auto &c = ctxOf(L).shared.camera;
  if (!lua_isnoneornil(L, 1))
    c.orthographic = lua_toboolean(L, 1) != 0;
  if (!lua_isnoneornil(L, 2))
    c.orthoSize = std::max(0.01f, numArg(L, 2));
  lua_pushboolean(L, c.orthographic);
  lua_pushnumber(L, c.orthoSize);
  return 2;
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
int camWorldToScreen(lua_State *L) {
  const auto &ctx = ctxOf(L);
  const Camera cam = ctx.shared.camera.currentCamera();
  const double aspect = activeAspect(ctx);
  const glm::dvec3 wp{dnumArg(L, 1), dnumArg(L, 2), dnumArg(L, 3)};
  const glm::dmat4 view = cameraViewMatrixD(cam);
  const glm::dmat4 proj = cameraProjectionD(cam, aspect);
  const glm::dvec4 vp = view * glm::dvec4(wp - cam.position, 1.0);
  const double depth = -vp.z;
  const glm::dvec4 clip = proj * vp;
  if (std::abs(clip.w) < 1e-12) {
    lua_pushnumber(L, 0.5);
    lua_pushnumber(L, 0.5);
    lua_pushboolean(L, false);
    lua_pushnumber(L, depth);
    return 4;
  }
  const glm::dvec3 ndc = glm::dvec3(clip) / clip.w;
  const double nx = ndc.x * 0.5 + 0.5;
  const double ny = ndc.y * 0.5 + 0.5;
  const bool inFront =
      cam.orthographic
          ? (depth >= double(cam.nearPlane) &&
             depth <= double(cam.nearPlane) +
                          double(std::max(cam.orthoDepth, 1.f)))
          : (depth > double(cam.nearPlane));
  const bool visible =
      inFront && nx >= 0.0 && nx <= 1.0 && ny >= 0.0 && ny <= 1.0;
  lua_pushnumber(L, nx);
  lua_pushnumber(L, ny);
  lua_pushboolean(L, visible);
  lua_pushnumber(L, depth);
  return 4;
}
int camScreenToWorld(lua_State *L) {
  const auto &ctx = ctxOf(L);
  const Camera cam = ctx.shared.camera.currentCamera();
  const double aspect = activeAspect(ctx);
  const double nx = dnumArg(L, 1);
  const double ny = dnumArg(L, 2);
  const bool hasDepth = !lua_isnoneornil(L, 3);
  const double targetDepth = hasDepth ? dnumArg(L, 3) : 0.0;
  const double ndcX = nx * 2.0 - 1.0;
  const double ndcY = ny * 2.0 - 1.0;
  const glm::dmat3 basis =
      glm::mat3_cast(glm::dquat(glm::normalize(cam.rotation)));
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
        std::isfinite(cam.verticalFov) ? double(cam.verticalFov) : 65.0, 1.0,
        170.0);
    const double ty = std::tan(glm::radians(fov) * 0.5);
    const double tx = ty * std::max(aspect, 1e-6);
    const glm::dvec3 unnorm = fwd + right * (ndcX * tx) - up * (ndcY * ty);
    dir = glm::normalize(unnorm);
    if (hasDepth)
      origin = cam.position + unnorm * targetDepth;
  }
  lua_pushnumber(L, origin.x);
  lua_pushnumber(L, origin.y);
  lua_pushnumber(L, origin.z);
  lua_pushnumber(L, dir.x);
  lua_pushnumber(L, dir.y);
  lua_pushnumber(L, dir.z);
  return 6;
}
int camSplineEval(lua_State *L) {
  auto pts = readSplinePoints(L, 1);
  const double t = dnumArg(L, 2);
  const bool loop = lua_toboolean(L, 3) != 0;
  const auto res = evaluateCameraSpline(pts, t, loop);
  lua_pushnumber(L, res.pos.x);
  lua_pushnumber(L, res.pos.y);
  lua_pushnumber(L, res.pos.z);
  lua_pushnumber(L, res.yaw);
  lua_pushnumber(L, res.pitch);
  lua_pushnumber(L, res.roll);
  lua_pushnumber(L, res.fov);
  return 7;
}
int camPlaySpline(lua_State *L) {
  auto &ctx = ctxOf(L);
  auto pts = readSplinePoints(L, 1);
  if (pts.size() < 2)
    return luaL_error(L, "camera.play_spline requires at least 2 points");
  const float duration = std::max(0.01f, numArg(L, 2));
  auto &sp = ctx.shared.camera.spline;
  sp = {};
  sp.points = std::move(pts);
  sp.duration = duration;
  sp.active = true;
  if (lua_istable(L, 3)) {
    const int oi = lua_absindex(L, 3);
    lua_getfield(L, oi, "loop");
    if (lua_isboolean(L, -1))
      sp.loop = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    lua_getfield(L, oi, "ease");
    if (lua_isstring(L, -1)) {
      std::string_view mode = lua_tostring(L, -1);
      sp.smoothEase = (mode != "linear");
    }
    lua_pop(L, 1);
    lua_getfield(L, oi, "auto_release");
    if (lua_isboolean(L, -1))
      sp.autoRelease = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    lua_getfield(L, oi, "look_at");
    if (readVec3Table(L, -1, sp.lookAt))
      sp.hasLookAt = true;
    lua_pop(L, 1);
    lua_getfield(L, oi, "look_at_entity");
    if (lua_isinteger(L, -1)) {
      auto eid = static_cast<entt::entity>(lua_tointeger(L, -1));
      if (ctx.scene.entities.valid(eid))
        sp.lookAtEntity = eid;
    }
    lua_pop(L, 1);
  }
  ctx.shared.camera.overrideActive = true;
  return 0;
}
int camStopSpline(lua_State *L) {
  auto &c = ctxOf(L).shared.camera;
  const bool release = lua_isnoneornil(L, 1) ? true : (lua_toboolean(L, 1) != 0);
  c.spline.active = false;
  c.spline.paused = false;
  if (release) {
    c.overrideActive = false;
    c.viewRoll = c.roll;
    c.syncRotation();
  }
  return 0;
}
int camPauseSpline(lua_State *L) {
  auto &sp = ctxOf(L).shared.camera.spline;
  sp.paused = lua_isnoneornil(L, 1) ? true : (lua_toboolean(L, 1) != 0);
  return 0;
}
int camSplineState(lua_State *L) {
  const auto &sp = ctxOf(L).shared.camera.spline;
  lua_newtable(L);
  lua_pushboolean(L, sp.active);
  lua_setfield(L, -2, "active");
  lua_pushboolean(L, sp.paused);
  lua_setfield(L, -2, "paused");
  lua_pushnumber(L, sp.t);
  lua_setfield(L, -2, "t");
  lua_pushnumber(L, sp.duration);
  lua_setfield(L, -2, "duration");
  lua_pushboolean(L, sp.loop);
  lua_setfield(L, -2, "loop");
  return 1;
}
int camDof(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  auto &env = sh.envState.env;
  bool changed = false;
  if (!lua_isnoneornil(L, 1)) {
    env.dofFocus = std::max(0.05f, numArg(L, 1));
    changed = true;
  }
  if (!lua_isnoneornil(L, 2)) {
    env.dofBlur = std::clamp(numArg(L, 2), 0.f, 10.f);
    changed = true;
  }
  if (changed) {
    sh.envState.dirty = true;
    if (sh.onApplyFullEnv)
      sh.onApplyFullEnv(sh.envState);
  }
  lua_pushnumber(L, env.dofFocus);
  lua_pushnumber(L, env.dofBlur);
  return 2;
}
int camAutofocus(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  auto &c = sh.camera;
  if (!lua_isnoneornil(L, 1))
    c.autofocusEnabled = lua_toboolean(L, 1) != 0;
  if (!lua_isnoneornil(L, 2))
    c.autofocusMaxDist = std::clamp(numArg(L, 2), 0.5f, 1000.f);
  if (!lua_isnoneornil(L, 3))
    c.autofocusSpeed = std::clamp(numArg(L, 3), 0.1f, 60.f);
  lua_pushboolean(L, c.autofocusEnabled);
  lua_pushnumber(L, c.autofocusMaxDist);
  lua_pushnumber(L, c.autofocusSpeed);
  lua_pushnumber(L, sh.envState.env.dofFocus);
  return 4;
}
int camCreateTarget(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  if (!sh.mutableEngine) {
    lua_pushinteger(L, 0);
    return 1;
  }
  const uint32_t w =
      uint32_t(std::clamp<lua_Integer>(luaL_checkinteger(L, 1), 16, 4096));
  const uint32_t h =
      uint32_t(std::clamp<lua_Integer>(luaL_checkinteger(L, 2), 16, 4096));
  auto rt = sh.mutableEngine->createRenderTarget(w, h);
  if (!rt) {
    lua_pushinteger(L, 0);
    return 1;
  }
  sh.camera.ownedTargets.push_back(rt);
  sh.camera.targetUiTex[rt.id] = rt.uiTextureId;
  lua_pushinteger(L, lua_Integer(rt.id));
  return 1;
}
int camDestroyTarget(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  const uint64_t id =
      uint64_t(std::max<lua_Integer>(0, luaL_checkinteger(L, 1)));
  if (id == 0)
    return 0;
  if (sh.mutableEngine)
    sh.mutableEngine->destroyRenderTarget(id);
  sh.camera.targetUiTex.erase(id);
  std::erase_if(sh.camera.ownedTargets,
                [id](const RenderTargetHandle &h) { return h.id == id; });
  std::erase_if(sh.camera.pendingTargetRenders,
                [id](const QueuedTargetRender &q) { return q.handle == id; });
  return 0;
}
int camTargetTexture(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  const uint64_t id =
      uint64_t(std::max<lua_Integer>(0, luaL_checkinteger(L, 1)));
  auto it = sh.camera.targetUiTex.find(id);
  lua_pushinteger(L, it != sh.camera.targetUiTex.end() ? lua_Integer(it->second)
                                                       : 0);
  return 1;
}
int camRenderTarget(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  const uint64_t id =
      uint64_t(std::max<lua_Integer>(0, luaL_checkinteger(L, 1)));
  auto it = sh.camera.targetUiTex.find(id);
  if (it == sh.camera.targetUiTex.end()) {
    lua_pushinteger(L, 0);
    return 1;
  }
  Camera cam{};
  cam.position = {dnumArg(L, 2), dnumArg(L, 3), dnumArg(L, 4)};
  const float yaw = numArg(L, 5);
  const float pitch = std::clamp(numArg(L, 6), -89.f, 89.f);
  const float roll = std::clamp(optNum(L, 7, 0.f), -89.f, 89.f);
  cam.rotation = orientation(yaw, pitch, roll);
  cam.verticalFov = std::clamp(optNum(L, 8, sh.camera.baseFov), 10.f, 140.f);
  if (!lua_isnoneornil(L, 9)) {
    const float osz = numArg(L, 9);
    if (osz > 0.f) {
      cam.orthographic = true;
      cam.orthoSize = std::max(0.01f, osz);
    }
  }
  cam.nearPlane = sh.camera.nearPlane > 0.f ? sh.camera.nearPlane
                                            : sh.camera.baseNearPlane;
  bool replaced = false;
  for (auto &q : sh.camera.pendingTargetRenders) {
    if (q.handle == id) {
      q.camera = cam;
      replaced = true;
      break;
    }
  }
  if (!replaced)
    sh.camera.pendingTargetRenders.push_back({id, cam});
  lua_pushinteger(L, lua_Integer(it->second));
  return 1;
}
int camSplitScreen(lua_State *L) {
  auto &c = ctxOf(L).shared.camera;
  if (lua_isnoneornil(L, 1)) {
    c.splitViews.clear();
    return 0;
  }
  luaL_checktype(L, 1, LUA_TTABLE);
  const lua_Integer n = luaL_len(L, 1);
  if (n <= 0) {
    c.splitViews.clear();
    return 0;
  }
  std::vector<SplitScreenViewSpec> views;
  views.reserve(std::min<size_t>(size_t(n), 4));
  for (lua_Integer i = 1; i <= n && views.size() < 4; ++i) {
    lua_rawgeti(L, 1, i);
    if (!lua_istable(L, -1)) {
      lua_pop(L, 1);
      continue;
    }
    const int vi = lua_absindex(L, -1);
    SplitScreenViewSpec spec{};
    spec.camera = c.currentCamera();
    lua_getfield(L, vi, "pos");
    readVec3Table(L, -1, spec.camera.position);
    lua_pop(L, 1);
    float yaw = c.viewYaw, pitch = c.viewPitch, roll = c.viewRoll;
    auto readF = [&](const char *k, float &dst) {
      lua_getfield(L, vi, k);
      if (lua_isnumber(L, -1))
        dst = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
    };
    readF("yaw", yaw);
    readF("pitch", pitch);
    readF("roll", roll);
    spec.camera.rotation = orientation(yaw, std::clamp(pitch, -89.f, 89.f),
                                       std::clamp(roll, -89.f, 89.f));
    readF("fov", spec.camera.verticalFov);
    spec.camera.verticalFov = std::clamp(spec.camera.verticalFov, 10.f, 140.f);
    lua_getfield(L, vi, "ortho");
    if (lua_isboolean(L, -1))
      spec.camera.orthographic = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    readF("ortho_size", spec.camera.orthoSize);
    spec.camera.orthoSize = std::max(0.01f, spec.camera.orthoSize);
    lua_getfield(L, vi, "rect");
    if (lua_istable(L, -1)) {
      const int ri = lua_absindex(L, -1);
      for (int k = 0; k < 4; ++k) {
        lua_rawgeti(L, ri, k + 1);
        if (lua_isnumber(L, -1))
          spec.rect[k] = float(lua_tonumber(L, -1));
        lua_pop(L, 1);
      }
    }
    lua_pop(L, 1);
    spec.rect.x = std::clamp(spec.rect.x, 0.f, 1.f);
    spec.rect.y = std::clamp(spec.rect.y, 0.f, 1.f);
    spec.rect.z = std::clamp(spec.rect.z, 0.f, 1.f - spec.rect.x);
    spec.rect.w = std::clamp(spec.rect.w, 0.f, 1.f - spec.rect.y);
    views.push_back(spec);
    lua_pop(L, 1);
  }
  c.splitViews = std::move(views);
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

EvaluatedSplineSample evaluateCameraSpline(const std::vector<SplinePoint> &pts,
                                           double t, bool loop) {
  EvaluatedSplineSample out{};
  const size_t n = pts.size();
  if (n == 0)
    return out;
  if (n == 1) {
    out.pos = pts[0].pos;
    out.yaw = pts[0].yaw;
    out.pitch = pts[0].pitch;
    out.roll = pts[0].roll;
    out.fov = pts[0].hasFov ? pts[0].fov : 65.f;
    out.hasYaw = pts[0].hasYaw;
    out.hasPitch = pts[0].hasPitch;
    out.hasRoll = pts[0].hasRoll;
    out.hasFov = pts[0].hasFov;
    out.hasLookAt = pts[0].hasLookAt;
    out.lookAt = pts[0].lookAt;
    return out;
  }
  size_t i0 = 0, i1 = 0, i2 = 1, i3 = 1;
  double s = 0.0;
  if (loop) {
    double u = t - std::floor(t);
    double scaled = u * double(n);
    size_t seg = size_t(std::floor(scaled)) % n;
    s = scaled - std::floor(scaled);
    i0 = (seg + n - 1) % n;
    i1 = seg;
    i2 = (seg + 1) % n;
    i3 = (seg + 2) % n;
  } else {
    double u = std::clamp(t, 0.0, 1.0);
    double scaled = u * double(n - 1);
    size_t seg = std::min(size_t(std::floor(scaled)), n - 2);
    s = scaled - double(seg);
    i0 = seg > 0 ? seg - 1 : 0;
    i1 = seg;
    i2 = seg + 1;
    i3 = std::min(seg + 2, n - 1);
  }
  const auto &p0 = pts[i0];
  const auto &p1 = pts[i1];
  const auto &p2 = pts[i2];
  const auto &p3 = pts[i3];
  out.pos = {catmullRom(p0.pos.x, p1.pos.x, p2.pos.x, p3.pos.x, s),
             catmullRom(p0.pos.y, p1.pos.y, p2.pos.y, p3.pos.y, s),
             catmullRom(p0.pos.z, p1.pos.z, p2.pos.z, p3.pos.z, s)};
  out.hasYaw = p0.hasYaw || p1.hasYaw || p2.hasYaw || p3.hasYaw;
  if (out.hasYaw)
    out.yaw = float(catmullRomAngleDeg(p0.yaw, p1.yaw, p2.yaw, p3.yaw, s));
  out.hasPitch = p0.hasPitch || p1.hasPitch || p2.hasPitch || p3.hasPitch;
  if (out.hasPitch)
    out.pitch = float(std::clamp(
        catmullRom(p0.pitch, p1.pitch, p2.pitch, p3.pitch, s), -89.0, 89.0));
  out.hasRoll = p0.hasRoll || p1.hasRoll || p2.hasRoll || p3.hasRoll;
  if (out.hasRoll)
    out.roll = float(std::clamp(
        catmullRom(p0.roll, p1.roll, p2.roll, p3.roll, s), -89.0, 89.0));
  out.hasFov = p1.hasFov || p2.hasFov;
  if (out.hasFov) {
    double f0 = p0.hasFov ? p0.fov : (p1.hasFov ? p1.fov : 65.0);
    double f1 = p1.hasFov ? p1.fov : 65.0;
    double f2 = p2.hasFov ? p2.fov : f1;
    double f3 = p3.hasFov ? p3.fov : f2;
    out.fov = float(std::clamp(catmullRom(f0, f1, f2, f3, s), 20.0, 130.0));
  }
  out.hasLookAt = p1.hasLookAt && p2.hasLookAt;
  if (out.hasLookAt) {
    out.lookAt = glm::mix(p1.lookAt, p2.lookAt, s);
  } else if (p1.hasLookAt) {
    out.hasLookAt = true;
    out.lookAt = p1.lookAt;
  } else if (p2.hasLookAt) {
    out.hasLookAt = true;
    out.lookAt = p2.lookAt;
  }
  return out;
}

bool saveStoryFile(const fs::path &storage, const StoryMap &story,
                   const Logger &log) {
  if (storage.empty())
    return false;
  try {
    Json j = Json::object();
    for (const auto &[k, v] : story) {
      if (auto *b = std::get_if<bool>(&v))
        j[k] = *b;
      else if (auto *d = std::get_if<double>(&v))
        j[k] = *d;
      else if (auto *s = std::get_if<std::string>(&v))
        j[k] = *s;
    }
    const auto text = j.dump(2);
    auto isValidJsonObject = [](std::string_view buf) {
      auto parsed = Json::parse(buf.begin(), buf.end(), nullptr, false);
      return !parsed.is_discarded() && parsed.is_object();
    };
    std::string error;
    if (!writeFileAtomic(storage / "story.json", text, kDefaultMaxBackups,
                         &error, isValidJsonObject)) {
      if (log && !error.empty())
        log("story.save: " + error);
      return false;
    }
    return true;
  } catch (const std::exception &e) {
    if (log)
      log(std::string("story.save: ") + e.what());
    return false;
  }
}

bool loadStoryFile(const fs::path &storage, StoryMap &story,
                   const Logger &log) {
  if (storage.empty())
    return false;
  try {
    std::string text;
    bool recovered = false;
    bool corrupted = false;
    Json parsedDoc;
    auto isValidJsonObject = [&parsedDoc](std::string_view buf) {
      auto parsed = Json::parse(buf.begin(), buf.end(), nullptr, false);
      if (!parsed.is_discarded() && parsed.is_object()) {
        parsedDoc = std::move(parsed);
        return true;
      }
      parsedDoc = nullptr;
      return false;
    };
    if (!readFileWithBackup(storage / "story.json", kDefaultMaxBackups, &text,
                            &recovered, isValidJsonObject, &corrupted)) {
      if (corrupted && log)
        log("story.load: story.json is corrupted and no valid backup exists");
      return false;
    }
    if (recovered && log)
      log("story.load: recovered story.json from backup");
    if (!parsedDoc.is_object())
      return false;
    StoryMap loaded;
    for (auto &[k, v] : parsedDoc.items()) {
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

void bindStoryApis(lua_State *L, ScriptContext &ctx) {
  luaL_Reg storyApi[] = {{"set", storySet},     {"get", storyGet},
                         {"has", storyHas},     {"clear", storyClear},
                         {"save", storySave},   {"load", storyLoad},
                         {"all", storyAll},     {nullptr, nullptr}};
  setLib(L, "story", storyApi, ctx);

  luaL_Reg cameraApi[] = {{"position", camPos},
                          {"rotation", camRot},
                          {"forward", camForward},
                          {"offset", camOffset},
                          {"roll", camRoll},
                          {"fov", camFov},
                          {"near", camNear},
                          {"ortho", camOrtho},
                          {"shake", camShake},
                          {"set", camSet},
                          {"release", camRelease},
                          {"look_at", camLookAt},
                          {"world_to_screen", camWorldToScreen},
                          {"screen_to_world", camScreenToWorld},
                          {"spline_eval", camSplineEval},
                          {"play_spline", camPlaySpline},
                          {"stop_spline", camStopSpline},
                          {"pause_spline", camPauseSpline},
                          {"spline_state", camSplineState},
                          {"dof", camDof},
                          {"autofocus", camAutofocus},
                          {"create_target", camCreateTarget},
                          {"destroy_target", camDestroyTarget},
                          {"render_target", camRenderTarget},
                          {"target_texture", camTargetTexture},
                          {"split_screen", camSplitScreen},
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
