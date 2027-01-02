#include "internal.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {

constexpr float kDegToRad = 0.01745329251994329577f;
constexpr float kRadToDeg = 57.2957795130823208768f;

ScriptContext &context(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}

entt::entity entityArg(lua_State *L, int arg = 1) {
  auto &reg = context(L).scene.entities;
  auto raw = luaL_checkinteger(L, arg);
  if (raw < 0 || raw > std::numeric_limits<uint32_t>::max())
    luaL_error(L, "Unknown object");
  auto e = static_cast<entt::entity>(static_cast<uint32_t>(raw));
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e) ||
      !reg.all_of<Identity, Transform>(e))
    luaL_error(L, "Unknown object");
  return e;
}

float checkFinite(lua_State *L, int idx) {
  double v = luaL_checknumber(L, idx);
  if (!std::isfinite(v))
    luaL_error(L, "Expected finite number");
  return float(v);
}

bool getOptFloat(lua_State *L, int tbl, const char *key, float &out) {
  lua_getfield(L, tbl, key);
  if (lua_isnil(L, -1)) {
    lua_pop(L, 1);
    return false;
  }
  double v = luaL_checknumber(L, -1);
  if (!std::isfinite(v)) {
    lua_pop(L, 1);
    luaL_error(L, "Expected finite number for %s", key);
  }
  out = float(v);
  lua_pop(L, 1);
  return true;
}

bool getOptBool(lua_State *L, int tbl, const char *key, bool &out) {
  lua_getfield(L, tbl, key);
  if (lua_isnil(L, -1)) {
    lua_pop(L, 1);
    return false;
  }
  out = lua_toboolean(L, -1) != 0;
  lua_pop(L, 1);
  return true;
}

bool getOptVec3(lua_State *L, int tbl, const char *key, glm::vec3 &out) {
  lua_getfield(L, tbl, key);
  if (lua_isnil(L, -1)) {
    lua_pop(L, 1);
    return false;
  }
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    luaL_error(L, "Expected vec3 table for %s", key);
  }
  glm::vec3 v = out;
  for (int i = 0; i < 3; ++i) {
    lua_rawgeti(L, -1, i + 1);
    if (!lua_isnil(L, -1)) {
      double c = luaL_checknumber(L, -1);
      if (!std::isfinite(c)) {
        lua_pop(L, 2);
        luaL_error(L, "Expected finite number in %s", key);
      }
      v[i] = float(c);
    }
    lua_pop(L, 1);
  }
  out = v;
  lua_pop(L, 1);
  return true;
}

void pushVec3Field(lua_State *L, const char *key, glm::vec3 v) {
  lua_newtable(L);
  lua_pushnumber(L, v.x);
  lua_rawseti(L, -2, 1);
  lua_pushnumber(L, v.y);
  lua_rawseti(L, -2, 2);
  lua_pushnumber(L, v.z);
  lua_rawseti(L, -2, 3);
  lua_setfield(L, -2, key);
}

int deformSet(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  auto &ds = c.scene.entities.get_or_emplace<DeformState>(e);
  auto &d = ds.deform;
  d.enabled = true;

  bool en = d.enabled;
  if (getOptBool(L, 2, "enabled", en))
    d.enabled = en;

  float f = 0.f;
  if (getOptFloat(L, 2, "weight", f))
    d.weight = std::clamp(f, 0.f, 1.f);
  if (getOptFloat(L, 2, "squash", f))
    d.squash = std::clamp(f, -0.85f, 3.f);
  if (getOptFloat(L, 2, "bend", f))
    d.bendAngle = std::clamp(f, -360.f, 360.f) * kDegToRad;
  if (getOptFloat(L, 2, "bend_dir", f))
    d.bendDir = f * kDegToRad;
  if (getOptFloat(L, 2, "twist", f))
    d.twistAngle = std::clamp(f, -720.f, 720.f) * kDegToRad;
  if (getOptFloat(L, 2, "taper", f))
    d.taper = std::clamp(f, -0.95f, 3.f);
  if (getOptFloat(L, 2, "wave_amp", f))
    d.waveAmp = std::clamp(f, -10.f, 10.f);
  if (getOptFloat(L, 2, "wave_freq", f))
    d.waveFreq = std::clamp(f, 0.f, 32.f);
  if (getOptFloat(L, 2, "wave_speed", f))
    ds.waveSpeed = std::clamp(f, -50.f, 50.f);
  if (getOptFloat(L, 2, "wave_phase", f))
    d.wavePhase = f;
  getOptVec3(L, 2, "wave_dir", d.waveDir);
  if (getOptFloat(L, 2, "jelly_freq", f))
    d.jellyFreq = std::clamp(f, 0.1f, 64.f);
  if (getOptFloat(L, 2, "jelly_wobble", f))
    d.jellyWobble = std::clamp(f, 0.f, 3.f);
  if (getOptFloat(L, 2, "wobble_decay", f))
    ds.wobbleDecay = std::clamp(f, 0.f, 50.f);
  if (getOptFloat(L, 2, "stiffness", f))
    ds.stiffness = std::clamp(f, 1.f, 2000.f);
  if (getOptFloat(L, 2, "damping", f))
    ds.damping = std::clamp(f, 0.1f, 200.f);
  if (getOptFloat(L, 2, "min_y", f))
    d.minY = f;
  if (getOptFloat(L, 2, "max_y", f))
    d.maxY = f;
  return 0;
}

int deformJelly(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  float strength = lua_isnoneornil(L, 2) ? 0.45f : std::clamp(checkFinite(L, 2), 0.f, 3.f);
  float freq = lua_isnoneornil(L, 3) ? 8.f : std::clamp(checkFinite(L, 3), 0.5f, 40.f);
  float damping = lua_isnoneornil(L, 4) ? 5.5f : std::clamp(checkFinite(L, 4), 0.2f, 80.f);

  auto &ds = c.scene.entities.get_or_emplace<DeformState>(e);
  ds.deform.enabled = true;
  ds.deform.weight = 1.f;
  ds.deform.jellyFreq = freq;
  ds.stiffness = freq * freq * 1.4f;
  ds.damping = damping;
  ds.wobbleDecay = std::max(0.5f, damping * 0.45f);
  ds.impulse({0.f, strength * 4.5f, 0.f}, strength);
  return 0;
}

int deformImpulse(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  float x = checkFinite(L, 2);
  float y = checkFinite(L, 3);
  float z = checkFinite(L, 4);
  auto &ds = c.scene.entities.get_or_emplace<DeformState>(e);
  float mag = std::sqrt(x * x + y * y + z * z);
  ds.impulse({x, y, z}, std::min(mag * 0.1f, 0.8f));
  return 0;
}

int deformGet(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  auto *ds = c.scene.entities.try_get<DeformState>(e);
  if (!ds)
    return 0;
  const auto &d = ds->deform;
  lua_newtable(L);
  lua_pushboolean(L, d.enabled ? 1 : 0);
  lua_setfield(L, -2, "enabled");
  lua_pushboolean(L, d.isActive() ? 1 : 0);
  lua_setfield(L, -2, "active");
  lua_pushnumber(L, d.weight);
  lua_setfield(L, -2, "weight");
  lua_pushnumber(L, d.squash);
  lua_setfield(L, -2, "squash");
  lua_pushnumber(L, d.bendAngle * kRadToDeg);
  lua_setfield(L, -2, "bend");
  lua_pushnumber(L, d.bendDir * kRadToDeg);
  lua_setfield(L, -2, "bend_dir");
  lua_pushnumber(L, d.twistAngle * kRadToDeg);
  lua_setfield(L, -2, "twist");
  lua_pushnumber(L, d.taper);
  lua_setfield(L, -2, "taper");
  lua_pushnumber(L, d.waveAmp);
  lua_setfield(L, -2, "wave_amp");
  lua_pushnumber(L, d.waveFreq);
  lua_setfield(L, -2, "wave_freq");
  lua_pushnumber(L, ds->waveSpeed);
  lua_setfield(L, -2, "wave_speed");
  lua_pushnumber(L, d.wavePhase);
  lua_setfield(L, -2, "wave_phase");
  pushVec3Field(L, "wave_dir", d.waveDir);
  pushVec3Field(L, "jelly", d.jelly);
  pushVec3Field(L, "jelly_vel", ds->jellyVel);
  lua_pushnumber(L, d.jellyWobble);
  lua_setfield(L, -2, "jelly_wobble");
  lua_pushnumber(L, d.jellyFreq);
  lua_setfield(L, -2, "jelly_freq");
  lua_pushnumber(L, ds->stiffness);
  lua_setfield(L, -2, "stiffness");
  lua_pushnumber(L, ds->damping);
  lua_setfield(L, -2, "damping");
  lua_pushnumber(L, d.minY);
  lua_setfield(L, -2, "min_y");
  lua_pushnumber(L, d.maxY);
  lua_setfield(L, -2, "max_y");
  return 1;
}

int deformClear(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  (void)c.scene.entities.remove<DeformState>(e);
  return 0;
}

} // namespace

void bindDeformApis(lua_State *L, ScriptContext &ctx) {
  const luaL_Reg deformApi[] = {
      {"set", deformSet},
      {"jelly", deformJelly},
      {"impulse", deformImpulse},
      {"get", deformGet},
      {"clear", deformClear},
      {nullptr, nullptr},
  };
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, deformApi, 1);
  lua_setglobal(L, "deform");
}

} // namespace fr
