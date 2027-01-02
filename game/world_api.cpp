#include "internal.hpp"
#include "save_store.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}
namespace fr {
namespace {
ScriptContext &context(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}
lua_Integer toLuaEntity(entt::entity e) {
  return static_cast<lua_Integer>(entt::to_integral(e));
}
entt::entity entityArg(lua_State *L, int arg = 1) {
  auto &c = context(L);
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
float number(lua_State *L, int i) {
  float v = float(luaL_checknumber(L, i));
  if (!std::isfinite(v))
    luaL_error(L, "Expected finite number");
  return v;
}
double dnumber(lua_State *L, int i) {
  double v = luaL_checknumber(L, i);
  if (!std::isfinite(v))
    luaL_error(L, "Expected finite number");
  return v;
}
glm::dvec3 dvector3(lua_State *L, int i) {
  return {dnumber(L, i), dnumber(L, i + 1), dnumber(L, i + 2)};
}
glm::vec3 vector3(lua_State *L, int i) {
  return {number(L, i), number(L, i + 1), number(L, i + 2)};
}
int push(lua_State *L, glm::dvec3 v) {
  lua_pushnumber(L, v.x);
  lua_pushnumber(L, v.y);
  lua_pushnumber(L, v.z);
  return 3;
}
int push(lua_State *L, glm::vec3 v) {
  lua_pushnumber(L, v.x);
  lua_pushnumber(L, v.y);
  lua_pushnumber(L, v.z);
  return 3;
}
int buildNavMesh(lua_State *L) {
  lua_pushboolean(
      L, context(L).physics.buildNavMesh(
             float(luaL_optnumber(L, 1, .35)), float(luaL_optnumber(L, 2, 1.8)),
             float(luaL_optnumber(L, 3, .4)), float(luaL_optnumber(L, 4, 45)),
             float(luaL_optnumber(L, 5, .2)),
             int(luaL_optinteger(L, 6, 48))));
  return 1;
}
int findPath(lua_State *L) {
  auto path = context(L).physics.findPath(dvector3(L, 1), dvector3(L, 4));
  lua_createtable(L, int(path.size()), 0);
  int i = 0;
  for (auto v : path) {
    lua_createtable(L, 3, 0);
    for (int j = 0; j < 3; ++j) {
      lua_pushnumber(L, v[j]);
      lua_rawseti(L, -2, j + 1);
    }
    lua_rawseti(L, -2, ++i);
  }
  return 1;
}
int ragdoll(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L);
  lua_pushboolean(
      L, c.physics.setRagdoll(c.scene.entities, e,
                              lua_isnoneornil(L, 2) || lua_toboolean(L, 2)));
  return 1;
}
int worldRequest(lua_State *L, bool loading) {
  auto &shared = context(L).shared;
  auto &control = shared.worldControl;
  const char *slot = luaL_checkstring(L, 1);
  bool ok =
      !shared.storage.empty() && isValidSlotKey(slot) && control.slot.empty();
  if (ok) {
    control.slot = slot;
    control.loading = loading;
    control.result = "pending";
  }
  lua_pushboolean(L, ok);
  return 1;
}
int saveWorld(lua_State *L) { return worldRequest(L, false); }
int loadWorld(lua_State *L) { return worldRequest(L, true); }
int saveStatus(lua_State *L) {
  lua_pushstring(L, context(L).shared.worldControl.result.c_str());
  return 1;
}
int addChunk(lua_State *L) {
  auto path = luaL_checkstring(L, 1);
  double x = dnumber(L, 2), z = dnumber(L, 3), radius = dnumber(L, 4);
  double outer = lua_isnoneornil(L, 5) ? radius * 1.25 : dnumber(L, 5);
  lua_pushboolean(
      L, context(L).shared.worldControl.add({path, x, z, radius, outer}));
  return 1;
}
int removeChunk(lua_State *L) {
  lua_pushboolean(
      L, context(L).shared.worldControl.remove(luaL_checkstring(L, 1)));
  return 1;
}
int chunkStatus(lua_State *L) {
  const char *names[] = {"unloaded", "loading", "loaded", "failed"};
  auto status = context(L).shared.worldControl.status(luaL_checkstring(L, 1));
  lua_pushstring(L, names[int(status)]);
  return 1;
}
int streamFocus(lua_State *L) {
  auto &focus = context(L).shared.worldControl.focus;
  if (lua_isnoneornil(L, 1))
    focus.reset();
  else
    focus = glm::dvec3(dnumber(L, 1), 0, dnumber(L, 2));
  return 0;
}
int spawn(lua_State *L) {
  auto &c = context(L);
  auto &reg = c.scene.entities;
  auto name = luaL_checkstring(L, 1);
  if (reg.view<Identity>().size() >= 32768)
    return luaL_error(L, "Runtime object limit");
  bool clone = !lua_isnoneornil(L, 2);
  entt::entity e = entt::null;
  if (clone) {
    auto src = entityArg(L, 2);
    Object o = exportObject(reg, src);
    o.guid = newGuid();
    if (!lua_toboolean(L, 3))
      o.script.clear();
    if (o.body == Body::Character)
      o.follow = 4.f; // Cloned character spawns as independent NPC controller.
    o.name = name;
    o.enabled = true;
    const auto *member = reg.try_get<WorldMember>(src);
    const auto prefab = member && !member->prefab.empty()
                            ? member->prefab
                            : reg.get<Identity>(src).guid;
    const auto scope = member ? member->scope : std::string{};
    e = spawnObject(reg, o);
    reg.emplace<WorldMember>(e, scope, prefab);
  } else {
    Object o;
    o.name = name;
    o.enabled = true;
    e = spawnObject(reg, o);
  }
  if (!clone)
    if (auto *owner = reg.try_get<WorldMember>(c.id))
      reg.emplace<WorldMember>(e, owner->scope, std::string{});
  ensureMotion(reg, e).rebuild = true;
  if (c.shared.onEntitySpawned)
    c.shared.onEntitySpawned(e);
  lua_pushinteger(L, toLuaEntity(e));
  return 1;
}
int activePlayer(lua_State *L) {
  auto &c = context(L);
  auto e = c.shared.activePlayer;
  if (e == entt::null || !c.scene.entities.valid(e) ||
      c.scene.entities.all_of<PendingDestroy>(e))
    return 0;
  lua_pushinteger(L, toLuaEntity(e));
  return 1;
}
int setActivePlayer(lua_State *L) {
  auto &c = context(L);
  if (lua_isnoneornil(L, 1)) {
    c.shared.activePlayer = entt::null;
    c.shared.playerChanged = true;
    return 0;
  }
  auto e = entityArg(L, 1);
  if (!c.scene.entities.all_of<Character>(e))
    return luaL_error(L, "Target entity must have Character Controller");
  c.shared.activePlayer = e;
  c.shared.playerChanged = true;
  return 0;
}
int findByGuid(lua_State *L) {
  auto &reg = context(L).scene.entities;
  std::string_view guid = luaL_checkstring(L, 1);
  for (auto e : reg.view<Identity>(entt::exclude<PendingDestroy>)) {
    if (reg.get<Identity>(e).guid == guid) {
      lua_pushinteger(L, toLuaEntity(e));
      return 1;
    }
  }
  return 0;
}
int find(lua_State *L) {
  auto &c = context(L);
  auto &reg = c.scene.entities;
  std::string_view key = luaL_checkstring(L, 1);
  bool tags = lua_toboolean(L, 2);
  lua_newtable(L);
  int n = 0;
  auto view = reg.view<Identity>();
  for (auto e : view) {
    if (reg.all_of<PendingDestroy>(e))
      continue;
    auto &id = view.get<Identity>(e);
    if ((tags ? id.tag : id.name) == key) {
      lua_pushinteger(L, toLuaEntity(e));
      lua_rawseti(L, -2, ++n);
    }
  }
  return 1;
}
int get(lua_State *L) {
  auto &c = context(L);
  auto &reg = c.scene.entities;
  auto e = entityArg(L);
  auto &id = reg.get<Identity>(e);
  auto &tr = reg.get<Transform>(e);
  auto *light = reg.try_get<Light>(e);
  auto *pb = reg.try_get<PhysicsBody>(e);
  auto *m = reg.try_get<Motion>(e);
  std::string_view k = luaL_checkstring(L, 2);
  if (k == "position")
    return push(L, tr.position);
  if (k == "rotation")
    return push(L, tr.angles);
  if (k == "velocity")
    return push(L, m ? m->velocity : glm::vec3{});
  if (k == "size")
    return push(L, pb ? pb->size : glm::vec3{1});
  if (k == "color")
    return push(L, light ? light->color : glm::vec3{1, .85f, .66f});
  if (k == "offset")
    return push(L, pb ? pb->offset : glm::vec3{});
  if (k == "name")
    lua_pushstring(L, id.name.c_str());
  else if (k == "tag")
    lua_pushstring(L, id.tag.c_str());
  else if (k == "guid")
    lua_pushstring(L, id.guid.c_str());
  else if (k == "light")
    lua_pushboolean(L, light != nullptr);
  else if (k == "enabled")
    lua_pushboolean(L, id.enabled);
  else if (k == "collider")
    lua_pushstring(L, colliderToString(pb ? pb->collider : Collider::Box));
  else if (k == "trigger")
    lua_pushboolean(L, pb && pb->trigger);
  else if (k == "power")
    lua_pushnumber(L, light ? light->power : 10.f);
  else if (k == "scale") {
    lua_createtable(L, 3, 0);
    lua_pushnumber(L, tr.scale.x);
    lua_rawseti(L, -2, 1);
    lua_pushnumber(L, tr.scale.y);
    lua_rawseti(L, -2, 2);
    lua_pushnumber(L, tr.scale.z);
    lua_rawseti(L, -2, 3);
  }
  else if (k == "mass")
    lua_pushnumber(L, pb ? pb->mass : 1.f);
  else if (k == "spin")
    lua_pushnumber(L, tr.spin);
  else if (k == "body") {
    static const char *names[] = {"none", "static", "dynamic", "character"};
    lua_pushstring(L, names[int(pb ? pb->type : Body::None)]);
  } else
    return luaL_error(L, "Unknown component field");
  return 1;
}
int set(lua_State *L) {
  auto &c = context(L);
  auto &reg = c.scene.entities;
  auto e = entityArg(L);
  auto &id = reg.get<Identity>(e);
  auto &tr = reg.get<Transform>(e);
  auto &m = ensureMotion(reg, e);
  auto *pb = reg.try_get<PhysicsBody>(e);
  Body bodyType = pb ? pb->type : Body::None;
  std::string_view k = luaL_checkstring(L, 2);
  if (k == "name")
    id.name = luaL_checkstring(L, 3);
  else if (k == "tag")
    id.tag = luaL_checkstring(L, 3);
  else if (k == "position") {
    tr.position = dvector3(L, 3);
    m.teleport = true;
  } else if (k == "rotation") {
    tr.angles = vector3(L, 3);
    if (bodyType != Body::Character)
      m.teleport = true;
  } else if (k == "light") {
    if (lua_toboolean(L, 3))
      reg.get_or_emplace<Light>(e);
    else
      reg.remove<Light>(e);
  } else if (k == "color")
    reg.get_or_emplace<Light>(e).color = vector3(L, 3);
  else if (k == "power")
    reg.get_or_emplace<Light>(e).power = std::max(0.f, number(L, 3));
  else if (k == "spin")
    tr.spin = number(L, 3);
  else if (k == "velocity" && bodyType == Body::Dynamic) {
    m.velocity = vector3(L, 3);
    m.velocityChanged = true;
  } else {
    if (bodyType == Body::Character && k != "enabled")
      return luaL_error(L, "Controller shape is fixed during Play");
    if (k == "collider") {
      std::string_view kind = luaL_checkstring(L, 3);
      auto parsed = parseCollider(kind);
      if (!parsed)
        return luaL_error(L, "Invalid collider (expected box, mesh, heightfield, "
                             "sphere, capsule, cylinder, convex or compound)");
      if (bodyType != Body::Static && bodyType != Body::Dynamic)
        return luaL_error(L, "Collider requires a static or dynamic body");
      if (isStaticOnlyCollider(*parsed) && bodyType != Body::Static)
        return luaL_error(
            L, "Mesh and HeightField colliders require a static body");
      pb->collider = *parsed;
    } else if (k == "size")
      reg.get_or_emplace<PhysicsBody>(e).size =
          glm::max(vector3(L, 3), glm::vec3(kMinColliderDimension));
    else if (k == "offset")
      reg.get_or_emplace<PhysicsBody>(e).offset = vector3(L, 3);
    else if (k == "scale") {
      if (lua_istable(L, 3)) {
        tr.scale = glm::max(vector3(L, 3), glm::vec3(.02f));
      } else {
        float s = std::max(.02f, number(L, 3));
        tr.scale = glm::vec3(s);
      }
    }
    else if (k == "mass")
      reg.get_or_emplace<PhysicsBody>(e).mass = std::max(.01f, number(L, 3));
    else if (k == "trigger")
      reg.get_or_emplace<PhysicsBody>(e).trigger = lua_toboolean(L, 3);
    else if (k == "enabled")
      id.enabled = lua_toboolean(L, 3);
    else if (k == "body") {
      std::string_view type = luaL_checkstring(L, 3);
      if (type == "none")
        reg.remove<PhysicsBody>(e);
      else if (type == "static")
        reg.get_or_emplace<PhysicsBody>(e).type = Body::Static;
      else if (type == "dynamic")
        reg.get_or_emplace<PhysicsBody>(e).type = Body::Dynamic;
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
  auto &reg = c.scene.entities;
  auto e = entityArg(L);
  if (e == c.shared.activePlayer)
    return luaL_error(L, "Cannot remove active controller");
  reg.get<Identity>(e).enabled = false;
  reg.emplace_or_replace<PendingDestroy>(e);
  ensureMotion(reg, e).rebuild = true;
  return 0;
}
int raycast(lua_State *L) {
  auto &c = context(L);
  auto &reg = c.scene.entities;
  auto origin = dvector3(L, 1);
  auto delta = vector3(L, 4);
  if (glm::length(delta) < 1e-6f)
    return 0;
  auto [hit, f] = c.physics.ray(origin, delta, c.id);
  if (hit == entt::null || !reg.valid(hit) || reg.all_of<PendingDestroy>(hit))
    return 0;
  lua_pushinteger(L, toLuaEntity(hit));
  lua_pushnumber(L, glm::length(delta) * f);
  return 2 + push(L, origin + glm::dvec3(delta * f));
}
int send(lua_State *L) {
  auto &c = context(L);
  auto target = entityArg(L);
  auto &m = ensureMotion(c.scene.entities, target).mail;
  auto key = luaL_checkstring(L, 2);
  auto data = luaL_optstring(L, 3, "");
  if (m.size() >= 256)
    return luaL_error(L, "Mailbox full");
  m.push_back({c.id, key, data});
  return 0;
}
int receive(lua_State *L) {
  auto &c = context(L);
  auto &m = ensureMotion(c.scene.entities, c.id).mail;
  if (m.empty())
    return 0;
  auto &v = m.front();
  lua_pushinteger(L, toLuaEntity(v.from));
  lua_pushstring(L, v.topic.c_str());
  lua_pushstring(L, v.payload.c_str());
  m.pop_front();
  return 3;
}
int contacts(lua_State *L) {
  auto &c = context(L);
  lua_newtable(L);
  if (auto *m = c.scene.entities.try_get<Motion>(c.id)) {
    for (auto &[other, sensor] : m->contacts) {
      if (!c.scene.entities.valid(other) ||
          c.scene.entities.all_of<PendingDestroy>(other))
        continue;
      lua_pushboolean(L, sensor);
      lua_rawseti(L, -2, toLuaEntity(other));
    }
  }
  return 1;
}
int store(lua_State *L) {
  auto &c = context(L);
  std::string_view key = luaL_checkstring(L, 1);
  if (!isValidSlotKey(key) || c.storage.empty())
    return luaL_error(L, "Invalid save slot or no project");
  bool write = lua_gettop(L) > 1;
  if (write) {
    size_t n = 0;
    const char *data = luaL_checklstring(L, 2, &n);
    std::string error;
    const bool ok =
        writeSlot(c.storage, key, {data, n}, kDefaultMaxBackups, &error);
    if (!ok && c.shared.log && !error.empty())
      c.shared.log("world.slot: failed to write '" + std::string(key) +
                   "': " + error);
    lua_pushboolean(L, ok);
    return 1;
  }
  SlotReadResult res;
  const bool ok = readSlot(c.storage, key, kDefaultMaxBackups, &res);
  if (res.recovered && c.shared.log)
    c.shared.log("world.slot: recovered slot '" + std::string(key) +
                 "' from backup");
  if (!ok || !res.found) {
    if (res.corrupted && c.shared.log)
      c.shared.log("world.slot: slot '" + std::string(key) +
                   "' is corrupted and no valid backup exists");
    return 0;
  }
  lua_pushlstring(L, res.data.data(), res.data.size());
  return 1;
}
int storeInfo(lua_State *L) {
  auto &c = context(L);
  std::string_view key = luaL_checkstring(L, 1);
  if (!isValidSlotKey(key) || c.storage.empty()) {
    lua_pushnil(L);
    return 1;
  }
  const SlotInfo info = slotInfo(c.storage, key, kDefaultMaxBackups);
  lua_createtable(L, 0, 5);
  lua_pushboolean(L, info.exists);
  lua_setfield(L, -2, "exists");
  lua_pushinteger(L, static_cast<lua_Integer>(info.size));
  lua_setfield(L, -2, "size");
  lua_pushinteger(L, info.backups);
  lua_setfield(L, -2, "backups");
  lua_pushboolean(L, info.corrupted);
  lua_setfield(L, -2, "corrupted");
  lua_pushboolean(L, info.recovered);
  lua_setfield(L, -2, "recovered");
  return 1;
}
int storeDelete(lua_State *L) {
  auto &c = context(L);
  std::string_view key = luaL_checkstring(L, 1);
  lua_pushboolean(L, !c.storage.empty() && isValidSlotKey(key) &&
                         deleteSlot(c.storage, key, kDefaultMaxBackups));
  return 1;
}
int storeList(lua_State *L) {
  auto &c = context(L);
  auto slots = listSlots(c.storage);
  lua_createtable(L, static_cast<int>(slots.size()), 0);
  int i = 0;
  for (const auto &key : slots) {
    lua_pushlstring(L, key.data(), key.size());
    lua_rawseti(L, -2, ++i);
  }
  return 1;
}
int autosaveConfig(lua_State *L) {
  auto &sh = context(L).shared;
  if (!lua_isnoneornil(L, 1)) {
    double interval = luaL_checknumber(L, 1);
    if (!std::isfinite(interval))
      return luaL_error(L, "Expected finite number");
    sh.autosaveInterval = std::max(0.0, interval);
    sh.autosaveTimer = 0.0;
  }
  if (!lua_isnoneornil(L, 2)) {
    double rawMax = luaL_checknumber(L, 2);
    if (!std::isfinite(rawMax))
      return luaL_error(L, "Expected finite number");
    sh.autosaveMaxSlots =
        std::clamp(static_cast<int>(rawMax), kMinAutosaveSlots, kMaxAutosaveSlots);
  }
  lua_pushnumber(L, sh.autosaveInterval);
  lua_pushinteger(L, sh.autosaveMaxSlots);
  return 2;
}
int autosaveNow(lua_State *L) {
  auto &sh = context(L).shared;
  if (!sh.onTriggerAutosave)
    return 0;
  const std::string key = sh.onTriggerAutosave();
  if (key.empty())
    return 0;
  lua_pushlstring(L, key.data(), key.size());
  return 1;
}
int loadScene(lua_State *L) {
  auto &c = context(L);
  std::string_view raw = luaL_checkstring(L, 1);
  if (raw.empty())
    return luaL_error(L, "world.load_scene: empty path");
  c.shared.pendingSceneLoad = std::string(raw);
  return 0;
}
Animator &animator(lua_State *L) {
  auto &ctx = context(L);
  auto e = entityArg(L);
  return ctx.scene.entities.get_or_emplace<Animator>(e);
}
int playClip(lua_State *L) {
  auto name = luaL_checkstring(L, 2);
  bool loop = lua_isnoneornil(L, 3) || lua_toboolean(L, 3);
  float fade = lua_isnoneornil(L, 4) ? .15f : number(L, 4);
  animator(L).play(name, loop, fade);
  return 0;
}
int stopClip(lua_State *L) {
  float fade = lua_isnoneornil(L, 2) ? .15f : number(L, 2);
  animator(L).play({}, true, fade);
  return 0;
}
int pauseClip(lua_State *L) {
  animator(L).paused = lua_isnoneornil(L, 2) || lua_toboolean(L, 2);
  return 0;
}
int clipSpeed(lua_State *L) {
  float speed = number(L, 2);
  animator(L).speed = speed;
  return 0;
}
int morph(lua_State *L) {
  auto &a = animator(L);
  if (lua_type(L, 2) == LUA_TSTRING) {
    size_t len = 0;
    const char *raw = lua_tolstring(L, 2, &len);
    std::string name(raw, len);
    if (name.empty())
      return luaL_error(L, "Invalid morph name");
    if (lua_isnoneornil(L, 3))
      a.morphWeightsByName.erase(name);
    else
      a.morphWeightsByName[std::move(name)] = number(L, 3);
    return 0;
  }
  auto i = luaL_checkinteger(L, 2);
  if (i < 1 || i > 65536)
    return luaL_error(L, "Invalid morph index");
  if (lua_isnoneornil(L, 3))
    a.morphWeights.erase(unsigned(i - 1));
  else
    a.morphWeights[unsigned(i - 1)] = number(L, 3);
  return 0;
}
int morphs(lua_State *L) {
  auto &ctx = context(L);
  auto e = entityArg(L);
  lua_newtable(L);
  auto *eng = ctx.shared.engine;
  auto *asset = ctx.scene.entities.try_get<AssetRef>(e);
  if (!eng || !asset)
    return 1;
  std::unordered_set<std::string> seen;
  int outIdx = 0;
  for (auto mesh : asset->meshes) {
    auto m = eng->morph(mesh);
    if (!m)
      continue;
    for (const auto &name : m->names) {
      if (name.empty() || !seen.insert(name).second)
        continue;
      lua_pushlstring(L, name.data(), name.size());
      lua_rawseti(L, -2, ++outIdx);
    }
  }
  return 1;
}
int clearMorphs(lua_State *L) {
  auto &a = animator(L);
  a.morphWeights.clear();
  a.morphWeightsByName.clear();
  return 0;
}
int clipTime(lua_State *L) {
  auto &a = animator(L);
  if (!lua_isnoneornil(L, 2))
    a.seek(dnumber(L, 2));
  lua_pushnumber(L, a.current.time);
  return 1;
}
} // namespace
void bindWorld(lua_State *L, ScriptContext &ctx) {
  const luaL_Reg animation[] = {{"play", playClip},
                                {"stop", stopClip},
                                {"pause", pauseClip},
                                {"speed", clipSpeed},
                                {"morph", morph},
                                {"morphs", morphs},
                                {"clear_morphs", clearMorphs},
                                {"time", clipTime},
                                {nullptr, nullptr}};
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, animation, 1);
  lua_setglobal(L, "animation");
  luaL_Reg api[] = {{"spawn", spawn},
                    {"by_guid", findByGuid},
                    {"save_world", saveWorld},
                    {"load_world", loadWorld},
                    {"save_status", saveStatus},
                    {"register_chunk", addChunk},
                    {"unregister_chunk", removeChunk},
                    {"chunk_status", chunkStatus},
                    {"stream_focus", streamFocus},
                    {"build_navmesh", buildNavMesh},
                    {"find_path", findPath},
                    {"ragdoll", ragdoll},
                    {"destroy", destroy},
                    {"find_all", find},
                    {"get", get},
                    {"set", set},
                    {"raycast", raycast},
                    {"send", send},
                    {"_receive", receive},
                    {"_contacts", contacts},
                    {"slot", store},
                    {"slot_info", storeInfo},
                    {"slot_delete", storeDelete},
                    {"slot_list", storeList},
                    {"autosave", autosaveConfig},
                    {"autosave_now", autosaveNow},
                    {"load_scene", loadScene},
                    {"player", activePlayer},
                    {"set_player", setActivePlayer},
                    {nullptr, nullptr}};
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, api, 1);
  lua_pushinteger(L, toLuaEntity(ctx.id));
  lua_setfield(L, -2, "self");
  lua_setglobal(L, "world");
  lua_newtable(L);
  if (auto *sc = ctx.scene.entities.try_get<Script>(ctx.id)) {
    for (auto &[k, v] : sc->parameters) {
      lua_pushnumber(L, v);
      lua_setfield(L, -2, k.c_str());
    }
  }
  lua_setglobal(L, "params");
  constexpr auto bootstrap = R"LUA(
 local time, tasks, previous = 0, {}, {}
 function world.find(name) return world.find_all(name)[1] end
 function world.tagged(tag) return world.find_all(tag,true) end
 function world.follow_path(path, index, speed, tolerance)
   local x, _, z = entity.position()
   local _, yaw = entity.rotation()
   local angle = math.rad(yaw)
   index = index or 1
   while index <= #path do
     local point = path[index]
     local dx, dz = point[1]-x, point[3]-z
     local distance = math.sqrt(dx*dx+dz*dz)
     if distance > math.max(.01, tolerance or .12) then
       local scale = math.min(speed or 3, distance*60) / distance
       local c, s = math.cos(angle), math.sin(angle)
       entity.move_character((dx*c-dz*s)*scale, 0, -(dx*s+dz*c)*scale)
       return index, false
     end
     index = index+1
   end
   entity.move_character(0,0,0)
   return index, #path > 0
 end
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
