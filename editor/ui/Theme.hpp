#pragma once
#include "../tools/EditorPrefs.hpp"
#include <imgui.h>

namespace fr {

struct ThemePalette {
  ImVec4 bgBase;      // Deepest dockspace / outer frame
  ImVec4 bgPanel;     // Panel content background
  ImVec4 bgSurface;   // Cards, component headers, elevated groups
  ImVec4 bgToolbar;   // Header & toolbar surface
  ImVec4 bgInput;     // Text fields, drags, combos
  ImVec4 bgHover;     // Subtle interactive hover
  ImVec4 bgActive;    // Pressed / active
  ImVec4 bgPopup;     // Menus, dropdowns, modals
  ImVec4 border;      // Thin crisp structural border
  ImVec4 borderLight; // Slightly brighter divider
  ImVec4 text;        // Primary text
  ImVec4 textMuted;   // Secondary labels & hints
  ImVec4 textDim;     // Subtle timestamps, metadata
  ImVec4 accent;      // FarReach mint (user-customizable)
  ImVec4 accentSoft;  // Soft translucent accent for selection/header
  ImVec4 accentHover; // Slightly brighter accent on hover
  ImVec4 accentInk;   // Dark ink for text on accent buttons
  ImVec4 danger;      // Errors, stop button, delete
  ImVec4 warning;     // Warnings, unsaved indicator
  ImVec4 info;        // Info badges
  ImVec4 success;     // Success toast
  ImVec4 axisX;       // Transform X (Red)
  ImVec4 axisY;       // Transform Y (Green)
  ImVec4 axisZ;       // Transform Z (Blue)
  ImVec4 playTint;    // Distinct Play mode border/header tint
};

struct EditorFonts {
  ImFont *regular = nullptr;
  ImFont *semibold = nullptr;
  ImFont *small = nullptr;
  ImFont *mono = nullptr;
  ImFont *monoSmall = nullptr;
  float loadedFontSize = 15.f;
  float loadedMonoSize = 13.5f;
};

struct AccentPreset {
  const char *name;
  glm::vec3 color;
};

const AccentPreset *accentPresets(int &count);
ThemePalette buildPalette(const EditorPrefs &prefs);
void applyTheme(const EditorPrefs &prefs, const ThemePalette &pal);
void loadEditorFonts(ImGuiIO &io, const EditorPrefs &prefs, EditorFonts &fonts);

inline ImU32 toU32(const ImVec4 &c, float alphaMul = 1.f) {
  return ImGui::ColorConvertFloat4ToU32(
      {c.x, c.y, c.z, c.w * alphaMul});
}

} // namespace fr
