#include "internal.hpp"
#include "Water.hpp"
#include <cmath>
#include <limits>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {
ScriptContext &wctx(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}
entt::entity checkEntity(lua_State *L, int arg) {
  auto &c = wctx(L);
  auto &reg = c.scene.entities;
  auto raw = luaL_checkinteger(L, arg);
  if (raw < 0 || raw > std::numeric_limits<uint32_t>::max())
    luaL_error(L, "Unknown object");
  auto e = static_cast<entt::entity>(static_cast<uint32_t>(raw));
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e) ||
      !reg.all_of<Identity, Transform>(e))
    luaL_error(L, "Unknown object");
  return e;
}

int waterHeight(lua_State *L) {
  auto &c = wctx(L);
  auto &reg = c.scene.entities;
  double x = luaL_checknumber(L, 1);
  double z = luaL_checknumber(L, 2);
  if (!std::isfinite(x) || !std::isfinite(z))
    return luaL_error(L, "Expected finite coordinates");
  const auto *state = reg.ctx().find<WaterSimState>();
  double t = state ? state->simTime : 0.0;
  bool found = false;
  double bestY = 0.0;
  for (auto e : reg.view<Identity, Transform, WaterSurface>(entt::exclude<PendingDestroy>)) {
    const auto &id = reg.get<Identity>(e);
    const auto &ws = reg.get<WaterSurface>(e);
    if (!id.enabled || !ws.enabled)
      continue;
    const auto &tr = reg.get<Transform>(e);
    WaterSurface eff = ws;
    eff.size *= glm::vec2(tr.scale.x, tr.scale.z);
    if (!pointInsideWater(eff, tr.position, x, z))
      continue;
    double wy = sampleWaterHeight(eff, tr.position, x, z, t).height;
    if (state && eff.ripplesEnabled) {
      auto rit = state->ripples.find(e);
      if (rit != state->ripples.end())
        wy += double(rit->second.sample(x, z)) * 0.22 * double(eff.rippleStrength);
    }
    if (!found || wy > bestY) {
      bestY = wy;
      found = true;
    }
  }
  if (!found) {
    lua_pushnil(L);
    return 1;
  }
  lua_pushnumber(L, bestY);
  return 1;
}

int waterIsSubmerged(lua_State *L) {
  auto &c = wctx(L);
  auto &reg = c.scene.entities;
  auto e = checkEntity(L, 1);
  if (auto *m = reg.try_get<Motion>(e)) {
    lua_pushboolean(L, m->inWater);
    lua_pushnumber(L, m->submergedDepth);
    return 2;
  }
  const auto &tr = reg.get<Transform>(e);
  const auto *state = reg.ctx().find<WaterSimState>();
  double t = state ? state->simTime : 0.0;
  bool sub = false;
  float depth = 0.f;
  for (auto we : reg.view<Identity, Transform, WaterSurface>(entt::exclude<PendingDestroy>)) {
    const auto &id = reg.get<Identity>(we);
    const auto &ws = reg.get<WaterSurface>(we);
    if (!id.enabled || !ws.enabled)
      continue;
    const auto &wtr = reg.get<Transform>(we);
    WaterSurface eff = ws;
    eff.size *= glm::vec2(wtr.scale.x, wtr.scale.z);
    if (!pointInsideWater(eff, wtr.position, tr.position.x, tr.position.z))
      continue;
    double wy = sampleWaterHeight(eff, wtr.position, tr.position.x, tr.position.z, t).height;
    float d = float(wy - tr.position.y);
    if (d > depth) {
      depth = d;
      sub = true;
    }
  }
  lua_pushboolean(L, sub);
  lua_pushnumber(L, depth);
  return 2;
}

int waterSplash(lua_State *L) {
  auto &c = wctx(L);
  auto &reg = c.scene.entities;
  double x = luaL_checknumber(L, 1);
  double z = luaL_checknumber(L, 2);
  float strength = float(luaL_optnumber(L, 3, 0.35));
  float radius = float(luaL_optnumber(L, 4, 0.9));
  if (!std::isfinite(x) || !std::isfinite(z) || !std::isfinite(strength) ||
      !std::isfinite(radius))
    return luaL_error(L, "Expected finite splash parameters");
  auto &state = reg.ctx().contains<WaterSimState>()
                    ? reg.ctx().get<WaterSimState>()
                    : reg.ctx().emplace<WaterSimState>();
  for (auto e : reg.view<Identity, Transform, WaterSurface>(entt::exclude<PendingDestroy>)) {
    const auto &id = reg.get<Identity>(e);
    const auto &ws = reg.get<WaterSurface>(e);
    if (!id.enabled || !ws.enabled || !ws.ripplesEnabled)
      continue;
    const auto &tr = reg.get<Transform>(e);
    WaterSurface eff = ws;
    eff.size *= glm::vec2(tr.scale.x, tr.scale.z);
    if (!pointInsideWater(eff, tr.position, x, z))
      continue;
    auto &grid = state.ripples[e];
    grid.setWorldSize(std::max(4.f, eff.rippleRadius * 2.f));
    grid.recenter(x, z);
    grid.splash(x, z, strength, radius);
  }
  return 0;
}

int waterSetWaves(lua_State *L) {
  auto &c = wctx(L);
  auto &reg = c.scene.entities;
  auto e = checkEntity(L, 1);
  auto *ws = reg.try_get<WaterSurface>(e);
  if (!ws)
    return luaL_error(L, "Entity has no WaterSurface component");
  luaL_checktype(L, 2, LUA_TTABLE);
  auto optFloat = [&](const char *key, float &dst, float lo, float hi) {
    lua_getfield(L, 2, key);
    if (lua_isnumber(L, -1))
      dst = std::clamp(float(lua_tonumber(L, -1)), lo, hi);
    lua_pop(L, 1);
  };
  optFloat("amplitude", ws->waveAmplitude, 0.f, 4.f);
  optFloat("length", ws->waveLength, 0.25f, 100.f);
  optFloat("speed", ws->waveSpeed, -10.f, 10.f);
  optFloat("steepness", ws->waveSteepness, 0.f, 0.95f);
  lua_getfield(L, 2, "wind");
  if (lua_istable(L, -1)) {
    lua_rawgeti(L, -1, 1);
    lua_rawgeti(L, -2, 2);
    if (lua_isnumber(L, -2) && lua_isnumber(L, -1))
      ws->windDir = {float(lua_tonumber(L, -2)), float(lua_tonumber(L, -1))};
    lua_pop(L, 2);
  }
  lua_pop(L, 1);
  return 0;
}

int waterList(lua_State *L) {
  auto &c = wctx(L);
  auto &reg = c.scene.entities;
  lua_newtable(L);
  int idx = 0;
  for (auto e : reg.view<Identity, WaterSurface>(entt::exclude<PendingDestroy>)) {
    if (!reg.get<Identity>(e).enabled)
      continue;
    lua_pushinteger(L, static_cast<lua_Integer>(entt::to_integral(e)));
    lua_rawseti(L, -2, ++idx);
  }
  return 1;
}

int waterAddDye(lua_State *L) {
  auto &c = wctx(L);
  auto &reg = c.scene.entities;
  auto e = checkEntity(L, 1);
  auto *ws = reg.try_get<WaterSurface>(e);
  if (!ws)
    return luaL_error(L, "Entity has no WaterSurface component");
  double x = luaL_checknumber(L, 2);
  double z = luaL_checknumber(L, 3);
  float r = float(luaL_checknumber(L, 4));
  float g = float(luaL_checknumber(L, 5));
  float b = float(luaL_checknumber(L, 6));
  float strength = float(luaL_optnumber(L, 7, 0.55));
  float radius = float(luaL_optnumber(L, 8, 0.65));
  if (!std::isfinite(x) || !std::isfinite(z) || !std::isfinite(r) ||
      !std::isfinite(g) || !std::isfinite(b) || !std::isfinite(strength) ||
      !std::isfinite(radius))
    return luaL_error(L, "Expected finite dye parameters");
  const auto &tr = reg.get<Transform>(e);
  auto &state = reg.ctx().contains<WaterSimState>()
                    ? reg.ctx().get<WaterSimState>()
                    : reg.ctx().emplace<WaterSimState>();
  auto &dye = state.dyes[e];
  float wsSize = std::max(ws->size.x * tr.scale.x, ws->size.y * tr.scale.z);
  dye.configure({tr.position.x, tr.position.z}, wsSize);
  dye.addDye(x, z, {r, g, b}, strength, radius);
  return 0;
}

int waterClearDye(lua_State *L) {
  auto &c = wctx(L);
  auto &reg = c.scene.entities;
  auto e = checkEntity(L, 1);
  if (auto *state = reg.ctx().find<WaterSimState>()) {
    auto it = state->dyes.find(e);
    if (it != state->dyes.end())
      it->second.clear();
  }
  return 0;
}
} // namespace

void bindWaterApis(lua_State *L, ScriptContext &ctx) {
  luaL_Reg waterApi[] = {{"height", waterHeight},
                         {"is_submerged", waterIsSubmerged},
                         {"splash", waterSplash},
                         {"set_waves", waterSetWaves},
                         {"list", waterList},
                         {"add_dye", waterAddDye},
                         {"clear_dye", waterClearDye},
                         {nullptr, nullptr}};
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, waterApi, 1);
  lua_setglobal(L, "water");
}

} // namespace fr
