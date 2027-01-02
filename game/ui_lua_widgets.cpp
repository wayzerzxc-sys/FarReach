#include "ui_lua_internal.hpp"
#include <algorithm>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace uilua {
namespace {

std::string createOrUpdateWidget(lua_State *L, ScriptContext &ctx,
                                 UIWidgetType type, int tblIdx,
                                 const std::string &forcedParent = {});

void applyWidgetTable(lua_State *L, ScriptContext &ctx, UIWidget &w, int idx) {
  idx = lua_absindex(L, idx);
  readStyle(L, idx, w.inlineStyle);

  auto setLen = [&](const char *k, UILength &dst) {
    lua_getfield(L, idx, k);
    if (!lua_isnil(L, -1))
      if (auto len = readLength(L, -1))
        dst = *len;
    lua_pop(L, 1);
  };
  setLen("width", w.width);
  setLen("height", w.height);
  setLen("x", w.x);
  setLen("y", w.y);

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
    w.checked = w.selected = lua_toboolean(L, -1) != 0;
  } else if (lua_isstring(L, -1) && w.type == UIWidgetType::Input) {
    w.text = lua_tostring(L, -1);
    w.caret = w.text.size();
  }
  lua_pop(L, 1);

  lua_getfield(L, idx, "checked");
  if (lua_isboolean(L, -1))
    w.checked = w.selected = lua_toboolean(L, -1) != 0;
  lua_pop(L, 1);

  lua_getfield(L, idx, "max_length");
  if (lua_isnumber(L, -1))
    w.maxLength = std::max(1, int(lua_tointeger(L, -1)));
  lua_pop(L, 1);

  for (auto listKey : {"items", "options", "tabs"}) {
    lua_getfield(L, idx, listKey);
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
  }
  for (auto idxKey : {"selected_index", "active_tab"}) {
    lua_getfield(L, idx, idxKey);
    if (lua_isnumber(L, -1))
      w.selectedIndex = std::max(0, int(lua_tointeger(L, -1)) - 1);
    lua_pop(L, 1);
  }

  static constexpr const char *kEvents[] = {
      "on_click",  "on_hover",      "on_enter",   "on_leave",
      "on_press",  "on_release",    "on_change",  "on_submit",
      "on_focus",  "on_blur",       "on_drag_start", "on_drag",
      "on_drop",   "on_close"};
  for (const char *ev : kEvents) {
    lua_getfield(L, idx, ev);
    if (lua_isfunction(L, -1))
      w.callbacks[ev] = storeLuaCallback(L, -1);
    else if (lua_isboolean(L, -1) && !lua_toboolean(L, -1))
      w.callbacks.erase(ev);
    lua_pop(L, 1);
  }

  lua_getfield(L, idx, "parent");
  if (lua_isstring(L, -1))
    ctx.shared.ui.reparent(w.id, lua_tostring(L, -1));
  lua_pop(L, 1);

  lua_getfield(L, idx, "children");
  if (lua_istable(L, -1)) {
    std::string myId = w.id;
    lua_Integer n = luaL_len(L, -1);
    for (lua_Integer i = 1; i <= n; ++i) {
      lua_rawgeti(L, -1, i);
      if (lua_isstring(L, -1)) {
        ctx.shared.ui.reparent(lua_tostring(L, -1), myId);
      } else if (lua_istable(L, -1)) {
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

int uiTheme(lua_State *L) {
  auto &ui = ctxOf(L).shared.ui;
  if (lua_isstring(L, 1)) {
    lua_pushboolean(L, ui.switchTheme(lua_tostring(L, 1)));
    return 1;
  }
  luaL_checktype(L, 1, LUA_TTABLE);
  ui.setTheme(readThemeTable(L, 1, defaultUITheme()));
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
  const auto &n = ctxOf(L).shared.ui.theme().name;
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
  const auto *w = ctxOf(L).shared.ui.find(luaL_checkstring(L, 1));
  if (!w) {
    lua_pushnil(L);
    return 1;
  }
  lua_newtable(L);
  auto setS = [&](const char *k, const std::string &v) {
    lua_pushlstring(L, v.data(), v.size());
    lua_setfield(L, -2, k);
  };
  auto setN = [&](const char *k, double v) {
    lua_pushnumber(L, v);
    lua_setfield(L, -2, k);
  };
  auto setB = [&](const char *k, bool v) {
    lua_pushboolean(L, v);
    lua_setfield(L, -2, k);
  };
  setS("id", w->id);
  setS("type", widgetTypeName(w->type));
  setS("text", w->text);
  setS("state", stateName(w->state));
  setN("value", w->value);
  setB("checked", w->checked);
  setB("visible", w->visible);
  setB("enabled", w->enabled);
  setB("hovered", w->hovered);
  setB("pressed", w->pressed);
  setB("focused", w->focused);
  setB("open", w->modalOpen);
  lua_pushinteger(L, w->selectedIndex + 1);
  lua_setfield(L, -2, "selected_index");
  setN("x", w->rect.x);
  setN("y", w->rect.y);
  setN("width", w->rect.w);
  setN("height", w->rect.h);
  return 1;
}

int uiShow(lua_State *L) {
  if (auto *w = ctxOf(L).shared.ui.find(luaL_checkstring(L, 1))) {
    w->visible = true;
    if (w->type == UIWidgetType::Modal)
      w->modalOpen = true;
  }
  return 0;
}

int uiHide(lua_State *L) {
  if (auto *w = ctxOf(L).shared.ui.find(luaL_checkstring(L, 1))) {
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
  lua_isnoneornil(L, 1) ? ui.blur() : ui.focus(luaL_checkstring(L, 1));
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
  if (k == "opacity" || k == "alpha") numAnim(UIAnimProp::Opacity);
  else if (k == "offset_x") numAnim(UIAnimProp::OffsetX);
  else if (k == "offset_y") numAnim(UIAnimProp::OffsetY);
  else if (k == "scale") numAnim(UIAnimProp::Scale);
  else if (k == "scale_x") numAnim(UIAnimProp::ScaleX);
  else if (k == "scale_y") numAnim(UIAnimProp::ScaleY);
  else if (k == "x") numAnim(UIAnimProp::X);
  else if (k == "y") numAnim(UIAnimProp::Y);
  else if (k == "width") numAnim(UIAnimProp::Width);
  else if (k == "height") numAnim(UIAnimProp::Height);
  else if (k == "radius") numAnim(UIAnimProp::Radius);
  else if (k == "border_width") numAnim(UIAnimProp::BorderWidth);
  else if (k == "font_size") numAnim(UIAnimProp::FontSize);
  else if (k == "value") numAnim(UIAnimProp::Value);
  else if (k == "glow_size") numAnim(UIAnimProp::GlowSize);
  else if (k == "background" || k == "bg") colAnim(UIAnimProp::Background);
  else if (k == "color" || k == "text_color") colAnim(UIAnimProp::Color);
  else if (k == "border_color") colAnim(UIAnimProp::BorderColor);
}

int uiAnimate(lua_State *L) {
  auto &ctx = ctxOf(L);
  std::string id = luaL_checkstring(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  float dur = float(luaL_optnumber(L, 3, 0.25));
  std::string easing = luaL_optstring(L, 4, "out_cubic");
  float delay = float(luaL_optnumber(L, 5, 0.0));
  uint64_t cb = lua_isfunction(L, 6) ? storeLuaCallback(L, 6) : 0;
  bool cbUsed = false;
  lua_pushnil(L);
  while (lua_next(L, 2)) {
    if (lua_type(L, -2) == LUA_TSTRING) {
      queueAnimProp(L, ctx, id, lua_tostring(L, -2), -1, dur, easing, delay,
                    cbUsed ? 0 : cb);
      cbUsed = true;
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
  ctx.shared.ui.addAnimation({id, UIAnimProp::Opacity, false, 0.f, 1.f, {}, {},
                              0.f, delay, std::max(0.f, dur), easing, false,
                              false, ctx.id, ctx.scriptEpoch, cb});
  return 0;
}

int uiFadeOut(lua_State *L) {
  auto &ctx = ctxOf(L);
  std::string id = luaL_checkstring(L, 1);
  float dur = float(luaL_optnumber(L, 2, 0.25));
  std::string easing = luaL_optstring(L, 3, "in_cubic");
  float delay = float(luaL_optnumber(L, 4, 0.0));
  uint64_t cb = lua_isfunction(L, 5) ? storeLuaCallback(L, 5) : 0;
  ctx.shared.ui.addAnimation({id, UIAnimProp::Opacity, false, 1.f, 0.f, {}, {},
                              0.f, delay, std::max(0.f, dur), easing, false,
                              false, ctx.id, ctx.scriptEpoch, cb});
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
  ctx.shared.ui.addAnimation({id, UIAnimProp::OffsetX, false, 0.f, dx, {}, {},
                              0.f, delay, std::max(0.f, dur), easing, false,
                              false, ctx.id, ctx.scriptEpoch, cb});
  ctx.shared.ui.addAnimation({id, UIAnimProp::OffsetY, false, 0.f, dy, {}, {},
                              0.f, delay, std::max(0.f, dur), easing, false,
                              false, ctx.id, ctx.scriptEpoch, 0});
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
  ctx.shared.ui.addAnimation({id, UIAnimProp::Scale, false, 1.f, target, {}, {},
                              0.f, delay, std::max(0.f, dur), easing, false,
                              false, ctx.id, ctx.scriptEpoch, cb});
  return 0;
}

int uiStopAnim(lua_State *L) {
  ctxOf(L).shared.ui.stopAnimations(luaL_checkstring(L, 1));
  return 0;
}

} // namespace

void registerWidgetAndThemeBindings(lua_State *L, ScriptContext &ctx) {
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
}

} // namespace uilua

int uiCreateTextFromTable(lua_State *L, ScriptContext &ctx) {
  auto id = uilua::createOrUpdateWidget(L, ctx, UIWidgetType::Text, 1);
  lua_pushlstring(L, id.data(), id.size());
  return 1;
}

} // namespace fr
