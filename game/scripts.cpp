#include "internal.hpp"
#include <cmath>
#include <fstream>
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
  Object &object() { return ctx.items[ctx.id]; }
  Motion &body() { return ctx.states[ctx.id]; }
  Logger &log;
  Actions input{};
  VM vm{nullptr, lua_close};
  std::string lastText;
  bool disabled = false, missing = false;
  Behaviour(ScriptContext c, Logger &l) : ctx(std::move(c)), log(l) {}
  static Behaviour &get(lua_State *L) {
    return **static_cast<Behaviour **>(lua_getextraspace(L));
  }
  static int push(lua_State *L, glm::vec3 v) {
    lua_pushnumber(L, v.x);
    lua_pushnumber(L, v.y);
    lua_pushnumber(L, v.z);
    return 3;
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
        {"position", [](lua_State *L) { return push(L, get(L).object().pos); }},
        {"rotation",
         [](lua_State *L) { return push(L, get(L).object().angles); }},
        {"set_position",
         [](lua_State *L) {
           auto &b = get(L);
           b.object().pos = read(L);
           b.body().teleport = true;
           return 0;
         }},
        {"set_rotation",
         [](lua_State *L) {
           auto &b = get(L);
           b.object().angles = read(L);
           b.body().teleport = true;
           return 0;
         }},
        {"velocity",
         [](lua_State *L) { return push(L, get(L).body().velocity); }},
        {"set_velocity",
         [](lua_State *L) {
           auto &b = get(L);
           if (b.object().body != Body::Dynamic)
             return luaL_error(L, "Dynamic body required");
           b.body().velocity = read(L);
           b.body().velocityChanged = true;
           return 0;
         }},
        {"impulse",
         [](lua_State *L) {
           auto &b = get(L);
           if (b.object().body != Body::Dynamic)
             return luaL_error(L, "Dynamic body required");
           b.body().impulse += read(L);
           return 0;
         }},
        {"move_character",
         [](lua_State *L) {
           auto &b = get(L);
           if (b.object().body != Body::Character)
             return luaL_error(L, "Character required");
           b.body().drive = read(L);
           b.body().scriptedMove = true;
           return 0;
         }},
        {"look_delta",
         [](lua_State *L) {
           auto &b = get(L);
           if (b.object().body != Body::Character)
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
    log(object().name + ": " + (text ? text : "Lua error"));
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
    std::ifstream file(object().script, std::ios::binary);
    if (!file) {
      if (!missing)
        log("Missing Lua: " + utf(object().script));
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
    auto old = object();
    auto prev = body();
    lua_sethook(L, limit, LUA_MASKCOUNT, 250000);
    if (luaL_loadbufferx(L, text.data(), text.size(),
                         utf(object().script.filename()).c_str(),
                         "t") != LUA_OK ||
        lua_pcall(L, 0, 0, 0) != LUA_OK) {
      error(L);
      object() = std::move(old);
      body() = prev;
      return;
    }
    if (!call(L, vm ? "on_reload" : "start", 0)) {
      object() = std::move(old);
      body() = prev;
      return;
    }
    if (vm)
      log("Reload: " + utf(object().script.filename()));
    vm = std::move(candidate);
    disabled = false;
  }
  void tick(const char *name, float dt, const Actions &a) {
    if (!object().enabled)
      return;
    input = a;
    if (vm && !disabled && !call(vm.get(), name, dt))
      disabled = true;
  }
};
} // namespace
struct Scripts::Impl {
  Logger log;
  std::vector<Object> &items;
  std::vector<Motion> &states;
  Physics &physics;
  fs::path storage;
  std::vector<std::unique_ptr<Behaviour>> list;
  float timer = 0;
  size_t scanned = 0;
  void attach() {
    auto count = items.size();
    while (scanned < count) {
      size_t i = scanned++;
      if (!items[i].script.empty() && !states[i].deleted) {
        auto &b = list.emplace_back(std::make_unique<Behaviour>(
            ScriptContext{items, states, physics, i, storage}, log));
        if (items[i].enabled)
          b->refresh();
      }
    }
  }
};
Scripts::Scripts(std::vector<Object> &items, std::vector<Motion> &states,
                 Logger log, Physics &physics, fs::path path)
    : p(std::make_unique<Impl>(std::move(log), items, states, physics,
                               std::move(path))) {
  p->attach();
}
Scripts::~Scripts() = default;
void Scripts::update(float dt, const Actions &a) {
  p->attach();
  p->timer += dt;
  bool reload = p->timer >= .25f;
  if (reload)
    p->timer = 0;
  for (auto &b : p->list) {
    if (!b->object().enabled)
      continue;
    if (reload || (!b->vm && !b->missing && b->lastText.empty()))
      b->refresh();
    b->tick("update", dt, a);
  }
}
void Scripts::fixed(float dt, const Actions &a) {
  for (auto &b : p->list)
    b->tick("fixed_update", dt, a);
}
} // namespace fr
