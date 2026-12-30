#pragma once
#include "internal.hpp"
#include <optional>
#include <string>
#include <string_view>

struct lua_State;

namespace fr::uilua {

ScriptContext &ctxOf(lua_State *L);
std::string lowerStr(std::string_view s);
uint64_t storeLuaCallback(lua_State *L, int idx);

std::optional<glm::vec4> readColor(lua_State *L, int idx);
std::optional<UILength> readLength(lua_State *L, int idx);
UIEdges readEdges(lua_State *L, int idx);
UIRadius readRadius(lua_State *L, int idx);
UIAnchor readAnchor(lua_State *L, int idx);
glm::vec2 readPivot(lua_State *L, int idx);

void readStyleProps(lua_State *L, int idx, UIStyleProps &p);
void readStyle(lua_State *L, int idx, UIStyle &st);
UITheme readThemeTable(lua_State *L, int idx, const UITheme &base);

void setOrExtendLib(lua_State *L, const char *name, const void *regs,
                    ScriptContext &ctx);

void registerWidgetAndThemeBindings(lua_State *L, ScriptContext &ctx);
void registerSettingsBindings(lua_State *L, ScriptContext &ctx);
void registerGameAndInputBindings(lua_State *L, ScriptContext &ctx);

} // namespace fr::uilua
