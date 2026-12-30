#include "internal.hpp"
#include <fstream>
#include <cmath>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
namespace fr {
namespace {
ScriptContext &context(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}
size_t index(lua_State *L, int arg = 1) {
  auto &c = context(L);
  auto id = size_t(luaL_checkinteger(L, arg) - 1);
  if (id >= c.items.size() || c.states[id].deleted)
    luaL_error(L, "Unknown object");
  return id;
}
float number(lua_State *L, int i) {
  float v = float(luaL_checknumber(L, i));
  if (!std::isfinite(v))
    luaL_error(L, "Expected finite number");
  return v;
}
glm::vec3 vector3(lua_State *L, int i) {
  return {number(L, i), number(L, i + 1), number(L, i + 2)};
}
int push(lua_State *L, glm::vec3 v) {
  lua_pushnumber(L, v.x);
  lua_pushnumber(L, v.y);
  lua_pushnumber(L, v.z);
  return 3;
}
int spawn(lua_State *L) {
  auto &c = context(L);
  auto name = luaL_checkstring(L, 1);
  if (c.items.size() >= 32768)
    return luaL_error(L, "Runtime object limit");
  bool clone = !lua_isnoneornil(L, 2);
  auto src = clone ? index(L, 2) : 0;
  if (clone && c.items[src].body == Body::Character)
    return luaL_error(L, "Cannot duplicate controller");
  Object o = clone ? c.items[src] : Object{};
  if (clone) {
    o.guid = newGuid();
    if (!lua_toboolean(L, 3))
      o.script.clear();
  }
  o.name = name;
  o.enabled = true;
  c.items.push_back(std::move(o));
  c.states.emplace_back().rebuild = true;
  lua_pushinteger(L, c.items.size());
  return 1;
}
int find(lua_State *L) {
  auto &c = context(L);
  std::string_view key = luaL_checkstring(L, 1);
  bool tags = lua_toboolean(L, 2);
  lua_newtable(L);
  int n = 0;
  for (size_t i = 0; i < c.items.size(); i++)
    if (!c.states[i].deleted &&
        (tags ? c.items[i].tag : c.items[i].name) == key) {
      lua_pushinteger(L, i + 1);
      lua_rawseti(L, -2, ++n);
    }
  return 1;
}
int get(lua_State *L) {
  auto &c = context(L);
  size_t i = index(L);
  auto &o = c.items[i];
  std::string_view k = luaL_checkstring(L, 2);
  if (k == "position")
    return push(L, o.pos);
  if (k == "rotation")
    return push(L, o.angles);
  if (k == "velocity")
    return push(L, c.states[i].velocity);
  if (k == "size")
    return push(L, o.size);
  if (k == "color")
    return push(L, o.color);
  if (k == "offset")
    return push(L, o.offset);
  if (k == "name")
    lua_pushstring(L, o.name.c_str());
  else if (k == "tag")
    lua_pushstring(L, o.tag.c_str());
  else if (k == "guid")
    lua_pushstring(L, o.guid.c_str());
  else if (k == "light")
    lua_pushboolean(L, o.light);
  else if (k == "enabled")
    lua_pushboolean(L, o.enabled);
  else if (k == "trigger")
    lua_pushboolean(L, o.trigger);
  else if (k == "power")
    lua_pushnumber(L, o.power);
  else if (k == "scale")
    lua_pushnumber(L, o.scale);
  else if (k == "mass")
    lua_pushnumber(L, o.mass);
  else if (k == "spin")
    lua_pushnumber(L, o.spin);
  else if (k == "body") {
    static const char *names[] = {"none", "static", "dynamic", "character"};
    lua_pushstring(L, names[int(o.body)]);
  } else
    return luaL_error(L, "Unknown component field");
  return 1;
}
int set(lua_State *L) {
  auto &c = context(L);
  size_t i = index(L);
  auto &o = c.items[i];
  auto &m = c.states[i];
  std::string_view k = luaL_checkstring(L, 2);
  if (k == "name")
    o.name = luaL_checkstring(L, 3);
  else if (k == "tag")
    o.tag = luaL_checkstring(L, 3);
  else if (k == "position") {
    o.pos = vector3(L, 3);
    m.teleport = true;
  } else if (k == "rotation") {
    o.angles = vector3(L, 3);
    m.teleport = true;
  } else if (k == "light")
    o.light = lua_toboolean(L, 3);
  else if (k == "color")
    o.color = vector3(L, 3);
  else if (k == "power")
    o.power = std::max(0.f, number(L, 3));
  else if (k == "spin")
    o.spin = number(L, 3);
  else if (k == "velocity" && o.body == Body::Dynamic) {
    m.velocity = vector3(L, 3);
    m.velocityChanged = true;
  } else {
    if (o.body == Body::Character)
      return luaL_error(L, "Controller shape is fixed during Play");
    if (k == "size")
      o.size = glm::max(vector3(L, 3), glm::vec3(.02f));
    else if (k == "offset")
      o.offset = vector3(L, 3);
    else if (k == "scale")
      o.scale = std::max(.02f, number(L, 3));
    else if (k == "mass")
      o.mass = std::max(.01f, number(L, 3));
    else if (k == "trigger")
      o.trigger = lua_toboolean(L, 3);
    else if (k == "enabled")
      o.enabled = lua_toboolean(L, 3);
    else if (k == "body") {
      std::string_view type = luaL_checkstring(L, 3);
      if (type == "none")
        o.body = Body::None;
      else if (type == "static")
        o.body = Body::Static;
      else if (type == "dynamic")
        o.body = Body::Dynamic;
      else
        return luaL_error(L, "Invalid body type");
    } else
      return luaL_error(L, "Unknown or read-only field");
    m.rebuild = true;
  }
  return 0;
}
int destroy(lua_State *L) {
  auto &c = context(L);
  auto i = index(L);
  if (c.items[i].body == Body::Character)
    return luaL_error(L, "Cannot remove active controller");
  c.items[i].enabled = false;
  c.states[i].deleted = c.states[i].rebuild = true;
  return 0;
}
int raycast(lua_State *L) {
  auto &c = context(L);
  auto origin = vector3(L, 1), delta = vector3(L, 4);
  if (glm::length(delta) < 1e-6f)
    return 0;
  auto [id, f] = c.physics.ray(origin, delta, c.id);
  if (id < 0 || c.states[id].deleted)
    return 0;
  lua_pushinteger(L, id + 1);
  lua_pushnumber(L, glm::length(delta) * f);
  return 2 + push(L, origin + delta * f);
}
int send(lua_State *L) {
  auto &c = context(L);
  auto &m = c.states[index(L)].mail;
  auto key = luaL_checkstring(L, 2);
  auto data = luaL_optstring(L, 3, "");
  if (m.size() >= 256)
    return luaL_error(L, "Mailbox full");
  m.push_back({c.id, key, data});
  return 0;
}
int receive(lua_State *L) {
  auto &c = context(L);
  auto &m = c.states[c.id].mail;
  if (m.empty())
    return 0;
  auto &v = m.front();
  lua_pushinteger(L, v.from + 1);
  lua_pushstring(L, v.topic.c_str());
  lua_pushstring(L, v.payload.c_str());
  m.pop_front();
  return 3;
}
int contacts(lua_State *L) {
  auto &c = context(L);
  lua_newtable(L);
  for (auto &[other, sensor] : c.states[c.id].contacts) {
    lua_pushboolean(L, sensor);
    lua_rawseti(L, -2, other + 1);
  }
  return 1;
}
int store(lua_State *L) {
  auto &c = context(L);
  std::string_view key = luaL_checkstring(L, 1);
  if (key.empty() || key.size() > 64 ||
      key.find_first_not_of(
          "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") !=
          key.npos ||
      c.storage.empty())
    return luaL_error(L, "Invalid save slot or no project");
  bool write = lua_gettop(L) > 1;
  size_t n = 0;
  auto data = write ? luaL_checklstring(L, 2, &n) : nullptr;
  try {
    auto file = c.storage / ("slot-" + std::string(key) + ".sav");
    if (write) {
      fs::create_directories(c.storage);
      std::ofstream out(file, std::ios::binary);
      out.write(data, n);
      out.close();
      lua_pushboolean(L, bool(out));
    } else {
      std::ifstream in(file, std::ios::binary);
      if (!in)
        return 0;
      std::string value((std::istreambuf_iterator<char>(in)), {});
      lua_pushlstring(L, value.data(), value.size());
    }
    return 1;
  } catch (...) {
    lua_pushnil(L);
    return 1;
  }
}
} // namespace
void bindWorld(lua_State *L, ScriptContext &ctx) {
  luaL_Reg api[] = {
      {"spawn", spawn}, {"destroy", destroy},  {"find_all", find},
      {"get", get},     {"set", set},          {"raycast", raycast},
      {"send", send},   {"_receive", receive}, {"_contacts", contacts},
      {"slot", store},  {nullptr, nullptr}};
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, api, 1);
  lua_pushinteger(L, ctx.id + 1);
  lua_setfield(L, -2, "self");
  lua_setglobal(L, "world");
  lua_newtable(L);
  for (auto &[k, v] : ctx.items[ctx.id].parameters) {
    lua_pushnumber(L, v);
    lua_setfield(L, -2, k.c_str());
  }
  lua_setglobal(L, "params");
  constexpr auto bootstrap = R"LUA(
 local time, tasks, previous = 0, {}, {}
 function world.find(name) return world.find_all(name)[1] end
 function world.tagged(tag) return world.find_all(tag,true) end
 function world.run(fn)
   local co=coroutine.create(fn)
   tasks[co]=time
   return co
 end
 function world.after(t,fn) local co=world.run(fn) tasks[co]=time+t return co end
 function world.cancel(co) tasks[co]=nil end
 function world.wait(t) coroutine.yield(t or 0) end
 function __update(dt)
   time=time+dt
   for i=1,256 do
     local from,key,value=world._receive()
     if not from then break end
     if on_message then on_message(from,key,value) end
   end
   local ready={}
   for co,at in pairs(tasks) do if at<=time then ready[#ready+1]=co end end
   for _,co in ipairs(ready) do
     if tasks[co] then
       local ok,delay=coroutine.resume(co)
       if not ok then error(delay) end
       if coroutine.status(co)=='dead' then tasks[co]=nil
       elseif tasks[co] then tasks[co]=time+(delay or 0) end
     end
   end
   if update then update(dt) end
 end
 local function event(id,trigger,phase)
   local cb=_G[(trigger and "on_trigger_" or "on_collision_")..phase]
   if cb then cb(id) end
 end
 function __fixed(dt)
   local now=world._contacts()
   for id,t in pairs(previous) do if now[id]~=t then event(id,t,"exit") end end
   for id,t in pairs(now) do event(id,t,previous[id]==t and "stay" or "enter") end
   previous=now
   if fixed_update then fixed_update(dt) end
 end
 )LUA";
  if (luaL_dostring(L, bootstrap) != LUA_OK)
    throw std::runtime_error(lua_tostring(L, -1));
}
} // namespace fr
