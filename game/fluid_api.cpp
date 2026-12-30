#include "internal.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {
ScriptContext &fctx(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}
entt::entity checkEntity(lua_State *L, int arg) {
  auto &c = fctx(L);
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
uint64_t ownerKey(entt::entity e) {
  return uint64_t(entt::to_integral(e)) + 0x9e3779b97f4a7c15ULL;
}
FluidSimState &ensureFluidState(entt::registry &reg) {
  return reg.ctx().contains<FluidSimState>() ? reg.ctx().get<FluidSimState>()
                                             : reg.ctx().emplace<FluidSimState>();
}
void readColorField(lua_State *L, int tbl, const char *key, glm::vec3 &dst) {
  lua_getfield(L, tbl, key);
  if (lua_istable(L, -1)) {
    lua_rawgeti(L, -1, 1);
    lua_rawgeti(L, -2, 2);
    lua_rawgeti(L, -3, 3);
    if (lua_isnumber(L, -3) && lua_isnumber(L, -2) && lua_isnumber(L, -1)) {
      dst = {float(lua_tonumber(L, -3)), float(lua_tonumber(L, -2)),
             float(lua_tonumber(L, -1))};
    }
    lua_pop(L, 3);
  }
  lua_pop(L, 1);
}
void readVec3Field(lua_State *L, int tbl, const char *key, glm::vec3 &dst) {
  readColorField(L, tbl, key, dst);
}
void optFloat(lua_State *L, int tbl, const char *key, float &dst, float lo,
              float hi) {
  lua_getfield(L, tbl, key);
  if (lua_isnumber(L, -1))
    dst = std::clamp(float(lua_tonumber(L, -1)), lo, hi);
  lua_pop(L, 1);
}

int fluidEmitterCfg(lua_State *L) {
  auto &c = fctx(L);
  auto &reg = c.scene.entities;
  auto e = checkEntity(L, 1);
  auto &em = reg.get_or_emplace<FluidEmitter>(e);
  if (lua_istable(L, 2)) {
    lua_getfield(L, 2, "enabled");
    if (lua_isboolean(L, -1))
      em.enabled = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    optFloat(L, 2, "rate", em.rate, 0.f, 2000.f);
    optFloat(L, 2, "speed", em.speed, 0.f, 40.f);
    optFloat(L, 2, "spread", em.spread, 0.f, 85.f);
    optFloat(L, 2, "radius", em.radius, 0.005f, 10.f);
    optFloat(L, 2, "particle_radius", em.particleRadius, 0.02f, 0.35f);
    optFloat(L, 2, "particleRadius", em.particleRadius, 0.02f, 0.35f);
    optFloat(L, 2, "density", em.density, 100.f, 4000.f);
    optFloat(L, 2, "viscosity", em.viscosity, 0.f, 1.f);
    optFloat(L, 2, "opacity", em.opacity, 0.f, 1.f);
    optFloat(L, 2, "lifetime", em.lifetime, 0.2f, 60.f);
    optFloat(L, 2, "gravity_scale", em.gravityScale, -2.f, 4.f);
    optFloat(L, 2, "gravityScale", em.gravityScale, -2.f, 4.f);
    optFloat(L, 2, "dye_strength", em.dyeStrength, 0.f, 2.f);
    optFloat(L, 2, "dyeStrength", em.dyeStrength, 0.f, 2.f);
    optFloat(L, 2, "splash_strength", em.splashStrength, 0.f, 2.f);
    optFloat(L, 2, "splashStrength", em.splashStrength, 0.f, 2.f);
    readColorField(L, 2, "color", em.color);
    readVec3Field(L, 2, "offset", em.localOffset);
    readVec3Field(L, 2, "localOffset", em.localOffset);
    readVec3Field(L, 2, "direction", em.direction);
    lua_getfield(L, 2, "max_particles");
    if (lua_isinteger(L, -1))
      em.maxParticles = std::clamp(int(lua_tointeger(L, -1)), 10, 4096);
    lua_pop(L, 1);
    lua_getfield(L, 2, "maxParticles");
    if (lua_isinteger(L, -1))
      em.maxParticles = std::clamp(int(lua_tointeger(L, -1)), 10, 4096);
    lua_pop(L, 1);
    lua_getfield(L, 2, "mode");
    if (lua_isinteger(L, -1)) {
      em.mode = std::clamp(int(lua_tointeger(L, -1)), 0, 3);
    } else if (lua_isstring(L, -1)) {
      std::string m = lua_tostring(L, -1);
      if (m == "spray" || m == "Spray") em.mode = 1;
      else if (m == "rain" || m == "Rain") em.mode = 2;
      else if (m == "burst" || m == "Burst") em.mode = 3;
      else em.mode = 0;
    }
    lua_pop(L, 1);
  }
  return 0;
}

int fluidSetEnabled(lua_State *L) {
  auto &reg = fctx(L).scene.entities;
  auto e = checkEntity(L, 1);
  if (auto *em = reg.try_get<FluidEmitter>(e))
    em->enabled = lua_toboolean(L, 2) != 0;
  return 0;
}

int fluidSetRate(lua_State *L) {
  auto &reg = fctx(L).scene.entities;
  auto e = checkEntity(L, 1);
  if (auto *em = reg.try_get<FluidEmitter>(e))
    em->rate = std::clamp(float(luaL_checknumber(L, 2)), 0.f, 2000.f);
  return 0;
}

int fluidSetColor(lua_State *L) {
  auto &reg = fctx(L).scene.entities;
  auto e = checkEntity(L, 1);
  if (auto *em = reg.try_get<FluidEmitter>(e)) {
    em->color = {std::clamp(float(luaL_checknumber(L, 2)), 0.f, 4.f),
                 std::clamp(float(luaL_checknumber(L, 3)), 0.f, 4.f),
                 std::clamp(float(luaL_checknumber(L, 4)), 0.f, 4.f)};
  }
  return 0;
}

int fluidBurst(lua_State *L) {
  auto &reg = fctx(L).scene.entities;
  auto e = checkEntity(L, 1);
  auto *em = reg.try_get<FluidEmitter>(e);
  if (!em)
    return luaL_error(L, "Entity has no FluidEmitter component");
  int count = std::clamp(int(luaL_optinteger(L, 2, 40)), 1, 1024);
  const auto &tr = reg.get<Transform>(e);
  auto &fs = ensureFluidState(reg);
  FluidEmitterFeed feed{};
  feed.id = ownerKey(e);
  feed.worldPos = tr.position;
  feed.worldRot = glm::quat(glm::radians(tr.angles));
  feed.emitter = *em;
  lua_pushinteger(L, static_cast<lua_Integer>(fs.system.burst(feed, count)));
  return 1;
}

int fluidSpawn(lua_State *L) {
  auto &reg = fctx(L).scene.entities;
  double x = luaL_checknumber(L, 1);
  double y = luaL_checknumber(L, 2);
  double z = luaL_checknumber(L, 3);
  float vx = float(luaL_checknumber(L, 4));
  float vy = float(luaL_checknumber(L, 5));
  float vz = float(luaL_checknumber(L, 6));
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
      !std::isfinite(vx) || !std::isfinite(vy) || !std::isfinite(vz))
    return luaL_error(L, "Expected finite fluid spawn coordinates and velocity");
  FluidSpawnOptions opts{};
  if (lua_istable(L, 7)) {
    lua_getfield(L, 7, "count");
    if (lua_isinteger(L, -1))
      opts.count = std::clamp(int(lua_tointeger(L, -1)), 1, 1024);
    lua_pop(L, 1);
    optFloat(L, 7, "density", opts.density, 100.f, 4000.f);
    optFloat(L, 7, "viscosity", opts.viscosity, 0.f, 1.f);
    optFloat(L, 7, "radius", opts.radius, 0.02f, 0.35f);
    optFloat(L, 7, "lifetime", opts.lifetime, 0.2f, 60.f);
    optFloat(L, 7, "spread", opts.spread, 0.f, 85.f);
    optFloat(L, 7, "opacity", opts.opacity, 0.f, 1.f);
    optFloat(L, 7, "gravity_scale", opts.gravityScale, -2.f, 4.f);
    optFloat(L, 7, "dye_strength", opts.dyeStrength, 0.f, 2.f);
    optFloat(L, 7, "splash_strength", opts.splashStrength, 0.f, 2.f);
    readColorField(L, 7, "color", opts.color);
  }
  auto &fs = ensureFluidState(reg);
  lua_pushinteger(
      L, static_cast<lua_Integer>(fs.system.spawn({x, y, z}, {vx, vy, vz}, opts)));
  return 1;
}

int fluidClear(lua_State *L) {
  auto &reg = fctx(L).scene.entities;
  auto e = checkEntity(L, 1);
  if (auto *fs = reg.ctx().find<FluidSimState>())
    fs->system.clearOwner(ownerKey(e));
  return 0;
}

int fluidClearAll(lua_State *L) {
  auto &reg = fctx(L).scene.entities;
  if (auto *fs = reg.ctx().find<FluidSimState>())
    fs->system.clear();
  return 0;
}

int fluidStats(lua_State *L) {
  auto &reg = fctx(L).scene.entities;
  const auto *fs = reg.ctx().find<FluidSimState>();
  lua_newtable(L);
  lua_pushinteger(L, fs ? fs->system.activeCount() : 0);
  lua_setfield(L, -2, "count");
  lua_pushinteger(L, fs ? fs->system.stats().emitters : 0);
  lua_setfield(L, -2, "emitters");
  lua_pushnumber(L, fs ? fs->system.stats().stepMs : 0.0);
  lua_setfield(L, -2, "step_ms");
  return 1;
}
} // namespace

void bindFluidApis(lua_State *L, ScriptContext &ctx) {
  luaL_Reg fluidApi[] = {{"emitter", fluidEmitterCfg},
                         {"set_enabled", fluidSetEnabled},
                         {"set_rate", fluidSetRate},
                         {"set_color", fluidSetColor},
                         {"burst", fluidBurst},
                         {"spawn", fluidSpawn},
                         {"clear", fluidClear},
                         {"clear_all", fluidClearAll},
                         {"stats", fluidStats},
                         {nullptr, nullptr}};
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, fluidApi, 1);
  lua_setglobal(L, "fluid");
}

} // namespace fr
