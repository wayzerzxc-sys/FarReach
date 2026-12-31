#include "internal.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <string>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {

ScriptContext &ectx(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}

entt::entity checkEntity(lua_State *L, int arg) {
  auto &reg = ectx(L).scene.entities;
  auto raw = luaL_checkinteger(L, arg);
  if (raw < 0 || raw > std::numeric_limits<uint32_t>::max())
    luaL_error(L, "Unknown object");
  auto e = static_cast<entt::entity>(static_cast<uint32_t>(raw));
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e) ||
      !reg.all_of<Identity, Transform>(e))
    luaL_error(L, "Unknown object");
  return e;
}

std::string lowerAscii(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return c < 128 ? char(std::tolower(c)) : char(c);
  });
  return s;
}

void pushColor(lua_State *L, const glm::vec3 &c) {
  lua_createtable(L, 3, 0);
  lua_pushnumber(L, c.r);
  lua_rawseti(L, -2, 1);
  lua_pushnumber(L, c.g);
  lua_rawseti(L, -2, 2);
  lua_pushnumber(L, c.b);
  lua_rawseti(L, -2, 3);
}

void setNum(lua_State *L, const char *k, double v) {
  lua_pushnumber(L, v);
  lua_setfield(L, -2, k);
}

void setBool(lua_State *L, const char *k, bool v) {
  lua_pushboolean(L, v ? 1 : 0);
  lua_setfield(L, -2, k);
}

void setColor(lua_State *L, const char *k, const glm::vec3 &c) {
  pushColor(L, c);
  lua_setfield(L, -2, k);
}

// Always call lua_absindex BEFORE pushing inside every table-reading helper!
bool readColor(lua_State *L, int idx, glm::vec3 &dst, float lo = 0.f,
               float hi = 100.f) {
  if (!lua_istable(L, idx))
    return false;
  idx = lua_absindex(L, idx);
  lua_rawgeti(L, idx, 1);
  lua_rawgeti(L, idx, 2);
  lua_rawgeti(L, idx, 3);
  bool ok = lua_isnumber(L, -3) && lua_isnumber(L, -2) && lua_isnumber(L, -1);
  if (ok) {
    float r = float(lua_tonumber(L, -3));
    float g = float(lua_tonumber(L, -2));
    float b = float(lua_tonumber(L, -1));
    if (std::isfinite(r) && std::isfinite(g) && std::isfinite(b)) {
      dst = {std::clamp(r, lo, hi), std::clamp(g, lo, hi),
             std::clamp(b, lo, hi)};
    } else {
      ok = false;
    }
  }
  lua_pop(L, 3);
  return ok;
}

void optColor(lua_State *L, int tbl, const char *k1, const char *k2,
              glm::vec3 &dst, float lo = 0.f, float hi = 100.f) {
  tbl = lua_absindex(L, tbl);
  lua_getfield(L, tbl, k1);
  if (!readColor(L, -1, dst, lo, hi) && k2) {
    lua_pop(L, 1);
    lua_getfield(L, tbl, k2);
    readColor(L, -1, dst, lo, hi);
  }
  lua_pop(L, 1);
}

void optFloat(lua_State *L, int tbl, const char *k1, const char *k2, float &dst,
              float lo, float hi) {
  tbl = lua_absindex(L, tbl);
  lua_getfield(L, tbl, k1);
  if (lua_isnumber(L, -1)) {
    double v = lua_tonumber(L, -1);
    if (std::isfinite(v))
      dst = std::clamp(float(v), lo, hi);
    lua_pop(L, 1);
    return;
  }
  lua_pop(L, 1);
  if (k2) {
    lua_getfield(L, tbl, k2);
    if (lua_isnumber(L, -1)) {
      double v = lua_tonumber(L, -1);
      if (std::isfinite(v))
        dst = std::clamp(float(v), lo, hi);
    }
    lua_pop(L, 1);
  }
}

void optBool(lua_State *L, int tbl, const char *k1, const char *k2, bool &dst) {
  tbl = lua_absindex(L, tbl);
  lua_getfield(L, tbl, k1);
  if (lua_isboolean(L, -1)) {
    dst = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    return;
  }
  lua_pop(L, 1);
  if (k2) {
    lua_getfield(L, tbl, k2);
    if (lua_isboolean(L, -1))
      dst = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
  }
}

void notifyEnv(SharedState &sh) {
  sh.envState.dirty = true;
  if (sh.onApplyFullEnv)
    sh.onApplyFullEnv(sh.envState);
}

int envGet(lua_State *L) {
  const auto &st = ectx(L).shared.envState;
  const auto &e = st.env;

  lua_createtable(L, 0, 35);
  setNum(L, "azimuth", st.azimuth);
  setNum(L, "elevation", st.elevation);
  setNum(L, "strength", st.strength);
  setNum(L, "exposure", st.exposure);
  setBool(L, "shadows", st.shadows);

  setColor(L, "sky_color", e.skyColor);
  setColor(L, "zenith_color", e.zenithColor);
  setColor(L, "horizon_color", e.horizonColor);
  setColor(L, "sun_color", e.sunColor);
  setNum(L, "cloud_coverage", e.cloudCoverage);
  setNum(L, "cloud_speed", e.cloudSpeed);
  setColor(L, "fog_color", e.fogColor);
  setNum(L, "fog_density", e.fogDensity);
  setNum(L, "fog_start", e.fogStart);
  setNum(L, "fog_height", e.fogHeight);
  setBool(L, "bloom", e.bloom);
  setNum(L, "bloom_threshold", e.bloomThreshold);
  setNum(L, "bloom_intensity", e.bloomIntensity);
  setNum(L, "contrast", e.contrast);
  setNum(L, "saturation", e.saturation);
  setNum(L, "temperature", e.temperature);
  setNum(L, "tint", e.tint);
  setNum(L, "gamma", e.gamma);
  setNum(L, "vignette", e.vignette);
  setNum(L, "grain", e.grain);
  setNum(L, "sharpen", e.sharpen);
  setNum(L, "god_rays", e.godRays);
  setBool(L, "ao_enabled", e.aoEnabled);
  setNum(L, "ao_intensity", e.aoIntensity);
  setNum(L, "stars_density", e.starsDensity);
  setNum(L, "stars_brightness", e.starsBrightness);
  setNum(L, "ground_wetness", e.groundWetness);
  setNum(L, "ground_roughness", e.groundRoughness);
  setNum(L, "ibl_intensity", e.iblIntensity);
  setBool(L, "auto_exposure", e.autoExposure);
  return 1;
}

int envSet(lua_State *L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  const int tbl = lua_absindex(L, 1);
  auto &sh = ectx(L).shared;
  auto &st = sh.envState;
  auto &e = st.env;

  optFloat(L, tbl, "azimuth", nullptr, st.azimuth, -360.f, 360.f);
  optFloat(L, tbl, "elevation", nullptr, st.elevation, -90.f, 90.f);
  optFloat(L, tbl, "strength", nullptr, st.strength, 0.f, 50.f);
  optFloat(L, tbl, "exposure", nullptr, st.exposure, 0.05f, 10.f);
  optBool(L, tbl, "shadows", nullptr, st.shadows);

  optColor(L, tbl, "sky_color", "skyColor", e.skyColor, 0.f, 20.f);
  optColor(L, tbl, "zenith_color", "zenithColor", e.zenithColor, 0.f, 20.f);
  optColor(L, tbl, "horizon_color", "horizonColor", e.horizonColor, 0.f, 20.f);
  optColor(L, tbl, "sun_color", "sunColor", e.sunColor, 0.f, 20.f);
  optFloat(L, tbl, "cloud_coverage", "cloudCoverage", e.cloudCoverage, 0.f, 1.f);
  optFloat(L, tbl, "cloud_speed", "cloudSpeed", e.cloudSpeed, -2.f, 2.f);
  optColor(L, tbl, "fog_color", "fogColor", e.fogColor, 0.f, 20.f);
  optFloat(L, tbl, "fog_density", "fogDensity", e.fogDensity, 0.f, 1.f);
  optFloat(L, tbl, "fog_start", "fogStart", e.fogStart, 0.f, 1000.f);
  optFloat(L, tbl, "fog_height", "fogHeight", e.fogHeight, 0.1f, 5000.f);
  optBool(L, tbl, "bloom", nullptr, e.bloom);
  optFloat(L, tbl, "bloom_threshold", "bloomThreshold", e.bloomThreshold, 0.f, 10.f);
  optFloat(L, tbl, "bloom_intensity", "bloomIntensity", e.bloomIntensity, 0.f, 3.f);
  optFloat(L, tbl, "contrast", nullptr, e.contrast, 0.1f, 3.f);
  optFloat(L, tbl, "saturation", nullptr, e.saturation, 0.f, 3.f);
  optFloat(L, tbl, "temperature", nullptr, e.temperature, -1.f, 1.f);
  optFloat(L, tbl, "tint", nullptr, e.tint, -1.f, 1.f);
  optFloat(L, tbl, "gamma", nullptr, e.gamma, 0.2f, 3.f);
  optFloat(L, tbl, "vignette", nullptr, e.vignette, 0.f, 2.f);
  optFloat(L, tbl, "grain", nullptr, e.grain, 0.f, 1.f);
  optFloat(L, tbl, "sharpen", nullptr, e.sharpen, 0.f, 2.f);
  optFloat(L, tbl, "god_rays", "godRays", e.godRays, 0.f, 3.f);
  optBool(L, tbl, "ao_enabled", "aoEnabled", e.aoEnabled);
  optFloat(L, tbl, "ao_intensity", "aoIntensity", e.aoIntensity, 0.f, 3.f);
  optFloat(L, tbl, "stars_density", "starsDensity", e.starsDensity, 0.f, 2.f);
  optFloat(L, tbl, "stars_brightness", "starsBrightness", e.starsBrightness, 0.f, 5.f);
  optFloat(L, tbl, "ground_wetness", "groundWetness", e.groundWetness, 0.f, 1.f);
  optFloat(L, tbl, "ground_roughness", "groundRoughness", e.groundRoughness, 0.02f, 1.f);
  optFloat(L, tbl, "ibl_intensity", "iblIntensity", e.iblIntensity, 0.f, 4.f);
  optBool(L, tbl, "auto_exposure", "autoExposure", e.autoExposure);

  notifyEnv(sh);
  return 0;
}

int envPreset(lua_State *L) {
  const auto &presets = stylePresets();
  const StylePreset *found = nullptr;

  if (lua_isinteger(L, 1)) {
    const lua_Integer idx = lua_tointeger(L, 1);
    if (idx >= 1 && static_cast<size_t>(idx) <= presets.size())
      found = &presets[static_cast<size_t>(idx - 1)];
  } else if (lua_isstring(L, 1)) {
    const std::string query = lua_tostring(L, 1);
    for (const auto &p : presets) {
      if (p.name == query) {
        found = &p;
        break;
      }
    }
    if (!found) {
      const std::string qlow = lowerAscii(query);
      for (const auto &p : presets) {
        if (lowerAscii(p.name) == qlow) {
          found = &p;
          break;
        }
      }
    }
  }

  if (!found) {
    lua_pushboolean(L, 0);
    return 1;
  }

  auto &sh = ectx(L).shared;
  sh.envState.env = found->env;
  sh.envState.azimuth = found->azimuth;
  sh.envState.elevation = found->elevation;
  sh.envState.strength = found->strength;
  sh.envState.exposure = found->exposure;
  sh.envState.shadows = found->shadows;
  notifyEnv(sh);

  lua_pushboolean(L, 1);
  return 1;
}

int lightGet(lua_State *L) {
  auto &reg = ectx(L).scene.entities;
  auto e = checkEntity(L, 1);
  const auto *lt = reg.try_get<Light>(e);
  if (!lt) {
    lua_pushnil(L);
    return 1;
  }
  const auto &id = reg.get<Identity>(e);
  lua_createtable(L, 0, 8);
  setBool(L, "enabled", id.enabled);
  lua_pushstring(L, lt->type == LightType::Spot ? "spot" : "point");
  lua_setfield(L, -2, "type");
  setColor(L, "color", lt->color);
  setNum(L, "power", lt->power);
  setNum(L, "radius", lt->radius);
  setNum(L, "inner_cone", lt->innerCone);
  setNum(L, "outer_cone", lt->outerCone);
  setBool(L, "shadows", lt->castShadows);
  return 1;
}

int lightSet(lua_State *L) {
  auto &reg = ectx(L).scene.entities;
  auto e = checkEntity(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  const int tbl = lua_absindex(L, 2);

  auto *lt = reg.try_get<Light>(e);
  if (!lt)
    return luaL_error(L, "Entity has no Light component");
  auto &id = reg.get<Identity>(e);

  optBool(L, tbl, "enabled", nullptr, id.enabled);
  lua_getfield(L, tbl, "type");
  if (lua_isinteger(L, -1)) {
    lt->type = std::clamp<int>(int(lua_tointeger(L, -1)), 0, 1) == 1
                   ? LightType::Spot
                   : LightType::Point;
  } else if (lua_isstring(L, -1)) {
    std::string s = lowerAscii(lua_tostring(L, -1));
    if (s == "spot")
      lt->type = LightType::Spot;
    else if (s == "point")
      lt->type = LightType::Point;
  }
  lua_pop(L, 1);

  optColor(L, tbl, "color", nullptr, lt->color, 0.f, 100.f);
  optFloat(L, tbl, "power", nullptr, lt->power, 0.f, 10000.f);
  optFloat(L, tbl, "radius", nullptr, lt->radius, 0.05f, 1000.f);
  optFloat(L, tbl, "inner_cone", "innerCone", lt->innerCone, 1.f, 89.f);
  optFloat(L, tbl, "outer_cone", "outerCone", lt->outerCone, 1.5f, 89.5f);
  if (lt->outerCone < lt->innerCone + 0.5f)
    lt->outerCone = std::clamp(lt->innerCone + 0.5f, 1.5f, 89.5f);
  optBool(L, tbl, "shadows", "cast_shadows", lt->castShadows);
  optBool(L, tbl, "castShadows", nullptr, lt->castShadows);
  return 0;
}

} // namespace

void bindEnvApis(lua_State *L, ScriptContext &ctx) {
  luaL_Reg envApi[] = {{"get", envGet},
                       {"set", envSet},
                       {"preset", envPreset},
                       {nullptr, nullptr}};
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, envApi, 1);
  lua_setglobal(L, "env");

  luaL_Reg lightApi[] = {{"get", lightGet},
                         {"set", lightSet},
                         {nullptr, nullptr}};
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, lightApi, 1);
  lua_setglobal(L, "light");
}

} // namespace fr
