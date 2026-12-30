#pragma once
#include "ui_types.hpp"

namespace fr {
UIStyle defaultWidgetStyle(UIWidgetType type);
UITheme defaultUITheme();
UIResolvedStyle resolveWidgetStyle(
    const UIWidget &w, const UITheme &theme,
    const std::unordered_map<std::string, UIStyle> &namedStyles,
    UIState state);
} // namespace fr
