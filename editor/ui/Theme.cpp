#include "Theme.hpp"
#include <algorithm>
#include <filesystem>

namespace fr {
namespace fs = std::filesystem;

const AccentPreset *accentPresets(int &count) {
  static constexpr AccentPreset kPresets[] = {
      {"Мята FarReach", {0.31f, 0.86f, 0.72f}},
      {"Бирюза", {0.22f, 0.78f, 0.86f}},
      {"Синий Rider", {0.36f, 0.60f, 0.96f}},
      {"Фиолетовый", {0.62f, 0.48f, 0.96f}},
      {"Янтарный", {0.95f, 0.66f, 0.28f}},
      {"Коралловый", {0.94f, 0.44f, 0.44f}},
  };
  count = int(sizeof(kPresets) / sizeof(kPresets[0]));
  return kPresets;
}

ThemePalette buildPalette(const EditorPrefs &prefs) {
  ThemePalette p{};
  // Layered neutral dark graphite (inspired by Rider / Unreal 5 / Blender)
  p.bgBase      = {0.068f, 0.072f, 0.080f, 1.0f};
  p.bgPanel     = {0.098f, 0.103f, 0.114f, 1.0f};
  p.bgSurface   = {0.125f, 0.131f, 0.146f, 1.0f};
  p.bgToolbar   = {0.086f, 0.090f, 0.100f, 1.0f};
  p.bgInput     = {0.074f, 0.078f, 0.088f, 1.0f};
  p.bgHover     = {0.175f, 0.184f, 0.205f, 1.0f};
  p.bgActive    = {0.215f, 0.226f, 0.252f, 1.0f};
  p.bgPopup     = {0.115f, 0.120f, 0.134f, 1.0f};
  p.border      = {0.175f, 0.184f, 0.205f, 1.0f};
  p.borderLight = {0.240f, 0.252f, 0.280f, 1.0f};

  p.text      = {0.91f, 0.92f, 0.94f, 1.0f};
  p.textMuted = {0.62f, 0.65f, 0.70f, 1.0f};
  p.textDim   = {0.44f, 0.47f, 0.52f, 1.0f};

  glm::vec3 ac = glm::clamp(prefs.accentColor, glm::vec3(0.08f), glm::vec3(1.f));
  p.accent      = {ac.r, ac.g, ac.b, 1.0f};
  p.accentSoft  = {ac.r, ac.g, ac.b, 0.22f};
  p.accentHover = {std::min(ac.r * 1.12f, 1.f), std::min(ac.g * 1.12f, 1.f),
                   std::min(ac.b * 1.12f, 1.f), 1.0f};
  float lum = 0.299f * ac.r + 0.587f * ac.g + 0.114f * ac.b;
  p.accentInk = lum > 0.52f ? ImVec4{0.05f, 0.08f, 0.09f, 1.0f}
                            : ImVec4{0.96f, 0.98f, 0.99f, 1.0f};

  p.danger   = {0.93f, 0.36f, 0.36f, 1.0f};
  p.warning  = {0.94f, 0.69f, 0.26f, 1.0f};
  p.info     = {0.40f, 0.68f, 0.96f, 1.0f};
  p.success  = {0.32f, 0.84f, 0.62f, 1.0f};

  p.axisX    = {0.90f, 0.36f, 0.36f, 1.0f};
  p.axisY    = {0.36f, 0.80f, 0.48f, 1.0f};
  p.axisZ    = {0.36f, 0.60f, 0.94f, 1.0f};

  p.playTint = {0.96f, 0.62f, 0.22f, 1.0f};
  return p;
}

void applyTheme(const EditorPrefs &prefs, const ThemePalette &p) {
  ImGuiStyle &s = ImGui::GetStyle();
  const float pad = prefs.compactDensity ? 0.78f : 1.0f;

  // Reset to baseline and apply unified design tokens
  s.Alpha = 1.0f;
  s.DisabledAlpha = 0.48f;
  s.WindowPadding = {8.f * pad, 8.f * pad};
  s.FramePadding = {8.f * pad, 4.5f * pad};
  s.CellPadding = {6.f * pad, 3.5f * pad};
  s.ItemSpacing = {6.f * pad, 5.f * pad};
  s.ItemInnerSpacing = {5.f * pad, 4.f * pad};
  s.IndentSpacing = 16.f;
  s.ScrollbarSize = 10.f;
  s.GrabMinSize = 8.f;

  // Restrained 4–6 px rounding, crisp 1 px borders
  s.WindowRounding = 0.f;
  s.ChildRounding = 4.f;
  s.FrameRounding = 4.f;
  s.PopupRounding = 6.f;
  s.ScrollbarRounding = 5.f;
  s.GrabRounding = 4.f;
  s.TabRounding = 4.f;

  s.WindowBorderSize = 1.f;
  s.ChildBorderSize = 0.f;
  s.PopupBorderSize = 1.f;
  s.FrameBorderSize = 1.f;
  s.TabBorderSize = 0.f;
  s.TabBarBorderSize = 1.f;
  s.SeparatorTextBorderSize = 1.f;
  s.DockingSeparatorSize = 2.f;

  s.WindowTitleAlign = {0.0f, 0.5f};
  s.WindowMenuButtonPosition = ImGuiDir_None;
  s.AntiAliasedLines = true;
  s.AntiAliasedFill = true;

  auto &c = s.Colors;
  c[ImGuiCol_Text] = p.text;
  c[ImGuiCol_TextDisabled] = p.textMuted;
  c[ImGuiCol_WindowBg] = p.bgPanel;
  c[ImGuiCol_ChildBg] = {0, 0, 0, 0};
  c[ImGuiCol_PopupBg] = p.bgPopup;
  c[ImGuiCol_Border] = p.border;
  c[ImGuiCol_BorderShadow] = {0, 0, 0, 0};

  c[ImGuiCol_FrameBg] = p.bgInput;
  c[ImGuiCol_FrameBgHovered] = p.bgHover;
  c[ImGuiCol_FrameBgActive] = p.bgActive;

  c[ImGuiCol_TitleBg] = p.bgBase;
  c[ImGuiCol_TitleBgActive] = p.bgToolbar;
  c[ImGuiCol_TitleBgCollapsed] = p.bgBase;
  c[ImGuiCol_MenuBarBg] = p.bgToolbar;

  c[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0};
  c[ImGuiCol_ScrollbarGrab] = {0.26f, 0.28f, 0.32f, 0.72f};
  c[ImGuiCol_ScrollbarGrabHovered] = {0.36f, 0.38f, 0.43f, 0.9f};
  c[ImGuiCol_ScrollbarGrabActive] = p.accent;

  c[ImGuiCol_CheckMark] = p.accent;
  c[ImGuiCol_SliderGrab] = {p.accent.x * 0.72f, p.accent.y * 0.72f,
                            p.accent.z * 0.72f, 1.f};
  c[ImGuiCol_SliderGrabActive] = p.accent;

  c[ImGuiCol_Button] = p.bgSurface;
  c[ImGuiCol_ButtonHovered] = p.bgHover;
  c[ImGuiCol_ButtonActive] = p.accentSoft;

  c[ImGuiCol_Header] = p.bgSurface;
  c[ImGuiCol_HeaderHovered] = p.bgHover;
  c[ImGuiCol_HeaderActive] = p.accentSoft;

  c[ImGuiCol_Separator] = p.border;
  c[ImGuiCol_SeparatorHovered] = p.accent;
  c[ImGuiCol_SeparatorActive] = p.accent;

  c[ImGuiCol_ResizeGrip] = {0, 0, 0, 0};
  c[ImGuiCol_ResizeGripHovered] = p.accentSoft;
  c[ImGuiCol_ResizeGripActive] = p.accent;

  // Docking Tabs — sleek flat tabs with mint underline indicator
  c[ImGuiCol_Tab] = p.bgBase;
  c[ImGuiCol_TabHovered] = p.bgHover;
  c[ImGuiCol_TabSelected] = p.bgPanel;
  c[ImGuiCol_TabSelectedOverline] = p.accent;
  c[ImGuiCol_TabDimmed] = p.bgBase;
  c[ImGuiCol_TabDimmedSelected] = p.bgToolbar;
  c[ImGuiCol_TabDimmedSelectedOverline] = {p.accent.x, p.accent.y, p.accent.z,
                                            0.35f};

  c[ImGuiCol_DockingPreview] = {p.accent.x, p.accent.y, p.accent.z, 0.30f};
  c[ImGuiCol_DockingEmptyBg] = p.bgBase;

  c[ImGuiCol_TableHeaderBg] = p.bgToolbar;
  c[ImGuiCol_TableBorderStrong] = p.border;
  c[ImGuiCol_TableBorderLight] = {p.border.x, p.border.y, p.border.z, 0.55f};
  c[ImGuiCol_TableRowBg] = {0, 0, 0, 0};
  c[ImGuiCol_TableRowBgAlt] = {1, 1, 1, 0.02f};

  c[ImGuiCol_TextSelectedBg] = {p.accent.x, p.accent.y, p.accent.z, 0.32f};
  c[ImGuiCol_DragDropTarget] = p.accent;
  c[ImGuiCol_NavHighlight] = p.accent;
  c[ImGuiCol_ModalWindowDimBg] = {0.02f, 0.02f, 0.03f, 0.62f};

  ImGui::GetIO().FontGlobalScale = std::clamp(prefs.uiScale, 0.75f, 1.75f);
  if (prefs.uiScale != 1.0f) {
    s.ScaleAllSizes(std::clamp(prefs.uiScale, 0.75f, 1.75f));
    s.WindowBorderSize = 1.f;
    s.FrameBorderSize = 1.f;
    s.PopupBorderSize = 1.f;
    s.DockingSeparatorSize = 2.f;
  }
}

void loadEditorFonts(ImGuiIO &io, const EditorPrefs &prefs,
                     EditorFonts &fonts) {
  io.Fonts->Clear();
  const ImWchar *cyrillic = io.Fonts->GetGlyphRangesCyrillic();

  auto pickFirst = [](std::initializer_list<const char *> paths) -> const char * {
    std::error_code ec;
    for (const char *p : paths)
      if (fs::is_regular_file(p, ec))
        return p;
    return nullptr;
  };

  auto addFont = [&](const char *path, float size) -> ImFont * {
    if (!path)
      return io.Fonts->AddFontDefault();
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
    cfg.PixelSnapH = true;
    auto *f = io.Fonts->AddFontFromFileTTF(path, size, &cfg, cyrillic);
    return f ? f : io.Fonts->AddFontDefault();
  };

  // Prefer Inter if user installed it, cleanly fall back to Segoe UI (full Cyrillic)
  const char *uiRegular = pickFirst({
      "C:/Windows/Fonts/Inter-Regular.ttf",
      "C:/Windows/Fonts/segoeui.ttf",
  });
  const char *uiBold = pickFirst({
      "C:/Windows/Fonts/Inter-SemiBold.ttf",
      "C:/Windows/Fonts/seguisb.ttf",
      "C:/Windows/Fonts/segoeuib.ttf",
  });
  const char *monoPath = pickFirst({
      "C:/Windows/Fonts/CascadiaMono.ttf",
      "C:/Windows/Fonts/JetBrainsMono-Regular.ttf",
      "C:/Windows/Fonts/consola.ttf",
  });

  float fs = std::clamp(prefs.fontSize, 12.f, 22.f);
  float ms = std::clamp(prefs.monoFontSize, 11.f, 20.f);
  fonts.regular = addFont(uiRegular, fs);
  fonts.semibold = addFont(uiBold ? uiBold : uiRegular, fs);
  fonts.small = addFont(uiRegular, std::max(11.f, fs - 2.f));
  fonts.mono = addFont(monoPath ? monoPath : uiRegular, ms);
  fonts.monoSmall =
      addFont(monoPath ? monoPath : uiRegular, std::max(10.f, ms - 1.5f));
  fonts.loadedFontSize = fs;
  fonts.loadedMonoSize = ms;
  io.FontDefault = fonts.regular;
}

} // namespace fr
