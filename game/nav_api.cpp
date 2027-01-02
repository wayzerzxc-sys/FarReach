#include "internal.hpp"
#include "navigation.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {

ScriptContext &nctx(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}

double dnum(lua_State *L, int idx) {
  double v = luaL_checknumber(L, idx);
  if (!std::isfinite(v))
    luaL_error(L, "Expected finite number");
  return v;
}

float fnum(lua_State *L, int idx) {
  float v = float(luaL_checknumber(L, idx));
  if (!std::isfinite(v))
    luaL_error(L, "Expected finite number");
  return v;
}

glm::dvec3 dvec3Arg(lua_State *L, int idx) {
  return {dnum(L, idx), dnum(L, idx + 1), dnum(L, idx + 2)};
}

glm::vec3 vec3Arg(lua_State *L, int idx) {
  return {fnum(L, idx), fnum(L, idx + 1), fnum(L, idx + 2)};
}

entt::entity navEntityArg(lua_State *L, int arg) {
  auto &c = nctx(L);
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

void pushVec3Table(lua_State *L, double x, double y, double z) {
  lua_createtable(L, 0, 3);
  lua_pushnumber(L, x);
  lua_setfield(L, -2, "x");
  lua_pushnumber(L, y);
  lua_setfield(L, -2, "y");
  lua_pushnumber(L, z);
  lua_setfield(L, -2, "z");
}

int navBuild(lua_State *L) {
  const float radius = float(luaL_optnumber(L, 1, 0.35));
  const float height = float(luaL_optnumber(L, 2, 1.8));
  const float climb = float(luaL_optnumber(L, 3, 0.4));
  const float slope = float(luaL_optnumber(L, 4, 45.0));
  const float cell = float(luaL_optnumber(L, 5, 0.2));
  const int tileSizeCells =
      int(luaL_optinteger(L, 6, Navigation::kDefaultTileSizeCells));
  lua_pushboolean(L, nctx(L).physics.buildNavMesh(radius, height, climb, slope,
                                                  cell, tileSizeCells));
  return 1;
}

int navClear(lua_State *L) {
  nctx(L).physics.clearNavMesh();
  return 0;
}

int navStats(lua_State *L) {
  const NavStats s = nctx(L).physics.navStats();
  lua_createtable(L, 0, 7);
  lua_pushboolean(L, s.built);
  lua_setfield(L, -2, "built");
  lua_pushinteger(L, s.tiles);
  lua_setfield(L, -2, "tiles");
  lua_pushinteger(L, s.obstacles);
  lua_setfield(L, -2, "obstacles");
  lua_pushinteger(L, s.agents);
  lua_setfield(L, -2, "agents");
  lua_pushnumber(L, s.cellSize);
  lua_setfield(L, -2, "cell_size");
  lua_pushinteger(L, s.tileSizeCells);
  lua_setfield(L, -2, "tile_size_cells");
  pushVec3Table(L, s.origin.x, s.origin.y, s.origin.z);
  lua_setfield(L, -2, "origin");
  return 1;
}

int navFindPath(lua_State *L) {
  const auto path =
      nctx(L).physics.findPath(dvec3Arg(L, 1), dvec3Arg(L, 4));
  lua_createtable(L, int(path.size()), 0);
  int i = 0;
  for (const auto &v : path) {
    lua_createtable(L, 3, 0);
    for (int j = 0; j < 3; ++j) {
      lua_pushnumber(L, v[j]);
      lua_rawseti(L, -2, j + 1);
    }
    lua_rawseti(L, -2, ++i);
  }
  return 1;
}

int navAddObstacleCylinder(lua_State *L) {
  const glm::dvec3 pos = dvec3Arg(L, 1);
  const float radius = fnum(L, 4);
  const float height = fnum(L, 5);
  const uint32_t handle =
      nctx(L).physics.addNavObstacleCylinder(pos, radius, height);
  lua_pushinteger(L, static_cast<lua_Integer>(handle));
  return 1;
}

int navAddObstacleBox(lua_State *L) {
  const glm::dvec3 center = dvec3Arg(L, 1);
  const glm::vec3 halfExt = vec3Arg(L, 4);
  const float yawDeg = float(luaL_optnumber(L, 7, 0.0));
  if (!std::isfinite(yawDeg))
    return luaL_error(L, "Expected finite number");
  const uint32_t handle =
      nctx(L).physics.addNavObstacleBox(center, halfExt, yawDeg);
  lua_pushinteger(L, static_cast<lua_Integer>(handle));
  return 1;
}

int navRemoveObstacle(lua_State *L) {
  const lua_Integer raw = luaL_checkinteger(L, 1);
  if (raw <= 0 || raw > std::numeric_limits<uint32_t>::max()) {
    lua_pushboolean(L, false);
    return 1;
  }
  lua_pushboolean(L, nctx(L).physics.removeNavObstacle(uint32_t(raw)));
  return 1;
}

int navClearObstacles(lua_State *L) {
  nctx(L).physics.clearNavObstacles();
  return 0;
}

int navFlushObstacles(lua_State *L) {
  nctx(L).physics.flushNavObstacles();
  return 0;
}

int navAddAgent(lua_State *L) {
  auto &c = nctx(L);
  auto &reg = c.scene.entities;
  const entt::entity e = navEntityArg(L, 1);
  const auto &tr = reg.get<Transform>(e);
  const auto *ch = reg.try_get<Character>(e);
  const float defSpeed = ch ? ch->speed : 3.5f;
  const float defRadius =
      ch ? ch->width * std::max(tr.scale.x, tr.scale.z) : 0.35f;
  const float defHeight = ch ? ch->height * tr.scale.y : 1.8f;

  const float maxSpeed = float(luaL_optnumber(L, 2, defSpeed));
  const float maxAccel = float(luaL_optnumber(L, 3, 8.0));
  const float radius = float(luaL_optnumber(L, 4, defRadius));
  const float height = float(luaL_optnumber(L, 5, defHeight));
  if (!std::isfinite(maxSpeed) || !std::isfinite(maxAccel) ||
      !std::isfinite(radius) || !std::isfinite(height))
    return luaL_error(L, "Expected finite number");

  const int handle = c.physics.addNavAgent(e, tr.position, radius, height,
                                           maxSpeed, maxAccel, 2);
  lua_pushinteger(L, handle);
  return 1;
}

int navRemoveAgent(lua_State *L) {
  const int id = int(luaL_checkinteger(L, 1));
  lua_pushboolean(L, nctx(L).physics.removeNavAgent(id));
  return 1;
}

int navSetTarget(lua_State *L) {
  const int id = int(luaL_checkinteger(L, 1));
  const glm::dvec3 target = dvec3Arg(L, 2);
  lua_pushboolean(L, nctx(L).physics.setNavAgentTarget(id, target));
  return 1;
}

int navStopAgent(lua_State *L) {
  const int id = int(luaL_checkinteger(L, 1));
  lua_pushboolean(L, nctx(L).physics.stopNavAgent(id));
  return 1;
}

int navAgentState(lua_State *L) {
  const int id = int(luaL_checkinteger(L, 1));
  const CrowdAgentState st = nctx(L).physics.navAgentState(id);
  lua_createtable(L, 0, 4);
  lua_pushboolean(L, st.active);
  lua_setfield(L, -2, "active");
  pushVec3Table(L, st.pos.x, st.pos.y, st.pos.z);
  lua_setfield(L, -2, "pos");
  pushVec3Table(L, st.vel.x, st.vel.y, st.vel.z);
  lua_setfield(L, -2, "vel");
  lua_pushboolean(L, st.hasTarget);
  lua_setfield(L, -2, "has_target");
  return 1;
}

int navClearAgents(lua_State *L) {
  nctx(L).physics.clearNavAgents();
  return 0;
}

int navStep(lua_State *L) {
  const float dt = fnum(L, 1);
  if (dt > 0.f)
    nctx(L).physics.stepNav(dt);
  return 0;
}

const luaL_Reg navApi[] = {
    {"build", navBuild},
    {"clear", navClear},
    {"stats", navStats},
    {"find_path", navFindPath},
    {"add_obstacle_cylinder", navAddObstacleCylinder},
    {"add_obstacle_box", navAddObstacleBox},
    {"remove_obstacle", navRemoveObstacle},
    {"clear_obstacles", navClearObstacles},
    {"flush_obstacles", navFlushObstacles},
    {"add_agent", navAddAgent},
    {"remove_agent", navRemoveAgent},
    {"set_target", navSetTarget},
    {"stop_agent", navStopAgent},
    {"agent_state", navAgentState},
    {"clear_agents", navClearAgents},
    {"step", navStep},
    {nullptr, nullptr}};

} // namespace

void bindNavApis(lua_State *L, ScriptContext &ctx) {
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, navApi, 1);
  lua_setglobal(L, "nav");
}

} // namespace fr
