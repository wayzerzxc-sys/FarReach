#include "audio.hpp"
#include "internal.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <json.hpp>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {
using Json = nlohmann::json;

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

uint64_t nextCallbackId() {
  static uint64_t seq = 1;
  return seq++;
}

uint64_t storeLuaCallback(lua_State *L, int idx) {
  if (!lua_isfunction(L, idx))
    return 0;
  uint64_t id = nextCallbackId();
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
  if (t == LUA_TSTRING) {
    return parseColor(lua_tostring(L, idx));
  }
  if (t == LUA_TTABLE) {
    glm::vec4 c{0, 0, 0, 1};
    lua_getfield(L, idx, "r");
    if (lua_isnumber(L, -1)) {
      c.r = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      lua_getfield(L, idx, "g");
      c.g = lua_isnumber(L, -1) ? float(lua_tonumber(L, -1)) : 0.f;
      lua_pop(L, 1);
      lua_getfield(L, idx, "b");
      c.b = lua_isnumber(L, -1) ? float(lua_tonumber(L, -1)) : 0.f;
      lua_pop(L, 1);
      lua_getfield(L, idx, "a");
      c.a = lua_isnumber(L, -1) ? float(lua_tonumber(L, -1)) : 1.f;
      lua_pop(L, 1);
    } else {
      lua_pop(L, 1);
      lua_Integer n = luaL_len(L, idx);
      if (n < 3)
        return std::nullopt;
      for (int i = 0; i < 4 && i < n; ++i) {
        lua_rawgeti(L, idx, i + 1);
        c[i] = lua_isnumber(L, -1) ? float(lua_tonumber(L, -1)) : (i == 3 ? 1.f : 0.f);
        lua_pop(L, 1);
      }
    }
    if (c.r > 1.f || c.g > 1.f || c.b > 1.f || c.a > 1.f)
      c /= 255.f;
    return glm::clamp(c, 0.f, 1.f);
  }
  return std::nullopt;
}

std::optional<UILength> readLength(lua_State *L, int idx) {
  int t = lua_type(L, idx);
  if (t == LUA_TNUMBER)
    return UILength::px(float(lua_tonumber(L, idx)));
  if (t == LUA_TSTRING) {
    std::string s = lowerStr(lua_tostring(L, idx));
    if (s == "auto" || s == "fit" || s == "content")
      return UILength::automatic();
    if (!s.empty() && s.back() == '%') {
      try {
        return UILength::pct(std::stof(s.substr(0, s.size() - 1)));
      } catch (...) {
        return std::nullopt;
      }
    }
    try {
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
  if (t == LUA_TTABLE) {
    lua_Integer n = luaL_len(L, idx);
    if (n == 2) {
      lua_rawgeti(L, idx, 1);
      float x = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      lua_rawgeti(L, idx, 2);
      float y = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      return UIEdges::xy(x, y);
    }
    if (n >= 4) {
      lua_rawgeti(L, idx, 1);
      e.left = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      lua_rawgeti(L, idx, 2);
      e.top = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      lua_rawgeti(L, idx, 3);
      e.right = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      lua_rawgeti(L, idx, 4);
      e.bottom = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      return e;
    }
    auto gf = [&](const char *k, float &dst) {
      lua_getfield(L, idx, k);
      if (lua_isnumber(L, -1))
        dst = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
    };
    float x = 0.f, y = 0.f;
    lua_getfield(L, idx, "x");
    if (lua_isnumber(L, -1)) {
      x = float(lua_tonumber(L, -1));
      e.left = e.right = x;
    }
    lua_pop(L, 1);
    lua_getfield(L, idx, "y");
    if (lua_isnumber(L, -1)) {
      y = float(lua_tonumber(L, -1));
      e.top = e.bottom = y;
    }
    lua_pop(L, 1);
    gf("left", e.left);
    gf("top", e.top);
    gf("right", e.right);
    gf("bottom", e.bottom);
    gf("l", e.left);
    gf("t", e.top);
    gf("r", e.right);
    gf("b", e.bottom);
  }
  return e;
}

UIRadius readRadius(lua_State *L, int idx) {
  UIRadius r;
  if (lua_isnumber(L, idx))
    return UIRadius::all(std::max(0.f, float(lua_tonumber(L, idx))));
  if (lua_istable(L, idx)) {
    lua_Integer n = luaL_len(L, idx);
    if (n >= 4) {
      lua_rawgeti(L, idx, 1);
      r.tl = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      lua_rawgeti(L, idx, 2);
      r.tr = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      lua_rawgeti(L, idx, 3);
      r.br = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      lua_rawgeti(L, idx, 4);
      r.bl = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      return r;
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
  }
  return r;
}

UIAnchor readAnchor(lua_State *L, int idx) {
  if (lua_isstring(L, idx))
    return parseAnchorPreset(lua_tostring(L, idx));
  if (lua_istable(L, idx)) {
    UIAnchor a{0, 0, 0, 0};
    lua_Integer n = luaL_len(L, idx);
    if (n == 2) {
      lua_rawgeti(L, idx, 1);
      a.minX = a.maxX = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      lua_rawgeti(L, idx, 2);
      a.minY = a.maxY = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      return a;
    }
    if (n >= 4) {
      lua_rawgeti(L, idx, 1);
      a.minX = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      lua_rawgeti(L, idx, 2);
      a.minY = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      lua_rawgeti(L, idx, 3);
      a.maxX = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      lua_rawgeti(L, idx, 4);
      a.maxY = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
      return a;
    }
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
  return {0, 0, 0, 0};
}

glm::vec2 readPivot(lua_State *L, int idx) {
  if (lua_isstring(L, idx)) {
    auto a = parseAnchorPreset(lua_tostring(L, idx));
    return {a.minX, a.minY};
  }
  if (lua_istable(L, idx)) {
    glm::vec2 p{0.f, 0.f};
    lua_Integer n = luaL_len(L, idx);
    if (n >= 2) {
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
  return {0.f, 0.f};
}

void readStyleProps(lua_State *L, int idx, UIStyleProps &p) {
  if (!lua_istable(L, idx))
    return;
  idx = lua_absindex(L, idx);

  auto colField = [&](const char *k, std::optional<glm::vec4> &dst) {
    lua_getfield(L, idx, k);
    if (!lua_isnil(L, -1)) {
      if (auto c = readColor(L, -1))
        dst = *c;
    }
    lua_pop(L, 1);
  };
  auto numField = [&](const char *k, std::optional<float> &dst) {
    lua_getfield(L, idx, k);
    if (lua_isnumber(L, -1))
      dst = float(lua_tonumber(L, -1));
    lua_pop(L, 1);
  };
  auto boolField = [&](const char *k, std::optional<bool> &dst) {
    lua_getfield(L, idx, k);
    if (lua_isboolean(L, -1))
      dst = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
  };
  auto strField = [&](const char *k, std::optional<std::string> &dst) {
    lua_getfield(L, idx, k);
    if (lua_isstring(L, -1))
      dst = lua_tostring(L, -1);
    lua_pop(L, 1);
  };

  colField("background", p.background);
  colField("bg", p.background);
  colField("background_end", p.backgroundEnd);
  colField("bg_end", p.backgroundEnd);
  numField("gradient_angle", p.gradientAngle);
  colField("color", p.color);
  colField("text_color", p.color);
  colField("border_color", p.borderColor);
  colField("accent", p.accent);
  colField("icon_color", p.iconColor);
  colField("track_color", p.trackColor);
  colField("thumb_color", p.thumbColor);
  colField("backdrop_color", p.backdropColor);
  colField("backdrop", p.backdropColor);
  colField("tint", p.tint);

  numField("opacity", p.opacity);
  numField("alpha", p.opacity);
  numField("border_width", p.borderWidth);
  numField("border", p.borderWidth);
  numField("spacing", p.spacing);
  numField("gap", p.spacing);
  numField("font_size", p.fontSize);
  numField("line_height", p.lineHeight);
  numField("icon_size", p.iconSize);
  numField("slice_scale", p.sliceScale);
  numField("scale", p.scale);
  numField("scale_x", p.scaleX);
  numField("scale_y", p.scaleY);
  numField("offset_x", p.offsetX);
  numField("offset_y", p.offsetY);
  numField("transition", p.transition);
  numField("thumb_size", p.thumbSize);
  numField("bar_height", p.barHeight);
  numField("min_width", p.minWidth);
  numField("min_height", p.minHeight);
  numField("max_width", p.maxWidth);
  numField("max_height", p.maxHeight);

  boolField("bold", p.bold);
  boolField("wrap", p.wrap);

  strField("font", p.font);
  strField("image", p.image);
  strField("background_image", p.backgroundImage);
  strField("bg_image", p.backgroundImage);
  strField("icon", p.icon);
  strField("transition_easing", p.transitionEasing);

  lua_getfield(L, idx, "z_index");
  if (lua_isnumber(L, -1))
    p.zIndex = int(lua_tointeger(L, -1));
  lua_pop(L, 1);

  lua_getfield(L, idx, "radius");
  if (!lua_isnil(L, -1))
    p.radius = readRadius(L, -1);
  lua_pop(L, 1);
  lua_getfield(L, idx, "border_radius");
  if (!lua_isnil(L, -1))
    p.radius = readRadius(L, -1);
  lua_pop(L, 1);

  lua_getfield(L, idx, "padding");
  if (!lua_isnil(L, -1))
    p.padding = readEdges(L, -1);
  lua_pop(L, 1);
  lua_getfield(L, idx, "padding_x");
  if (lua_isnumber(L, -1)) {
    float px = float(lua_tonumber(L, -1));
    if (!p.padding)
      p.padding = UIEdges{};
    p.padding->left = p.padding->right = px;
  }
  lua_pop(L, 1);
  lua_getfield(L, idx, "padding_y");
  if (lua_isnumber(L, -1)) {
    float py = float(lua_tonumber(L, -1));
    if (!p.padding)
      p.padding = UIEdges{};
    p.padding->top = p.padding->bottom = py;
  }
  lua_pop(L, 1);

  lua_getfield(L, idx, "margin");
  if (!lua_isnil(L, -1))
    p.margin = readEdges(L, -1);
  lua_pop(L, 1);

  lua_getfield(L, idx, "nine_slice");
  if (!lua_isnil(L, -1))
    p.nineSlice = readEdges(L, -1);
  lua_pop(L, 1);

  lua_getfield(L, idx, "text_align");
  if (lua_isstring(L, -1))
    p.textAlign = parseAlign(lua_tostring(L, -1));
  lua_pop(L, 1);

  lua_getfield(L, idx, "valign");
  if (lua_isstring(L, -1))
    p.valign = parseAlign(lua_tostring(L, -1));
  lua_pop(L, 1);

  lua_getfield(L, idx, "icon_position");
  if (lua_isstring(L, -1))
    p.iconPos = parseIconPos(lua_tostring(L, -1));
  lua_pop(L, 1);

  lua_getfield(L, idx, "image_fit");
  if (lua_isstring(L, -1))
    p.imageFit = parseImageFit(lua_tostring(L, -1));
  lua_pop(L, 1);

  lua_getfield(L, idx, "width");
  if (!lua_isnil(L, -1))
    p.width = readLength(L, -1);
  lua_pop(L, 1);

  lua_getfield(L, idx, "height");
  if (!lua_isnil(L, -1))
    p.height = readLength(L, -1);
  lua_pop(L, 1);

  // gradient = { from = ..., to = ..., angle = ... | direction = "horizontal"/"vertical" }
  lua_getfield(L, idx, "gradient");
  if (lua_istable(L, -1)) {
    int gi = lua_absindex(L, -1);
    lua_getfield(L, gi, "from");
    if (auto c = readColor(L, -1))
      p.background = *c;
    lua_pop(L, 1);
    lua_getfield(L, gi, "to");
    if (auto c = readColor(L, -1))
      p.backgroundEnd = *c;
    lua_pop(L, 1);
    if (!p.background && !p.backgroundEnd && luaL_len(L, gi) >= 2) {
      lua_rawgeti(L, gi, 1);
      if (auto c = readColor(L, -1))
        p.background = *c;
      lua_pop(L, 1);
      lua_rawgeti(L, gi, 2);
      if (auto c = readColor(L, -1))
        p.backgroundEnd = *c;
      lua_pop(L, 1);
    }
    lua_getfield(L, gi, "angle");
    if (lua_isnumber(L, -1))
      p.gradientAngle = float(lua_tonumber(L, -1));
    lua_pop(L, 1);
    lua_getfield(L, gi, "direction");
    if (lua_isstring(L, -1)) {
      std::string dir = lowerStr(lua_tostring(L, -1));
      if (dir == "horizontal" || dir == "h")
        p.gradientAngle = 0.f;
      else if (dir == "vertical" || dir == "v")
        p.gradientAngle = 90.f;
      else if (dir == "diagonal" || dir == "diag")
        p.gradientAngle = 45.f;
    }
    lua_pop(L, 1);
  }
  lua_pop(L, 1);

  // shadow = bool | { offset_x, offset_y, blur, spread, color }
  lua_getfield(L, idx, "shadow");
  if (lua_isboolean(L, -1)) {
    UIShadow sh;
    sh.enabled = lua_toboolean(L, -1) != 0;
    p.shadow = sh;
  } else if (lua_istable(L, -1)) {
    int si = lua_absindex(L, -1);
    UIShadow sh;
    sh.enabled = true;
    auto gf = [&](const char *k, float &dst) {
      lua_getfield(L, si, k);
      if (lua_isnumber(L, -1))
        dst = float(lua_tonumber(L, -1));
      lua_pop(L, 1);
    };
    gf("offset_x", sh.offsetX);
    gf("offset_y", sh.offsetY);
    gf("x", sh.offsetX);
    gf("y", sh.offsetY);
    gf("blur", sh.blur);
    gf("spread", sh.spread);
    lua_getfield(L, si, "color");
    if (auto c = readColor(L, -1))
      sh.color = *c;
    lua_pop(L, 1);
    lua_getfield(L, si, "enabled");
    if (lua_isboolean(L, -1))
      sh.enabled = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    p.shadow = sh;
  }
  lua_pop(L, 1);

  // glow = bool | { size, color, intensity }
  lua_getfield(L, idx, "glow");
  if (lua_isboolean(L, -1)) {
    UIGlow gl;
    gl.enabled = lua_toboolean(L, -1) != 0;
    p.glow = gl;
  } else if (lua_istable(L, -1)) {
    int gi = lua_absindex(L, -1);
    UIGlow gl;
    gl.enabled = true;
    lua_getfield(L, gi, "size");
    if (lua_isnumber(L, -1))
      gl.size = std::max(0.f, float(lua_tonumber(L, -1)));
    lua_pop(L, 1);
    lua_getfield(L, gi, "intensity");
    if (lua_isnumber(L, -1))
      gl.intensity = std::max(0.f, float(lua_tonumber(L, -1)));
    lua_pop(L, 1);
    lua_getfield(L, gi, "color");
    if (auto c = readColor(L, -1))
      gl.color = *c;
    lua_pop(L, 1);
    lua_getfield(L, gi, "enabled");
    if (lua_isboolean(L, -1))
      gl.enabled = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    p.glow = gl;
  }
  lua_pop(L, 1);
}

void readStyle(lua_State *L, int idx, UIStyle &st) {
  if (!lua_istable(L, idx))
    return;
  idx = lua_absindex(L, idx);
  readStyleProps(L, idx, st.base);
  for (size_t i = 0; i < size_t(UIState::Count); ++i) {
    lua_getfield(L, idx, stateName(UIState(i)));
    if (lua_istable(L, -1))
      readStyleProps(L, -1, st.states[i]);
    lua_pop(L, 1);
  }
  // Alias "active" -> pressed
  lua_getfield(L, idx, "active");
  if (lua_istable(L, -1))
    readStyleProps(L, -1, st.states[size_t(UIState::Pressed)]);
  lua_pop(L, 1);
}

UITheme readThemeTable(lua_State *L, int idx, const UITheme &base) {
  idx = lua_absindex(L, idx);
  UITheme th = base;
  lua_getfield(L, idx, "name");
  if (lua_isstring(L, -1))
    th.name = lua_tostring(L, -1);
  lua_pop(L, 1);

  readStyle(L, idx, th.global);

  lua_getfield(L, idx, "reference_resolution");
  if (lua_istable(L, -1)) {
    if (luaL_len(L, -1) >= 2) {
      lua_rawgeti(L, -1, 1);
      th.refWidth = std::max(100.f, float(lua_tonumber(L, -1)));
      lua_pop(L, 1);
      lua_rawgeti(L, -1, 2);
      th.refHeight = std::max(100.f, float(lua_tonumber(L, -1)));
      lua_pop(L, 1);
    } else {
      lua_getfield(L, -1, "width");
      if (lua_isnumber(L, -1))
        th.refWidth = std::max(100.f, float(lua_tonumber(L, -1)));
      lua_pop(L, 1);
      lua_getfield(L, -1, "height");
      if (lua_isnumber(L, -1))
        th.refHeight = std::max(100.f, float(lua_tonumber(L, -1)));
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);

  lua_getfield(L, idx, "scale_mode");
  if (lua_isstring(L, -1)) {
    if (auto sm = parseScaleMode(lua_tostring(L, -1)))
      th.scaleMode = *sm;
  }
  lua_pop(L, 1);

  lua_getfield(L, idx, "transition");
  if (lua_isnumber(L, -1))
    th.transition = std::max(0.f, float(lua_tonumber(L, -1)));
  lua_pop(L, 1);

  for (size_t i = 0; i < size_t(UIWidgetType::Count); ++i) {
    lua_getfield(L, idx, widgetTypeName(UIWidgetType(i)));
    if (lua_istable(L, -1))
      readStyle(L, -1, th.byType[i]);
    lua_pop(L, 1);
  }
  return th;
}

std::string createOrUpdateWidget(lua_State *L, ScriptContext &ctx,
                                 UIWidgetType type, int tblIdx,
                                 const std::string &forcedParent = {});

void applyWidgetTable(lua_State *L, ScriptContext &ctx, UIWidget &w, int idx) {
  idx = lua_absindex(L, idx);

  // Style properties (including inline state overrides normal/hover/pressed/focused/disabled/selected)
  readStyle(L, idx, w.inlineStyle);

  // Apply explicit size/constraint props on widget
  lua_getfield(L, idx, "width");
  if (!lua_isnil(L, -1))
    if (auto len = readLength(L, -1))
      w.width = *len;
  lua_pop(L, 1);
  lua_getfield(L, idx, "height");
  if (!lua_isnil(L, -1))
    if (auto len = readLength(L, -1))
      w.height = *len;
  lua_pop(L, 1);
  lua_getfield(L, idx, "x");
  if (!lua_isnil(L, -1))
    if (auto len = readLength(L, -1))
      w.x = *len;
  lua_pop(L, 1);
  lua_getfield(L, idx, "y");
  if (!lua_isnil(L, -1))
    if (auto len = readLength(L, -1))
      w.y = *len;
  lua_pop(L, 1);
  lua_getfield(L, idx, "width_pct");
  if (lua_isnumber(L, -1))
    w.width = UILength::pct(float(lua_tonumber(L, -1)));
  lua_pop(L, 1);
  lua_getfield(L, idx, "height_pct");
  if (lua_isnumber(L, -1))
    w.height = UILength::pct(float(lua_tonumber(L, -1)));
  lua_pop(L, 1);
  lua_getfield(L, idx, "fit_content");
  if (lua_toboolean(L, -1)) {
    w.width = UILength::automatic();
    w.height = UILength::automatic();
  }
  lua_pop(L, 1);

  auto numOpt = [&](const char *k, float &dst) {
    lua_getfield(L, idx, k);
    if (lua_isnumber(L, -1))
      dst = float(lua_tonumber(L, -1));
    lua_pop(L, 1);
  };
  auto boolOpt = [&](const char *k, bool &dst) {
    lua_getfield(L, idx, k);
    if (lua_isboolean(L, -1))
      dst = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
  };
  auto strOpt = [&](const char *k, std::string &dst) {
    lua_getfield(L, idx, k);
    if (lua_isstring(L, -1))
      dst = lua_tostring(L, -1);
    lua_pop(L, 1);
  };

  numOpt("min_width", w.minWidth);
  numOpt("min_height", w.minHeight);
  numOpt("max_width", w.maxWidth);
  numOpt("max_height", w.maxHeight);
  numOpt("cell_width", w.cellWidth);
  numOpt("cell_height", w.cellHeight);

  lua_getfield(L, idx, "columns");
  if (lua_isnumber(L, -1))
    w.columns = std::max(1, int(lua_tointeger(L, -1)));
  lua_pop(L, 1);
  lua_getfield(L, idx, "z_index");
  if (lua_isnumber(L, -1))
    w.zIndex = int(lua_tointeger(L, -1));
  lua_pop(L, 1);

  lua_getfield(L, idx, "anchor");
  if (!lua_isnil(L, -1))
    w.anchor = readAnchor(L, -1);
  lua_pop(L, 1);
  lua_getfield(L, idx, "pivot");
  if (!lua_isnil(L, -1))
    w.pivot = readPivot(L, -1);
  lua_pop(L, 1);

  lua_getfield(L, idx, "layout");
  if (lua_isstring(L, -1))
    if (auto lm = parseLayoutMode(lua_tostring(L, -1)))
      w.layout = *lm;
  lua_pop(L, 1);

  lua_getfield(L, idx, "align");
  if (lua_isstring(L, -1)) {
    if (auto al = parseAlign(lua_tostring(L, -1))) {
      w.align = *al;
      if (w.type == UIWidgetType::Text || w.type == UIWidgetType::RichText ||
          w.type == UIWidgetType::Button)
        w.inlineStyle.base.textAlign = *al;
    }
  }
  lua_pop(L, 1);

  lua_getfield(L, idx, "valign");
  if (lua_isstring(L, -1)) {
    if (auto va = parseAlign(lua_tostring(L, -1))) {
      w.valign = *va;
      w.inlineStyle.base.valign = *va;
    }
  }
  lua_pop(L, 1);

  // Named style(s): style = "danger" or style = {"card", "danger"}
  lua_getfield(L, idx, "style");
  if (lua_isstring(L, -1)) {
    w.styleNames = {lua_tostring(L, -1)};
  } else if (lua_istable(L, -1)) {
    w.styleNames.clear();
    lua_Integer n = luaL_len(L, -1);
    for (lua_Integer i = 1; i <= n; ++i) {
      lua_rawgeti(L, -1, i);
      if (lua_isstring(L, -1))
        w.styleNames.emplace_back(lua_tostring(L, -1));
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);

  boolOpt("visible", w.visible);
  boolOpt("enabled", w.enabled);
  boolOpt("focusable", w.focusable);
  boolOpt("clip", w.clip);
  boolOpt("interactive", w.interactive);
  boolOpt("selected", w.selected);
  boolOpt("password", w.password);
  boolOpt("read_only", w.readOnly);
  boolOpt("draggable", w.draggable);
  boolOpt("droppable", w.droppable);
  boolOpt("show_value", w.showValue);
  boolOpt("close_on_esc", w.closeOnEsc);
  boolOpt("close_on_backdrop", w.closeOnBackdrop);
  boolOpt("show_close_button", w.showCloseButton);
  boolOpt("horizontal", w.horizontal);

  lua_getfield(L, idx, "vertical");
  if (lua_isboolean(L, -1) && lua_toboolean(L, -1))
    w.horizontal = false;
  lua_pop(L, 1);

  lua_getfield(L, idx, "open");
  if (lua_isboolean(L, -1)) {
    bool open = lua_toboolean(L, -1) != 0;
    if (w.type == UIWidgetType::Modal) {
      w.modalOpen = open;
      w.visible = open;
    } else if (w.type == UIWidgetType::Dropdown) {
      w.dropdownOpen = open;
    }
  }
  lua_pop(L, 1);

  lua_getfield(L, idx, "blocks_input");
  if (lua_isboolean(L, -1)) {
    w.blocksInput = lua_toboolean(L, -1) != 0;
    w.blocksInputExplicit = true;
  }
  lua_pop(L, 1);

  lua_getfield(L, idx, "show_cursor");
  if (lua_isboolean(L, -1)) {
    w.showCursor = lua_toboolean(L, -1) != 0;
    w.showCursorExplicit = true;
  }
  lua_pop(L, 1);

  strOpt("text", w.text);
  strOpt("title", w.text);
  strOpt("label", w.text);
  strOpt("placeholder", w.placeholder);
  strOpt("tooltip", w.tooltipText);
  strOpt("target", w.tooltipFor);
  strOpt("for_id", w.tooltipFor);
  strOpt("group", w.group);
  strOpt("drag_payload", w.dragPayload);
  strOpt("format", w.valueFormat);

  numOpt("min", w.minValue);
  numOpt("max", w.maxValue);
  numOpt("step", w.step);
  lua_getfield(L, idx, "value");
  if (lua_isnumber(L, -1)) {
    w.value = float(lua_tonumber(L, -1));
  } else if (lua_isboolean(L, -1)) {
    w.checked = lua_toboolean(L, -1) != 0;
    w.selected = w.checked;
  } else if (lua_isstring(L, -1) && w.type == UIWidgetType::Input) {
    w.text = lua_tostring(L, -1);
    w.caret = w.text.size();
  }
  lua_pop(L, 1);

  lua_getfield(L, idx, "checked");
  if (lua_isboolean(L, -1)) {
    w.checked = lua_toboolean(L, -1) != 0;
    w.selected = w.checked;
  }
  lua_pop(L, 1);

  lua_getfield(L, idx, "max_length");
  if (lua_isnumber(L, -1))
    w.maxLength = std::max(1, int(lua_tointeger(L, -1)));
  lua_pop(L, 1);

  lua_getfield(L, idx, "items");
  if (lua_istable(L, -1)) {
    w.items.clear();
    lua_Integer n = luaL_len(L, -1);
    for (lua_Integer i = 1; i <= n; ++i) {
      lua_rawgeti(L, -1, i);
      if (lua_isstring(L, -1))
        w.items.emplace_back(lua_tostring(L, -1));
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);
  lua_getfield(L, idx, "options");
  if (lua_istable(L, -1)) {
    w.items.clear();
    lua_Integer n = luaL_len(L, -1);
    for (lua_Integer i = 1; i <= n; ++i) {
      lua_rawgeti(L, -1, i);
      if (lua_isstring(L, -1))
        w.items.emplace_back(lua_tostring(L, -1));
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);
  lua_getfield(L, idx, "tabs");
  if (lua_istable(L, -1)) {
    w.items.clear();
    lua_Integer n = luaL_len(L, -1);
    for (lua_Integer i = 1; i <= n; ++i) {
      lua_rawgeti(L, -1, i);
      if (lua_isstring(L, -1))
        w.items.emplace_back(lua_tostring(L, -1));
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);

  lua_getfield(L, idx, "selected_index");
  if (lua_isnumber(L, -1))
    w.selectedIndex = std::max(0, int(lua_tointeger(L, -1)) - 1);
  lua_pop(L, 1);
  lua_getfield(L, idx, "active_tab");
  if (lua_isnumber(L, -1))
    w.selectedIndex = std::max(0, int(lua_tointeger(L, -1)) - 1);
  lua_pop(L, 1);

  // Event callbacks
  static constexpr const char *kEvents[] = {
      "on_click",  "on_hover",      "on_enter",   "on_leave",
      "on_press",  "on_release",    "on_change",  "on_submit",
      "on_focus",  "on_blur",       "on_drag_start", "on_drag",
      "on_drop",   "on_close"};
  for (const char *ev : kEvents) {
    lua_getfield(L, idx, ev);
    if (lua_isfunction(L, -1)) {
      w.callbacks[ev] = storeLuaCallback(L, -1);
    } else if (lua_isboolean(L, -1) && !lua_toboolean(L, -1)) {
      w.callbacks.erase(ev);
    }
    lua_pop(L, 1);
  }

  // Parent
  lua_getfield(L, idx, "parent");
  if (lua_isstring(L, -1)) {
    ctx.shared.ui.reparent(w.id, lua_tostring(L, -1));
  }
  lua_pop(L, 1);

  // Nested children tables: children = { { type = "button", ... }, ... }
  lua_getfield(L, idx, "children");
  if (lua_istable(L, -1)) {
    std::string myId = w.id;
    lua_Integer n = luaL_len(L, -1);
    for (lua_Integer i = 1; i <= n; ++i) {
      lua_rawgeti(L, -1, i);
      if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "type");
        UIWidgetType ctype = UIWidgetType::Panel;
        if (lua_isstring(L, -1))
          if (auto pt = parseWidgetType(lua_tostring(L, -1)))
            ctype = *pt;
        lua_pop(L, 1);
        createOrUpdateWidget(L, ctx, ctype, -1, myId);
      }
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);

  ctx.shared.ui.markStylesDirty();
}

std::string createOrUpdateWidget(lua_State *L, ScriptContext &ctx,
                                 UIWidgetType type, int tblIdx,
                                 const std::string &forcedParent) {
  tblIdx = lua_absindex(L, tblIdx);
  std::string id;
  lua_getfield(L, tblIdx, "id");
  if (lua_isstring(L, -1))
    id = lua_tostring(L, -1);
  lua_pop(L, 1);
  if (id.empty())
    id = ctx.shared.ui.nextAutoId(type);
  auto &w = ctx.shared.ui.upsert(id, type, ctx.id, ctx.scriptEpoch);
  if (!forcedParent.empty())
    ctx.shared.ui.reparent(id, forcedParent);
  applyWidgetTable(L, ctx, w, tblIdx);
  return id;
}

template <UIWidgetType T> int uiMakeWidget(lua_State *L) {
  auto &ctx = ctxOf(L);
  luaL_checktype(L, 1, LUA_TTABLE);
  auto id = createOrUpdateWidget(L, ctx, T, 1);
  lua_pushlstring(L, id.data(), id.size());
  return 1;
}

// ---- Theme / Style Lua API ----
int uiTheme(lua_State *L) {
  auto &ui = ctxOf(L).shared.ui;
  if (lua_isstring(L, 1)) {
    lua_pushboolean(L, ui.switchTheme(lua_tostring(L, 1)));
    return 1;
  }
  luaL_checktype(L, 1, LUA_TTABLE);
  UITheme th = readThemeTable(L, 1, defaultUITheme());
  ui.setTheme(std::move(th));
  lua_pushboolean(L, 1);
  return 1;
}

int uiRegisterTheme(lua_State *L) {
  auto &ui = ctxOf(L).shared.ui;
  std::string name = luaL_checkstring(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  UITheme th = readThemeTable(L, 2, defaultUITheme());
  th.name = name;
  ui.registerTheme(name, std::move(th));
  return 0;
}

int uiGetTheme(lua_State *L) {
  auto &ui = ctxOf(L).shared.ui;
  const auto &n = ui.theme().name;
  lua_pushlstring(L, n.data(), n.size());
  return 1;
}

int uiStyle(lua_State *L) {
  auto &ui = ctxOf(L).shared.ui;
  std::string name = luaL_checkstring(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  UIStyle st;
  readStyle(L, 2, st);
  ui.setStyle(name, std::move(st));
  return 0;
}

// ---- Widget CRUD / Query ----
int uiSet(lua_State *L) {
  auto &ctx = ctxOf(L);
  std::string id = luaL_checkstring(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  auto *w = ctx.shared.ui.find(id);
  if (!w) {
    lua_pushboolean(L, 0);
    return 1;
  }
  applyWidgetTable(L, ctx, *w, 2);
  lua_pushboolean(L, 1);
  return 1;
}

int uiGet(lua_State *L) {
  auto &ui = ctxOf(L).shared.ui;
  std::string id = luaL_checkstring(L, 1);
  const auto *w = ui.find(id);
  if (!w) {
    lua_pushnil(L);
    return 1;
  }
  lua_newtable(L);
  lua_pushstring(L, w->id.c_str());
  lua_setfield(L, -2, "id");
  lua_pushstring(L, widgetTypeName(w->type));
  lua_setfield(L, -2, "type");
  lua_pushstring(L, w->text.c_str());
  lua_setfield(L, -2, "text");
  lua_pushnumber(L, w->value);
  lua_setfield(L, -2, "value");
  lua_pushboolean(L, w->checked);
  lua_setfield(L, -2, "checked");
  lua_pushboolean(L, w->visible);
  lua_setfield(L, -2, "visible");
  lua_pushboolean(L, w->enabled);
  lua_setfield(L, -2, "enabled");
  lua_pushboolean(L, w->hovered);
  lua_setfield(L, -2, "hovered");
  lua_pushboolean(L, w->pressed);
  lua_setfield(L, -2, "pressed");
  lua_pushboolean(L, w->focused);
  lua_setfield(L, -2, "focused");
  lua_pushboolean(L, w->modalOpen);
  lua_setfield(L, -2, "open");
  lua_pushinteger(L, w->selectedIndex + 1);
  lua_setfield(L, -2, "selected_index");
  lua_pushstring(L, stateName(w->state));
  lua_setfield(L, -2, "state");
  lua_pushnumber(L, w->rect.x);
  lua_setfield(L, -2, "x");
  lua_pushnumber(L, w->rect.y);
  lua_setfield(L, -2, "y");
  lua_pushnumber(L, w->rect.w);
  lua_setfield(L, -2, "width");
  lua_pushnumber(L, w->rect.h);
  lua_setfield(L, -2, "height");
  return 1;
}

int uiShow(lua_State *L) {
  auto &ui = ctxOf(L).shared.ui;
  if (auto *w = ui.find(luaL_checkstring(L, 1))) {
    w->visible = true;
    if (w->type == UIWidgetType::Modal)
      w->modalOpen = true;
  }
  return 0;
}

int uiHide(lua_State *L) {
  auto &ui = ctxOf(L).shared.ui;
  if (auto *w = ui.find(luaL_checkstring(L, 1))) {
    w->visible = false;
    if (w->type == UIWidgetType::Modal)
      w->modalOpen = false;
  }
  return 0;
}

int uiRemove(lua_State *L) {
  lua_pushboolean(L, ctxOf(L).shared.ui.remove(luaL_checkstring(L, 1)));
  return 1;
}

int uiExists(lua_State *L) {
  lua_pushboolean(L, ctxOf(L).shared.ui.find(luaL_checkstring(L, 1)) != nullptr);
  return 1;
}

int uiFocus(lua_State *L) {
  auto &ui = ctxOf(L).shared.ui;
  if (lua_isnoneornil(L, 1))
    ui.blur();
  else
    ui.focus(luaL_checkstring(L, 1));
  return 0;
}

int uiBlur(lua_State *L) {
  ctxOf(L).shared.ui.blur();
  return 0;
}

int uiGetFocused(lua_State *L) {
  const auto &id = ctxOf(L).shared.ui.focusedId();
  if (id.empty())
    lua_pushnil(L);
  else
    lua_pushlstring(L, id.data(), id.size());
  return 1;
}

int uiBlocksInput(lua_State *L) {
  lua_pushboolean(L, ctxOf(L).shared.ui.blocksInput());
  return 1;
}

int uiViewport(lua_State *L) {
  auto &ui = ctxOf(L).shared.ui;
  auto r = ui.viewportRect();
  lua_pushnumber(L, r.w);
  lua_pushnumber(L, r.h);
  lua_pushnumber(L, ui.uiScale());
  lua_pushnumber(L, ui.virtualWidth());
  lua_pushnumber(L, ui.virtualHeight());
  return 5;
}

int uiReleaseUnused(lua_State *L) {
  ctxOf(L).shared.ui.requestReleaseUnused();
  return 0;
}

// ---- Animation API ----
void queueAnimProp(lua_State *L, ScriptContext &ctx, const std::string &id,
                   const std::string &propName, int valIdx, float duration,
                   const std::string &easing, float delay, uint64_t doneCb) {
  std::string k = lowerStr(propName);
  UIAnimation a;
  a.widgetId = id;
  a.duration = std::max(0.f, duration);
  a.delay = std::max(0.f, delay);
  a.easing = easing;
  a.owner = ctx.id;
  a.ownerEpoch = ctx.scriptEpoch;
  a.onCompleteCb = doneCb;

  auto numAnim = [&](UIAnimProp pr) {
    if (!lua_isnumber(L, valIdx))
      return;
    a.prop = pr;
    a.isColor = false;
    a.toF = float(lua_tonumber(L, valIdx));
    ctx.shared.ui.addAnimation(std::move(a));
  };
  auto colAnim = [&](UIAnimProp pr) {
    if (auto c = readColor(L, valIdx)) {
      a.prop = pr;
      a.isColor = true;
      a.toC = *c;
      ctx.shared.ui.addAnimation(std::move(a));
    }
  };

  if (k == "opacity" || k == "alpha")
    numAnim(UIAnimProp::Opacity);
  else if (k == "offset_x")
    numAnim(UIAnimProp::OffsetX);
  else if (k == "offset_y")
    numAnim(UIAnimProp::OffsetY);
  else if (k == "scale")
    numAnim(UIAnimProp::Scale);
  else if (k == "scale_x")
    numAnim(UIAnimProp::ScaleX);
  else if (k == "scale_y")
    numAnim(UIAnimProp::ScaleY);
  else if (k == "x")
    numAnim(UIAnimProp::X);
  else if (k == "y")
    numAnim(UIAnimProp::Y);
  else if (k == "width")
    numAnim(UIAnimProp::Width);
  else if (k == "height")
    numAnim(UIAnimProp::Height);
  else if (k == "radius")
    numAnim(UIAnimProp::Radius);
  else if (k == "border_width")
    numAnim(UIAnimProp::BorderWidth);
  else if (k == "font_size")
    numAnim(UIAnimProp::FontSize);
  else if (k == "value")
    numAnim(UIAnimProp::Value);
  else if (k == "glow_size")
    numAnim(UIAnimProp::GlowSize);
  else if (k == "background" || k == "bg")
    colAnim(UIAnimProp::Background);
  else if (k == "color" || k == "text_color")
    colAnim(UIAnimProp::Color);
  else if (k == "border_color")
    colAnim(UIAnimProp::BorderColor);
}

int uiAnimate(lua_State *L) {
  auto &ctx = ctxOf(L);
  std::string id = luaL_checkstring(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  float duration = float(luaL_optnumber(L, 3, 0.25));
  std::string easing = luaL_optstring(L, 4, "out_cubic");
  float delay = float(luaL_optnumber(L, 5, 0.0));
  uint64_t cb = lua_isfunction(L, 6) ? storeLuaCallback(L, 6) : 0;
  bool cbAttached = false;
  lua_pushnil(L);
  while (lua_next(L, 2)) {
    if (lua_type(L, -2) == LUA_TSTRING) {
      queueAnimProp(L, ctx, id, lua_tostring(L, -2), -1, duration, easing,
                    delay, cbAttached ? 0 : cb);
      cbAttached = true;
    }
    lua_pop(L, 1);
  }
  return 0;
}

int uiFadeIn(lua_State *L) {
  auto &ctx = ctxOf(L);
  std::string id = luaL_checkstring(L, 1);
  float dur = float(luaL_optnumber(L, 2, 0.25));
  std::string easing = luaL_optstring(L, 3, "out_cubic");
  float delay = float(luaL_optnumber(L, 4, 0.0));
  uint64_t cb = lua_isfunction(L, 5) ? storeLuaCallback(L, 5) : 0;
  if (auto *w = ctx.shared.ui.find(id)) {
    w->visible = true;
    if (w->type == UIWidgetType::Modal)
      w->modalOpen = true;
    w->animOpacity = 0.f;
  }
  UIAnimation a{id, UIAnimProp::Opacity, false, 0.f, 1.f, {}, {}, 0.f, delay,
                std::max(0.f, dur), easing, false, false, ctx.id,
                ctx.scriptEpoch, cb};
  ctx.shared.ui.addAnimation(std::move(a));
  return 0;
}

int uiFadeOut(lua_State *L) {
  auto &ctx = ctxOf(L);
  std::string id = luaL_checkstring(L, 1);
  float dur = float(luaL_optnumber(L, 2, 0.25));
  std::string easing = luaL_optstring(L, 3, "in_cubic");
  float delay = float(luaL_optnumber(L, 4, 0.0));
  uint64_t cb = lua_isfunction(L, 5) ? storeLuaCallback(L, 5) : 0;
  UIAnimation a{id, UIAnimProp::Opacity, false, 1.f, 0.f, {}, {}, 0.f, delay,
                std::max(0.f, dur), easing, false, false, ctx.id,
                ctx.scriptEpoch, cb};
  ctx.shared.ui.addAnimation(std::move(a));
  return 0;
}

int uiSlide(lua_State *L) {
  auto &ctx = ctxOf(L);
  std::string id = luaL_checkstring(L, 1);
  float dx = float(luaL_checknumber(L, 2));
  float dy = float(luaL_checknumber(L, 3));
  float dur = float(luaL_optnumber(L, 4, 0.3));
  std::string easing = luaL_optstring(L, 5, "out_cubic");
  float delay = float(luaL_optnumber(L, 6, 0.0));
  uint64_t cb = lua_isfunction(L, 7) ? storeLuaCallback(L, 7) : 0;
  UIAnimation ax{id, UIAnimProp::OffsetX, false, 0.f, dx, {}, {}, 0.f, delay,
                 std::max(0.f, dur), easing, false, false, ctx.id,
                 ctx.scriptEpoch, cb};
  UIAnimation ay{id, UIAnimProp::OffsetY, false, 0.f, dy, {}, {}, 0.f, delay,
                 std::max(0.f, dur), easing, false, false, ctx.id,
                 ctx.scriptEpoch, 0};
  ctx.shared.ui.addAnimation(std::move(ax));
  ctx.shared.ui.addAnimation(std::move(ay));
  return 0;
}

int uiScaleAnim(lua_State *L) {
  auto &ctx = ctxOf(L);
  std::string id = luaL_checkstring(L, 1);
  float target = std::max(0.01f, float(luaL_checknumber(L, 2)));
  float dur = float(luaL_optnumber(L, 3, 0.25));
  std::string easing = luaL_optstring(L, 4, "out_back");
  float delay = float(luaL_optnumber(L, 5, 0.0));
  uint64_t cb = lua_isfunction(L, 6) ? storeLuaCallback(L, 6) : 0;
  UIAnimation a{id, UIAnimProp::Scale, false, 1.f, target, {}, {}, 0.f, delay,
                std::max(0.f, dur), easing, false, false, ctx.id,
                ctx.scriptEpoch, cb};
  ctx.shared.ui.addAnimation(std::move(a));
  return 0;
}

int uiStopAnim(lua_State *L) {
  ctxOf(L).shared.ui.stopAnimations(luaL_checkstring(L, 1));
  return 0;
}

// ---- game.* ----
int gamePause(lua_State *L) {
  ctxOf(L).shared.paused = true;
  return 0;
}
int gameResume(lua_State *L) {
  ctxOf(L).shared.paused = false;
  return 0;
}
int gameIsPaused(lua_State *L) {
  lua_pushboolean(L, ctxOf(L).shared.paused);
  return 1;
}
int gameQuit(lua_State *L) {
  ctxOf(L).shared.quitRequested = true;
  return 0;
}
int gameRestartScene(lua_State *L) {
  ctxOf(L).shared.restartRequested = true;
  return 0;
}
int gameTimeScale(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  if (!lua_isnoneornil(L, 1))
    sh.timeScale = std::clamp(float(luaL_checknumber(L, 1)), 0.f, 10.f);
  lua_pushnumber(L, sh.timeScale);
  return 1;
}
int gameIsLoading(lua_State *L) {
  lua_pushboolean(L, ctxOf(L).shared.asyncStatus.loading);
  return 1;
}
int gameLoadProgress(lua_State *L) {
  lua_pushnumber(L, ctxOf(L).shared.asyncStatus.progress);
  return 1;
}
int gameLoadStatus(lua_State *L) {
  const auto &s = ctxOf(L).shared.asyncStatus.status;
  lua_pushlstring(L, s.data(), s.size());
  return 1;
}
int gameLoadError(lua_State *L) {
  const auto &s = ctxOf(L).shared.asyncStatus.error;
  lua_pushlstring(L, s.data(), s.size());
  return 1;
}
int gameLoadSceneAsync(lua_State *L) {
  std::string raw = luaL_checkstring(L, 1);
  if (raw.empty())
    return luaL_error(L, "load_scene_async: empty path");
  ctxOf(L).shared.pendingAsyncSceneLoad = std::move(raw);
  return 0;
}

// ---- settings.* ----
int settingsGet(lua_State *L) {
  const auto &s = ctxOf(L).shared.settings;
  std::string k = lowerStr(luaL_checkstring(L, 1));
  if (k == "width") {
    lua_pushinteger(L, s.width);
    return 1;
  }
  if (k == "height") {
    lua_pushinteger(L, s.height);
    return 1;
  }
  if (k == "window_mode") {
    const char *m = s.windowMode == 2 ? "fullscreen"
                    : s.windowMode == 1 ? "borderless"
                                        : "windowed";
    lua_pushstring(L, m);
    return 1;
  }
  if (k == "fullscreen") {
    lua_pushboolean(L, s.windowMode != 0);
    return 1;
  }
  if (k == "vsync") {
    lua_pushboolean(L, s.vsync);
    return 1;
  }
  if (k == "fps_limit") {
    lua_pushinteger(L, s.fpsLimit);
    return 1;
  }
  if (k == "volume") {
    lua_pushnumber(L, s.volume);
    return 1;
  }
  if (k == "sensitivity") {
    lua_pushnumber(L, s.sensitivity);
    return 1;
  }
  if (k == "fov") {
    lua_pushnumber(L, s.fov);
    return 1;
  }
  if (k == "shadows") {
    lua_pushboolean(L, s.shadows);
    return 1;
  }
  if (k == "exposure") {
    lua_pushnumber(L, s.exposure);
    return 1;
  }
  if (k == "bloom") {
    lua_pushboolean(L, s.bloom);
    return 1;
  }
  if (k == "bloom_intensity") {
    lua_pushnumber(L, s.bloomIntensity);
    return 1;
  }
  if (k == "fxaa") {
    lua_pushboolean(L, s.fxaa);
    return 1;
  }
  if (k == "motion_blur") {
    lua_pushnumber(L, s.motionBlur);
    return 1;
  }
  if (k == "auto_exposure") {
    lua_pushboolean(L, s.autoExposure);
    return 1;
  }
  if (k == "tone_map") {
    lua_pushinteger(L, s.toneMap);
    return 1;
  }
  if (k == "vignette") {
    lua_pushnumber(L, s.vignette);
    return 1;
  }
  if (k == "grain") {
    lua_pushnumber(L, s.grain);
    return 1;
  }
  if (k == "chromatic_aberration") {
    lua_pushnumber(L, s.chromaticAberration);
    return 1;
  }
  if (k == "sharpen") {
    lua_pushnumber(L, s.sharpen);
    return 1;
  }
  if (k == "dof_blur") {
    lua_pushnumber(L, s.dofBlur);
    return 1;
  }
  if (k == "god_rays") {
    lua_pushnumber(L, s.godRays);
    return 1;
  }
  if (k == "lens_flare") {
    lua_pushnumber(L, s.lensFlare);
    return 1;
  }
  if (k == "contrast") {
    lua_pushnumber(L, s.contrast);
    return 1;
  }
  if (k == "saturation") {
    lua_pushnumber(L, s.saturation);
    return 1;
  }
  if (k == "gamma") {
    lua_pushnumber(L, s.gamma);
    return 1;
  }
  if (auto it = s.customBools.find(k); it != s.customBools.end()) {
    lua_pushboolean(L, it->second);
    return 1;
  }
  if (auto it = s.customNumbers.find(k); it != s.customNumbers.end()) {
    lua_pushnumber(L, it->second);
    return 1;
  }
  if (auto it = s.customStrings.find(k); it != s.customStrings.end()) {
    lua_pushlstring(L, it->second.data(), it->second.size());
    return 1;
  }
  if (lua_gettop(L) >= 2) {
    lua_pushvalue(L, 2);
    return 1;
  }
  lua_pushnil(L);
  return 1;
}

int settingsSet(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  auto &s = sh.settings;
  std::string k = lowerStr(luaL_checkstring(L, 1));
  if (k == "width")
    s.width = std::clamp(int(luaL_checkinteger(L, 2)), 640, 7680);
  else if (k == "height")
    s.height = std::clamp(int(luaL_checkinteger(L, 2)), 360, 4320);
  else if (k == "window_mode") {
    std::string m = lowerStr(luaL_checkstring(L, 2));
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
    switch (lua_type(L, 2)) {
    case LUA_TBOOLEAN:
      s.customBools[k] = lua_toboolean(L, 2) != 0;
      s.customNumbers.erase(k);
      s.customStrings.erase(k);
      break;
    case LUA_TNUMBER:
      s.customNumbers[k] = lua_tonumber(L, 2);
      s.customBools.erase(k);
      s.customStrings.erase(k);
      break;
    case LUA_TSTRING:
      s.customStrings[k] = lua_tostring(L, 2);
      s.customBools.erase(k);
      s.customNumbers.erase(k);
      break;
    default:
      s.customBools.erase(k);
      s.customNumbers.erase(k);
      s.customStrings.erase(k);
      break;
    }
  }
  s.dirty = true;
  return 0;
}

int settingsApply(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  sh.settings.dirty = true;
  sh.settingsDirty = true;
  sh.mouseSensitivity = sh.settings.sensitivity;
  sh.camera.baseFov = sh.settings.fov;
  if (sh.audio)
    sh.audio->setMasterVolume(sh.settings.volume);
  if (sh.onApplyEnv)
    sh.onApplyEnv(sh.settings);
  return 0;
}

int settingsSave(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  lua_pushboolean(L, saveSettingsFile(sh.storage, sh.settings));
  return 1;
}

int settingsLoad(lua_State *L) {
  auto &sh = ctxOf(L).shared;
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
  auto &modes = ctxOf(L).shared.videoModes;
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
  auto &presets = ctxOf(L).shared.graphicsPresets;
  lua_newtable(L);
  int idx = 1;
  for (const auto &name : presets) {
    lua_pushlstring(L, name.data(), name.size());
    lua_rawseti(L, -2, idx++);
  }
  return 1;
}

// ---- Extended input.* ----
int inputCursorVisible(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  if (!lua_isnoneornil(L, 1))
    sh.cursorVisibleOverride = lua_toboolean(L, 1) != 0;
  lua_pushboolean(L, sh.cursorVisibleOverride.value_or(true));
  return 1;
}
int inputCursorLocked(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  if (!lua_isnoneornil(L, 1))
    sh.cursorLockedOverride = lua_toboolean(L, 1) != 0;
  lua_pushboolean(L, sh.cursorLockedOverride.value_or(false));
  return 1;
}
int inputSensitivity(lua_State *L) {
  auto &sh = ctxOf(L).shared;
  if (!lua_isnoneornil(L, 1)) {
    sh.mouseSensitivity =
        std::clamp(float(luaL_checknumber(L, 1)), 0.05f, 10.f);
    sh.settings.sensitivity = sh.mouseSensitivity;
  }
  lua_pushnumber(L, sh.mouseSensitivity);
  return 1;
}
int inputBind(lua_State *L) {
  auto &b = ctxOf(L).shared.settings.bindings;
  std::string action = lowerStr(luaL_checkstring(L, 1));
  std::string key = lowerStr(luaL_checkstring(L, 2));
  if (key.empty())
    b.erase(action);
  else
    b[action] = key;
  return 0;
}
int inputGetBind(lua_State *L) {
  const auto &b = ctxOf(L).shared.settings.bindings;
  std::string action = lowerStr(luaL_checkstring(L, 1));
  if (auto it = b.find(action); it != b.end())
    lua_pushlstring(L, it->second.data(), it->second.size());
  else
    lua_pushnil(L);
  return 1;
}
int inputBinds(lua_State *L) {
  const auto &b = ctxOf(L).shared.settings.bindings;
  lua_newtable(L);
  for (const auto &[k, v] : b) {
    lua_pushlstring(L, v.data(), v.size());
    lua_setfield(L, -2, k.c_str());
  }
  return 1;
}
int inputResetBinds(lua_State *L) {
  auto &b = ctxOf(L).shared.settings.bindings;
  b = {{"forward", "w"},  {"backward", "s"}, {"left", "a"},
       {"right", "d"},    {"jump", "space"}, {"sprint", "shift"},
       {"interact", "e"}, {"pause", "esc"}};
  return 0;
}
int inputListenKey(lua_State *L) {
  auto &ctx = ctxOf(L);
  if (lua_isnoneornil(L, 1)) {
    ctx.shared.ui.cancelKeyListen();
    return 0;
  }
  luaL_checktype(L, 1, LUA_TFUNCTION);
  uint64_t cb = storeLuaCallback(L, 1);
  ctx.shared.ui.startKeyListen(ctx.id, ctx.scriptEpoch, cb);
  return 0;
}

void setOrExtendLib(lua_State *L, const char *name, luaL_Reg *funcs,
                    ScriptContext &ctx) {
  lua_getglobal(L, name);
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_setglobal(L, name);
  }
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, funcs, 1);
  lua_pop(L, 1);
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

int uiCreateTextFromTable(lua_State *L, ScriptContext &ctx) {
  auto id = createOrUpdateWidget(L, ctx, UIWidgetType::Text, 1);
  lua_pushlstring(L, id.data(), id.size());
  return 1;
}

void bindUiAndGameApis(lua_State *L, ScriptContext &ctx) {
  luaL_Reg uiWidgets[] = {
      {"button", uiMakeWidget<UIWidgetType::Button>},
      {"image_button", uiMakeWidget<UIWidgetType::ImageButton>},
      {"rich_text", uiMakeWidget<UIWidgetType::RichText>},
      {"image", uiMakeWidget<UIWidgetType::Image>},
      {"panel", uiMakeWidget<UIWidgetType::Panel>},
      {"slider", uiMakeWidget<UIWidgetType::Slider>},
      {"checkbox", uiMakeWidget<UIWidgetType::Checkbox>},
      {"toggle", uiMakeWidget<UIWidgetType::Toggle>},
      {"dropdown", uiMakeWidget<UIWidgetType::Dropdown>},
      {"radio", uiMakeWidget<UIWidgetType::Radio>},
      {"input", uiMakeWidget<UIWidgetType::Input>},
      {"progress", uiMakeWidget<UIWidgetType::Progress>},
      {"scroll", uiMakeWidget<UIWidgetType::Scroll>},
      {"list", uiMakeWidget<UIWidgetType::List>},
      {"tabs", uiMakeWidget<UIWidgetType::Tabs>},
      {"tooltip", uiMakeWidget<UIWidgetType::Tooltip>},
      {"modal", uiMakeWidget<UIWidgetType::Modal>},
      {"separator", uiMakeWidget<UIWidgetType::Separator>},
      {"theme", uiTheme},
      {"register_theme", uiRegisterTheme},
      {"get_theme", uiGetTheme},
      {"style", uiStyle},
      {"set", uiSet},
      {"get", uiGet},
      {"show", uiShow},
      {"hide", uiHide},
      {"remove", uiRemove},
      {"exists", uiExists},
      {"focus", uiFocus},
      {"blur", uiBlur},
      {"get_focused", uiGetFocused},
      {"blocks_input", uiBlocksInput},
      {"viewport", uiViewport},
      {"release_unused", uiReleaseUnused},
      {"animate", uiAnimate},
      {"fade_in", uiFadeIn},
      {"fade_out", uiFadeOut},
      {"slide", uiSlide},
      {"scale", uiScaleAnim},
      {"stop_anim", uiStopAnim},
      {nullptr, nullptr}};
  setOrExtendLib(L, "ui", uiWidgets, ctx);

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

  luaL_Reg settingsApi[] = {{"get", settingsGet},
                            {"set", settingsSet},
                            {"apply", settingsApply},
                            {"save", settingsSave},
                            {"load", settingsLoad},
                            {"resolutions", settingsResolutions},
                            {"graphics_presets", settingsPresets},
                            {nullptr, nullptr}};
  setOrExtendLib(L, "settings", settingsApi, ctx);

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

} // namespace fr
