#include "internal.hpp"
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {

ScriptContext &pctx(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}

void setNum(lua_State *L, const char *key, double val) {
  lua_pushnumber(L, val);
  lua_setfield(L, -2, key);
}

void setInt(lua_State *L, const char *key, lua_Integer val) {
  lua_pushinteger(L, val);
  lua_setfield(L, -2, key);
}

void setBool(lua_State *L, const char *key, bool val) {
  lua_pushboolean(L, val ? 1 : 0);
  lua_setfield(L, -2, key);
}

void setStr(lua_State *L, const char *key, const std::string &val) {
  lua_pushlstring(L, val.data(), val.size());
  lua_setfield(L, -2, key);
}

int perfFrame(lua_State *L) {
  const auto &sh = pctx(L).shared;
  const Engine *eng = sh.engine;
  Frame f{};
  if (eng)
    f = eng->lastFrame();
  double fps = 0.0;
  if (sh.unscaledDt > 1e-5f)
    fps = 1.0 / double(sh.unscaledDt);
  else if (f.cpuMs + f.cpuWaitMs > 1e-4)
    fps = 1000.0 / (f.cpuMs + f.cpuWaitMs);

  lua_createtable(L, 0, 10);
  setNum(L, "fps", fps);
  setNum(L, "cpu_ms", f.cpuMs);
  setNum(L, "cpu_wait_ms", f.cpuWaitMs);
  setNum(L, "gpu_ms", f.gpuMs);
  setInt(L, "visible", lua_Integer(f.visible));
  setInt(L, "occluded", lua_Integer(f.occluded));
  setInt(L, "batches", lua_Integer(f.batches));
  setInt(L, "indirect_calls", lua_Integer(f.indirectCalls));
  setInt(L, "lod_switches", lua_Integer(f.lodSwitches));
  setNum(L, "geometry_mb", double(f.geometryBytes) / (1024.0 * 1024.0));
  return 1;
}

int perfPasses(lua_State *L) {
  const Engine *eng = pctx(L).shared.engine;
  PassTimings pt{};
  if (eng)
    pt = eng->passTimings();

  lua_createtable(L, 0, 11);
  setNum(L, "shadow_ms", pt.shadowMs);
  setNum(L, "opaque_ms", pt.opaqueMs);
  setNum(L, "sky_ms", pt.skyMs);
  setNum(L, "ground_ms", pt.groundMs);
  setNum(L, "ao_ms", pt.aoMs);
  setNum(L, "water_ms", pt.waterMs);
  setNum(L, "fluid_ms", pt.fluidMs);
  setNum(L, "particles_ms", pt.particlesMs);
  setNum(L, "shafts_ms", pt.shaftsMs);
  setNum(L, "bloom_ms", pt.bloomMs);
  setNum(L, "post_ms", pt.postMs);
  return 1;
}

int perfMemory(lua_State *L) {
  const Engine *eng = pctx(L).shared.engine;
  Engine::MemoryStats ms{};
  if (eng)
    ms = eng->memoryStats();
  constexpr double kMiB = 1024.0 * 1024.0;
  lua_createtable(L, 0, 3);
  setNum(L, "vram_used_mb", double(ms.used) / kMiB);
  setNum(L, "vram_budget_mb", double(ms.budget) / kMiB);
  setNum(L, "vram_alloc_mb", double(ms.allocated) / kMiB);
  return 1;
}

int perfPhysics(lua_State *L) {
  const auto ps = pctx(L).physics.stats();
  lua_createtable(L, 0, 6);
  setInt(L, "static_bodies", lua_Integer(ps.staticBodies));
  setInt(L, "dynamic_bodies", lua_Integer(ps.dynamicBodies));
  setInt(L, "characters", lua_Integer(ps.characters));
  setInt(L, "contacts", lua_Integer(ps.activeContacts));
  setInt(L, "steps", lua_Integer(ps.steps));
  setNum(L, "step_ms", double(ps.stepMs));
  return 1;
}

int perfParticles(lua_State *L) {
  const auto &reg = pctx(L).scene.entities;
  uint32_t count = 0, emitters = 0;
  float stepMs = 0.f;
  if (const auto *ps = reg.ctx().find<ParticleSimState>()) {
    const auto st = ps->system.stats();
    count = ps->system.activeCount();
    emitters = st.emitters;
    stepMs = st.stepMs;
  }
  lua_createtable(L, 0, 3);
  setInt(L, "count", lua_Integer(count));
  setInt(L, "emitters", lua_Integer(emitters));
  setNum(L, "step_ms", double(stepMs));
  return 1;
}

int perfFluid(lua_State *L) {
  const auto &reg = pctx(L).scene.entities;
  uint32_t count = 0, emitters = 0;
  float stepMs = 0.f;
  if (const auto *fs = reg.ctx().find<FluidSimState>()) {
    const auto st = fs->system.stats();
    count = fs->system.activeCount();
    emitters = st.emitters;
    stepMs = st.stepMs;
  }
  lua_createtable(L, 0, 3);
  setInt(L, "count", lua_Integer(count));
  setInt(L, "emitters", lua_Integer(emitters));
  setNum(L, "step_ms", double(stepMs));
  return 1;
}

int perfEntities(lua_State *L) {
  auto &ctx = pctx(L);
  auto &reg = ctx.scene.entities;
  lua_Integer total = 0, enabled = 0, scripted = 0;
  auto view = reg.view<Identity>(entt::exclude<PendingDestroy>);
  for (auto e : view) {
    ++total;
    if (view.get<Identity>(e).enabled)
      ++enabled;
    if (const auto *sc = reg.try_get<Script>(e); sc && !sc->path.empty())
      ++scripted;
  }
  lua_createtable(L, 0, 4);
  setInt(L, "total", total);
  setInt(L, "enabled", enabled);
  setInt(L, "scripted", scripted);
  setNum(L, "lua_ms", double(ctx.shared.lastLuaMs));
  return 1;
}

int perfGpu(lua_State *L) {
  const Engine *eng = pctx(L).shared.engine;
  lua_createtable(L, 0, 5);
  if (eng) {
    const auto [w, h] = eng->extent();
    setStr(L, "name", eng->gpu());
    setInt(L, "width", lua_Integer(w));
    setInt(L, "height", lua_Integer(h));
    setBool(L, "vsync", eng->vsync());
    setStr(L, "present_mode", eng->presentMode());
  } else {
    setStr(L, "name", "");
    setInt(L, "width", 0);
    setInt(L, "height", 0);
    setBool(L, "vsync", false);
    setStr(L, "present_mode", "");
  }
  return 1;
}

} // namespace

void bindPerfApis(lua_State *L, ScriptContext &ctx) {
  luaL_Reg perfApi[] = {{"frame", perfFrame},
                        {"passes", perfPasses},
                        {"memory", perfMemory},
                        {"physics", perfPhysics},
                        {"particles", perfParticles},
                        {"fluid", perfFluid},
                        {"entities", perfEntities},
                        {"gpu", perfGpu},
                        {nullptr, nullptr}};
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, perfApi, 1);
  lua_setglobal(L, "perf");
}

} // namespace fr
