#include "ui_lua_internal.hpp"
#include <algorithm>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {

int gamePause(lua_State *L) {
  uilua::ctxOf(L).shared.paused = true;
  return 0;
}
int gameResume(lua_State *L) {
  uilua::ctxOf(L).shared.paused = false;
  return 0;
}
int gameIsPaused(lua_State *L) {
  lua_pushboolean(L, uilua::ctxOf(L).shared.paused);
  return 1;
}
int gameQuit(lua_State *L) {
  uilua::ctxOf(L).shared.quitRequested = true;
  return 0;
}
int gameRestartScene(lua_State *L) {
  uilua::ctxOf(L).shared.restartRequested = true;
  return 0;
}
int gameTimeScale(lua_State *L) {
  auto &sh = uilua::ctxOf(L).shared;
  if (!lua_isnoneornil(L, 1))
    sh.timeScale = std::clamp(float(luaL_checknumber(L, 1)), 0.f, 10.f);
  lua_pushnumber(L, sh.timeScale);
  return 1;
}
int gameIsLoading(lua_State *L) {
  lua_pushboolean(L, uilua::ctxOf(L).shared.asyncStatus.loading);
  return 1;
}
int gameLoadProgress(lua_State *L) {
  lua_pushnumber(L, uilua::ctxOf(L).shared.asyncStatus.progress);
  return 1;
}
int gameLoadStatus(lua_State *L) {
  const auto &s = uilua::ctxOf(L).shared.asyncStatus.status;
  lua_pushlstring(L, s.data(), s.size());
  return 1;
}
int gameLoadError(lua_State *L) {
  const auto &s = uilua::ctxOf(L).shared.asyncStatus.error;
  lua_pushlstring(L, s.data(), s.size());
  return 1;
}
int gameLoadSceneAsync(lua_State *L) {
  std::string raw = luaL_checkstring(L, 1);
  if (raw.empty())
    return luaL_error(L, "load_scene_async: empty path");
  uilua::ctxOf(L).shared.pendingAsyncSceneLoad = std::move(raw);
  return 0;
}

int inputCursorVisible(lua_State *L) {
  auto &sh = uilua::ctxOf(L).shared;
  if (!lua_isnoneornil(L, 1))
    sh.cursorVisibleOverride = lua_toboolean(L, 1) != 0;
  lua_pushboolean(L, sh.cursorVisibleOverride.value_or(true));
  return 1;
}
int inputCursorLocked(lua_State *L) {
  auto &sh = uilua::ctxOf(L).shared;
  if (!lua_isnoneornil(L, 1))
    sh.cursorLockedOverride = lua_toboolean(L, 1) != 0;
  lua_pushboolean(L, sh.cursorLockedOverride.value_or(false));
  return 1;
}
int inputSensitivity(lua_State *L) {
  auto &sh = uilua::ctxOf(L).shared;
  if (!lua_isnoneornil(L, 1)) {
    sh.mouseSensitivity =
        std::clamp(float(luaL_checknumber(L, 1)), 0.05f, 10.f);
    sh.settings.sensitivity = sh.mouseSensitivity;
  }
  lua_pushnumber(L, sh.mouseSensitivity);
  return 1;
}
int inputBind(lua_State *L) {
  auto &b = uilua::ctxOf(L).shared.settings.bindings;
  std::string action = uilua::lowerStr(luaL_checkstring(L, 1));
  std::string key = uilua::lowerStr(luaL_checkstring(L, 2));
  if (key.empty())
    b.erase(action);
  else
    b[action] = key;
  return 0;
}
int inputGetBind(lua_State *L) {
  const auto &b = uilua::ctxOf(L).shared.settings.bindings;
  std::string action = uilua::lowerStr(luaL_checkstring(L, 1));
  if (auto it = b.find(action); it != b.end())
    lua_pushlstring(L, it->second.data(), it->second.size());
  else
    lua_pushnil(L);
  return 1;
}
int inputBinds(lua_State *L) {
  const auto &b = uilua::ctxOf(L).shared.settings.bindings;
  lua_newtable(L);
  for (const auto &[k, v] : b) {
    lua_pushlstring(L, v.data(), v.size());
    lua_setfield(L, -2, k.c_str());
  }
  return 1;
}
int inputResetBinds(lua_State *L) {
  uilua::ctxOf(L).shared.settings.bindings = {
      {"forward", "w"},  {"backward", "s"}, {"left", "a"},
      {"right", "d"},    {"jump", "space"}, {"sprint", "shift"},
      {"interact", "e"}, {"pause", "esc"}};
  return 0;
}
int inputListenKey(lua_State *L) {
  auto &ctx = uilua::ctxOf(L);
  if (lua_isnoneornil(L, 1)) {
    ctx.shared.ui.cancelKeyListen();
    return 0;
  }
  luaL_checktype(L, 1, LUA_TFUNCTION);
  ctx.shared.ui.startKeyListen(ctx.id, ctx.scriptEpoch,
                               uilua::storeLuaCallback(L, 1));
  return 0;
}
} // namespace

namespace uilua {
void registerGameAndInputBindings(lua_State *L, ScriptContext &ctx) {
  luaL_Reg gameApi[] = {{"pause", gamePause},
                        {"resume", gameResume},
                        {"is_paused", gameIsPaused},
                        {"quit", gameQuit},
                        {"restart_scene", gameRestartScene},
                        {"time_scale", gameTimeScale},
                        {"is_loading", gameIsLoading},
                        {"load_progress", gameLoadProgress},
                        {"load_status", gameLoadStatus},
                        {"load_error", gameLoadError},
                        {"load_scene_async", gameLoadSceneAsync},
                        {nullptr, nullptr}};
  setOrExtendLib(L, "game", gameApi, ctx);

  luaL_Reg inputExt[] = {{"cursor_visible", inputCursorVisible},
                         {"cursor_locked", inputCursorLocked},
                         {"sensitivity", inputSensitivity},
                         {"bind", inputBind},
                         {"get_bind", inputGetBind},
                         {"binds", inputBinds},
                         {"reset_binds", inputResetBinds},
                         {"listen_key", inputListenKey},
                         {nullptr, nullptr}};
  setOrExtendLib(L, "input", inputExt, ctx);
}
} // namespace uilua

void bindUiAndGameApis(lua_State *L, ScriptContext &ctx) {
  uilua::registerWidgetAndThemeBindings(L, ctx);
  uilua::registerSettingsBindings(L, ctx);
  uilua::registerGameAndInputBindings(L, ctx);
}

} // namespace fr
