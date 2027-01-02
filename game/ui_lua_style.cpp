#include "ui_lua_internal.hpp"
#include <algorithm>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr::uilua {

void readStyleProps(lua_State *L, int idx, UIStyleProps &p) {
  if (!lua_istable(L, idx))
    return;
  idx = lua_absindex(L, idx);

  auto col = [&](const char *k, std::optional<glm::vec4> &dst) {
    lua_getfield(L, idx, k);
    if (!lua_isnil(L, -1))
      if (auto c = readColor(L, -1))
        dst = *c;
    lua_pop(L, 1);
  };
  auto num = [&](const char *k, std::optional<float> &dst) {
    lua_getfield(L, idx, k);
    if (lua_isnumber(L, -1))
      dst = float(lua_tonumber(L, -1));
    lua_pop(L, 1);
  };
  auto flag = [&](const char *k, std::optional<bool> &dst) {
    lua_getfield(L, idx, k);
    if (lua_isboolean(L, -1))
      dst = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
  };
  auto str = [&](const char *k, std::optional<std::string> &dst) {
    lua_getfield(L, idx, k);
    if (lua_isstring(L, -1))
      dst = lua_tostring(L, -1);
    lua_pop(L, 1);
  };

  col("background", p.background);
  col("bg", p.background);
  col("background_end", p.backgroundEnd);
  col("bg_end", p.backgroundEnd);
  num("gradient_angle", p.gradientAngle);
  col("color", p.color);
  col("text_color", p.color);
  col("border_color", p.borderColor);
  col("accent", p.accent);
  col("icon_color", p.iconColor);
  col("track_color", p.trackColor);
  col("thumb_color", p.thumbColor);
  col("backdrop_color", p.backdropColor);
  col("backdrop", p.backdropColor);
  col("tint", p.tint);

  num("opacity", p.opacity);
  num("alpha", p.opacity);
  num("border_width", p.borderWidth);
  num("border", p.borderWidth);
  num("spacing", p.spacing);
  num("gap", p.spacing);
  num("font_size", p.fontSize);
  num("line_height", p.lineHeight);
  num("icon_size", p.iconSize);
  num("slice_scale", p.sliceScale);
  num("scale", p.scale);
  num("scale_x", p.scaleX);
  num("scale_y", p.scaleY);
  num("offset_x", p.offsetX);
  num("offset_y", p.offsetY);
  num("transition", p.transition);
  num("thumb_size", p.thumbSize);
  num("bar_height", p.barHeight);
  num("min_width", p.minWidth);
  num("min_height", p.minHeight);
  num("max_width", p.maxWidth);
  num("max_height", p.maxHeight);

  flag("bold", p.bold);
  flag("wrap", p.wrap);
  str("font", p.font);
  str("image", p.image);
  str("background_image", p.backgroundImage);
  str("bg_image", p.backgroundImage);
  str("icon", p.icon);
  str("transition_easing", p.transitionEasing);

  lua_getfield(L, idx, "z_index");
  if (lua_isnumber(L, -1))
    p.zIndex = int(lua_tointeger(L, -1));
  lua_pop(L, 1);

  for (auto k : {"radius", "border_radius"}) {
    lua_getfield(L, idx, k);
    if (!lua_isnil(L, -1))
      p.radius = readRadius(L, -1);
    lua_pop(L, 1);
  }
  lua_getfield(L, idx, "padding");
  if (!lua_isnil(L, -1))
    p.padding = readEdges(L, -1);
  lua_pop(L, 1);
  lua_getfield(L, idx, "padding_x");
  if (lua_isnumber(L, -1)) {
    if (!p.padding)
      p.padding = UIEdges{};
    p.padding->left = p.padding->right = float(lua_tonumber(L, -1));
  }
  lua_pop(L, 1);
  lua_getfield(L, idx, "padding_y");
  if (lua_isnumber(L, -1)) {
    if (!p.padding)
      p.padding = UIEdges{};
    p.padding->top = p.padding->bottom = float(lua_tonumber(L, -1));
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
  lua_getfield(L, idx, "texture_id");
  if (lua_isinteger(L, -1))
    p.textureId = uint64_t(std::max<lua_Integer>(0, lua_tointeger(L, -1)));
  else if (lua_isnumber(L, -1))
    p.textureId = uint64_t(std::max(0.0, lua_tonumber(L, -1)));
  lua_pop(L, 1);
  lua_getfield(L, idx, "width");
  if (!lua_isnil(L, -1))
    p.width = readLength(L, -1);
  lua_pop(L, 1);
  lua_getfield(L, idx, "height");
  if (!lua_isnil(L, -1))
    p.height = readLength(L, -1);
  lua_pop(L, 1);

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

  lua_getfield(L, idx, "shadow");
  if (lua_isboolean(L, -1)) {
    p.shadow = UIShadow{lua_toboolean(L, -1) != 0};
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

  lua_getfield(L, idx, "glow");
  if (lua_isboolean(L, -1)) {
    p.glow = UIGlow{lua_toboolean(L, -1) != 0};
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
  if (lua_isstring(L, -1))
    if (auto sm = parseScaleMode(lua_tostring(L, -1)))
      th.scaleMode = *sm;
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

} // namespace fr::uilua
