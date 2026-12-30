#include "audio.hpp"
#include "ui_lua_internal.hpp"
#include <algorithm>
#include <fstream>
#include <json.hpp>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {
using Json = nlohmann::json;

int settingsGet(lua_State *L) {
  const auto &s = uilua::ctxOf(L).shared.settings;
  std::string k = uilua::lowerStr(luaL_checkstring(L, 1));
  if (k == "width") return lua_pushinteger(L, s.width), 1;
  if (k == "height") return lua_pushinteger(L, s.height), 1;
  if (k == "window_mode") {
    const char *m = s.windowMode == 2 ? "fullscreen"
                    : s.windowMode == 1 ? "borderless"
                                        : "windowed";
    return lua_pushstring(L, m), 1;
  }
  if (k == "fullscreen") return lua_pushboolean(L, s.windowMode != 0), 1;
  if (k == "vsync") return lua_pushboolean(L, s.vsync), 1;
  if (k == "fps_limit") return lua_pushinteger(L, s.fpsLimit), 1;
  if (k == "volume") return lua_pushnumber(L, s.volume), 1;
  if (k == "sensitivity") return lua_pushnumber(L, s.sensitivity), 1;
  if (k == "fov") return lua_pushnumber(L, s.fov), 1;
  if (k == "shadows") return lua_pushboolean(L, s.shadows), 1;
  if (k == "exposure") return lua_pushnumber(L, s.exposure), 1;
  if (k == "bloom") return lua_pushboolean(L, s.bloom), 1;
  if (k == "bloom_intensity") return lua_pushnumber(L, s.bloomIntensity), 1;
  if (k == "fxaa") return lua_pushboolean(L, s.fxaa), 1;
  if (k == "motion_blur") return lua_pushnumber(L, s.motionBlur), 1;
  if (k == "auto_exposure") return lua_pushboolean(L, s.autoExposure), 1;
  if (k == "tone_map") return lua_pushinteger(L, s.toneMap), 1;
  if (k == "vignette") return lua_pushnumber(L, s.vignette), 1;
  if (k == "grain") return lua_pushnumber(L, s.grain), 1;
  if (k == "chromatic_aberration")
    return lua_pushnumber(L, s.chromaticAberration), 1;
  if (k == "sharpen") return lua_pushnumber(L, s.sharpen), 1;
  if (k == "dof_blur") return lua_pushnumber(L, s.dofBlur), 1;
  if (k == "god_rays") return lua_pushnumber(L, s.godRays), 1;
  if (k == "lens_flare") return lua_pushnumber(L, s.lensFlare), 1;
  if (k == "contrast") return lua_pushnumber(L, s.contrast), 1;
  if (k == "saturation") return lua_pushnumber(L, s.saturation), 1;
  if (k == "gamma") return lua_pushnumber(L, s.gamma), 1;
  if (auto it = s.customBools.find(k); it != s.customBools.end())
    return lua_pushboolean(L, it->second), 1;
  if (auto it = s.customNumbers.find(k); it != s.customNumbers.end())
    return lua_pushnumber(L, it->second), 1;
  if (auto it = s.customStrings.find(k); it != s.customStrings.end())
    return lua_pushlstring(L, it->second.data(), it->second.size()), 1;
  if (lua_gettop(L) >= 2)
    return lua_pushvalue(L, 2), 1;
  lua_pushnil(L);
  return 1;
}

int settingsSet(lua_State *L) {
  auto &sh = uilua::ctxOf(L).shared;
  auto &s = sh.settings;
  std::string k = uilua::lowerStr(luaL_checkstring(L, 1));
  if (k == "width")
    s.width = std::clamp(int(luaL_checkinteger(L, 2)), 640, 7680);
  else if (k == "height")
    s.height = std::clamp(int(luaL_checkinteger(L, 2)), 360, 4320);
  else if (k == "window_mode") {
    std::string m = uilua::lowerStr(luaL_checkstring(L, 2));
    s.windowMode = (m == "fullscreen" ? 2 : (m == "borderless" ? 1 : 0));
  } else if (k == "fullscreen")
    s.windowMode = lua_toboolean(L, 2) ? 2 : 0;
  else if (k == "vsync")
    s.vsync = lua_toboolean(L, 2) != 0;
  else if (k == "fps_limit")
    s.fpsLimit = std::clamp(int(luaL_checkinteger(L, 2)), 0, 1000);
  else if (k == "volume") {
    s.volume = std::clamp(float(luaL_checknumber(L, 2)), 0.f, 1.f);
    if (sh.audio)
      sh.audio->setMasterVolume(s.volume);
  } else if (k == "sensitivity") {
    s.sensitivity = std::clamp(float(luaL_checknumber(L, 2)), 0.05f, 10.f);
    sh.mouseSensitivity = s.sensitivity;
  } else if (k == "fov") {
    s.fov = std::clamp(float(luaL_checknumber(L, 2)), 30.f, 120.f);
    sh.camera.baseFov = s.fov;
  } else if (k == "shadows")
    s.shadows = lua_toboolean(L, 2) != 0;
  else if (k == "exposure")
    s.exposure = std::clamp(float(luaL_checknumber(L, 2)), 0.1f, 6.f);
  else if (k == "bloom")
    s.bloom = lua_toboolean(L, 2) != 0;
  else if (k == "bloom_intensity")
    s.bloomIntensity = std::clamp(float(luaL_checknumber(L, 2)), 0.f, 1.5f);
  else if (k == "fxaa")
    s.fxaa = lua_toboolean(L, 2) != 0;
  else if (k == "motion_blur")
    s.motionBlur = std::clamp(float(luaL_checknumber(L, 2)), 0.f, 2.f);
  else if (k == "auto_exposure")
    s.autoExposure = lua_toboolean(L, 2) != 0;
  else if (k == "tone_map")
    s.toneMap = std::clamp(int(luaL_checkinteger(L, 2)), 0, 4);
  else if (k == "vignette")
    s.vignette = std::clamp(float(luaL_checknumber(L, 2)), 0.f, 1.f);
  else if (k == "grain")
    s.grain = std::clamp(float(luaL_checknumber(L, 2)), 0.f, 0.15f);
  else if (k == "chromatic_aberration")
    s.chromaticAberration = std::clamp(float(luaL_checknumber(L, 2)), 0.f, 1.f);
  else if (k == "sharpen")
    s.sharpen = std::clamp(float(luaL_checknumber(L, 2)), 0.f, 1.f);
  else if (k == "dof_blur")
    s.dofBlur = std::clamp(float(luaL_checknumber(L, 2)), 0.f, 2.f);
  else if (k == "god_rays")
    s.godRays = std::clamp(float(luaL_checknumber(L, 2)), 0.f, 2.f);
  else if (k == "lens_flare")
    s.lensFlare = std::clamp(float(luaL_checknumber(L, 2)), 0.f, 2.f);
  else if (k == "contrast")
    s.contrast = std::clamp(float(luaL_checknumber(L, 2)), 0.5f, 2.f);
  else if (k == "saturation")
    s.saturation = std::clamp(float(luaL_checknumber(L, 2)), 0.f, 2.5f);
  else if (k == "gamma")
    s.gamma = std::clamp(float(luaL_checknumber(L, 2)), 0.5f, 2.f);
  else {
    s.customBools.erase(k);
    s.customNumbers.erase(k);
    s.customStrings.erase(k);
    switch (lua_type(L, 2)) {
    case LUA_TBOOLEAN:
      s.customBools[k] = lua_toboolean(L, 2) != 0;
      break;
    case LUA_TNUMBER:
      s.customNumbers[k] = lua_tonumber(L, 2);
      break;
    case LUA_TSTRING:
      s.customStrings[k] = lua_tostring(L, 2);
      break;
    default:
      break;
    }
  }
  s.dirty = true;
  return 0;
}

int settingsApply(lua_State *L) {
  auto &sh = uilua::ctxOf(L).shared;
  sh.settings.dirty = sh.settingsDirty = true;
  sh.mouseSensitivity = sh.settings.sensitivity;
  sh.camera.baseFov = sh.settings.fov;
  if (sh.audio)
    sh.audio->setMasterVolume(sh.settings.volume);
  if (sh.onApplyEnv)
    sh.onApplyEnv(sh.settings);
  return 0;
}

int settingsSave(lua_State *L) {
  auto &sh = uilua::ctxOf(L).shared;
  lua_pushboolean(L, saveSettingsFile(sh.storage, sh.settings));
  return 1;
}

int settingsLoad(lua_State *L) {
  auto &sh = uilua::ctxOf(L).shared;
  bool ok = loadSettingsFile(sh.storage, sh.settings, sh.log);
  if (ok) {
    sh.settingsDirty = true;
    sh.mouseSensitivity = sh.settings.sensitivity;
    sh.camera.baseFov = sh.settings.fov;
    if (sh.audio)
      sh.audio->setMasterVolume(sh.settings.volume);
    if (sh.onApplyEnv)
      sh.onApplyEnv(sh.settings);
  }
  lua_pushboolean(L, ok);
  return 1;
}

int settingsResolutions(lua_State *L) {
  auto &modes = uilua::ctxOf(L).shared.videoModes;
  lua_newtable(L);
  int idx = 1;
  if (modes.empty()) {
    static constexpr int kFallback[][2] = {
        {1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}};
    for (auto &m : kFallback) {
      lua_newtable(L);
      lua_pushinteger(L, m[0]);
      lua_setfield(L, -2, "width");
      lua_pushinteger(L, m[1]);
      lua_setfield(L, -2, "height");
      lua_rawseti(L, -2, idx++);
    }
  } else {
    for (const auto &m : modes) {
      lua_newtable(L);
      lua_pushinteger(L, m.width);
      lua_setfield(L, -2, "width");
      lua_pushinteger(L, m.height);
      lua_setfield(L, -2, "height");
      lua_pushinteger(L, m.refresh);
      lua_setfield(L, -2, "refresh");
      lua_rawseti(L, -2, idx++);
    }
  }
  return 1;
}

int settingsPresets(lua_State *L) {
  auto &presets = uilua::ctxOf(L).shared.graphicsPresets;
  lua_newtable(L);
  int idx = 1;
  for (const auto &name : presets) {
    lua_pushlstring(L, name.data(), name.size());
    lua_rawseti(L, -2, idx++);
  }
  return 1;
}
} // namespace

bool saveSettingsFile(const fs::path &storage, const GameSettings &s) {
  if (storage.empty())
    return false;
  try {
    fs::create_directories(storage);
    Json j = {{"width", s.width},
              {"height", s.height},
              {"window_mode", s.windowMode},
              {"vsync", s.vsync},
              {"fps_limit", s.fpsLimit},
              {"volume", s.volume},
              {"sensitivity", s.sensitivity},
              {"fov", s.fov},
              {"shadows", s.shadows},
              {"exposure", s.exposure},
              {"bloom", s.bloom},
              {"bloom_intensity", s.bloomIntensity},
              {"fxaa", s.fxaa},
              {"motion_blur", s.motionBlur},
              {"auto_exposure", s.autoExposure},
              {"tone_map", s.toneMap},
              {"vignette", s.vignette},
              {"grain", s.grain},
              {"chromatic_aberration", s.chromaticAberration},
              {"sharpen", s.sharpen},
              {"dof_blur", s.dofBlur},
              {"god_rays", s.godRays},
              {"lens_flare", s.lensFlare},
              {"contrast", s.contrast},
              {"saturation", s.saturation},
              {"gamma", s.gamma},
              {"bindings", s.bindings},
              {"custom_bools", s.customBools},
              {"custom_numbers", s.customNumbers},
              {"custom_strings", s.customStrings}};
    auto file = storage / "settings.json";
    auto temp = file;
    temp += ".tmp-" + newGuid();
    auto text = j.dump(2);
    std::ofstream out(temp, std::ios::binary);
    out.write(text.data(), text.size());
    out.close();
    if (!out)
      return false;
    fs::rename(temp, file);
    return true;
  } catch (...) {
    return false;
  }
}

bool loadSettingsFile(const fs::path &storage, GameSettings &s,
                      const Logger &log) {
  if (storage.empty())
    return false;
  try {
    auto file = storage / "settings.json";
    if (!fs::is_regular_file(file))
      return false;
    std::ifstream in(file);
    if (!in)
      return false;
    auto j = Json::parse(in);
    if (!j.is_object())
      return false;
    s.width = std::clamp(j.value("width", s.width), 640, 7680);
    s.height = std::clamp(j.value("height", s.height), 360, 4320);
    s.windowMode = std::clamp(j.value("window_mode", s.windowMode), 0, 2);
    s.vsync = j.value("vsync", s.vsync);
    s.fpsLimit = std::clamp(j.value("fps_limit", s.fpsLimit), 0, 1000);
    s.volume = std::clamp(j.value("volume", s.volume), 0.f, 1.f);
    s.sensitivity =
        std::clamp(j.value("sensitivity", s.sensitivity), 0.05f, 10.f);
    s.fov = std::clamp(j.value("fov", s.fov), 30.f, 120.f);
    s.shadows = j.value("shadows", s.shadows);
    s.exposure = std::clamp(j.value("exposure", s.exposure), 0.1f, 6.f);
    s.bloom = j.value("bloom", s.bloom);
    s.bloomIntensity =
        std::clamp(j.value("bloom_intensity", s.bloomIntensity), 0.f, 1.5f);
    s.fxaa = j.value("fxaa", s.fxaa);
    s.motionBlur = std::clamp(j.value("motion_blur", s.motionBlur), 0.f, 2.f);
    s.autoExposure = j.value("auto_exposure", s.autoExposure);
    s.toneMap = std::clamp(j.value("tone_map", s.toneMap), 0, 4);
    s.vignette = std::clamp(j.value("vignette", s.vignette), 0.f, 1.f);
    s.grain = std::clamp(j.value("grain", s.grain), 0.f, 0.15f);
    s.chromaticAberration = std::clamp(
        j.value("chromatic_aberration", s.chromaticAberration), 0.f, 1.f);
    s.sharpen = std::clamp(j.value("sharpen", s.sharpen), 0.f, 1.f);
    s.dofBlur = std::clamp(j.value("dof_blur", s.dofBlur), 0.f, 2.f);
    s.godRays = std::clamp(j.value("god_rays", s.godRays), 0.f, 2.f);
    s.lensFlare = std::clamp(j.value("lens_flare", s.lensFlare), 0.f, 2.f);
    s.contrast = std::clamp(j.value("contrast", s.contrast), 0.5f, 2.f);
    s.saturation = std::clamp(j.value("saturation", s.saturation), 0.f, 2.5f);
    s.gamma = std::clamp(j.value("gamma", s.gamma), 0.5f, 2.f);
    if (j.contains("bindings") && j["bindings"].is_object())
      s.bindings = j["bindings"].get<std::map<std::string, std::string>>();
    if (j.contains("custom_bools") && j["custom_bools"].is_object())
      s.customBools = j["custom_bools"].get<std::map<std::string, bool>>();
    if (j.contains("custom_numbers") && j["custom_numbers"].is_object())
      s.customNumbers =
          j["custom_numbers"].get<std::map<std::string, double>>();
    if (j.contains("custom_strings") && j["custom_strings"].is_object())
      s.customStrings =
          j["custom_strings"].get<std::map<std::string, std::string>>();
    return true;
  } catch (const std::exception &e) {
    if (log)
      log(std::string("settings.load: ") + e.what());
    return false;
  }
}

namespace uilua {
void registerSettingsBindings(lua_State *L, ScriptContext &ctx) {
  luaL_Reg settingsApi[] = {{"get", settingsGet},
                            {"set", settingsSet},
                            {"apply", settingsApply},
                            {"save", settingsSave},
                            {"load", settingsLoad},
                            {"resolutions", settingsResolutions},
                            {"graphics_presets", settingsPresets},
                            {nullptr, nullptr}};
  setOrExtendLib(L, "settings", settingsApi, ctx);
}
} // namespace uilua

} // namespace fr
