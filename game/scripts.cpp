#include "internal.hpp"
#include "rider.hpp"
#include <algorithm>
#include <chrono>
#include <charconv>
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
struct PendingState {
  ReflectMap values;
};

// Keep the root table alive for scripts capturing 'local s = state'.
void fillState(lua_State *L, const ReflectMap &values, int depth = 0) {
  if (depth > 16 || !lua_checkstack(L, 5))
    return;
  for (const auto &[key, val] : values) {
    if (key.starts_with("#")) {
      lua_Integer n = 0;
      if (std::from_chars(key.data() + 1, key.data() + key.size(), n).ec !=
          std::errc{})
        continue;
      lua_pushinteger(L, n);
    } else {
      auto name = std::string_view(key);
      if (name.starts_with("$"))
        name.remove_prefix(1);
      lua_pushlstring(L, name.data(), name.size());
    }
    if (auto *b = std::get_if<bool>(&val.data))
      lua_pushboolean(L, *b);
    else if (auto *i = std::get_if<int64_t>(&val.data))
      lua_pushinteger(L, *i);
    else if (auto *d = std::get_if<double>(&val.data))
      lua_pushnumber(L, *d);
    else if (auto *s = std::get_if<std::string>(&val.data))
      lua_pushlstring(L, s->data(), s->size());
    else if (auto *m = std::get_if<ReflectMap>(&val.data)) {
      lua_newtable(L);
      fillState(L, *m, depth + 1);
    } else
      lua_pushnil(L);
    lua_rawset(L, -3);
  }
}
void replaceState(lua_State *L, const ReflectMap &values) {
  lua_getglobal(L, "state");
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_setglobal(L, "state");
  }
  lua_pushnil(L);
  while (lua_next(L, -2)) {
    lua_pop(L, 1);
    lua_pushvalue(L, -1);
    lua_pushnil(L);
    lua_rawset(L, -4);
  }
  fillState(L, values);
  lua_pop(L, 1);
}
using VM = std::unique_ptr<lua_State, decltype(&lua_close)>;
struct CachedModule {
  std::string text;
  fs::file_time_type mtime{};
  uintmax_t size = 0;
  uint64_t version = 1;
};
using ModuleCache = std::unordered_map<std::string, CachedModule>;

fs::path findModule(const fs::path &root, const fs::path &baseDir,
                    std::string_view name) {
  if (name.empty() || name.find('\0') != std::string_view::npos)
    return {};
  std::error_code ec;
  fs::path allowed = root.empty() ? baseDir : root;
  if (allowed.empty())
    return {};
  allowed = fs::weakly_canonical(allowed, ec);
  if (ec)
    return {};
  std::string raw(name);
  std::vector<std::string> candidates;
  candidates.push_back(raw);
  if (!raw.ends_with(".lua")) {
    candidates.push_back(raw + ".lua");
    candidates.push_back(raw + "/init.lua");
  }
  if (raw.find('/') == std::string::npos &&
      raw.find('\\') == std::string::npos &&
      raw.find('.') != std::string::npos && !raw.ends_with(".lua")) {
    std::string dotted = raw;
    std::replace(dotted.begin(), dotted.end(), '.', '/');
    candidates.push_back(dotted + ".lua");
    candidates.push_back(dotted + "/init.lua");
  }
  std::vector<fs::path> bases;
  if (!baseDir.empty())
    bases.push_back(baseDir);
  if (!root.empty()) {
    bases.push_back(root / "Assets" / "Scripts");
    bases.push_back(root / "Data" / "Assets" / "Scripts");
    bases.push_back(root);
    bases.push_back(root / "Data");
    bases.push_back(root / "Assets");
  }
  auto inside = [&](const fs::path &base, std::string_view cand) -> fs::path {
    fs::path relPath = fs::u8path(std::string(cand));
    if (relPath.is_absolute() || relPath.has_root_name() ||
        relPath.has_root_directory())
      return {};
    std::error_code e2;
    auto canon = fs::weakly_canonical(base / relPath, e2);
    if (e2 || !fs::is_regular_file(canon, e2))
      return {};
    auto r = fs::relative(canon, allowed, e2);
    if (e2 || r.empty() || r.is_absolute() || *r.begin() == "..")
      return {};
    return canon;
  };
  for (const auto &b : bases)
    for (const auto &c : candidates)
      if (auto p = inside(b, c); !p.empty())
        return p;
  return {};
}

// Lua 5.4 resolves C globals and the default _ENV for loaded chunks via
// LUA_RIDX_GLOBALS. Keep each script's globals and private registry tables
// together. Only the game thread enters the VM, including event callbacks.
struct ScriptEnvironment {
  lua_State *L;
  int ref = LUA_NOREF;
  explicit ScriptEnvironment(lua_State *state) : L(state) {}
  ScriptEnvironment(const ScriptEnvironment &) = delete;
  ~ScriptEnvironment() {
    if (*this) luaL_unref(L, LUA_REGISTRYINDEX, ref);
  }
  explicit operator bool() const { return ref != LUA_NOREF; }
  static constexpr const char *keys[] = {
    LUA_LOADED_TABLE, LUA_PRELOAD_TABLE, "_FR_LOADED", "_FR_UI_CALLBACKS", "_FR_STD_REQUIRE"
  };
  void create() {
    lua_newtable(L);
    for (int i = 0; i <= int(std::size(keys)); ++i) {
      lua_newtable(L);
      lua_rawseti(L, -2, i);
    }
    ref = luaL_ref(L, LUA_REGISTRYINDEX);
  }
  void globals() const {
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    lua_rawgeti(L, -1, 0);
    lua_remove(L, -2);
  }
  lua_State *activate(void *owner) const {
    *static_cast<void **>(lua_getextraspace(L)) = owner;
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    lua_rawgeti(L, -1, 0);
    lua_rawseti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
    int i = 1;
    for (auto key : keys) {
      lua_rawgeti(L, -1, i++);
      lua_setfield(L, LUA_REGISTRYINDEX, key);
    }
    lua_pop(L, 1);
    return L;
  }
};
// Inspect each source once per polling interval, even if a crowd shares it.
struct ScriptSources {
  struct File {
    fs::file_time_type stamp{};
    uintmax_t size = 0;
    uint64_t checked = 0;
    std::shared_ptr<const std::string> text;
  };
  uint64_t generation = 1;
  std::unordered_map<fs::path, File> files;

  std::shared_ptr<const std::string> read(const fs::path &path, bool force) {
    auto &file = files[path];
    if (file.checked == generation) return file.text;
    file.checked = generation;
    std::error_code ec;
    auto stamp = fs::last_write_time(path, ec);
    auto size = fs::file_size(path, ec);
    if (!force && !ec && file.text && file.stamp == stamp && file.size == size)
      return file.text;
    std::ifstream input(path, std::ios::binary);
    if (!input) {
      file.text.reset();
      return {};
    }
    std::string text((std::istreambuf_iterator<char>(input)), {});
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    if (!file.text || text != *file.text)
      file.text = std::make_shared<const std::string>(std::move(text));
    file.stamp = stamp;
    file.size = size;
    return file.text;
  }
};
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
  ModuleCache &modules;
  Actions input{};
  ScriptEnvironment vm;
  ScriptSources &sources;
  std::shared_ptr<const std::string> lastText;
  std::vector<fs::path> dirStack;
  std::unordered_map<std::string, uint64_t> usedModules;
  std::set<std::string> loadingModules;
  bool disabled = false, missing = false;
  Behaviour(ScriptContext c, Logger &l, ModuleCache &m, lua_State *L, ScriptSources &files)
      : ctx(std::move(c)), log(l), modules(m), vm(L), sources(files) {}
  static Behaviour &get(lua_State *L) {
    return *static_cast<Behaviour *>(*static_cast<void **>(lua_getextraspace(L)));
  }
  static int requireModule(lua_State *L) {
    auto &b = get(L);
    std::string_view name = luaL_checkstring(L, 1);
    fs::path base = !b.dirStack.empty()
                        ? b.dirStack.back()
                        : (b.alive() && !b.script().path.empty()
                               ? b.script().path.parent_path()
                               : b.ctx.shared.projectRoot);
    fs::path root = b.ctx.shared.projectRoot;
    if (root.empty() && b.alive() && !b.script().path.empty())
      root = b.script().path.parent_path();
    auto resolved = findModule(root, base, name);
    if (resolved.empty()) {
      if (b.ctx.shared.allowUnsafeLua) {
        lua_getfield(L, LUA_REGISTRYINDEX, "_FR_STD_REQUIRE");
        if (lua_isfunction(L, -1)) {
          lua_pushvalue(L, 1);
          lua_call(L, 1, 1);
          return 1;
        }
        lua_pop(L, 1);
      }
      return luaL_error(L, "module '%s' not found (or outside project)",
                        std::string(name).c_str());
    }
    std::string key = utf(resolved);
    // Check per-environment loaded cache first.
    lua_getfield(L, LUA_REGISTRYINDEX, "_FR_LOADED");
    if (lua_istable(L, -1)) {
      lua_getfield(L, -1, key.c_str());
      if (!lua_isnil(L, -1)) {
        lua_remove(L, -2);
        return 1;
      }
      lua_pop(L, 1);
    } else {
      lua_pop(L, 1);
      lua_newtable(L);
      lua_pushvalue(L, -1);
      lua_setfield(L, LUA_REGISTRYINDEX, "_FR_LOADED");
    }
    if (b.loadingModules.contains(key)) {
      lua_pop(L, 1);
      return luaL_error(L, "circular require '%s'", std::string(name).c_str());
    }
    auto it = b.modules.find(key);
    if (it == b.modules.end()) {
      std::ifstream file(resolved, std::ios::binary);
      if (!file) {
        lua_pop(L, 1);
        return luaL_error(L, "cannot read module '%s'",
                          std::string(name).c_str());
      }
      std::string text((std::istreambuf_iterator<char>(file)), {});
      if (text.starts_with("\xEF\xBB\xBF"))
        text.erase(0, 3);
      std::error_code ec;
      CachedModule entry;
      entry.text = std::move(text);
      entry.mtime = fs::last_write_time(resolved, ec);
      entry.size = fs::file_size(resolved, ec);
      entry.version = 1;
      it = b.modules.emplace(key, std::move(entry)).first;
    }
    b.usedModules[key] = it->second.version;
    b.loadingModules.insert(key);
    b.dirStack.push_back(resolved.parent_path());
    int loadStatus =
        luaL_loadbufferx(L, it->second.text.data(), it->second.text.size(),
                         utf(resolved.filename()).c_str(), "t");
    if (loadStatus == LUA_OK)
      loadStatus = lua_pcall(L, 0, 1, 0);
    b.dirStack.pop_back();
    b.loadingModules.erase(key);
    if (loadStatus != LUA_OK)
      return lua_error(L);
    if (lua_isnil(L, -1)) {
      lua_pop(L, 1);
      lua_pushboolean(L, 1);
    }
    lua_pushvalue(L, -1);
    lua_setfield(L, -3, key.c_str());
    lua_remove(L, -2); // remove _FR_LOADED table
    return 1;
  }
  static int keyDown(lua_State *L) {
    auto &b = get(L);
    int bit = keyBit(luaL_checkstring(L, 1));
    lua_pushboolean(L, bit >= 0 && (b.input.keysDown & (uint64_t(1) << bit)));
    return 1;
  }
  static int keyPressed(lua_State *L) {
    auto &b = get(L);
    int bit = keyBit(luaL_checkstring(L, 1));
    lua_pushboolean(L,
                    bit >= 0 && (b.input.keysPressed & (uint64_t(1) << bit)));
    return 1;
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
  void armHook(lua_State *L) const {
    if (ctx.shared.allowUnsafeLua)
      lua_sethook(L, nullptr, 0, 0);
    else
      lua_sethook(L, limit, LUA_MASKCOUNT, 250000);
  }
  void bind(lua_State *L) {
    lua_sethook(L, nullptr, 0, 0);
    luaL_requiref(L, "_G", luaopen_base, 1);
    lua_pop(L, 1);
    luaL_requiref(L, "coroutine", luaopen_coroutine, 1);
    lua_pop(L, 1);
    luaL_requiref(L, "math", luaopen_math, 1);
    lua_pop(L, 1);
    luaL_requiref(L, "table", luaopen_table, 1);
    lua_pop(L, 1);
    // String methods use a VM-wide metatable. Keep that table private,
    // giving scripts independent writable copies of the string library.
    lua_getfield(L, LUA_REGISTRYINDEX, "_FR_STRING");
    lua_newtable(L);
    lua_pushnil(L);
    while (lua_next(L, -3)) {
      lua_pushvalue(L, -2);
      lua_insert(L, -2);
      lua_rawset(L, -4);
    }
    lua_pushvalue(L, -1);
    lua_setglobal(L, "string");
    lua_getfield(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);
    lua_insert(L, -2);
    lua_setfield(L, -2, "string");
    lua_pop(L, 2);
    luaL_requiref(L, "utf8", luaopen_utf8, 1);
    lua_pop(L, 1);
    if (ctx.shared.allowUnsafeLua) {
      luaL_requiref(L, "package", luaopen_package, 1);
      lua_pop(L, 1);
      lua_getglobal(L, "require");
      if (lua_isfunction(L, -1))
        lua_setfield(L, LUA_REGISTRYINDEX, "_FR_STD_REQUIRE");
      else
        lua_pop(L, 1);
      luaL_requiref(L, "io", luaopen_io, 1);
      lua_pop(L, 1);
      luaL_requiref(L, "os", luaopen_os, 1);
      lua_pop(L, 1);
      luaL_requiref(L, "debug", luaopen_debug, 1);
      lua_pop(L, 1);
    } else {
      for (auto key : {"dofile", "loadfile", "load"}) {
        lua_pushnil(L);
        lua_setglobal(L, key);
      }
    }
    lua_pushcfunction(L, requireModule);
    lua_setglobal(L, "require");
    luaL_Reg api[] = {
        {"position",
         [](lua_State *L) { return push(L, get(L).transform().position); }},
        {"render_position",
         [](lua_State *L) {
           auto &b = get(L);
           auto *pose = b.ctx.scene.entities.try_get<RenderMotion>(b.ctx.id);
           return push(L, pose ? pose->position : b.transform().position);
         }},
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
           if (!b.ctx.scene.entities.all_of<Character>(b.ctx.id))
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
        {"ride_vehicle",
         [](lua_State *L) {
           auto &b = get(L);
           if (b.bodyType() != Body::Character)
             return luaL_error(L, "Character required");
           auto &reg = b.ctx.scene.entities;
           const auto raw = luaL_checkinteger(L, 1);
           const auto e = static_cast<entt::entity>(raw);
           if (raw < 0 || raw > UINT32_MAX || e == b.ctx.id || !reg.valid(e) ||
               !reg.all_of<Vehicle, Transform>(e) || reg.all_of<PendingDestroy>(e))
             return luaL_error(L, "Vehicle required");
           const bool world = !lua_isnoneornil(L, 5);
           const float yaw = float(luaL_optnumber(L, 5, 0));
           if (!std::isfinite(yaw))
             return luaL_error(L, "Invalid rider yaw");
           lua_remove(L, 1);
           const auto pos = readDouble(L);
           reg.emplace_or_replace<RiderPose>(b.ctx.id, RiderPose{e, pos, world, yaw});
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
    lua_pushcfunction(L, keyDown);
    lua_setfield(L, -2, "key");
    lua_pushcfunction(L, keyDown);
    lua_setfield(L, -2, "key_down");
    lua_pushcfunction(L, keyPressed);
    lua_setfield(L, -2, "key_pressed");
    lua_setglobal(L, "input");
    lua_newtable(L);
    if (vm) {
      vm.globals();
      lua_pushliteral(L, "state");
      lua_rawget(L, -2);
      if (lua_istable(L, -1)) {
        lua_pushnil(L);
        while (lua_next(L, -2)) {
          int type = lua_type(L, -1);
          if (lua_type(L, -2) == LUA_TSTRING &&
              (type == LUA_TBOOLEAN || type == LUA_TNUMBER || type == LUA_TSTRING)) {
            lua_pushvalue(L, -2);
            lua_pushvalue(L, -2);
            lua_rawset(L, -7);
          }
          lua_pop(L, 1);
        }
      }
      lua_pop(L, 2);
    }
    lua_setglobal(L, "state");
    bindWorld(L, ctx);
    bindNavApis(L, ctx);
    bindAnimationApis(L, ctx);
    bindDeformApis(L, ctx);
    bindStoryApis(L, ctx);
    bindUiAndGameApis(L, ctx);
    bindWaterApis(L, ctx);
    bindFluidApis(L, ctx);
    bindParticlesApis(L, ctx);
    bindVehicleApis(L, ctx);
    bindPerfApis(L, ctx);
    bindSystemApis(L, ctx);
    bindEnvApis(L, ctx);
  }
  void error(lua_State *L) {
    const char *text = lua_tostring(L, -1);
    std::string msg = text ? text : "Lua error";
    int line = 0;
    std::string src = alive() ? utf(script().path) : std::string{};
    // Parse standard Lua error format: "<chunk>:<line>: <message>"
    if (auto c1 = msg.find(':'); c1 != std::string::npos) {
      if (auto c2 = msg.find(':', c1 + 1); c2 != std::string::npos) {
        std::string lineStr = msg.substr(c1 + 1, c2 - c1 - 1);
        if (!lineStr.empty() &&
            lineStr.find_first_not_of("0123456789") == std::string::npos) {
          line = std::atoi(lineStr.c_str());
        }
      }
    }
    ctx.shared.pushError("lua", src, msg, line);
    log(identity().name + ": " + msg);
    lua_pop(L, 1);
  }
  bool call(lua_State *L, const char *name, float dt) {
    if (std::string_view(name) == "update")
      name = "__update";
    else if (std::string_view(name) == "fixed_update")
      name = "__fixed";
    lua_getglobal(L, name);
    if (lua_isnil(L, -1)) {
      lua_pop(L, 1);
      return true;
    }
    lua_getglobal(L, "input");
    if (!lua_istable(L, -1)) {
      lua_pop(L, 2);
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
    lua_pushnumber(L, dt);
    armHook(L);
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
      error(L);
      return false;
    }
    return true;
  }
  void refresh(bool forceReload = false) {
    if (!alive())
      return;
    auto path = script().path;
    if (path.empty())
      return;
    auto source = sources.read(path, forceReload);
    if (!source) {
      if (!missing) log("Missing Lua: " + utf(path));
      missing = true;
      return;
    }
    if (!forceReload && !missing && source == lastText) return;
    missing = false;
    lastText = source;
    const auto &text = *source;
    if (text.empty()) return;
    ScriptEnvironment candidate(vm.L);
    candidate.create();
    auto L = candidate.activate(this);
    auto prevModules = usedModules;
    uint64_t prevEpoch = ctx.scriptEpoch;
    uint64_t nextEpoch = prevEpoch + 1;
    ctx.scriptEpoch = nextEpoch;
    usedModules.clear();
    loadingModules.clear();
    dirStack.clear();
    bind(L);
    if (auto *saved = ctx.scene.entities.try_get<PendingState>(ctx.id))
      replaceState(L, saved->values);
    if (ctx.shared.allowUnsafeLua) {
      lua_rawgeti(L, LUA_REGISTRYINDEX, candidate.ref);
      lua_getfield(L, LUA_REGISTRYINDEX, "_FR_STD_REQUIRE");
      lua_rawseti(L, -2, std::size(ScriptEnvironment::keys));
      lua_pop(L, 1);
    }
    auto old = exportObject(ctx.scene.entities, ctx.id);
    bool hadAnimator = ctx.scene.entities.all_of<Animator>(ctx.id);
    auto prev = body();
    armHook(L);
    if (luaL_loadbufferx(L, text.data(), text.size(),
                         utf(path.filename()).c_str(), "t") != LUA_OK ||
        lua_pcall(L, 0, 0, 0) != LUA_OK) {
      error(L);
      ctx.scriptEpoch = prevEpoch;
      usedModules = std::move(prevModules);
      restore(old, prev, hadAnimator);
      return;
    }
    if (!call(L, vm ? "on_reload" : "start", 0)) {
      ctx.scriptEpoch = prevEpoch;
      usedModules = std::move(prevModules);
      restore(old, prev, hadAnimator);
      return;
    }
    if (vm) {
      ctx.shared.ui.invalidateOwnerEpoch(ctx.id, nextEpoch);
      log("Reload: " + utf(path.filename()));
    }
    if (auto *saved = ctx.scene.entities.try_get<PendingState>(ctx.id)) {
      replaceState(L, saved->values);
      ctx.scene.entities.remove<PendingState>(ctx.id);
    }
    std::swap(vm.ref, candidate.ref);
    disabled = false;
  }
  void dispatchUiEvent(const UIEvent &ev) {
    if (!alive() || !vm || disabled || ev.ownerEpoch != ctx.scriptEpoch ||
        ev.callbackId == 0)
      return;
    lua_State *L = vm.activate(this);
    lua_getfield(L, LUA_REGISTRYINDEX, "_FR_UI_CALLBACKS");
    if (!lua_istable(L, -1)) {
      lua_pop(L, 1);
      return;
    }
    lua_rawgeti(L, -1, lua_Integer(ev.callbackId));
    lua_remove(L, -2);
    if (!lua_isfunction(L, -1)) {
      lua_pop(L, 1);
      return;
    }
    int nargs = 0;
    switch (ev.kind) {
    case UIEvent::ArgKind::None:
      break;
    case UIEvent::ArgKind::Number:
      lua_pushnumber(L, ev.num);
      nargs = 1;
      if (!ev.str.empty()) {
        lua_pushlstring(L, ev.str.data(), ev.str.size());
        nargs = 2;
      }
      break;
    case UIEvent::ArgKind::Bool:
      lua_pushboolean(L, ev.flag);
      nargs = 1;
      break;
    case UIEvent::ArgKind::String:
      lua_pushlstring(L, ev.str.data(), ev.str.size());
      nargs = 1;
      break;
    case UIEvent::ArgKind::Drop:
      lua_pushlstring(L, ev.str.data(), ev.str.size());
      lua_pushlstring(L, ev.str2.data(), ev.str2.size());
      lua_pushlstring(L, ev.widgetId.data(), ev.widgetId.size());
      nargs = 3;
      break;
    case UIEvent::ArgKind::Key:
      lua_pushlstring(L, ev.str.data(), ev.str.size());
      nargs = 1;
      break;
    }
    armHook(L);
    if (lua_pcall(L, nargs, 0, 0) != LUA_OK) {
      error(L);
      disabled = true;
    }
  }
  void dispatchChoice(int index, const std::string &label) {
    if (!alive() || !vm || disabled)
      return;
    lua_State *L = vm.activate(this);
    lua_getglobal(L, "on_choice");
    if (lua_isnil(L, -1)) {
      lua_pop(L, 1);
      return;
    }
    lua_pushinteger(L, index);
    lua_pushlstring(L, label.data(), label.size());
    armHook(L);
    if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
      error(L);
      disabled = true;
    }
  }
  void dispatchAnimEvent(const FiredAnimationEvent &ev) {
    if (!alive() || !vm || disabled)
      return;
    lua_State *L = vm.activate(this);
    lua_getglobal(L, "on_animation_event");
    if (lua_isnil(L, -1)) {
      lua_pop(L, 1);
      return;
    }
    lua_pushlstring(L, ev.name.data(), ev.name.size());
    lua_pushlstring(L, ev.clip.data(), ev.clip.size());
    lua_pushnumber(L, ev.time);
    lua_pushlstring(L, ev.payload.data(), ev.payload.size());
    armHook(L);
    if (lua_pcall(L, 4, 0, 0) != LUA_OK) {
      error(L);
      disabled = true;
    }
  }
  void dispatchAutosave(const std::string &slotKey) {
    if (!alive() || !vm || disabled)
      return;
    lua_State *L = vm.activate(this);
    lua_getglobal(L, "on_autosave");
    if (!lua_isfunction(L, -1)) {
      lua_pop(L, 1);
      return;
    }
    lua_pushlstring(L, slotKey.data(), slotKey.size());
    armHook(L);
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
      error(L);
      disabled = true;
    }
  }
  void restore(const Object &o, const Motion &prev, bool hadAnimator) {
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
          ctx.id, PhysicsBody{o.body, o.size, o.offset, o.mass, o.trigger,
                              o.collider, o.compoundShapes});
    else
      reg.remove<PhysicsBody>(ctx.id);
    if (hadAnimator)
      reg.emplace_or_replace<Animator>(ctx.id, o.animation);
    else
      (void)reg.remove<Animator>(ctx.id);
    if (!o.animConfig.isDefault())
      reg.emplace_or_replace<AnimationConfig>(ctx.id, o.animConfig);
    else
      (void)reg.remove<AnimationConfig>(ctx.id);
    reg.emplace_or_replace<Motion>(ctx.id, prev);
  }
  void tick(const char *name, float dt, const Actions &a) {
    if (!alive() || !identity().enabled)
      return;
    input = a;
    if (vm && !disabled && !call(vm.activate(this), name, dt))
      disabled = true;
  }
};
} // namespace
struct Scripts::Impl {
  Logger log;
  Scene &scene;
  Physics &physics;
  fs::path storage;
  SharedState &shared;
  bool hotReload = true;
  VM state{luaL_newstate(), lua_close};
  ModuleCache modules;
  ScriptSources sources;
  std::unordered_map<entt::entity, std::unique_ptr<Behaviour>> list;
  float timer = 0;
  std::set<std::string> checkModulesChanged() {
    std::set<std::string> changed;
    for (auto &[key, entry] : modules) {
      std::error_code ec;
      fs::path path = fs::u8path(key);
      if (!fs::is_regular_file(path, ec))
        continue;
      auto mtime = fs::last_write_time(path, ec);
      auto sz = fs::file_size(path, ec);
      if (ec || (mtime == entry.mtime && sz == entry.size))
        continue;
      std::ifstream file(path, std::ios::binary);
      if (!file)
        continue;
      std::string text((std::istreambuf_iterator<char>(file)), {});
      if (text.starts_with("\xEF\xBB\xBF"))
        text.erase(0, 3);
      entry.mtime = mtime;
      entry.size = sz;
      if (text != entry.text) {
        entry.text = std::move(text);
        entry.version++;
        changed.insert(key);
      }
    }
    return changed;
  }
  void attach() {
    auto &reg = scene.entities;
    for (auto e : reg.view<Identity, Transform, Script>()) {
      if (reg.all_of<PendingDestroy>(e) || list.contains(e))
        continue;
      if (reg.get<Script>(e).path.empty())
        continue;
      auto [it, ok] = list.emplace(
          e, std::make_unique<Behaviour>(
                 ScriptContext{scene, physics, e, storage, shared}, log,
                 modules, state.get(), sources));
      if (ok && reg.get<Identity>(e).enabled)
        it->second->refresh();
    }
  }
  void dispatchChoices() {
    while (!shared.choiceQueue.empty()) {
      auto ev = std::move(shared.choiceQueue.front());
      shared.choiceQueue.pop_front();
      auto it = list.find(ev.owner);
      if (it != list.end() && it->second->alive()) {
        it->second->dispatchChoice(ev.index, ev.label);
      } else {
        for (auto &[_, b] : list)
          if (b->alive())
            b->dispatchChoice(ev.index, ev.label);
      }
    }
  }
};
Scripts::Scripts(Scene &scene, Logger log, Physics &physics, fs::path path,
                 SharedState &shared, bool hotReload)
    : p(std::make_unique<Impl>(std::move(log), scene, physics,
                               std::move(path), shared, hotReload)) {
  auto *L = p->state.get();
  if (!L) throw std::bad_alloc();
  *static_cast<void **>(lua_getextraspace(L)) = nullptr;
  luaopen_string(L);
  lua_setfield(L, LUA_REGISTRYINDEX, "_FR_STRING");
  lua_pushliteral(L, "");
  lua_getmetatable(L, -1);
  lua_pushboolean(L, false);
  lua_setfield(L, -2, "__metatable");
  lua_pop(L, 2);
  p->attach();
}
Scripts::~Scripts() = default;
void Scripts::attachPending() { p->attach(); }
void Scripts::restoreState(entt::entity e, const ReflectMap &values) {
  auto it = p->list.find(e);
  if (it == p->list.end() || !it->second->vm) {
    p->scene.entities.emplace_or_replace<PendingState>(e, values);
    return;
  }
  replaceState(it->second->vm.activate(it->second.get()), values);
}
void Scripts::detach(entt::entity e) {
  p->shared.ui.clearByOwner(e);
  if (auto it = p->list.find(e); it != p->list.end()) {
    // dispatchAutosave restores the previous environment after callbacks.
    auto &active = *static_cast<void **>(lua_getextraspace(p->state.get()));
    if (active == it->second.get())
      active = nullptr;
    p->list.erase(it);
  }
}
void Scripts::dispatchUiEvents() {
  const auto t0 = std::chrono::steady_clock::now();
  UIEvent ev;
  while (p->shared.ui.popEvent(ev)) {
    auto it = p->list.find(ev.owner);
    if (it != p->list.end() && it->second->alive())
      it->second->dispatchUiEvent(ev);
  }
  p->shared.accumLuaMs +=
      std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0)
          .count();
}
void Scripts::dispatchAnimationEvent(entt::entity e,
                                     const FiredAnimationEvent &ev) {
  const auto t0 = std::chrono::steady_clock::now();
  auto it = p->list.find(e);
  if (it != p->list.end() && it->second->alive())
    it->second->dispatchAnimEvent(ev);
  p->shared.accumLuaMs +=
      std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0)
          .count();
}
void Scripts::dispatchAutosave(const std::string &slotKey) {
  const auto t0 = std::chrono::steady_clock::now();
  lua_State *L = p->state.get();
  void *prevOwner = L ? *static_cast<void **>(lua_getextraspace(L)) : nullptr;
  std::vector<entt::entity> keys;
  keys.reserve(p->list.size());
  for (auto &[e, _] : p->list)
    keys.push_back(e);
  for (auto e : keys) {
    auto it = p->list.find(e);
    if (it == p->list.end())
      continue;
    it->second->dispatchAutosave(slotKey);
  }
  if (prevOwner) {
    auto *prev = static_cast<Behaviour *>(prevOwner);
    if (prev->vm)
      prev->vm.activate(prevOwner);
  }
  p->shared.accumLuaMs +=
      std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0)
          .count();
}
void Scripts::update(float dt, const Actions &a) {
  const auto t0 = std::chrono::steady_clock::now();
  p->attach();
  p->dispatchChoices();
  dispatchUiEvents();
  bool reload = false;
  std::set<std::string> changedModules;
  if (p->hotReload) {
    p->timer += p->shared.unscaledDt;
    reload = p->timer >= .25f;
    if (reload) {
      p->timer = 0;
      ++p->sources.generation;
      changedModules = p->checkModulesChanged();
    }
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
    bool modChanged = false;
    if (!changedModules.empty()) {
      for (auto &mk : changedModules)
        if (b->usedModules.contains(mk)) {
          modChanged = true;
          break;
        }
    }
    if (reload || modChanged || (!b->vm && !b->missing && !b->lastText))
      b->refresh(modChanged);
    b->tick("update", dt, a);
  }
  p->dispatchChoices();
  dispatchUiEvents();
  p->shared.accumLuaMs +=
      std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0)
          .count();
}
void Scripts::fixed(float dt, const Actions &a) {
  dispatchTick("fixed_update", dt, a);
}
void Scripts::late(float dt, const Actions &a) {
  dispatchTick("late_update", dt, a);
}
void Scripts::dispatchTick(const char *callback, float dt, const Actions &a) {
  const auto t0 = std::chrono::steady_clock::now();
  std::vector<entt::entity> keys;
  keys.reserve(p->list.size());
  for (auto &[e, _] : p->list)
    keys.push_back(e);
  for (auto e : keys) {
    auto it = p->list.find(e);
    if (it == p->list.end())
      continue;
    it->second->tick(callback, dt, a);
  }
  p->shared.accumLuaMs +=
      std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0)
          .count();
}
void Scripts::reloadAll() {
  ++p->sources.generation;
  p->attach();
  auto changed = p->checkModulesChanged();
  for (auto &[e, b] : p->list) {
    if (b->alive() && b->identity().enabled) {
      b->disabled = false;
      b->refresh(true);
    }
  }
}
void Scripts::reloadEntity(entt::entity e) {
  ++p->sources.generation;
  p->attach();
  auto it = p->list.find(e);
  if (it != p->list.end() && it->second->alive()) {
    it->second->disabled = false;
    it->second->refresh(true);
  }
}
std::vector<std::string> Scripts::loadedModules() const {
  std::vector<std::string> out;
  out.reserve(p->modules.size());
  for (const auto &[k, _] : p->modules)
    out.push_back(k);
  std::sort(out.begin(), out.end());
  return out;
}
namespace {
ReflectValue luaToReflect(lua_State *L, int idx, int depth = 0,
                          int *budget = nullptr) {
  if (budget && (depth > 16 || --*budget < 0 || !lua_checkstack(L, 6)))
    throw std::runtime_error("Lua state is cyclic, too large or too deep");
  if (!budget && depth > 8)
    return ReflectValue(nullptr);
  idx = lua_absindex(L, idx);
  switch (lua_type(L, idx)) {
  case LUA_TBOOLEAN:
    return ReflectValue(lua_toboolean(L, idx) != 0);
  case LUA_TNUMBER:
    if (lua_isinteger(L, idx))
      return ReflectValue(int64_t(lua_tointeger(L, idx)));
    if (budget && !std::isfinite(lua_tonumber(L, idx)))
      throw std::runtime_error("Non-finite Lua state number");
    return ReflectValue(double(lua_tonumber(L, idx)));
  case LUA_TSTRING: {
    size_t len = 0;
    const char *s = lua_tolstring(L, idx, &len);
    return ReflectValue(std::string(s, len));
  }
  case LUA_TTABLE: {
    bool isArray = !budget;
    size_t count = 0;
    lua_pushnil(L);
    while (lua_next(L, idx) != 0) {
      ++count;
      if (!lua_isinteger(L, -2) || lua_tointeger(L, -2) != lua_Integer(count))
        isArray = false;
      lua_pop(L, 1);
    }
    if (isArray && count > 0) {
      ReflectArray arr;
      arr.reserve(count);
      for (size_t i = 1; i <= count; ++i) {
        lua_geti(L, idx, lua_Integer(i));
        arr.push_back(luaToReflect(L, -1, depth + 1));
        lua_pop(L, 1);
      }
      return ReflectValue(std::move(arr));
    }
    ReflectMap m;
    lua_pushnil(L);
    while (lua_next(L, idx) != 0) {
      std::string key;
      if (lua_type(L, -2) == LUA_TSTRING) {
        size_t len;
        const char *s = lua_tolstring(L, -2, &len);
        key.assign(s, len);
        if (budget && (key.starts_with("#") || key.starts_with("$")))
          key.insert(0, "$");
      } else if (lua_isinteger(L, -2))
        key = (budget ? "#" : "") + std::to_string(lua_tointeger(L, -2));
      else if (budget)
        throw std::runtime_error("Unsupported key in Lua state");
      if (budget || !key.empty())
        m[key] = luaToReflect(L, -1, depth + 1, budget);
      lua_pop(L, 1);
    }
    return ReflectValue(std::move(m), FieldType::Map);
  }
  default:
    if (budget) throw std::runtime_error("Unsupported value in Lua state");
    return ReflectValue(nullptr);
  }
}
} // namespace
bool Scripts::readState(entt::entity e, ReflectMap &out,
                        bool persistent) const {
  if (auto *pending = p->scene.entities.try_get<PendingState>(e)) {
    out = pending->values;
    return true;
  }
  auto it = p->list.find(e);
  if (it == p->list.end() || !it->second->vm)
    return false;
  lua_State *L = it->second->vm.activate(it->second.get());
  lua_getglobal(L, "state");
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    return false;
  }
  struct Guard {
    lua_State *L;
    int base;
    ~Guard() { lua_settop(L, base); }
  } guard{L, lua_gettop(L) - 1};
  int budget = 100000;
  auto val = luaToReflect(L, -1, 0, persistent ? &budget : nullptr);
  if (auto *m = std::get_if<ReflectMap>(&val.data)) {
    out = std::move(*m);
    return true;
  }
  return false;
}
bool Scripts::validateSyntax(std::string_view code, std::string_view chunkName,
                             std::string &outError, int &outLine) {
  outError.clear();
  outLine = 0;
  VM L(luaL_newstate(), lua_close);
  if (!L) {
    outError = "Failed to allocate Lua state";
    return false;
  }
  std::string name(chunkName.empty() ? "script.lua" : chunkName);
  int status = luaL_loadbufferx(L.get(), code.data(), code.size(),
                                name.c_str(), "t");
  if (status == LUA_OK)
    return true;
  const char *msg = lua_tostring(L.get(), -1);
  outError = msg ? msg : "Syntax error";
  if (auto c1 = outError.find(':'); c1 != std::string::npos) {
    if (auto c2 = outError.find(':', c1 + 1); c2 != std::string::npos) {
      std::string ls = outError.substr(c1 + 1, c2 - c1 - 1);
      if (!ls.empty() && ls.find_first_not_of("0123456789") == std::string::npos)
        outLine = std::atoi(ls.c_str());
    }
  }
  return false;
}
} // namespace fr
