#include "ui_lua_internal.hpp"
#include <algorithm>
#include <cctype>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr::uilua {

ScriptContext &ctxOf(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}

std::string lowerStr(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (unsigned char c : s)
    out.push_back(char(std::tolower(c)));
  return out;
}

uint64_t storeLuaCallback(lua_State *L, int idx) {
  if (!lua_isfunction(L, idx))
    return 0;
  static uint64_t seq = 1;
  uint64_t id = seq++;
  lua_getfield(L, LUA_REGISTRYINDEX, "_FR_UI_CALLBACKS");
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_setfield(L, LUA_REGISTRYINDEX, "_FR_UI_CALLBACKS");
  }
  lua_pushvalue(L, idx < 0 ? idx - 1 : idx);
  lua_rawseti(L, -2, lua_Integer(id));
  lua_pop(L, 1);
  return id;
}

std::optional<glm::vec4> readColor(lua_State *L, int idx) {
  int t = lua_type(L, idx);
  if (t == LUA_TSTRING)
    return parseColor(lua_tostring(L, idx));
  if (t != LUA_TTABLE)
    return std::nullopt;
  glm::vec4 c{0, 0, 0, 1};
  lua_getfield(L, idx, "r");
  if (lua_isnumber(L, -1)) {
    c.r = float(lua_tonumber(L, -1));
    lua_pop(L, 1);
    auto ch = [&](const char *k, float def) {
      lua_getfield(L, idx, k);
      float v = lua_isnumber(L, -1) ? float(lua_tonumber(L, -1)) : def;
      lua_pop(L, 1);
      return v;
    };
    c.g = ch("g", 0.f);
    c.b = ch("b", 0.f);
    c.a = ch("a", 1.f);
  } else {
    lua_pop(L, 1);
    lua_Integer n = luaL_len(L, idx);
    if (n < 3)
      return std::nullopt;
    for (int i = 0; i < 4 && i < n; ++i) {
      lua_rawgeti(L, idx, i + 1);
      c[i] = lua_isnumber(L, -1) ? float(lua_tonumber(L, -1))
                                 : (i == 3 ? 1.f : 0.f);
      lua_pop(L, 1);
    }
  }
  if (c.r > 1.f || c.g > 1.f || c.b > 1.f || c.a > 1.f)
    c /= 255.f;
  return glm::clamp(c, 0.f, 1.f);
}

std::optional<UILength> readLength(lua_State *L, int idx) {
  int t = lua_type(L, idx);
  if (t == LUA_TNUMBER)
    return UILength::px(float(lua_tonumber(L, idx)));
  if (t == LUA_TSTRING) {
    std::string s = lowerStr(lua_tostring(L, idx));
    if (s == "auto" || s == "fit" || s == "content")
      return UILength::automatic();
    try {
      if (!s.empty() && s.back() == '%')
        return UILength::pct(std::stof(s.substr(0, s.size() - 1)));
      return UILength::px(std::stof(s));
    } catch (...) {
      return std::nullopt;
    }
  }
  return std::nullopt;
}

UIEdges readEdges(lua_State *L, int idx) {
  UIEdges e;
  int t = lua_type(L, idx);
  if (t == LUA_TNUMBER)
    return UIEdges::all(float(lua_tonumber(L, idx)));
  if (t != LUA_TTABLE)
    return e;
  lua_Integer n = luaL_len(L, idx);
  auto at = [&](lua_Integer i) {
    lua_rawgeti(L, idx, i);
    float v = float(lua_tonumber(L, -1));
    lua_pop(L, 1);
    return v;
  };
  if (n == 2)
    return UIEdges::xy(at(1), at(2));
  if (n >= 4)
    return {at(1), at(2), at(3), at(4)};
  auto gf = [&](const char *k, float &dst) {
    lua_getfield(L, idx, k);
    if (lua_isnumber(L, -1))
      dst = float(lua_tonumber(L, -1));
    lua_pop(L, 1);
  };
  lua_getfield(L, idx, "x");
  if (lua_isnumber(L, -1))
    e.left = e.right = float(lua_tonumber(L, -1));
  lua_pop(L, 1);
  lua_getfield(L, idx, "y");
  if (lua_isnumber(L, -1))
    e.top = e.bottom = float(lua_tonumber(L, -1));
  lua_pop(L, 1);
  gf("left", e.left);
  gf("top", e.top);
  gf("right", e.right);
  gf("bottom", e.bottom);
  gf("l", e.left);
  gf("t", e.top);
  gf("r", e.right);
  gf("b", e.bottom);
  return e;
}

UIRadius readRadius(lua_State *L, int idx) {
  UIRadius r;
  if (lua_isnumber(L, idx))
    return UIRadius::all(std::max(0.f, float(lua_tonumber(L, idx))));
  if (!lua_istable(L, idx))
    return r;
  lua_Integer n = luaL_len(L, idx);
  if (n >= 4) {
    auto at = [&](lua_Integer i) {
      lua_rawgeti(L, idx, i);
      float v = std::max(0.f, float(lua_tonumber(L, -1)));
      lua_pop(L, 1);
      return v;
    };
    return {at(1), at(2), at(3), at(4)};
  }
  auto gf = [&](const char *k, float &dst) {
    lua_getfield(L, idx, k);
    if (lua_isnumber(L, -1))
      dst = std::max(0.f, float(lua_tonumber(L, -1)));
    lua_pop(L, 1);
  };
  gf("tl", r.tl);
  gf("tr", r.tr);
  gf("br", r.br);
  gf("bl", r.bl);
  return r;
}

UIAnchor readAnchor(lua_State *L, int idx) {
  if (lua_isstring(L, idx))
    return parseAnchorPreset(lua_tostring(L, idx));
  UIAnchor a{0, 0, 0, 0};
  if (!lua_istable(L, idx))
    return a;
  lua_Integer n = luaL_len(L, idx);
  auto at = [&](lua_Integer i) {
    lua_rawgeti(L, idx, i);
    float v = float(lua_tonumber(L, -1));
    lua_pop(L, 1);
    return v;
  };
  if (n == 2) {
    a.minX = a.maxX = at(1);
    a.minY = a.maxY = at(2);
    return a;
  }
  if (n >= 4)
    return {at(1), at(2), at(3), at(4)};
  auto gf = [&](const char *k, float &dst) {
    lua_getfield(L, idx, k);
    if (lua_isnumber(L, -1))
      dst = float(lua_tonumber(L, -1));
    lua_pop(L, 1);
  };
  gf("min_x", a.minX);
  gf("min_y", a.minY);
  gf("max_x", a.maxX);
  gf("max_y", a.maxY);
  return a;
}

glm::vec2 readPivot(lua_State *L, int idx) {
  if (lua_isstring(L, idx)) {
    auto a = parseAnchorPreset(lua_tostring(L, idx));
    return {a.minX, a.minY};
  }
  glm::vec2 p{0.f, 0.f};
  if (!lua_istable(L, idx))
    return p;
  if (luaL_len(L, idx) >= 2) {
    lua_rawgeti(L, idx, 1);
    p.x = float(lua_tonumber(L, -1));
    lua_pop(L, 1);
    lua_rawgeti(L, idx, 2);
    p.y = float(lua_tonumber(L, -1));
    lua_pop(L, 1);
    return p;
  }
  lua_getfield(L, idx, "x");
  if (lua_isnumber(L, -1))
    p.x = float(lua_tonumber(L, -1));
  lua_pop(L, 1);
  lua_getfield(L, idx, "y");
  if (lua_isnumber(L, -1))
    p.y = float(lua_tonumber(L, -1));
  lua_pop(L, 1);
  return p;
}

void setOrExtendLib(lua_State *L, const char *name, const void *regs,
                    ScriptContext &ctx) {
  lua_getglobal(L, name);
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_setglobal(L, name);
  }
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, static_cast<const luaL_Reg *>(regs), 1);
  lua_pop(L, 1);
}

} // namespace fr::uilua
