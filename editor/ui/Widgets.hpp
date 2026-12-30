#pragma once
#include "Icons.hpp"
#include "Theme.hpp"
#include <glm/glm.hpp>
#include <string>

namespace fr {

struct ToastMessage {
  std::string text;
  enum class Level { Info, Success, Warning, Error } level = Level::Info;
  double expireAt = 0.0;
};

void showTooltip(const char *text);
void sectionHeader(const char *label, const ThemePalette &pal,
                   const EditorFonts &fonts);

// Aligned label + compact slider with double-click reset & monospace readout.
bool propSlider(const char *label, float &v, float lo, float hi,
                const char *fmt, const ThemePalette &pal,
                const EditorFonts &fonts, float defaultVal = 0.f,
                const char *tooltip = nullptr, bool hasDefault = false,
                float labelWidth = 116.f);

// Aligned label + drag float with double-click reset.
bool propDragFloat(const char *label, float &v, float speed, float lo, float hi,
                   const char *fmt, const EditorFonts &fonts,
                   float defaultVal = 0.f, const char *tooltip = nullptr,
                   bool hasDefault = false, float labelWidth = 116.f);

// Aligned label + color edit3.
bool propColor3(const char *label, glm::vec3 &color,
                const char *tooltip = nullptr, float labelWidth = 116.f);

// Aligned label + checkbox.
bool propCheckbox(const char *label, bool &v, const char *tooltip = nullptr,
                  float labelWidth = 116.f);

// Compact single-row XYZ vector control with Red/Green/Blue axis pills,
// double-click axis reset, optional uniform lock callback.
bool vec3Row(const char *id, const char *label, glm::vec3 &v, float speed,
             const glm::vec3 &resetVal, const char *fmt,
             const ThemePalette &pal, const EditorFonts &fonts,
             float labelWidth = 76.f, float minVal = 0.f, float maxVal = 0.f);

bool dvec3Row(const char *id, const char *label, glm::dvec3 &v, float speed,
              const glm::dvec3 &resetVal, const char *fmt,
              const ThemePalette &pal, const EditorFonts &fonts,
              float labelWidth = 76.f);

// Collapsible Inspector component card with icon, optional enable toggle,
// and context menu trigger (Reset / Copy / Paste / Remove).
struct ComponentCardResult {
  bool open = false;
  bool toggled = false;
  bool resetClicked = false;
  bool copyClicked = false;
  bool pasteClicked = false;
  bool removeClicked = false;
};
ComponentCardResult beginComponentCard(const char *id, const char *title,
                                       Icon icon, bool *enabled,
                                       bool removable, bool canPaste,
                                       bool defaultOpen,
                                       const ThemePalette &pal,
                                       const EditorFonts &fonts);
void endComponentCard();

// Compact rounded pill badge
void badge(const char *text, const ImVec4 &bg, const ImVec4 &fg,
           const EditorFonts &fonts);

// Search input box with embedded magnifying glass icon and clear button
bool searchBox(const char *id, char *buf, size_t bufSize, const char *hint,
               const ThemePalette &pal, float fixedWidth = 0.f);

} // namespace fr
