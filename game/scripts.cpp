#include "internal.hpp"
#include <cmath>
#include <fstream>
#include <unordered_map>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}
namespace fr {
namespace {
using VM = std::unique_ptr<lua_State, decltype(&lua_close)>;
struct Behaviour {
  ScriptContext ctx;
  Identity &identity() { return ctx.scene.entities.get<Identity>(ctx.id); }
  Transform &transform() { return ctx.scene.entities.get<Transform>(ctx.id); }
  Script &script() { return ctx.scene.entities.get<Script>(ctx.id); }
  Motion &body() { return ensureMotion(ctx.scene.entities, ctx.id); }
  Body bodyType() const {
    auto *pb = ctx.scene.entities.try_get<PhysicsBody>(ctx.id);
    return pb ? pb->type : Body::None;
  }
  bool alive() const {
    return ctx.scene.entities.valid(ctx.id) &&
           !ctx.scene.entities.all_of<PendingDestroy>(ctx.id) &&
           ctx.scene.entities.all_of<Identity, Transform, Script>(ctx.id);
  }
  Logger &log;
  Actions input{};
  VM vm{nullptr, lua_close};
  std::string lastText;
  bool disabled = false, missing = false;
  Behaviour(ScriptContext c, Logger &l) : ctx(std::move(c)), log(l) {}
  static Behaviour &get(lua_State *L) {
    return **static_cast<Behaviour **>(lua_getextraspace(L));
  }
  static int push(lua_State *L, glm::dvec3 v) {
    lua_pushnumber(L, v.x);
    lua_pushnumber(L, v.y);
    lua_pushnumber(L, v.z);
    return 3;
  }
  static int push(lua_State *L, glm::vec3 v) {
    lua_pushnumber(L, v.x);
    lua_pushnumber(L, v.y);
    lua_pushnumber(L, v.z);
    return 3;
  }
  static glm::dvec3 readDouble(lua_State *L) {
    glm::dvec3 v;
    for (int i = 0; i < 3; i++) {
      v[i] = luaL_checknumber(L, i + 1);
      if (!std::isfinite(v[i]))
        luaL_error(L, "Invalid vector");
    }
    return v;
  }
  static glm::vec3 read(lua_State *L) {
    glm::vec3 v;
    for (int i = 0; i < 3; i++) {
      v[i] = float(luaL_checknumber(L, i + 1));
      if (!std::isfinite(v[i]))
        luaL_error(L, "Invalid vector");
    }
    return v;
  }
  static void limit(lua_State *L, lua_Debug *) {
    luaL_error(L, "Lua instruction limit exceeded");
  }
  void bind(lua_State *L) {
    *static_cast<Behaviour **>(lua_getextraspace(L)) = this;
    luaL_requiref(L, "_G", luaopen_base, 1);
    lua_pop(L, 1);
    for (auto key : {"dofile", "loadfile", "load", "collectgarbage",
                     "setmetatable", "getmetatable", "pcall", "xpcall"}) {
      lua_pushnil(L);
      lua_setglobal(L, key);
    }
    luaL_requiref(L, "coroutine", luaopen_coroutine, 1);
    lua_pop(L, 1);
    luaL_requiref(L, "math", luaopen_math, 1);
    lua_pop(L, 1);
    luaL_requiref(L, "table", luaopen_table, 1);
    lua_pop(L, 1);
    luaL_requiref(L, "string", luaopen_string, 1);
    lua_pop(L, 1);
    luaL_Reg api[] = {
        {"position",
         [](lua_State *L) { return push(L, get(L).transform().position); }},
        {"rotation",
         [](lua_State *L) { return push(L, get(L).transform().angles); }},
        {"set_position",
         [](lua_State *L) {
           auto &b = get(L);
           b.transform().position = readDouble(L);
           b.body().teleport = true;
           return 0;
         }},
        {"set_rotation",
         [](lua_State *L) {
           auto &b = get(L);
           b.transform().angles = read(L);
           b.body().teleport = true;
           return 0;
         }},
        {"velocity",
         [](lua_State *L) { return push(L, get(L).body().velocity); }},
        {"set_velocity",
         [](lua_State *L) {
           auto &b = get(L);
           if (b.bodyType() != Body::Dynamic)
             return luaL_error(L, "Dynamic body required");
           b.body().velocity = read(L);
           b.body().velocityChanged = true;
           return 0;
         }},
        {"impulse",
         [](lua_State *L) {
           auto &b = get(L);
           if (b.bodyType() != Body::Dynamic)
             return luaL_error(L, "Dynamic body required");
           b.body().impulse += read(L);
           return 0;
         }},
        {"move_character",
         [](lua_State *L) {
           auto &b = get(L);
           if (b.bodyType() != Body::Character)
             return luaL_error(L, "Character required");
           b.body().drive = read(L);
           b.body().scriptedMove = true;
           return 0;
         }},
        {"look_delta",
         [](lua_State *L) {
           auto &b = get(L);
           if (b.bodyType() != Body::Character)
             return luaL_error(L, "Character required");
           glm::vec2 delta(float(luaL_checknumber(L, 1)),
                           float(luaL_checknumber(L, 2)));
           if (!std::isfinite(delta.x) || !std::isfinite(delta.y))
             return luaL_error(L, "Invalid look");
           b.body().look = delta;
           b.body().scriptedLook = true;
           return 0;
         }},
        {"grounded",
         [](lua_State *L) {
           lua_pushboolean(L, get(L).body().grounded);
           return 1;
         }},
        {"log",
         [](lua_State *L) {
           auto text = luaL_checkstring(L, 1);
           get(L).log(text);
           return 0;
         }},
        {nullptr, nullptr}};
    lua_newtable(L);
    luaL_setfuncs(L, api, 0);
    lua_setglobal(L, "entity");
    lua_newtable(L);
    lua_setglobal(L, "input");
    lua_newtable(L);
    if (vm) {
      lua_getglobal(vm.get(), "state");
      if (lua_istable(vm.get(), -1)) {
        lua_pushnil(vm.get());
        while (lua_next(vm.get(), -2)) {
          if (lua_type(vm.get(), -2) == LUA_TSTRING) {
            auto key = lua_tostring(vm.get(), -2);
            switch (lua_type(vm.get(), -1)) {
            case LUA_TNUMBER:
              lua_pushnumber(L, lua_tonumber(vm.get(), -1));
              break;
            case LUA_TBOOLEAN:
              lua_pushboolean(L, lua_toboolean(vm.get(), -1));
              break;
            case LUA_TSTRING:
              lua_pushstring(L, lua_tostring(vm.get(), -1));
              break;
            default:
              lua_pushnil(L);
            }
            lua_setfield(L, -2, key);
          }
          lua_pop(vm.get(), 1);
        }
      }
      lua_pop(vm.get(), 1);
    }
    lua_setglobal(L, "state");
    bindWorld(L, ctx);
  }
  void error(lua_State *L) {
    const char *text = lua_tostring(L, -1);
    log(identity().name + ": " + (text ? text : "Lua error"));
    lua_pop(L, 1);
  }
  bool call(lua_State *L, const char *name, float dt) {
    lua_getglobal(L, "input");
    if (!lua_istable(L, -1)) {
      lua_pop(L, 1);
      log("Lua input must be a table");
      return false;
    }
    auto number = [&](const char *k, float n) {
      lua_pushnumber(L, n);
      lua_setfield(L, -2, k);
    };
    auto flag = [&](const char *k, bool v) {
      lua_pushboolean(L, v);
      lua_setfield(L, -2, k);
    };
    number("x", input.move.x);
    number("y", input.move.y);
    number("look_x", input.look.x);
    number("look_y", input.look.y);
    flag("jump", input.jump);
    flag("sprint", input.sprint);
    flag("fire", input.fire);
    lua_pop(L, 1);
    if (std::string_view(name) == "update")
      name = "__update";
    else if (std::string_view(name) == "fixed_update")
      name = "__fixed";
    lua_getglobal(L, name);
    if (lua_isnil(L, -1)) {
      lua_pop(L, 1);
      return true;
    }
    lua_pushnumber(L, dt);
    lua_sethook(L, limit, LUA_MASKCOUNT, 250000);
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
      error(L);
      return false;
    }
    return true;
  }
  void refresh() {
    if (!alive())
      return;
    auto path = script().path;
    if (path.empty())
      return;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
      if (!missing)
        log("Missing Lua: " + utf(path));
      missing = true;
      return;
    }
    std::string text((std::istreambuf_iterator<char>(file)), {});
    if (!missing && text == lastText && (!text.empty() || vm))
      return;
    missing = false;
    lastText = text;
    if (text.starts_with("\xEF\xBB\xBF"))
      text.erase(0, 3);
    if (text.empty())
      return;
    VM candidate(luaL_newstate(), lua_close);
    auto L = candidate.get();
    if (!L)
      throw std::bad_alloc();
    bind(L);
    auto old = exportObject(ctx.scene.entities, ctx.id);
    auto prev = body();
    lua_sethook(L, limit, LUA_MASKCOUNT, 250000);
    if (luaL_loadbufferx(L, text.data(), text.size(),
                         utf(path.filename()).c_str(), "t") != LUA_OK ||
        lua_pcall(L, 0, 0, 0) != LUA_OK) {
      error(L);
      restore(old, prev);
      return;
    }
    if (!call(L, vm ? "on_reload" : "start", 0)) {
      restore(old, prev);
      return;
    }
    if (vm)
      log("Reload: " + utf(path.filename()));
    vm = std::move(candidate);
    disabled = false;
  }
  void restore(const Object &o, const Motion &prev) {
    auto &reg = ctx.scene.entities;
    if (!reg.valid(ctx.id))
      return;
    reg.emplace_or_replace<Identity>(ctx.id,
                                     Identity{o.name, o.tag, o.guid, o.enabled});
    reg.emplace_or_replace<Transform>(
        ctx.id, Transform{o.pos, o.angles, o.scale, o.spin});
    if (o.light)
      reg.emplace_or_replace<Light>(ctx.id, Light{o.color, o.power, o.radius});
    else
      reg.remove<Light>(ctx.id);
    if (o.body != Body::None)
      reg.emplace_or_replace<PhysicsBody>(
          ctx.id, PhysicsBody{o.body, o.size, o.offset, o.mass, o.trigger});
    else
      reg.remove<PhysicsBody>(ctx.id);
    reg.emplace_or_replace<Motion>(ctx.id, prev);
  }
  void tick(const char *name, float dt, const Actions &a) {
    if (!alive() || !identity().enabled)
      return;
    input = a;
    if (vm && !disabled && !call(vm.get(), name, dt))
      disabled = true;
  }
};
} // namespace
struct Scripts::Impl {
  Logger log;
  Scene &scene;
  Physics &physics;
  fs::path storage;
  bool hotReload = true;
  std::unordered_map<entt::entity, std::unique_ptr<Behaviour>> list;
  float timer = 0;
  void attach() {
    auto &reg = scene.entities;
    for (auto e : reg.view<Identity, Transform, Script>()) {
      if (reg.all_of<PendingDestroy>(e) || list.contains(e))
        continue;
      if (reg.get<Script>(e).path.empty())
        continue;
      auto [it, ok] = list.emplace(
          e, std::make_unique<Behaviour>(ScriptContext{scene, physics, e, storage},
                                         log));
      if (ok && reg.get<Identity>(e).enabled)
        it->second->refresh();
    }
  }
};
Scripts::Scripts(Scene &scene, Logger log, Physics &physics, fs::path path,
                 bool hotReload)
    : p(std::make_unique<Impl>(std::move(log), scene, physics,
                               std::move(path), hotReload)) {
  p->attach();
}
Scripts::~Scripts() = default;
void Scripts::detach(entt::entity e) { p->list.erase(e); }
void Scripts::update(float dt, const Actions &a) {
  p->attach();
  bool reload = false;
  if (p->hotReload) {
    p->timer += dt;
    reload = p->timer >= .25f;
    if (reload)
      p->timer = 0;
  }
  std::vector<entt::entity> keys;
  keys.reserve(p->list.size());
  for (auto &[e, _] : p->list)
    keys.push_back(e);
  for (auto e : keys) {
    auto it = p->list.find(e);
    if (it == p->list.end())
      continue;
    auto &b = it->second;
    if (!b->alive() || !b->identity().enabled)
      continue;
    if (reload || (!b->vm && !b->missing && b->lastText.empty()))
      b->refresh();
    b->tick("update", dt, a);
  }
}
void Scripts::fixed(float dt, const Actions &a) {
  std::vector<entt::entity> keys;
  keys.reserve(p->list.size());
  for (auto &[e, _] : p->list)
    keys.push_back(e);
  for (auto e : keys) {
    auto it = p->list.find(e);
    if (it == p->list.end())
      continue;
    it->second->tick("fixed_update", dt, a);
  }
}
} // namespace fr
